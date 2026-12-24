import { test } from 'node:test'
import assert from 'node:assert/strict'
import { once } from 'node:events'
import { mkdtemp, rm } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { Secret, TOTP } from 'otpauth'
import { Sessions } from '../server/auth.mjs'
import { server } from '../server/http.mjs'

const login = { username: 'personal', password: 'local authentication test only' }
const minute = 60000

test('the configured reverse proxy is the only permitted API peer', () => {
  const origin = 'https://notes.example.org'
  const sessions = new Sessions({...login, origin, trustedProxies:['192.0.2.1']})
  const request = {method:'POST', socket:{remoteAddress:'192.0.2.2'},
    headers:{origin,'x-real-ip':'192.0.2.1','x-forwarded-for':'192.0.2.1'}}
  assert.throws(() => sessions.sameOrigin(request), {status:403})
  request.socket.remoteAddress = '::ffff:192.0.2.1'
  sessions.sameOrigin(request)
})

async function fixture(idleMinutes) {
  const sessions = new Sessions({...login, idleMinutes})
  const req = { socket: { remoteAddress: '127.0.0.1' }, headers: {} }
  const res = { setHeader: (key, value) => {
    if (key === 'Set-Cookie') req.headers.cookie = value.split(';')[0]
  } }
  const credentials = await sessions.login(req, res, login)
  req.headers['x-vesper'] = credentials.token
  return {sessions, req, res, credentials, check: op => sessions.require(req, res, op)}
}

test('only authenticated activity extends idle time, and the absolute deadline wins', async t => {
  for (const idleMinutes of [1, 721, NaN, 2.5])
    assert.throws(() => new Sessions({...login, idleMinutes}), /NOTES_IDLE_MINUTES/)
  t.mock.timers.enable({apis:['Date'], now: 1000})
  const {req, check, credentials} = await fixture(15)
  assert.equal(credentials.expiresInMs, 15 * minute)
  t.mock.timers.tick(14 * minute)
  assert.equal(check('session').expiresInMs, minute)
  req.headers['x-vesper'] = 'wrong'
  assert.throws(() => check('activity'), {status:401})
  req.headers['x-vesper'] = credentials.token
  assert.equal(check('session').expiresInMs, minute)
  assert.equal(check('activity').expiresInMs, 15 * minute)
  for (let n=28; n<=714; n+=14) {
    t.mock.timers.tick(14 * minute)
    assert.equal(check('activity').expiresInMs, Math.min(15, 720-n) * minute)
  }
  t.mock.timers.tick(6 * minute)
  assert.throws(() => check('activity'), {status:401})
})

test('reauthentication replaces the old cookie and background requests cannot prevent expiry', async t => {
  t.mock.timers.enable({apis:['Date'], now: 1000})
  const {sessions, req, res, credentials, check} = await fixture(15)
  const old = { headers: {...req.headers} }
  const next = await sessions.login(req, res, login)
  assert.notEqual(next.token, credentials.token)
  assert.notEqual(req.headers.cookie, old.headers.cookie)
  assert.throws(() => sessions.require(old, res, 'session'), {status:401})
  req.headers['x-vesper'] = next.token
  t.mock.timers.tick(14 * minute)
  for (const op of ['session','workspaces','getImage','backupDownload'])
    assert.equal(check(op).expiresInMs, minute)
  t.mock.timers.tick(minute)
  for (const op of ['session','activity','save','getImage','backupDownload','action'])
    assert.throws(() => check(op), {status:401})
})

test('the HTTP boundary checks origins, both factors, replay and CSRF before dispatch', async t => {
  const secret = new Secret({size:20}).base32
  const origin = 'https://notes.example.org'
  const directory = await mkdtemp(join(tmpdir(),'vesper-factor-'))
  const called = []
  const service = server({private:directory, dispatch(op) { called.push(op); return [] }}, {
    ...login, origin, totpSecret:secret, trustedProxies:['127.0.0.1']
  })
  t.after(async () => {
    await new Promise(resolve => service.close(resolve))
    await rm(directory, {recursive:true,force:true})
  })
  service.listen(0, '127.0.0.1')
  await once(service, 'listening')
  const url = 'http://127.0.0.1:' + service.address().port + '/api/'
  const post = (op, data = {}, headers = {}) => fetch(url+op, {
    method:'POST',body:JSON.stringify(data),
    headers:{origin,'content-type':'application/json','x-real-ip':'192.0.2.44',...headers}
  })
  const options = await fetch(url+'auth-options')
  assert.equal(options.headers.get('cache-control'), 'no-store')
  assert.deepEqual(await options.json(), {totp:true})
  assert.equal((await fetch(url+'login', {method:'POST'})).status,403)
  assert.equal((await post('login',login,{'sec-fetch-site':'cross-site'})).status,403)
  for (const op of ['read','history','action','restore','image','activity','logout'])
    assert.equal((await post(op)).status,401)
  const otp = new TOTP({secret}).generate()
  for (const attempt of [login,{ ...login,otp:'incorrect' },{ ...login,otp,password:'incorrect' }]) {
    const denial = await post('login',attempt)
    assert.equal(denial.status,401)
    assert.equal(denial.headers.get('set-cookie'), null)
    assert.deepEqual(await denial.json(),{error:'Incorrect sign-in details.'})
  }
  const result = await post('login',{...login,otp})
  assert.equal(result.status,200)
  const cookie = result.headers.get('set-cookie').split(';')[0]
  const {token} = await result.json()
  assert.equal((await post('login',{...login,otp})).status,401)
  for (const op of ['read','history','action','save','activity','logout'])
    assert.equal((await post(op,{},{cookie})).status,401)
  assert.deepEqual(called,[])
  assert.equal((await post('workspaces',{},{cookie,'x-vesper':token})).status,200)
  assert.deepEqual(called,['workspaces'])
})
