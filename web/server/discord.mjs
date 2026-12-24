import { randomBytes, randomInt, timingSafeEqual } from 'node:crypto'
import { RequestError } from './core.mjs'
import { expect } from './files.mjs'

const lifetime = 3 * 60_000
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

// One server, one account. A new delivery invalidates the previous challenge.
// The browser holds the random challenge identifier. Only Discord gets the code.
export class DiscordCodes {
  constructor(deliver) {
    this.deliver = deliver
    this.nextSend = 0
  }

  clear() {
    clearTimeout(this.timer)
    this.pending?.value.fill(0)
    this.pending = undefined
  }

  async issue(res) {
    const now = Date.now()
    if (now < this.nextSend) {
      const seconds = Math.ceil((this.nextSend - now) / 1000)
      res.setHeader('Retry-After', seconds)
      throw new RequestError('Please wait ' + seconds + ' seconds before requesting another Discord code.', 429)
    }
    this.nextSend = now + 60_000
    this.clear()
    const code = String(randomInt(1_000_000)).padStart(6, '0')
    try { await this.deliver(code) }
    catch {
      throw new RequestError('Could not send a Discord code. Try signing in again later.', 503)
    }
    const challenge = randomBytes(32).toString('base64url')
    this.pending = { challenge, value: Buffer.from(code), until: Date.now() + lifetime, attempts: 5 }
    this.timer = setTimeout(() => this.clear(), lifetime)
    this.timer.unref()
    return { challenge, expiresInMs: lifetime }
  }

  consume({ challenge, code }) {
    const active = this.pending
    expect(active && active.challenge === challenge && Date.now() < active.until, expired, 410)
    const correct = typeof code === 'string' && /^\d{6}$/.test(code) &&
      timingSafeEqual(active.value, Buffer.from(code))
    if (!correct && --active.attempts > 0) throw new RequestError('Incorrect Discord code. Try again.', 401)
    // Consume synchronously, before any session cookie can be created.
    this.clear()
    expect(correct, expired, 410)
  }
}
