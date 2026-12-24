import { randomBytes } from 'node:crypto'
import { isIP, SocketAddress } from 'node:net'
import timers from 'node:timers/promises'
import { DockerProxy } from './docker-proxy.mjs'
import { expect } from './files.mjs'

const windowMs = 5 * 60000
const maxPeers = 4096
const maxChecks = 2
const maxFailures = 10
const attemptCookie = '__Host-vesper-attempt='
const attributes = '; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age='

function address(ip) {
  if (typeof ip !== 'string' || ip.includes('%')) return
  switch (isIP(ip)) {
    case 4: return ip
    case 6: {
      const value = new SocketAddress({ address: ip, family: 'ipv6' }).address
      return value.startsWith('::ffff:') && value.includes('.') ? value.slice(7) : value
    }
  }
}

export class LoginLimit {
  constructor(proxies = []) {
    if (proxies.length === 1 && proxies[0].startsWith('docker:')) {
      this.docker = new DockerProxy(proxies[0].slice(7))
      this.verified = new WeakSet()
      proxies = []
    }
    this.proxies = new Set(proxies.map(ip => {
      const value = address(ip)
      if (!value) throw new Error('Use docker:NAME or a list of exact IP addresses in NOTES_TRUSTED_PROXIES.')
      return value
    }))
    this.failures = new Map()
    this.gateway = { count:0, until:0 }
    this.pending = 0
  }

  // When the operator has designated a proxy, traffic from other services
  // on the same Docker network must not bypass its access controls.
  async allowPeer(req) {
    const peer = address(req.socket.remoteAddress)
    if (!this.docker) return !this.proxies.size || this.proxies.has(peer)
    if (!await this.docker.matches(peer)) return false
    this.verified.add(req)
    return true
  }

  client(req) {
    const peer = address(req.socket.remoteAddress)
    expect(peer, 'Missing client address.', 403)
    if (this.docker) expect(this.verified.has(req), 'Use the configured reverse proxy.', 403)
    else if (!this.proxies.has(peer)) return peer
    // The allowlisted last hop must replace this header with a single IP.
    // Lists, repeated fields and missing addresses are configuration errors.
    const ip = address(req.headers[this.docker ? 'x-forwarded-for' : 'x-real-ip'])
    expect(ip, 'The sign-in proxy did not provide a valid client address.', 403)
    return ip
  }

  async check(req, res, verify) {
    const now = Date.now()
    const ip = this.client(req)
    // Entries retain insertion order and a fixed expiry, so only drain the
    // expired prefix. A stream of new addresses cannot grow this map forever.
    for (const [key, entry] of this.failures) {
      if (entry.until > now) break
      this.failures.delete(key)
    }
    // Rootless port forwarding can replace *every* visitor IP with the
    // bridge gateway. Use a short-lived, server-issued attempt ID only in
    // this case. It has no authentication or session privileges.
    const masked = this.docker && (this.docker.onNetwork(ip) || ip === '::1' || ip.startsWith('127.'))
    let client = ip
    if (masked) {
      const cookie = req.headers.cookie?.split(/;\s*/).find(c => c.startsWith(attemptCookie))
      client = this.failures.has(cookie) ? cookie : attemptCookie + randomBytes(24).toString('base64url')
      if (this.gateway.until <= now) this.gateway = { count:0, until:now + windowMs }
    }
    const bucket = this.failures.get(client)
    if (bucket?.count >= maxFailures) {
      res.setHeader('Retry-After', Math.ceil((bucket.until - now) / 1000))
      expect(false, 'Too many sign-in attempts. Try again in five minutes.', 429)
    }
    if (this.pending >= maxChecks || (!bucket && this.failures.size >= maxPeers)) {
      res.setHeader('Retry-After', 5)
      expect(false, 'Sign-in is busy. Try again later.', 429)
    }
    const entry = bucket ?? { count: 0, until: now + windowMs }
    entry.count++
    this.failures.set(client, entry)
    this.pending++
    try {
      // Discarding cookies cannot skip the shared slowdown. Hold a bounded
      // check slot while waiting, without imposing a five-minute site lock.
      if (masked && this.gateway.count >= maxFailures) await timers.setTimeout(5000)
      await verify()
      if (this.failures.get(client) === entry) this.failures.delete(client)
      if (masked && bucket) res.setHeader('Set-Cookie',attemptCookie + attributes + '0')
    } catch (error) {
      if (masked) {
        this.gateway.count++
        if (!bucket) res.setHeader('Set-Cookie',client + attributes + windowMs / 1000)
      }
      throw error
    } finally {
      this.pending--
    }
  }
}
