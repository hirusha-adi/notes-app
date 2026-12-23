import { expect, test as base, type Page } from '@playwright/test'
import { execFileSync } from 'node:child_process'
import { once } from 'node:events'
import { mkdtemp, mkdir, readFile, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { core } from '../../server/core.mjs'
import { server } from '../../server/http.mjs'
import { Workspaces } from '../../server/workspaces.mjs'

const login = { username: 'qa', password: 'local fixture', secure: false }
const read = (path: string) => readFile(path, 'utf8')
const button = (page: Page, name: string) => page.getByRole('button', { name, exact: true })
const editor = (page: Page) => page.locator('.cm-content:visible')
const ready = (page: Page) => expect(page.locator('.vesper:not([inert])')).toBeVisible()
function git(cwd: string, ...args: string[]) {
  return execFileSync('git', args, {cwd, encoding: 'utf8', env: {
    ...process.env, GIT_CONFIG_GLOBAL: '/dev/null', GIT_CONFIG_NOSYSTEM: '1'
  }}).trim()
}

interface Workspace {
  home: string
  remote: string
  web: string
}

// Use two real checkouts and a local bare repository. No deployment directory,
// service, remote account or inherited browser session participates in this test.
const test = base.extend<{ workspace: Workspace }>({
  workspace: async ({page}, use) => {
    const root = await mkdtemp(join(tmpdir(), 'vesper-browser-'))
    const home = join(root, 'desktop')
    const remote = join(root, 'notes.git')
    const data = join(root, 'data')
    const web = join(data, 'Field notes')
    const store = new Workspaces(data, { localRemotes: root })
    const http = server(store, login)
    try {
      await mkdir(join(home, 'Docs'), {recursive: true})
      await mkdir(data)
      await writeFile(join(home, 'Welcome.md'), '# Welcome\n\nTry test here.\n')
      await writeFile(join(home, 'Docs/Example.md'), 'The lest example.\n')
      git(root, 'init', '-q', '--bare', '--initial-branch=main', remote)
      await core(home, 'initialize')
      await core(home, 'setOrigin', {arg: remote})
      await core(home, 'push', {arg: remote})
      git(root, 'clone', '-q', '--no-local', remote, web)
      await store.init()
      http.listen(0, '127.0.0.1')
      await once(http, 'listening')
      await page.goto('http://127.0.0.1:' + http.address().port)
      await page.locator('#username').fill(login.username)
      await page.locator('#password').fill(login.password)
      await button(page, 'Sign in').click()
      await expect(editor(page)).toContainText('Try test here.')
      await ready(page)
      await use({ home, remote, web })
      expect(await page.pageErrors()).toEqual([])
    } finally {
      await page.close()
      if (http.listening) await new Promise(resolve => http.close(resolve))
      await store.close()
      await rm(root, {recursive: true, force: true})
    }
  }
})

test('fresh clone pulls, edits, commits and pushes back to the desktop branch', async ({page, workspace}) => {
  const {home, web, remote} = workspace
  await expect(button(page, 'Pull from origin')).toBeVisible()
  await writeFile(join(home, 'Welcome.md'), '# Back home\n\nFrom desktop.\n')
  await writeFile(join(home, 'Travel.md'), 'Packing list\n')
  await core(home, 'commit', {arg: 'Desktop changes'})
  await core(home, 'push', {arg: remote})
  await button(page, 'Pull from origin').click()
  const confirm = page.getByRole('dialog', {name: 'Pull from origin?'})
  await expect(confirm).toContainText(remote)
  await confirm.getByRole('button', {name: 'Pull'}).click()
  await expect(editor(page)).toContainText('From desktop.')
  await expect(page.locator('[data-path="Travel.md"]')).toBeVisible()
  expect(git(web, 'rev-parse', 'HEAD')).toBe(git(home, 'rev-parse', 'HEAD'))
  await button(page, 'Markdown only').click()
  await expect(page.locator('.cm-lineNumbers:visible')).toBeVisible()
  await page.keyboard.press('Control+End')
  await page.keyboard.insertText('Added from my browser.')
  await button(page, 'Git history').click()
  const settings = page.getByRole('dialog', {name: 'Settings'})
  await expect(settings).toContainText('Last push · Never')
  await settings.getByLabel('Commit message').fill('Travel update')
  await button(page, 'Commit changes').click()
  await expect(settings.locator('.versions')).toContainText('Travel update')
  await button(page, 'Push now').click()
  await page.getByRole('dialog', {name: 'Push now'}).getByRole('button', {name: 'Push now'}).click()
  await expect(settings).toContainText('Branch pushed to origin.')
  await expect(settings).not.toContainText('Last push · Never')
  await button(page, 'Done').click()
  await core(home, 'pull', {arg: remote})
  expect(await read(join(home, 'Welcome.md'))).toBe('# Back home\n\nFrom desktop.\nAdded from my browser.')
  expect(git(home, 'rev-parse', 'HEAD')).toBe(git(web, 'rev-parse', 'HEAD'))
  expect(git(web, 'status', '--porcelain')).toBe('')
  await page.reload()
  await expect(editor(page)).toContainText('Added from my browser.')
  await expect(button(page, 'Pull from origin')).toHaveAttribute('title', /Last push/)
})

test('folder creation, bookmarks, tags, preferences and sign out', async ({page, workspace}) => {
  await page.locator('[data-path="Docs"]').click()
  await page.locator('.vsidebar .new').click()
  const create = page.getByRole('dialog', {name: 'New note'})
  await expect(create).toContainText('Field notes/Docs')
  await create.getByRole('textbox').fill('Ideas')
  await create.getByRole('button', {name: 'Create'}).click()
  const row = page.locator('[data-path="Docs/Ideas.md"]')
  await expect(row).toHaveAttribute('aria-current', 'true')
  await row.click({button: 'right'})
  await button(page, 'Bookmark').click()
  await button(page, 'Bookmarks').click()
  await expect(page.locator('.vfiles')).toContainText('Docs/Ideas.md')
  await button(page, 'Edit tags').click()
  await page.getByLabel('Add tags, separated by commas').fill('field, study/notes')
  await button(page, 'Done').click()
  await expect(page.getByRole('dialog', {name: 'Edit tags'})).toHaveCount(0)
  expect(await read(join(workspace.web, 'Docs/Ideas.md'))).toContain('study/notes')
  await page.getByLabel('Notes, globs or #tags').fill('#field')
  await expect(page.locator('.vfiles')).toContainText('Ideas.md')
  await button(page, 'Appearance').click()
  await button(page, 'AMOLED').click()
  await expect(page.locator('html')).toHaveAttribute('data-scheme', 'amoled')
  await button(page, 'Done').click()
  await expect(page.locator('.vsettings')).toHaveCount(0)
  await page.reload()
  await expect(page.locator('html')).toHaveAttribute('data-scheme', 'amoled')
  await button(page, 'Field notes').click()
  await button(page, 'Sign out').click()
  await expect(page.locator('#login')).toBeVisible()
})

test('workspace shell patterns replace and undo across closed files after Escape', async ({page, workspace}) => {
  await button(page, 'Search workspace').click()
  await page.getByLabel('Search Markdown').fill('{t,l}est')
  await expect(page.getByLabel('Search in other files')).toBeChecked()
  await expect(page.locator('.vresults mark')).toHaveCount(2)
  await button(page, 'Replace').click()
  await page.getByLabel('Replace with').fill('revised')
  await button(page, 'Replace all').click()
  await page.getByRole('dialog', {name: 'Replace all matches?'}).getByRole('button', {name: 'Replace all'}).click()
  await expect(editor(page)).toContainText('Try revised here.')
  const other = join(workspace.web, 'Docs/Example.md')
  expect(await read(other)).toContain('revised')
  await ready(page)
  await page.keyboard.press('Escape')
  await expect(page.locator('.vsearch')).toBeHidden()
  await page.keyboard.press('Control+z')
  await expect(editor(page)).toContainText('Try test here.')
  expect(await read(other)).toContain('lest')
  await ready(page)
  await page.keyboard.press('Control+Shift+z')
  await expect(editor(page)).toContainText('Try revised here.')
  expect(await read(other)).toContain('revised')
})

test('scheduled backup preferences, integrity check and safe restore', async ({page, workspace}) => {
  await button(page, 'Backups').click()
  const dialog = page.getByRole('dialog', {name: 'Settings'})
  await expect(dialog.getByLabel('Keep automatic backups')).toHaveValue('2')
  await expect(dialog.getByLabel('Back up every')).toHaveValue('1')
  await dialog.getByLabel('Keep automatic backups').fill('4')
  await button(page, 'Apply').click()
  await expect(dialog).toContainText('Settings saved')
  await button(page, 'Back up now').click()
  await dialog.locator('.versions button').first().click()
  await button(page, 'Verify').click()
  await expect(dialog).toContainText('Backup verified.')
  await button(page, 'Done').click()
  await editor(page).click()
  await page.keyboard.press('Control+End')
  await page.keyboard.insertText('Extra draft')
  await button(page, 'Backups').click()
  await dialog.locator('.versions button').first().click()
  await button(page, 'Browse backup files').click()
  const incoming = page.waitForEvent('download')
  await page.getByRole('dialog', {name: 'Download a file from backup'}).getByRole('button',{name: 'Welcome.md'}).click()
  const download = await incoming
  expect(download.suggestedFilename()).toBe('Welcome.md')
  expect(await read(await download.path())).toBe('# Welcome\n\nTry test here.\n')
  await button(page, 'Restore').click()
  await button(page, 'Restore backup').click()
  await expect(dialog).toContainText('Workspace restored.')
  await expect(dialog.locator('.versions')).toContainText('safety')
  await button(page, 'Done').click()
  await expect(editor(page)).not.toContainText('Extra draft')
  expect(await read(join(workspace.web, 'Welcome.md'))).toBe('# Welcome\n\nTry test here.\n')
})

test('search jumps to a later section and edits preserve surrounding pages', async ({page, workspace}) => {
  const path = join(workspace.web, 'Journal.md')
  const row = 'x'.repeat(126) + '\r\n'
  const prefix = row.repeat(4096) // 512 KiB, exactly one full section
  const tail = row.repeat(256)
  const source = prefix + 'Tomorrow\r\nCoffee ☕ at the Bridge\r\n' + tail
  await writeFile(path, source)
  await page.keyboard.press('F5')
  await page.locator('[data-path="Journal.md"]').click()
  await button(page, 'Markdown only').click()
  await expect(button(page, 'Next section')).toBeEnabled()
  const gutter = page.locator('.cm-activeLineGutter:visible')
  await expect(gutter).toHaveText('1')
  await button(page, 'Search workspace').click()
  await page.getByLabel('Search Markdown').fill('Bridge')
  await page.locator('.vresults mark').click()
  await expect(gutter).toHaveText('4098')
  await page.keyboard.press('Escape')
  expect(await page.evaluate(()=>window.getSelection()?.toString())).toBe('Bridge')
  await page.keyboard.insertText('Library')
  await page.keyboard.press('Control+s')
  const edited = source.replace('Bridge', 'Library')
  await expect.poll(async () => (await read(path)) === edited).toBe(true)
  await page.keyboard.press('Control+Alt+ArrowLeft')
  await expect(gutter).toHaveText('1')
  await button(page, 'Next section').click()
  await expect(gutter).toHaveText('4097')
  await expect(editor(page)).toContainText('Coffee ☕ at the Library')
})
