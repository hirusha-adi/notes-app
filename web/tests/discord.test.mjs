import assert from 'node:assert/strict'
import { test } from 'node:test'
import { DiscordCodes, discordDelivery } from '../server/discord.mjs'

const webhook = 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68)
const res = {setHeader() {}}

test('six-digit codes expire at three minutes and are invalidated by replacement or use', async t => {
  t.mock.timers.enable({apis:['Date'],now:1})
  const sent = []
  const codes = new DiscordCodes(async value => sent.push(value))
  const issue = async () => {
    const {challenge,expiresInMs} = await codes.issue(res)
    assert.equal(expiresInMs,180000)
    const code = sent.at(-1)
    assert.match(code,/^\d{6}$/)
    return {challenge,code}
  }
  const first = await issue()
  await assert.rejects(codes.issue(res),{status:429})
  assert.equal(sent.length,1)
  t.mock.timers.tick(60000)
  const second = await issue()
  assert.throws(() => codes.consume(first),{status:410})
  t.mock.timers.tick(179999)
  codes.consume(second)
  assert.throws(() => codes.consume(second),{status:410})
  const last = await issue()
  t.mock.timers.tick(180000)
  assert.throws(() => codes.consume(last),{status:410})
  codes.clear()
})

test('the fifth wrong submission retires the challenge, even with invalid input types', async () => {
  let delivered
  const codes = new DiscordCodes(async value => { delivered = value })
  const {challenge} = await codes.issue(res)
  for (const code of [null, Number(delivered), [delivered], '12345'])
    assert.throws(() => codes.consume({challenge,code}),{status:401})
  assert.throws(() => codes.consume({challenge,code:'1234567'}),{status:410})
  assert.throws(() => codes.consume({challenge,code:delivered}),{status:410})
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
    assert.equal(codes.pending,undefined)
    request.mock.restore()
  }
})
