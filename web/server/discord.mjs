import { randomBytes, randomInt, timingSafeEqual } from 'node:crypto'
import { RequestError } from './core.mjs'
import { expect } from './files.mjs'

const lifetime = 3 * 60_000
const deliveryWindow = 60_000
const maxDeliveries = 5
const expired = 'This code is no longer valid. Sign in again to request a new one.'

// Only allow Discord's HTTPS execute-webhook endpoint. Do not forward secrets
// to redirects, allow arbitrary destinations, or include URLs in error text.
export function discordDelivery(url) {
  if (typeof url !== 'string' ||
      !/^https:\/\/discord\.com\/api\/(?:v10\/)?webhooks\/\d{17,20}\/[A-Za-z0-9_-]{32,256}$/.test(url))
    throw new Error('Set NOTES_DISCORD_WEBHOOK_URL to the HTTPS webhook URL copied from Discord.')
  return async code => {
    const response = await fetch(url + '?wait=true', {
      method: 'POST', redirect: 'error', signal: AbortSignal.timeout(8000),
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        content: 'Your Vesper sign-in code is **' + code + '**. It expires in 3 minutes. ' +
          'Never share it. If you did not request this, change your Vesper password.',
        allowed_mentions: {parse: []}
      })
    })
    if (!response.ok || !(await response.json()).id) throw new Error('Discord did not confirm delivery.')
  }
}

// A challenge belongs to the tab that received its random identifier. Multiple
// sign-ins may use the same IP or finish delivery in a different order.
export class DiscordCodes {
  constructor(deliver) {
    this.deliver = deliver
    this.pending = new Map()
    this.sends = []
  }

  retire(challenge) {
    const active = this.pending.get(challenge)
    if (!active) return
    clearTimeout(active.timer)
    active.value.fill(0)
    this.pending.delete(challenge)
  }

  clear() {
    for (const challenge of this.pending.keys()) this.retire(challenge)
  }

  async issue(res) {
    // Bound traffic to the single webhook, including failed and in-flight
    // deliveries. Only a correct password can reach this point.
    const now = Date.now()
    this.sends = this.sends.filter(time => now - time < deliveryWindow)
    if (this.sends.length >= maxDeliveries) {
      const seconds = Math.ceil((this.sends[0] + deliveryWindow - now) / 1000)
      res.setHeader('Retry-After', seconds)
      throw new RequestError('Please wait ' + seconds + ' seconds before requesting another Discord code.', 429)
    }
    this.sends.push(now)
    const challenge = randomBytes(32).toString('base64url')
    // Reserve a distinct code before yielding, but only activate it after
    // Discord confirms delivery.
    let value
    do {
      value = Buffer.from(String(randomInt(1_000_000)).padStart(6, '0'))
    } while ([...this.pending.values()].some(entry => entry.value.equals(value)))
    const active = { value, until: 0, attempts: 5 }
    this.pending.set(challenge,active)
    try { await this.deliver(value.toString()) }
    catch {
      this.retire(challenge)
      throw new RequestError('Could not send a Discord code. Try signing in again later.', 503)
    }
    expect(this.pending.has(challenge), expired, 410)
    active.until = Date.now() + lifetime
    active.timer = setTimeout(() => this.retire(challenge), lifetime)
    active.timer.unref()
    return { challenge, expiresInMs: lifetime }
  }

  consume({ challenge, code }) {
    const active = this.pending.get(challenge)
    expect(active?.until, expired, 410)
    if (Date.now() >= active.until) {
      this.retire(challenge)
      throw new RequestError(expired,410)
    }
    const correct = typeof code === 'string' && /^\d{6}$/.test(code) &&
      timingSafeEqual(active.value, Buffer.from(code))
    if (!correct && --active.attempts > 0) throw new RequestError('Incorrect Discord code. Try again.', 401)
    // Consume synchronously, before any session cookie can be created.
    this.retire(challenge)
    expect(correct, expired, 410)
  }
}
