import { test } from 'node:test'
import assert from 'node:assert/strict'
import { mkdtemp, rm } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { Secret, TOTP } from 'otpauth'
import { Authenticator } from '../server/totp.mjs'

test('an authenticator code can be accepted only once, including after a restart', async t => {
  const root = await mkdtemp(join(tmpdir(),'vesper-otp-'))
  t.after(() => rm(root, { recursive: true, force: true }))
  for (const secret of [' ', 'too short', '0'.repeat(32)]) {
    assert.throws(() => new Authenticator(secret, root), /NOTES_TOTP_SECRET/)
  }
  const secret = new Secret({ size: 20 }).base32
  const generator = new TOTP({ secret })
  const auth = new Authenticator(secret.toLowerCase(), root)
  for (const invalid of [undefined, null, 111111, ['123456'], '12345', 'ABCDEF']) {
    assert.equal(await auth.verify(invalid), false)
  }
  const code = generator.generate()
  const attempts = await Promise.all([auth.verify(code), auth.verify(code)])
  assert.deepEqual(attempts, [true, false])
  assert.equal(await new Authenticator(secret, root).verify(code), false)
})
