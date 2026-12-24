// Exercise the README proxy and production image on an isolated network.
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
const cleanup = []
let browser

try {
  const dir = join(temp,'data'), env = join(temp,'login'), caddy = join(temp,'Caddyfile')
  mkdirSync(dir,{mode:0o700})
  const docs = readFileSync(new URL('../../README.md',import.meta.url),'utf8')
  const example = docs.split('```caddy\n')[1].split('```')[0]
  assert.match(example, /^notes\.example\.org \{/)
  writeFileSync(caddy, '{\n  auto_https disable_redirects\n  admin off\n}\n' +
    example.replace('notes.example.org {','https://localhost:8443 {\n    tls internal'))
  docker('network','create',network)
  cleanup.push(() => docker('network','rm',network))
  docker('run','--rm','--detach','--name',proxy,'--network',network,'--memory=144m',
    '-p','127.0.0.1:0:8443','-v',caddy+':/etc/caddy/Caddyfile:ro','caddy:2-alpine')
  cleanup.push(() => docker('rm','--force',proxy))

  const ip = docker('inspect','--format','{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}',proxy)
  assert.ok(ip)
  const port = docker('port',proxy,'8443/tcp').split(':')[1]
  const origin = 'https://localhost:' + port
  const pass = randomBytes(30).toString('hex')
  const stub = fileURLToPath(new URL('./discord-stub.mjs', import.meta.url))
  const webhook = 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68)
  writeFileSync(env, ['NOTES_USERNAME=qa','NOTES_PASSWORD='+pass,'NOTES_DISCORD_WEBHOOK_URL='+webhook,
    'NOTES_PUBLIC_ORIGIN='+origin,'NOTES_TRUSTED_PROXIES='+ip,'NOTES_IDLE_MINUTES=2',
    'NOTES_GITHUB_REPOSITORIES=example/notes'].join('\n')+'\n',{mode:0o600})
  docker('run','--rm','--detach','--pull=never','--name',service,'--network',network,
    '--network-alias','hirusha-notes-app','--user',rootless ? '0:0' : '1000:1000',
    '--memory=512m','--init','--read-only','--cap-drop=ALL','--security-opt=no-new-privileges=true',
    '--tmpfs','/tmp:rw,nosuid,nodev,noexec,mode=1777,size=128m',
    '-v',dir+':/data','-v',env+':/run/secrets/vesper_login:ro',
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
  context.on('requestfailed', r => console.log(new URL(r.url()).pathname, r.failure().errorText))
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
  await other.getByRole('button',{name:'Vesper Notes',exact:true}).click()
  await other.getByRole('button',{name:'Sign out',exact:true}).click()
  await page.locator('#login').waitFor()
  await other.locator('#username').waitFor()
  assert.equal((await context.cookies()).length,0)
  await expect(page.locator('.cm-content')).toHaveCount(0)
  console.log('HTTPS reload, cross-tab lock, editor disposal and cookie removal OK')
} finally {
  try { await browser?.close() } finally {
    for (const remove of cleanup.reverse()) {
      try { remove() } catch { process.exitCode = 1 }
    }
    rmSync(temp,{recursive:true,force:true})
  }
}
