import { join } from 'node:path'
import { TOTP } from 'otpauth'
import { atomic, readBytes, stat } from './files.mjs'

// Single-account, single-server deployment. Only the last accepted time
// step lives in .vesper, outside the Git repositories and their backups.
export class Authenticator {
  constructor(secret, directory) {
    if (typeof secret !== 'string' || !/^[A-Z2-7]{32}$/i.test(secret))
      throw new Error('Set NOTES_TOTP_SECRET to a 32-character Base32 key or leave it empty.')
    this.totp = new TOTP({ secret: secret.toUpperCase(), digits: 6, period: 30 })
    this.path = join(directory, 'login-counter')
    this.busy = false
  }

  async verify(token) {
    if (this.busy || typeof token !== 'string' || !/^\d{6}$/.test(token)) return false
    const timestamp = Date.now()
    const delta = this.totp.validate({ token, timestamp, window: 1 })
    if (delta === null) return false
    const counter = this.totp.counter({ timestamp }) + delta
    // Serialize acceptance, including two simultaneous submissions. A failed
    // or incomplete disk write must never grant a session.
    this.busy = true
    try {
      if (await stat(this.path)) {
        const previous = (await readBytes(this.path, 24)).toString('utf8')
        if (!/^\d+$/.test(previous) || Number(previous) >= counter) return false
      }
      await atomic(this.path, String(counter))
      return true
    } finally { this.busy = false }
  }
}
