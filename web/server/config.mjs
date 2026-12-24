import { isIPv4 } from 'node:net'

function loopback(host) {
  return host === '::1' || host === '[::1]' || host === 'localhost' ||
    (isIPv4(host) && host.startsWith('127.'))
}

function publicOrigin(value) {
  if (!value) return undefined
  // URL parsing alone normalizes away some paths, whitespace and empty
  // credentials. Reject them before parsing and never log the supplied URL.
  if (/^https?:\/\/[^\s\\/?#@]+\/?$/i.test(value)) {
    const url = URL.parse(value)
    if (url?.hostname) return url
  }
  throw new Error('Set NOTES_PUBLIC_ORIGIN to an origin without credentials, path, query or fragment.')
}

// The process owns the bind address and deployment mode. The mounted login
// file can configure authentication only.
export function config(login, { bind = '127.0.0.1', production = false } = {}) {
  const url = publicOrigin(login.NOTES_PUBLIC_ORIGIN)
  const local = !production && loopback(bind) && (!url || loopback(url.hostname))
  if (!local && url?.protocol !== 'https:')
    throw new Error('Set NOTES_PUBLIC_ORIGIN to your public HTTPS origin.')
  const cookies = login.NOTES_COOKIE_SECURE ?? 'true'
  if (!['true', 'false'].includes(cookies) || (cookies === 'false' && (!local || url?.protocol === 'https:')))
    throw new Error('Set NOTES_COOKIE_SECURE=true. Only local HTTP development permits false.')

  const password = login.NOTES_PASSWORD
  if (!local && (!password || password.length > 1024 || [...password.trim()].length < 15))
    throw new Error('Set NOTES_PASSWORD to at least 15 characters excluding outer whitespace, up to 1024 characters.')
  if (!local && !login.NOTES_DISCORD_WEBHOOK_URL?.trim())
    throw new Error('Set NOTES_DISCORD_WEBHOOK_URL for public two-factor sign-in.')

  const proxies = login.NOTES_TRUSTED_PROXIES?.trim()
  return {
    username: login.NOTES_USERNAME,
    password,
    origin: url?.origin,
    secure: cookies === 'true',
    discordWebhook: login.NOTES_DISCORD_WEBHOOK_URL,
    trustedProxies: proxies ? proxies.split(',').map(ip => ip.trim()) : [],
    idleMinutes: Number(login.NOTES_IDLE_MINUTES || 15)
  }
}
