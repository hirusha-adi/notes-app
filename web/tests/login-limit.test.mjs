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
