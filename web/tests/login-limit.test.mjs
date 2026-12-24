import { test } from 'node:test'
import assert from 'node:assert/strict'
import { LoginLimit } from '../server/login-limit.mjs'

const proxy = '192.0.2.10'
const client = '203.0.113.1'
const other = '203.0.113.2'
function attempt(limit, peer, header, verify = () => {}) {
  return limit.check({socket:{remoteAddress:peer},headers:{'x-real-ip':header}},
    {setHeader: () => {}}, verify)
}
const bad = () => { throw new Error('invalid') }

test('only a designated peer can assign independent visitor limits', async () => {
  for (const trusted of [true, false]) {
    const limiter = new LoginLimit(trusted ? [proxy] : [])
    for (let i=0; i<10; ++i) await assert.rejects(attempt(limiter, proxy, client, bad), /invalid/)
    await assert.rejects(attempt(limiter, '::ffff:' + proxy, client), {status:429})
    if (trusted) await attempt(limiter, proxy, other)
    else await assert.rejects(attempt(limiter, proxy, other), {status:429})
    await attempt(limiter, other, client)
  }
})

test('reject ambiguous addresses and catch-all trust settings', async () => {
  for (const value of ['', '*', '192.0.2.0/24', 'proxy', 'fe80::1%eth0'])
    assert.throws(() => new LoginLimit([value]), /NOTES_TRUSTED_PROXIES/)
  const limiter = new LoginLimit([proxy])
  for (const value of [undefined, '', 'client', '1.2.3.4:1234', client + ', ' + other])
    await assert.rejects(attempt(limiter, proxy, value), {status:403})
})

test('concurrent login checks are bounded across peers and release their slots', async () => {
  const limiter = new LoginLimit()
  const gate = Promise.withResolvers()
  const running = [client,other].map(peer => attempt(limiter, peer, '', () => gate.promise))
  await assert.rejects(attempt(limiter, proxy, ''), {status:429})
  gate.resolve()
  await Promise.all(running)
  await attempt(limiter, proxy, '')
})

test('the client table is bounded and buckets expire after five minutes', async t => {
  t.mock.timers.enable({apis:['Date'], now: 1})
  const limiter = new LoginLimit()
  for (let i=0; i<4096; ++i)
    await assert.rejects(attempt(limiter, '2001:db8::'+i.toString(16), '', bad), /invalid/)
  await assert.rejects(attempt(limiter, other, ''), {status:429})
  t.mock.timers.tick(300000)
  await attempt(limiter, other, '')
  assert.equal(limiter.failures.size, 0)
})

function dockerLimit() {
  const limit = new LoginLimit(['docker:caddy'])
  limit.docker.networks.addSubnet('172.18.0.3',16)
  limit.docker.dns.resolve4 = async name => {
    assert.equal(name,'caddy')
    return ['172.18.0.6']
  }
  return limit
}

const viaCaddy = (ip, peer = '172.18.0.6') => ({
  socket:{remoteAddress:peer}, headers:{'x-forwarded-for':ip, 'x-real-ip':other}
})

test('Docker trust follows the unique service name and fails closed during a DNS outage', async () => {
  for (const values of [['docker:'], ['docker:*.example'], ['docker:caddy',proxy], ['docker:caddy:80']])
    assert.throws(() => new LoginLimit(values), /NOTES_TRUSTED_PROXIES/)
  const limit = dockerLimit()
  assert.deepEqual(limit.docker.dns.getServers(), ['127.0.0.11'])
  const old = viaCaddy(client), current = viaCaddy(client,'::ffff:172.18.0.8')
  assert.equal(await limit.allowPeer(old),true)
  assert.equal(await limit.allowPeer(current),false)
  limit.docker.dns.resolve4 = async () => ['172.18.0.6','172.18.0.8']
  assert.equal(await limit.allowPeer(old),false)
  limit.docker.dns.resolve4 = async () => { throw new Error('lookup failed') }
  await assert.rejects(limit.allowPeer(old),{status:503})
  limit.docker.dns.resolve4 = async () => ['172.18.0.8']
  assert.equal(await limit.allowPeer(old),false)
  assert.equal(await limit.allowPeer(current),true)
  limit.docker.dns.resolve4 = async () => ['127.0.0.1']
  assert.equal(await limit.allowPeer(viaCaddy(client,'127.0.0.1')),false)
})

test('only a verified Caddy request with a single forwarded address sets the client IP', async () => {
  const limit = dockerLimit()
  const req = viaCaddy(client)
  assert.throws(() => limit.client(req), {status:403})
  assert.ok(await limit.allowPeer(req))
  assert.equal(limit.client(req),client)
  for (const value of [undefined,'',client+', '+other,'unknown',client+':443']) {
    req.headers['x-forwarded-for'] = value
    assert.throws(() => limit.client(req), {status:403})
  }
})

test('a masked Docker gateway slows repeated failures without locking out other browsers', async t => {
  t.mock.timers.enable({apis:['Date','setTimeout'],now:100})
  const limit = dockerLimit()
  const first = viaCaddy('172.18.0.1'), second = viaCaddy('172.18.0.1')
  assert.ok(await limit.allowPeer(first))
  assert.ok(await limit.allowPeer(second))
  const headers = {}
  const res = { setHeader(name, value) { headers[name] = value } }
  await assert.rejects(limit.check(first,res,bad), /invalid/)
  assert.match(headers['Set-Cookie'], /^__Host-vesper-attempt=[\w-]{32}; Path=\/; Secure; HttpOnly; SameSite=Strict; Max-Age=300$/)
  first.headers.cookie = headers['Set-Cookie'].split(';')[0]
  for (let i=1; i<10; ++i) await assert.rejects(limit.check(first,res,bad), /invalid/)
  await assert.rejects(limit.check(first,res,()=>{}), {status:429})
  assert.equal(headers['Retry-After'],300)
  let passed = false
  const success = limit.check(second,res,() => { passed=true })
  t.mock.timers.tick(4999)
  await Promise.resolve()
  assert.equal(passed,false)
  t.mock.timers.tick(1)
  await success
  assert.equal(passed,true)
  // A cookie-less request still encounters the aggregate delay.
  const next = assert.rejects(limit.check(second,res,bad), /invalid/)
  assert.equal(limit.pending,1)
  t.mock.timers.tick(5000)
  await next
  assert.notEqual(headers['Set-Cookie'].split(';')[0],first.headers.cookie)
  second.headers.cookie = 'other=abc; ' + headers['Set-Cookie'].split(';')[0]
  const retry = limit.check(second,res,()=>{})
  t.mock.timers.tick(5000)
  await retry
  assert.match(headers['Set-Cookie'], /^__Host-vesper-attempt=; .*Max-Age=0$/)
  t.mock.timers.tick(300000)
  await limit.check(first,res,()=>{})
  assert.equal(limit.failures.size,0)
})

test('a real visitor IP keeps its own throttle even if the browser drops cookies', async () => {
  const limit = dockerLimit(), req = viaCaddy(client)
  assert.ok(await limit.allowPeer(req))
  const res = {setHeader(name){ assert.notEqual(name,'Set-Cookie') }}
  for (let i=0; i<10; ++i) await assert.rejects(limit.check(req,res,bad), /invalid/)
  await assert.rejects(limit.check(req,res,()=>{}), {status:429})
  const different = viaCaddy(other)
  assert.ok(await limit.allowPeer(different))
  await limit.check(different,res,()=>{})
})
