import { Resolver } from 'node:dns/promises'
import { BlockList, isIP } from 'node:net'
import { networkInterfaces } from 'node:os'
import { RequestError } from './core.mjs'

// Restrict Docker names to the directly connected container networks. Docker's
// DNS server can also forward unknown names to an external resolver.
export class DockerProxy {
  constructor(name) {
    if (!/^[a-z0-9][a-z0-9_-]{0,62}$/i.test(name))
      throw new Error('Use docker:NAME with a single Caddy service name in NOTES_TRUSTED_PROXIES.')
    this.name = name
    this.dns = new Resolver({ timeout:1000, tries:1 })
    this.dns.setServers(['127.0.0.11'])
    this.networks = new BlockList()
    for (const item of Object.values(networkInterfaces()).flat()) {
      if (!item || item.internal || !item.cidr) continue
      const prefix = Number(item.cidr.split('/')[1])
      if (prefix > 0) this.networks.addSubnet(item.address,prefix,item.family.toLowerCase())
    }
    this.queries = new Map()
  }

  onNetwork(ip) {
    const family = isIP(ip)
    return !!family && this.networks.check(ip, family === 4 ? 'ipv4' : 'ipv6')
  }

  async matches(peer) {
    if (!this.onNetwork(peer)) return false
    // Share concurrent lookups, never a cached address. If Caddy restarts or
    // an alias becomes ambiguous, never fall back to a previously trusted IP.
    const family = isIP(peer)
    if (!this.queries.has(family)) {
      const answer = family === 4 ? this.dns.resolve4(this.name) : this.dns.resolve6(this.name)
      this.queries.set(family,answer.finally(() => this.queries.delete(family)))
    }
    try {
      const addresses = await this.queries.get(family)
      return addresses.length === 1 && addresses[0] === peer
    } catch {
      throw new RequestError('Cannot resolve the configured Caddy container on the Docker network.',503)
    }
  }
}
