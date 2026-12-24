import { expect, test as base, type Page } from '@playwright/test'
import { once } from 'node:events'
import { mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { Secret, TOTP } from 'otpauth'
import { server } from '../../server/http.mjs'
import { Workspaces } from '../../server/workspaces.mjs'

const login = { username: 'qa', password: 'local browser fixture only', secure: false }
const secret = new Secret({ size: 20 }).base32
const note = 'Private draft'
const editor = (page: Page) => page.locator('.cm-content:visible')
const session = (page: Page, url: string) =>
  page.request.post(url + '/api/session', { headers: { Origin: url }, data: {} })
const metadata = (page: Page) => page.evaluate(() =>
  [localStorage, sessionStorage].flatMap(storage =>
    Object.keys(storage).filter(key => key === 'vesper:last' || key.startsWith('vesper:workspace:'))))

const test = base.extend<{ site: { url: string, path: string }, otp: boolean }>({
  otp: [false, { option: true }],
  site: async ({context, otp}, use) => {
    const root = await mkdtemp(join(tmpdir(), 'vesper-auth-'))
    const workspace = join(root, 'Field notes')
    const path = join(workspace, 'Welcome.md')
    const store = new Workspaces(root)
    const http = server(store, { ...login, totpSecret: otp ? secret : undefined })
    try {
      await mkdir(workspace)
      await writeFile(path, note)
      await store.init()
      http.listen(0, '127.0.0.1')
      await once(http, 'listening')
      await use({ url: 'http://127.0.0.1:' + http.address().port, path })
      for (const page of context.pages()) expect(await page.pageErrors()).toEqual([])
    } finally {
      for (const page of context.pages()) await page.close()
      if (http.listening) await new Promise(resolve => http.close(resolve))
      await store.close()
      await rm(root, { recursive: true, force: true })
    }
  }
})

async function signIn(page: Page, otp = false) {
  await page.locator('#username').fill(login.username)
  await page.locator('#password').fill(login.password)
  if (otp) {
    const input = page.getByLabel('Authenticator code')
    await expect(input).toHaveAttribute('autocomplete', 'one-time-code')
    await input.fill(new TOTP({ secret }).generate())
  } else {
    await expect(page.locator('#otp')).toBeHidden()
  }
  await page.locator('#submit').click()
  await expect(page.locator('#login')).toBeHidden()
  await expect(editor(page)).toContainText(note)
  await expect(page.locator('.vesper:not([inert])')).toBeVisible()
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
  const response = page.waitForResponse('**/api/login')
  await signIn(page)
  const { expiresInMs } = await (await response).json()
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

test.describe('optional authenticator', () => {
  test.use({ otp: true })
  test('the configured one-time code field signs in and is cleared', async ({page, site}) => {
    await page.goto(site.url)
    await signIn(page, true)
    await expect(page.locator('#otp')).toHaveValue('')
  })
})
