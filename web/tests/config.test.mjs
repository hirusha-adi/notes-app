import assert from 'node:assert/strict'
import { test } from 'node:test'
import { parseEnv } from 'node:util'
import { config } from '../server/config.mjs'

const production = { production: true }
const login = {
  NOTES_USERNAME: 'demo',
  NOTES_PASSWORD: 'a long fixture phrase',
  NOTES_DISCORD_WEBHOOK_URL: 'https://discord.com/api/webhooks/123456789012345678/' + 'a'.repeat(68),
  NOTES_PUBLIC_ORIGIN: 'https://notes.example.org'
}

test('public login options use secure defaults and preserve quoted secrets', () => {
  const options = config(parseEnv(`
    NOTES_USERNAME=demo
    NOTES_PASSWORD='  fixture $ # words  '
    NOTES_PUBLIC_ORIGIN=https://Notes.example.org:443/
    NOTES_DISCORD_WEBHOOK_URL='${login.NOTES_DISCORD_WEBHOOK_URL}'
    NOTES_TRUSTED_PROXIES=' 192.0.2.1 , 2001:db8::1 '
    NOTES_IDLE_MINUTES=30
  `), production)
  assert.deepEqual(options, {
    username: 'demo', password: '  fixture $ # words  ',
    origin: 'https://notes.example.org', secure: true,
    discordWebhook: login.NOTES_DISCORD_WEBHOOK_URL,
    trustedProxies: ['192.0.2.1', '2001:db8::1'], idleMinutes: 30
  })
  const defaults = config(login, production)
  assert.equal(defaults.idleMinutes, 15)
  assert.deepEqual(defaults.trustedProxies, [])
})

test('public sign-in requires a Discord webhook', () => {
  for (const options of [production, { bind: '0.0.0.0' }, { bind: '::' }]) {
    for (const NOTES_DISCORD_WEBHOOK_URL of [undefined, '', '  '])
      assert.throws(() => config({ ...login, NOTES_DISCORD_WEBHOOK_URL }, options), /NOTES_DISCORD_WEBHOOK_URL/)
  }
})

test('production and non-loopback binds require HTTPS and secure cookies', () => {
  for (const runtime of [production, { bind: '0.0.0.0' }, { bind: '::' }, { bind: '127.example.org' }]) {
    const options = { ...login, NODE_ENV: 'development', NOTES_BIND: '127.0.0.1' }
    for (const NOTES_PUBLIC_ORIGIN of ['', 'http://localhost:8080', 'http://notes.example.org'])
      assert.throws(() => config({ ...options, NOTES_PUBLIC_ORIGIN }, runtime), /NOTES_PUBLIC_ORIGIN/)
    for (const NOTES_COOKIE_SECURE of ['false', 'typo'])
      assert.throws(() => config({ ...options, NOTES_COOKIE_SECURE }, runtime), /NOTES_COOKIE_SECURE/)
    assert.throws(() => config({ ...options, NOTES_PASSWORD: 'short' }, runtime), /NOTES_PASSWORD/)
  }
})

test('reject invalid origins without including the supplied value in errors', () => {
  for (const NOTES_PUBLIC_ORIGIN of [
    'https://private:secret@notes.example.org', 'https://@notes.example.org', 'https://private:invalid',
    'https://notes.example.org/private', 'https://notes.example.org/private/..',
    'https://notes.example.org?private', 'https://notes.example.org#private',
    'https://notes.example.org\\private', 'ftp://private', 'private'
  ]) {
    assert.throws(() => config({ ...login, NOTES_PUBLIC_ORIGIN }, production), error => {
      assert.match(error.message, /NOTES_PUBLIC_ORIGIN/)
      assert.doesNotMatch(error.message, /private|secret@/)
      assert.equal(error.input, undefined)
      assert.equal(error.cause, undefined)
      return true
    })
  }
})

test('public passwords count Unicode characters and exclude outer whitespace', () => {
  for (const NOTES_PASSWORD of [undefined, ' '.repeat(15), '  fourteen chars  ', '🌲'.repeat(14), 'x'.repeat(1025)])
    assert.throws(() => config({ ...login, NOTES_PASSWORD }, production), /NOTES_PASSWORD/)
  const password = '🌲'.repeat(15)
  assert.equal(config({ ...login, NOTES_PASSWORD: password }, production).password, password)
})

test('HTTP development is limited to loopback binds and origins', () => {
  const local = { NOTES_USERNAME: 'demo', NOTES_PUBLIC_ORIGIN: '', NOTES_COOKIE_SECURE: 'false', NOTES_PASSWORD: 'dev' }
  assert.equal(config(local).secure, false)
  assert.equal(config(local).origin, undefined)
  for (const bind of ['127.0.0.1', '127.0.0.2', 'localhost', '::1']) {
    const origin = 'http://' + (bind === '::1' ? '[::1]' : bind) + ':8080'
    assert.equal(config({ ...local, NOTES_PUBLIC_ORIGIN: origin }, { bind }).origin, origin)
  }
  assert.throws(() => config({ ...local, NOTES_PUBLIC_ORIGIN: 'http://notes.example.org' }), /NOTES_PUBLIC_ORIGIN/)
  assert.throws(() => config({ ...login, NOTES_COOKIE_SECURE: 'false' }), /NOTES_COOKIE_SECURE/)
})
