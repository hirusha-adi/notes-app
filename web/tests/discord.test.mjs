import assert from 'node:assert/strict'
import { test } from 'node:test'
import { DiscordCodes, discordDelivery } from '../server/discord.mjs'

const webhook = 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68)
const res = {setHeader() {}}

test('overlapping device requests retain distinct, single-use codes even if delivery finishes out of order', async () => {
  const sent = []
  const delivery = Promise.withResolvers()
  const codes = new DiscordCodes(async value => {
    sent.push(value)
    if (sent.length === 1) await delivery.promise
  })
  const first = codes.issue(res)
  const second = await codes.issue(res)
  delivery.resolve()
  const original = await first
  assert.equal(original.expiresInMs,180000)
  assert.equal(second.expiresInMs,180000)
  assert.notEqual(original.challenge,second.challenge)
  for (const code of sent) assert.match(code,/^\d{6}$/)
  assert.notEqual(sent[0],sent[1])
  assert.throws(() => codes.consume({...original,code:sent[1]}),{status:401})
  for (const [i,challenge] of [original,second].entries()) {
    const proof = {...challenge,code:sent[i]}
    codes.consume(proof)
    assert.throws(() => codes.consume(proof),{status:410})
  }
  assert.equal(codes.pending.size,0)
})

test('each code expires three minutes after its own confirmed delivery', async t => {
  t.mock.timers.enable({apis:['Date','setTimeout'],now:1})
  const sent = []
  const codes = new DiscordCodes(async value => sent.push(value))
  const first = await codes.issue(res)
  t.mock.timers.tick(1000)
  const second = await codes.issue(res)
  t.mock.timers.tick(179000)
  assert.equal(codes.pending.size,1)
  assert.throws(() => codes.consume({...first,code:sent[0]}),{status:410})
  t.mock.timers.tick(999)
  codes.consume({...second,code:sent[1]})
  assert.equal(codes.pending.size,0)
})

test('delivery bursts are bounded without retiring other sign-ins, including on delivery failure', async t => {
  t.mock.timers.enable({apis:['Date'],now:1})
  let calls = 0, previous, retry
  const codes = new DiscordCodes(async value => {
    if (++calls > 1) throw new Error('No delivery')
    previous = value
  })
  const first = await codes.issue(res)
  t.mock.timers.tick(5000)
  for (let i=0; i<4; ++i) await assert.rejects(codes.issue(res),{status:503})
  await assert.rejects(codes.issue({setHeader(key,n) {
    assert.equal(key,'Retry-After')
    retry = n
  }}),{status:429})
  assert.equal(retry,55)
  assert.equal(calls,5)
  assert.equal(codes.pending.size,1)
  codes.consume({...first,code:previous})
  t.mock.timers.tick(55000)
  await assert.rejects(codes.issue(res),{status:503})
  assert.equal(calls,6)
  assert.equal(codes.pending.size,0)
})

test('the fifth wrong submission retires the challenge, even with invalid input types', async () => {
  let delivered
  const codes = new DiscordCodes(async value => { delivered = value })
  const other = await codes.issue(res)
  const proof = {...other,code:delivered}
  const {challenge} = await codes.issue(res)
  for (const code of [null, Number(delivered), [delivered], '12345'])
    assert.throws(() => codes.consume({challenge,code}),{status:401})
  assert.throws(() => codes.consume({challenge,code:'1234567'}),{status:410})
  assert.throws(() => codes.consume({challenge,code:delivered}),{status:410})
  codes.consume(proof)
})

test('delivery uses only the Discord endpoint, refuses redirects and asks for confirmation', async t => {
  for (const url of ['invalid',webhook+'?extra',webhook+'#fragment',webhook.replace('https:','http:'),
                     webhook.replace('discord.com','example.org'),webhook.replace('discord.com','discord.com@example.org')])
    assert.throws(() => discordDelivery(url), /NOTES_DISCORD_WEBHOOK_URL/)
  let sent
  t.mock.method(globalThis,'fetch', async (url, options) => {
    sent = {url,options}
    return Response.json({id:'message'})
  })
  await discordDelivery(webhook)('001234')
  assert.equal(sent.url,webhook+'?wait=true')
  assert.equal(sent.options.method,'POST')
  assert.equal(sent.options.redirect,'error')
  const message = JSON.parse(sent.options.body)
  assert.deepEqual(Object.keys(message).sort(),['allowed_mentions','content'])
  assert.deepEqual(message.allowed_mentions,{parse:[]})
  assert.match(message.content,/001234/)
  assert.ok(!message.content.includes(webhook))
})

test('failed, unconfirmed or timed out deliveries leave no usable code or private error details', async t => {
  for (const result of [new Response(null,{status:429}),Response.json({}),new Error(webhook)]) {
    const request = t.mock.method(globalThis,'fetch', async () => {
      if (result instanceof Error) throw result
      return result
    })
    const codes = new DiscordCodes(discordDelivery(webhook))
    await assert.rejects(codes.issue(res), error => {
      assert.equal(error.status,503)
      assert.ok(!error.message.includes(webhook))
      return true
    })
    assert.equal(codes.pending.size,0)
    request.mock.restore()
  }
})
