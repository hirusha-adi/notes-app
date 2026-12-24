import { expect, test as base, type Page } from '@playwright/test'
import { once } from 'node:events'
import { mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { server } from '../../server/http.mjs'
import { Workspaces } from '../../server/workspaces.mjs'

const login = { username: 'qa', password: 'local browser fixture only', secure: false }
const note = 'Private draft'
const editor = (page: Page) => page.locator('.cm-content:visible')
const session = (page: Page, url: string) =>
  page.request.post(url + '/api/session', { headers: { Origin: url }, data: {} })
const metadata = (page: Page) => page.evaluate(() =>
  [localStorage, sessionStorage].flatMap(storage =>
    Object.keys(storage).filter(key => key === 'vesper:last' || key.startsWith('vesper:workspace:'))))

type Site = { url: string, path: string, codes: string[] }
type Delivery = 'disabled' | 'available' | 'offline'

const test = base.extend<{ site: Site, delivery: Delivery }>({
  delivery: ['disabled', { option: true }],
  site: async ({context, delivery}, use) => {
    const root = await mkdtemp(join(tmpdir(), 'vesper-auth-'))
    const workspace = join(root, 'Field notes')
    const path = join(workspace, 'Welcome.md')
    const store = new Workspaces(root)
    // Each test has a fresh challenge store and a local delivery stub. No
    // Discord account, webhook connection or deployment secret is involved.
    const codes: string[] = []
    const webhook = 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68)
    const http = server(store, {
      ...login,
      discordWebhook: delivery === 'disabled' ? undefined : webhook,
      deliverCode: async (code: string) => {
        if (delivery === 'offline') throw new Error('Private delivery failure detail')
        codes.push(code)
      }
    })
    try {
      await mkdir(workspace)
      await writeFile(path, note)
      await store.init()
      http.listen(0, '127.0.0.1')
      await once(http, 'listening')
      await use({ url: 'http://127.0.0.1:' + http.address().port, path, codes })
      for (const page of context.pages()) expect(await page.pageErrors()).toEqual([])
    } finally {
      for (const page of context.pages()) await page.close()
      if (http.listening) await new Promise(resolve => http.close(resolve))
      await store.close()
      await rm(root, { recursive: true, force: true })
    }
  }
})

async function submitPassword(page: Page, password = login.password) {
  await page.locator('#username').fill(login.username)
  await page.locator('#password').fill(password)
  await expect(page.locator('#otp')).toBeHidden()
  const response = page.waitForResponse('**/api/login')
  await page.getByRole('button', { name: 'Sign in', exact: true }).click()
  return response
}

async function signIn(page: Page) {
  const response = await submitPassword(page)
  expect(response.status()).toBe(200)
  await expect(page.locator('#login')).toBeHidden()
  await expect(editor(page)).toContainText(note)
  await expect(page.locator('.vesper:not([inert])')).toBeVisible()
  return response
}

async function signOut(page: Page) {
  await page.getByRole('button', { name: 'Field notes', exact: true }).click()
  await page.getByRole('button', { name: 'Sign out', exact: true }).click()
}

async function expectLocked(page: Page) {
  await expect(page.locator('#login')).toBeVisible()
  await expect(page.locator('body')).toHaveAttribute('data-private', '')
  await expect(page.locator('#password')).toHaveValue('')
}

test('sign-out locks both tabs, removes workspace metadata and revokes the cookie', async ({page, context, site}) => {
  await page.goto(site.url)
  await expectLocked(page)
  await page.evaluate(() => {
    localStorage.setItem('vesper:last', '"Previous notes"')
    localStorage.setItem('vesper:workspace:Previous notes', '{"path":"Personal.md"}')
  })
  await page.reload()
  await expectLocked(page)
  expect(await metadata(page)).toEqual([])
  await signIn(page)
  const other = await context.newPage()
  await other.goto(site.url)
  await expect(editor(other)).toContainText(note)
  for (const tab of [page, other]) expect(await metadata(tab)).toContain('vesper:last')

  const revoked = other.waitForResponse('**/api/logout')
  await signOut(other)
  expect((await revoked).ok()).toBe(true)
  for (const tab of [page, other]) {
    await expectLocked(tab)
    await expect.poll(() => metadata(tab)).toEqual([])
  }
  expect((await session(page, site.url)).status()).toBe(401)
  await page.reload()
  await expectLocked(page)
})

test('failed logout stays locked on reload until revocation can be retried', async ({page, site}) => {
  await page.goto(site.url)
  await signIn(page)
  await page.route('**/api/logout', route => route.abort('failed'))
  await signOut(page)
  const retry = page.locator('#retry-logout')
  await expect(retry).toBeVisible()
  await expectLocked(page)
  expect((await session(page, site.url)).ok()).toBe(true)
  await page.reload()
  await expectLocked(page)
  await expect(retry).toBeVisible()
  await expect(page.locator('.vesper')).toHaveCount(0)
  await page.unroute('**/api/logout')
  const revoked = page.waitForResponse('**/api/logout')
  await retry.click()
  expect((await revoked).ok()).toBe(true)
  await expect(retry).toBeHidden()
  expect((await session(page, site.url)).status()).toBe(401)
  await page.reload()
  await expectLocked(page)
  await expect(retry).toBeHidden()
})

test('malformed session data cannot open even an authenticated workspace', async ({page, site}) => {
  await page.goto(site.url)
  await signIn(page)
  await page.route('**/api/session', route => route.fulfill({ json: { token: 'bad', expiresInMs: 60000 } }))
  await page.reload()
  await expectLocked(page)
  await expect(page.locator('.vesper')).toHaveCount(0)
})

test('an idle tab locks at the reported deadline without waiting for an API error', async ({page, site}) => {
  await page.clock.install()
  await page.goto(site.url)
  const response = await signIn(page)
  const { expiresInMs } = await response.json()
  expect(expiresInMs).toBeGreaterThan(0)
  await page.clock.fastForward(expiresInMs + 1000)
  await expectLocked(page)
})

test('reauthentication preserves edits when the session expires during save', async ({page, site}) => {
  await page.goto(site.url)
  await signIn(page)
  await page.route('**/api/save', route => route.fulfill({
    status: 401, json: { error: 'Sign in to continue.' }
  }), { times: 1 })
  await editor(page).click()
  await page.keyboard.press('Control+End')
  await page.keyboard.insertText(' in progress')
  await expectLocked(page)
  expect(await readFile(site.path, 'utf8')).toBe(note)
  await signIn(page)
  await expect(editor(page)).toContainText(note + ' in progress')
  await editor(page).click()
  await page.keyboard.press('Control+s')
  await expect.poll(() => readFile(site.path, 'utf8')).toBe(note + ' in progress')
})

async function verifyCode(page: Page, code: string) {
  await page.getByLabel('Discord code').fill(code)
  const response = page.waitForResponse('**/api/verify')
  await page.getByRole('button', { name: 'Verify code', exact: true }).click()
  return response
}

test.describe('Discord verification', () => {
  test.use({ delivery: 'available' })
  test('requires both steps, permits a correction, and revokes access at sign-out', async ({page, site}) => {
    await page.goto(site.url)
    expect((await submitPassword(page, 'incorrect fixture password')).status()).toBe(401)
    await expectLocked(page)
    expect(site.codes).toEqual([])
    expect((await session(page, site.url)).status()).toBe(401)

    const response = await submitPassword(page)
    expect(response.status()).toBe(202)
    const data = await response.json()
    expect(data.challenge).toEqual(expect.any(String))
    expect(data.expiresInMs).toBe(180000)
    expect(data).not.toHaveProperty('token')
    expect(data).not.toHaveProperty('code')
    await expect(page.getByLabel('Discord code')).toBeVisible()
    await expect(page.getByLabel('Discord code')).toHaveAttribute('autocomplete', 'one-time-code')
    await expect(page.locator('#login')).toContainText('3 minutes')
    await expectLocked(page)
    await expect(page.locator('.vesper')).toHaveCount(0)
    expect((await session(page, site.url)).status()).toBe(401)
    expect(site.codes).toHaveLength(1)
    const [code] = site.codes
    expect(code).toMatch(/^\d{6}$/)
    const typo = (code[0] === '0' ? '1' : '0') + code.slice(1)
    expect((await verifyCode(page, typo)).status()).toBe(401)
    await expectLocked(page)
    await expect(page.getByLabel('Discord code')).toHaveValue('')
    expect((await session(page, site.url)).status()).toBe(401)

    expect((await verifyCode(page, code)).status()).toBe(200)
    await expect(editor(page)).toContainText(note)
    await expect(page.locator('#otp')).toHaveValue('')
    expect((await session(page, site.url)).ok()).toBe(true)
    expect(site.codes).toHaveLength(1)
    const revoked = page.waitForResponse('**/api/logout')
    await signOut(page)
    expect((await revoked).ok()).toBe(true)
    await expectLocked(page)
    expect((await session(page, site.url)).status()).toBe(401)
  })

  test('a pending code expires after three minutes and returns to sign-in', async ({page, site}) => {
    await page.clock.install()
    await page.goto(site.url)
    expect((await submitPassword(page)).status()).toBe(202)
    await page.getByLabel('Discord code').fill('123')
    await page.clock.fastForward(181000)
    await expectLocked(page)
    await expect(page.locator('#username')).toBeVisible()
    await expect(page.locator('#notice')).toContainText('code is no longer valid')
    await expect(page.locator('#otp')).toHaveValue('')
    expect((await session(page, site.url)).status()).toBe(401)
  })

  test('Back clears the challenge form without signing in', async ({page, site}) => {
    await page.goto(site.url)
    expect((await submitPassword(page)).status()).toBe(202)
    await page.getByLabel('Discord code').fill('123')
    await page.locator('#back-to-login').click()
    await expectLocked(page)
    await expect(page.locator('#username')).toBeVisible()
    await expect(page.locator('#otp')).toBeHidden()
    await expect(page.locator('#otp')).toHaveValue('')
    expect((await session(page, site.url)).status()).toBe(401)
  })
})

test.describe('Discord delivery failure', () => {
  test.use({ delivery: 'offline' })
  test('reports a safe error and leaves notes locked', async ({page, site}) => {
    await page.goto(site.url)
    const response = await submitPassword(page)
    expect(response.status()).toBe(503)
    expect(await response.text()).not.toContain('Private delivery failure detail')
    await expectLocked(page)
    await expect(page.locator('#notice')).toContainText('Could not confirm delivery of a Discord code')
    await expect(page.locator('#otp')).toBeHidden()
    expect(site.codes).toEqual([])
    expect((await session(page, site.url)).status()).toBe(401)
  })
})
