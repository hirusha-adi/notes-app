import { expect, test, type Page } from '@playwright/test'
import { once } from 'node:events'
import { mkdir, mkdtemp, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { server } from '../../server/http.mjs'
import { Workspaces } from '../../server/workspaces.mjs'

const credentials = { username: 'qa', password: 'local terminal browser fixture' }
const button = (page: Page, name: string) => page.getByRole('button', { name, exact: true })

async function openTerminal(tab: Page, password: string) {
  await tab.locator('#password').fill(password)
  const response = tab.waitForResponse('**/api/terminal/open')
  await button(tab, 'Open terminal').click()
  return response
}

test('a file opens a password-protected terminal in its folder until the notes session signs out', async ({page, context}) => {
  test.skip(process.platform !== 'linux', 'The container terminal uses a Linux helper.')
  const root = await mkdtemp(join(tmpdir(), 'vesper-terminal-'))
  const workspace = join(root, 'Notebook')
  const folder = join(workspace, 'Docs')
  const store = new Workspaces(root, { containerTerminal: true })
  // Only the initial notes login should send a code. Delivery stays local.
  const codes: string[] = []
  const http = server(store, {
    ...credentials, secure: false, containerTerminal: true,
    discordWebhook: 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68),
    deliverCode: async (code: string) => { codes.push(code) }
  })
  try {
    await mkdir(folder, { recursive: true })
    await writeFile(join(workspace, 'Welcome.md'), 'Home note')
    await writeFile(join(folder, 'Plan.md'), 'Project outline')
    await store.init()
    http.listen(0, '127.0.0.1')
    await once(http, 'listening')
    const url = 'http://127.0.0.1:' + http.address().port
    const denied = await page.request.post(url + '/api/terminal/open', {
      headers: { Origin: url },
      data: { workspace: 'Notebook', folder: 'Docs', password: credentials.password, cols: 80, rows: 24 }
    })
    expect(denied.status()).toBe(401)
    expect(codes).toHaveLength(0)

    await page.goto(url)
    await page.locator('#username').fill(credentials.username)
    await page.locator('#password').fill(credentials.password)
    await button(page, 'Sign in').click()
    await expect(page.getByLabel('Discord code')).toBeVisible()
    expect(codes).toHaveLength(1)
    await page.getByLabel('Discord code').fill(codes[0])
    await button(page, 'Verify code').click()
    const editor = page.locator('.cm-content:visible')
    await expect(editor).toContainText('Home note')
    await expect(page.locator('.vesper:not([inert])')).toBeVisible()
    await page.locator('[data-path="Docs"]').click()
    const file = page.locator('[data-path="Docs/Plan.md"]')
    await file.click({ button: 'right' })
    const tab = context.waitForEvent('page')
    await button(page, 'Open in terminal').click()
    const terminal = await tab
    await terminal.waitForURL(location => location.pathname === '/terminal.html')
    expect(await terminal.evaluate(() => window.opener === null)).toBe(true)
    const screen = terminal.locator('#terminal .xterm')
    await expect(terminal.locator('#folder')).toContainText('Notebook/Docs')
    await expect(terminal.locator('#password')).toBeVisible()
    await expect(terminal.locator('#password')).toHaveValue('')
    await expect(terminal.locator('#username, #otp')).toHaveCount(0)
    await expect(screen).toBeHidden()

    const retry = await openTerminal(terminal, 'mistyped fixture password')
    expect(retry.status()).toBe(403)
    await expect(terminal.locator('#notice')).not.toBeEmpty()
    await expect(screen).toBeHidden()
    const stream = await openTerminal(terminal, credentials.password)
    expect(stream.status()).toBe(200)
    expect(stream.headers()['content-type']).toContain('application/octet-stream')
    expect(codes).toHaveLength(1)
    await expect(screen).toBeVisible()
    await screen.locator('.xterm-helper-textarea').focus()
    await terminal.keyboard.type('pwd')
    await terminal.keyboard.press('Enter')
    // Match a complete output line so the shell prompt alone cannot pass.
    const rows = screen.locator('.xterm-rows > div')
    await expect.poll(async () => (await rows.allTextContents()).map(line => line.trim())).toContain(folder)

    await page.bringToFront()
    await file.click()
    await expect(editor).toContainText('Project outline')
    await button(page, 'Notebook').click()
    const logout = page.waitForResponse('**/api/logout')
    await button(page, 'Sign out').click()
    expect((await logout).ok()).toBe(true)
    await expect(page.locator('#login')).toBeVisible()
    await expect(terminal.getByRole('heading', { name: 'Terminal closed' })).toBeVisible()
    await expect(screen).toBeHidden()
    for (const tab of context.pages()) expect(await tab.pageErrors()).toEqual([])
  } finally {
    for (const tab of context.pages()) await tab.close()
    if (http.listening) await new Promise(resolve => http.close(resolve))
    await store.close()
    await rm(root, { recursive: true, force: true })
  }
})
