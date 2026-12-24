import assert from 'node:assert/strict'
import { mkdir, mkdtemp, readFile, rm, symlink, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { test } from 'node:test'
import { server } from '../server/http.mjs'
import { Workspaces } from '../server/workspaces.mjs'

const credentials = { username:'qa', password:'local terminal server fixture' }
const target = { workspace:'Notebook', folder:'Docs', cols:96, rows:31, password:credentials.password }
const linux = { skip:process.platform !== 'linux' }

async function fixture(t, enabled = true, workspaceEnabled = true) {
  const root = await mkdtemp(join(tmpdir(), 'vesper-terminal-'))
  const store = new Workspaces(root, { containerTerminal:workspaceEnabled })
  const http = server(store, { ...credentials, secure:false, containerTerminal:enabled, idleMinutes:2 })
  t.after(async () => {
    http.closeTerminals()
    await new Promise(resolve => http.close(resolve))
    await store.close()
    await rm(root, { recursive:true, force:true })
  })
  await mkdir(join(root, target.workspace, target.folder), { recursive:true })
  await new Promise(resolve => http.listen(0, '127.0.0.1', resolve))
  const origin = 'http://127.0.0.1:' + http.address().port
  const post = (route, headers, body = {}) => fetch(origin + '/api/' + route, {
    method:'POST', headers:{ origin, 'content-type':'application/json', ...headers },
    body:JSON.stringify(body), signal:AbortSignal.timeout(8000)
  })
  async function login(previous) {
    const response = await post('login', previous, credentials)
    assert.equal(response.status, 200)
    return { cookie:response.headers.get('set-cookie').split(';')[0], 'x-vesper':(await response.json()).token }
  }
  return { root, post, login }
}

test('both the server and workspace must enable the terminal', async t => {
  for (const flags of [[false,true], [true,false]]) {
    const { post, login } = await fixture(t, ...flags)
    assert.equal((await post('terminal/open', await login(), target)).status, 404)
  }
})

test('session and CSRF checks precede terminal password confirmation', async t => {
  t.mock.timers.enable({ apis:['Date'], now:Date.now() })
  const { post, login } = await fixture(t)
  const owner = await login()
  const typo = { ...target, password:'mistyped' }
  for (const op of ['open', 'input', 'close']) {
    const response = await post('terminal/' + op, { ...owner, 'x-vesper':'wrong' }, typo)
    assert.equal(response.status, 401)
  }
  assert.equal((await post('terminal/open', owner, typo)).status, 403)
  assert.equal((await post('session', owner)).status, 200)
  t.mock.timers.tick(120000)
  assert.equal((await post('terminal/open', owner, typo)).status, 401)
})

test('terminal targets reject invalid requests and identify missing or linked directories', linux, async t => {
  const { root, post, login } = await fixture(t)
  const owner = await login()
  for (const change of [{workspace:'..'}, {folder:'.git'}, {folder:'Docs/..'}, {cols:0}, {rows:101}]) {
    assert.equal((await post('terminal/open', owner, { ...target, ...change })).status, 400)
  }
  await symlink('Notebook', join(root, 'Alias'))
  await symlink('Docs', join(root, 'Notebook', 'Alias'))
  for (const change of [{workspace:'Alias'}, {folder:'Alias'}, {workspace:'Gone'}, {folder:'Gone'}]) {
    const response = await post('terminal/open', owner, { ...target, ...change })
    assert.equal(response.status, 503)
    assert.equal(response.headers.has('x-terminal-id'), false)
    assert.deepEqual(await response.json(), {
      error:'The workspace or folder is missing or inaccessible. Check the folder in Vesper and try again.'
    })
  }
})

test('a helper launch failure does not blame the folder or kernel', async t => {
  const { root, post, login } = await fixture(t)
  const owner = await login()
  await rm(root, { recursive:true }) // The helper cannot start in a missing working directory.
  const response = await post('terminal/open', owner, target)
  assert.equal(response.status, 503)
  assert.equal(response.headers.has('x-terminal-id'), false)
  assert.deepEqual(await response.json(), {
    error:'The terminal failed to start. Try opening it again from your workspace.'
  })
})

test('shell redirection edits notes and cannot truncate a sibling workspace', linux, async t => {
  const { root, post, login } = await fixture(t)
  const note = join(root, target.workspace, target.folder, 'Plan.md')
  const other = join(root,'Other','Private.md')
  await mkdir(join(root,'Other'))
  await writeFile(note,'An earlier and longer draft')
  await writeFile(other,'Leave intact')
  const owner = await login()
  const stream = await post('terminal/open',owner,target)
  assert.equal(stream.status,200)
  const id = stream.headers.get('x-terminal-id')
  const data = 'printf new > Plan.md\rprintf draft >> Plan.md\rprintf denied > ../../Other/Private.md\rexit\r'
  assert.equal((await post('terminal/input',owner,{id,data})).status,200)
  await stream.text()
  assert.equal(await readFile(note,'utf8'),'newdraft')
  assert.equal(await readFile(other,'utf8'),'Leave intact')
})

test('only the opening session can control a terminal, and session changes end its stream', linux, async t => {
  const { post, login } = await fixture(t)
  const owner = await login(), other = await login()
  const stream = await post('terminal/open', owner, target)
  assert.equal(stream.status, 200)
  const id = stream.headers.get('x-terminal-id')
  assert.ok(id)
  const dimensions = { id, cols:80, rows:24 }
  assert.equal((await post('terminal/input', other, dimensions)).status, 410)
  assert.equal((await post('terminal/close', other, { id })).status, 410)
  const reader = stream.body.pipeThrough(new TextDecoderStream()).getReader()
  async function checkSize(expected) {
    assert.equal((await post('terminal/input', owner, { id, data:'stty size\r' })).status, 200)
    let output = ''
    while (!output.includes(expected)) {
      const { value, done } = await reader.read()
      assert.ok(!done, 'Terminal ended before reporting its size')
      output += value
      assert.doesNotMatch(output, /stty: /)
    }
  }
  await checkSize('31 96')
  assert.equal((await post('terminal/input', owner, dimensions)).status, 200)
  await checkSize('24 80')
  assert.equal((await post('logout', owner)).status, 200)
  while (!(await reader.read()).done) { /* Drain the final prompt through EOF. */ }

  const next = await post('terminal/open', other, target)
  assert.equal(next.status, 200)
  const replacement = await login(other)
  await next.text() // A surviving stream times out instead of reaching EOF.
  assert.equal((await post('session', other)).status, 401)
  assert.equal((await post('session', replacement)).status, 200)
})
