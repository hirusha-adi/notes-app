import { randomBytes, scrypt, scryptSync, timingSafeEqual } from 'node:crypto'
import { promisify } from 'node:util'
import { expect } from './files.mjs'
import { LoginLimit } from './login-limit.mjs'
import { discordDelivery, DiscordCodes } from './discord.mjs'

const derive = promisify(scrypt)
const token = () => randomBytes(32).toString('base64url')
function valid(first, second) {
  const a = Buffer.from(first), b = Buffer.from(second || '')
  return a.length === b.length && timingSafeEqual(a,b)
}
const lifetime = 12 * 3600
const minute = 60000
const expired = 'Sign in to continue.'
const invalid = 'Incorrect sign-in details.'

export class Sessions {
  constructor({ username, password, secure = true, origin, discordWebhook, trustedProxies,
                idleMinutes = 15, deliverCode }) {
    if (!username?.trim() || !password?.trim() || password.length > 1024 || username.length > 256)
      throw new Error('Set NOTES_USERNAME and NOTES_PASSWORD in .env before starting Vesper.')
    if (!Number.isInteger(idleMinutes) || idleMinutes < 2 || idleMinutes > 720)
      throw new Error('Set NOTES_IDLE_MINUTES to a whole number between 2 and 720.')
    this.idle = idleMinutes * minute
    this.limit = new LoginLimit(trustedProxies)
    this.codes = discordWebhook ? new DiscordCodes(deliverCode ?? discordDelivery(discordWebhook)) : null
    this.username = username
    this.salt = randomBytes(16)
    this.identity = scryptSync(JSON.stringify([username, password]),this.salt,32)
    this.origin = origin && new URL(origin).origin
    this.cookie = secure ? '__Host-vesper' : 'vesper'
    this.attributes = '; Path=/; HttpOnly; SameSite=Strict' + (secure ? '; Secure' : '')
    this.active = new Map()
  }

  async sameOrigin(req) {
    expect(await this.limit.allowPeer(req), 'Use the configured reverse proxy.', 403)
    const source = req.headers.origin
    const site = req.headers['sec-fetch-site']
    expect(!site || site === 'same-origin' || site === 'none','Invalid request origin.',403)
    // Same-origin image/backup GETs need not include Origin. Browser POSTs do.
    if (source !== undefined || req.method === 'POST') {
      const allowed = this.origin ? source === this.origin :
        source === 'http://' + req.headers.host || source === 'https://' + req.headers.host
      expect(allowed,'Request origin does not match this Vesper site.',403)
    }
  }

  sessionId(req) {
    const prefix = this.cookie + '='
    const cookie = req.headers.cookie?.split(/;\s*/).find(value => value.startsWith(prefix))
    return cookie?.slice(prefix.length)
  }

  async checkPassword(req, res, { username, password }, status = 401) {
    await this.limit.check(req, res, async () => {
      expect(typeof username === 'string' && typeof password === 'string' &&
        username.length <= 256 && password.length <= 1024, invalid, status)
      const actual = await derive(JSON.stringify([username,password]),this.salt,32)
      expect(timingSafeEqual(actual,this.identity), invalid, status)
    })
  }

  async confirmPassword(req, res, password) {
    await this.checkPassword(req, res, {username:this.username, password}, 403)
    // A logout during password verification must cancel the launch.
    this.require(req,res,'terminal/open')
    return this.active.get(this.sessionId(req)).controller.signal
  }

  async login(req, res, body) {
    await this.checkPassword(req, res, body)
    return this.codes ? this.codes.issue(res) : this.start(req, res)
  }

  verify(req, res, body) {
    expect(this.codes, 'No active sign-in request.', 410)
    this.codes.consume(body)
    return this.start(req, res)
  }

  revoke(id) {
    const session = this.active.get(id)
    if (!session) return
    this.active.delete(id)
    clearTimeout(session.timer)
    session.controller.abort()
  }

  schedule(id, session, now) {
    clearTimeout(session.timer)
    session.until = Math.min(session.absolute, now + this.idle)
    session.timer = setTimeout(() => this.revoke(id), session.until - now)
    session.timer.unref()
  }

  start(req, res) {
    const now = Date.now()
    this.revoke(this.sessionId(req))
    for (const [id,s] of this.active) if (s.until <= now) this.revoke(id)
    const id = token()
    const session = { token: token(), controller: new AbortController(), absolute: now + lifetime * 1000 }
    if (this.active.size >= 32) this.revoke(this.active.keys().next().value)
    this.active.set(id,session)
    this.schedule(id,session,now)
    res.setHeader('Set-Cookie', this.cookie + '=' + id + '; Max-Age=' + lifetime + this.attributes)
    return { token: session.token, expiresInMs: this.idle }
  }

  require(req, res, op) {
    const now = Date.now()
    const id = this.sessionId(req)
    const session = this.active.get(id)
    if (session && session.until <= now) this.revoke(id)
    expect(session && session.until > now, expired, 401)
    if (!['session','getImage','backupDownload'].includes(op))
      expect(valid(session.token, req.headers['x-vesper']), 'Reload this page and sign in again.',401)
    if (op === 'logout') {
      this.revoke(id)
      res.setHeader('Set-Cookie', this.cookie + '=; Max-Age=0' + this.attributes)
      return null
    }
    // Background polling, image requests and session probes cannot keep
    // an unattended browser signed in. Only the client's activity signal can.
    if (op === 'activity') this.schedule(id,session,now)
    return { token: session.token, expiresInMs: session.until - now }
  }
}
