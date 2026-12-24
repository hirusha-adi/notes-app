import { isIP, SocketAddress } from 'node:net'
import { DockerProxy } from './docker-proxy.mjs'
import { expect } from './files.mjs'

const windowMs = 5 * 60000
const maxPeers = 4096
const maxChecks = 2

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
    const client = this.client(req)
    // Entries retain insertion order and a fixed expiry, so only drain the
    // expired prefix. A stream of new addresses cannot grow this map forever.
    for (const [key, entry] of this.failures) {
      if (entry.until > now) break
      this.failures.delete(key)
    }
    const bucket = this.failures.get(client)
    if (bucket?.count >= 10) {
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
      await verify()
      if (this.failures.get(client) === entry) this.failures.delete(client)
    } finally {
      this.pending--
    }
  }
}
