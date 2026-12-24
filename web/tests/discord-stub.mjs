// Preloaded only by disposable Docker tests. This file is excluded from the
// production image. No request made by this stub can reach the internet.
import assert from 'node:assert/strict'
import { writeFile } from 'node:fs/promises'

globalThis.fetch = async (url, options) => {
  assert.match(url, /^https:\/\/discord\.com\/api\/webhooks\/\d+\/a+\?wait=true$/)
  assert.equal(options.method, 'POST')
  assert.equal(options.redirect, 'error')
  const { content, allowed_mentions } = JSON.parse(options.body)
  assert.deepEqual(allowed_mentions, {parse:[]})
  const code = content.match(/\b\d{6}\b/)[0]
  await writeFile('/tmp/fixture-code', code, {mode:0o600})
  return Response.json({id:'test-message'})
}
