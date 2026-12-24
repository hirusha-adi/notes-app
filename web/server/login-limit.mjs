import { isIP, SocketAddress } from 'node:net'
import { expect } from './files.mjs'

const windowMs = 5 * 60000
const maxPeers = 4096
const maxChecks = 2

function address(ip) {
  if (!ip || ip.includes('%')) return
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
    this.proxies = new Set(proxies.map(ip => {
      const value = address(ip)
      if (!value) throw new Error('NOTES_TRUSTED_PROXIES must contain only exact IP addresses.')
      return value
    }))
    this.failures = new Map()
    this.pending = 0
  }

  // When the operator has designated a proxy, traffic from other services
  // on the same Docker network must not bypass its access controls.
  allowPeer(req) {
    return !this.proxies.size || this.proxies.has(address(req.socket.remoteAddress))
  }

  client(req) {
    const peer = address(req.socket.remoteAddress)
    expect(peer, 'Missing client address.', 403)
    if (!this.proxies.has(peer)) return peer
    // The allowlisted last hop must replace this header with a single IP.
    // Lists, repeated fields and missing addresses are configuration errors.
    const ip = address(req.headers['x-real-ip'])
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
