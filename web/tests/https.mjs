// Exercise the web guide's proxy and production image on an isolated network.
// Only Caddy publishes a port, chosen by Docker and bound to loopback.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { randomBytes } from 'node:crypto'
import { mkdtempSync, writeFileSync, readFileSync, mkdirSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { chromium, expect } from '@playwright/test'
import { fileURLToPath } from 'node:url'

const docker = (...args) => execFileSync('docker', args, {encoding:'utf8'}).trim()
const rootless = docker('info','--format','{{json .SecurityOptions}}').includes('name=rootless')
if (!rootless && process.getuid() !== 1000)
  throw new Error('Run as UID 1000 when using rootful Docker.')
const temp = mkdtempSync(join(tmpdir(),'vesper-https-'))
const network = 'vesper-https-' + randomBytes(6).toString('hex')
const proxy = network + '-caddy', service = network + '-app'
// An explicit subnet lets the test reuse Caddy's original IP for a different
// container and assign its alias to a new IP without relying on allocation order.
const prefix = '10.' + randomBytes(2).join('.') + '.'
const oldIP = prefix + '2', newIP = prefix + '4'
const cleanup = []
let browser

try {
  const dir = join(temp,'data'), env = join(temp,'login'), caddy = join(temp,'Caddyfile')
  mkdirSync(dir,{mode:0o700})
  const gh = join(temp,'gh')
  mkdirSync(gh,{mode:0o700})
  writeFileSync(join(gh,'marker'),'synthetic test file')
  const docs = readFileSync(new URL('../../docs/web.md',import.meta.url),'utf8')
  const example = docs.split('```caddy\n')[1].split('```')[0]
  assert.match(example, /^notes\.example\.org \{/)
  writeFileSync(caddy, '{\n  auto_https disable_redirects\n  admin off\n}\n' +
    example.replace('notes.example.org {','https://localhost:8443 {\n    tls internal'))
  docker('network','create','--subnet',prefix+'0/29',network)
  cleanup.push(() => docker('network','rm',network))
  docker('run','--rm','--detach','--name',proxy,'--network',network,'--memory=144m',
    '--network-alias','caddy','--ip',oldIP,
    '-p','127.0.0.1:0:8443','-v',caddy+':/etc/caddy/Caddyfile:ro','caddy:2-alpine')
  cleanup.push(() => docker('rm','--force',proxy))

  const port = docker('port',proxy,'8443/tcp').split(':')[1]
  const origin = 'https://localhost:' + port
  const pass = randomBytes(30).toString('hex')
  const stub = fileURLToPath(new URL('./discord-stub.mjs', import.meta.url))
  const webhook = 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68)
  writeFileSync(env, ['NOTES_USERNAME=qa','NOTES_PASSWORD='+pass,'NOTES_DISCORD_WEBHOOK_URL='+webhook,
    'NOTES_PUBLIC_ORIGIN='+origin,'NOTES_TRUSTED_PROXIES=docker:caddy','NOTES_IDLE_MINUTES=2',
    'NOTES_GITHUB_REPOSITORIES=example/notes'].join('\n')+'\n',{mode:0o600})
  docker('run','--rm','--detach','--pull=never','--name',service,'--network',network,
    '--network-alias','hirusha-notes-app','--ip',prefix+'3','--user',rootless ? '0:0' : '1000:1000',
    '--memory=512m','--init','--read-only','--cap-drop=ALL','--security-opt=no-new-privileges=true',
    '--tmpfs','/tmp:rw,nosuid,nodev,noexec,mode=1777,size=128m',
    '-v',dir+':/data','-v',gh+':/run/gh:ro','-v',env+':/run/secrets/vesper_login:ro',
    '--add-host','discord.com:127.0.0.1','-v',stub+':/fixture.mjs:ro','vesper-web:local',
    'node','--import=file:///fixture.mjs','web/server/index.mjs')
  cleanup.push(() => docker('rm','--force',service))

  // Wait for the app's health check and for Docker's network to be ready
  // before Chromium establishes any connections.
  await expect.poll(() => docker('inspect','-f','{{.State.Health.Status}}',service),
    {timeout:30000,intervals:[500,1000]}).toBe('healthy')
  browser = await chromium.launch()
  // The private CA exists only for the lifetime of this test.
  const context = await browser.newContext({ignoreHTTPSErrors:true, viewport:{width:390,height:700}})
  context.setDefaultTimeout(10000)
  context.on('requestfailed', r => {
    const path = new URL(r.url()).pathname, failure = r.failure().errorText
    // Cross-tab sign-out aborts the long-lived response by design.
    if (path !== '/api/terminal/open' || failure !== 'net::ERR_ABORTED') console.log(path, failure)
  })
  const page = await context.newPage()
  const result = await page.goto(origin)
  assert.ok(result.ok())
  assert.equal(result.headers()['strict-transport-security'], 'max-age=31536000')
  await page.locator('#username').fill('qa')
  await page.locator('#password').fill(pass)
  await page.locator('#submit').click()
  await page.locator('#otp').waitFor()
  assert.equal((await context.cookies()).length,0)
  await page.locator('#otp').fill(docker('exec',service,'cat','/tmp/fixture-code'))
  await page.locator('#submit').click()
  await page.locator('.cm-content:visible').waitFor()
  const [cookie] = await context.cookies()
  assert.equal(cookie.name,'__Host-vesper')
  assert.ok(cookie.secure && cookie.httpOnly && cookie.sameSite==='Strict')
  console.log('Mobile sign-in with MFA and Secure __Host- cookie via local HTTPS Caddy OK')
  await page.reload()
  await page.locator('.cm-content:visible').waitFor()

  const other = await context.newPage()
  await other.setViewportSize({width:1400,height:840})
  await other.goto(origin)
  await other.locator('.cm-content:visible').waitFor()
  await other.locator('[data-path="Welcome.md"]').click({button:'right'})
  const opened = context.waitForEvent('page')
  await other.getByRole('button',{name:'Open in terminal',exact:true}).click()
  const shell = await opened
  await shell.setViewportSize({width:1100,height:620})
  await shell.locator('#password').fill(pass)
  const connected = shell.waitForResponse('**/api/terminal/open')
  await shell.locator('#submit').click()
  assert.equal((await connected).status(),200)
  const output = shell.locator('.xterm-rows > div')
  await shell.locator('.xterm-helper-textarea').focus()
  async function command(text, line) {
    await shell.keyboard.insertText(text)
    await shell.keyboard.press('Enter')
    await expect.poll(async () => (await output.allTextContents()).map(row => row.trim())).toContain(line)
  }
  await command('pwd','/data/Vesper Notes')
  await command('ls Welcome.md','Welcome.md')
  await command('sleep 60 & echo running','running')
  const processes = () => docker('top',service,'-eo','pid,comm').split('\n').map(line => line.trim().split(/\s+/)[1])
  await expect.poll(processes).toEqual(expect.arrayContaining(['vesper-terminal','sleep']))
  // Only disposable files are mounted. Check read permission with redirection
  // so a failed sandbox never dumps even fixture credentials into test logs.
  for (const path of ['/run/secrets/vesper_login','/run/gh/marker','/tmp/fixture-code'])
    await command('if true < '+path+'; then echo UNEXPECTED; else echo blocked-'+path+'; fi','blocked-'+path)
  console.log('Container PTY, initial folder, file access and denial of all three private mounts OK')
  await other.bringToFront()
  await other.getByRole('button',{name:'Vesper Notes',exact:true}).click()
  await other.getByRole('button',{name:'Sign out',exact:true}).click()
  await page.locator('#login').waitFor()
  await other.locator('#username').waitFor()
  assert.equal((await context.cookies()).length,0)
  await expect(page.locator('.cm-content')).toHaveCount(0)
  await expect(shell.locator('#title')).toHaveText('Terminal closed')
  await expect(shell.locator('.xterm')).toHaveCount(0)
  await expect.poll(processes).not.toContain('vesper-terminal')
  await expect.poll(processes).not.toContain('sleep')
  console.log('HTTPS reload, cross-tab lock, cookie removal and shell process cleanup OK')

  await context.close()
  docker('network','disconnect',network,proxy)
  // Only the alias moves. Leave the app running and use the existing image
  // for two disposable, unprivileged peers with no mounts or credentials.
  const replacement = network + '-replacement'
  const peer = ['run','--rm','--pull=never','--network',network,'--no-healthcheck',
    '--read-only','--cap-drop=ALL','--memory=96m']
  docker(...peer,'--detach','--name',replacement,'--ip',newIP,'--network-alias','caddy',
    'vesper-web:local','sleep','60')
  cleanup.push(() => docker('rm','--force',replacement))
  const probe = ['node','--input-type=module','-e',`
    const response = await fetch('http://hirusha-notes-app:8080/api/auth-options',
      {signal:AbortSignal.timeout(5000),redirect:'error'})
    console.log(response.status)
  `]
  assert.equal(docker(...peer,'--ip',oldIP,'vesper-web:local',...probe),'403')
  assert.equal(docker('exec',replacement,...probe),'200')
  console.log('Caddy alias moved, replacement accepted and former address denied without app restart OK')
} finally {
  try { await browser?.close() } finally {
    for (const remove of cleanup.reverse()) {
      try { remove() } catch { process.exitCode = 1 }
    }
    rmSync(temp,{recursive:true,force:true})
  }
}
