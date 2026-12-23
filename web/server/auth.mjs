import { randomBytes, scrypt, scryptSync, timingSafeEqual } from 'node:crypto'
import { promisify } from 'node:util'
import { expect } from './files.mjs'

const derive = promisify(scrypt)
const token = () => randomBytes(32).toString('base64url')
const valid = (first, second) => {
  const a = Buffer.from(first || ''), b = Buffer.from(second || '')
  return a.length === b.length && timingSafeEqual(a,b)
}
const lifetime = 12 * 3600
const minute = 60000

export class Sessions {
  constructor({ username, password, secure = true, origin }) {
    if (!username?.trim() || !password || password.length > 1024 || username.length > 256)
      throw new Error('Set NOTES_USERNAME and NOTES_PASSWORD in .env before starting Vesper.')
    this.salt = randomBytes(16)
    this.identity = scryptSync(JSON.stringify([username, password]),this.salt,32)
    this.origin = origin && new URL(origin).origin
    this.cookie = secure ? '__Host-vesper' : 'vesper'
    this.attributes = '; Path=/; HttpOnly; SameSite=Strict' + (secure ? '; Secure' : '')
    this.active = new Map()
    this.failures = new Map()
  }

  sameOrigin(req) {
    const source = req.headers.origin
    const site = req.headers['sec-fetch-site']
    expect(!site || site === 'same-origin' || site === 'none','Invalid request origin.',403)
    if (source) {
      const allowed = this.origin ? source === this.origin :
        source === 'http://' + req.headers.host || source === 'https://' + req.headers.host
      expect(allowed,'Request origin does not match this Vesper site.',403)
    }
  }

  async login(req, res, body) {
    const now = Date.now()
    for (const [key,bucket] of this.failures) if (bucket.until <= now) this.failures.delete(key)
    for (const [id,s] of this.active) if (s.until <= now) this.active.delete(id)
    const ip = req.socket.remoteAddress
    const attempts = this.failures.get(ip) ?? { count: 0, until: now + 5 * minute }
    expect(attempts.count < 10, 'Too many sign-in attempts. Try again in five minutes.',429)
    attempts.count++
    this.failures.set(ip, attempts)
    const { username, password } = body
    expect(typeof username === 'string' && typeof password === 'string' &&
      username.length <= 256 && password.length <= 1024, 'Invalid sign-in.',401)
    const actual = await derive(JSON.stringify([username,password]),this.salt,32)
    expect(timingSafeEqual(actual,this.identity), 'Incorrect username or password.',401)
    this.failures.delete(ip)
    const id = token()
    const session = { token: token(), until: now + lifetime * 1000 }
    if (this.active.size >= 32) this.active.delete(this.active.keys().next().value)
    this.active.set(id,session)
    res.setHeader('Set-Cookie', this.cookie + '=' + id + '; Max-Age=' + lifetime + this.attributes)
    return { token: session.token }
  }

  require(req, res, op) {
    const prefix = this.cookie + '='
    const cookie = req.headers.cookie?.split(/;\s*/).find(value => value.startsWith(prefix))
    const id = cookie?.slice(prefix.length)
    const session = this.active.get(id)
    expect(session && session.until > Date.now(), 'Sign in to continue.',401)
    if (!['session','getImage','backupDownload'].includes(op))
      expect(valid(session.token, req.headers['x-vesper']), 'Reload this page and sign in again.',401)
    if (op === 'logout') {
      this.active.delete(id)
      res.setHeader('Set-Cookie', prefix + '; Max-Age=0' + this.attributes)
      return null
    }
    return { token: session.token }
  }
}
