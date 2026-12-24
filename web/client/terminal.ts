import { Terminal } from '@xterm/xterm'
import { FitAddon } from '@xterm/addon-fit'
import '@xterm/xterm/css/xterm.css'
import { api, ApiError, setToken, type Session } from './api'
import './terminal.css'

// The folder is display and request data only. Never pass a command, login
// credential or session token in the URL, or store the target for a reload.
function consumeTarget() {
  const params = new URLSearchParams(location.hash.slice(1))
  history.replaceState(null, '', '/terminal.html')
  const workspace = params.get('workspace'), folder = params.get('folder')
  if (params.size !== 2 || !workspace || folder === null ||
      workspace.includes('/') || folder.length > 4096) return
  const parts = folder ? [workspace, ...folder.split('/')] : [workspace]
  if (parts.some(part => !part || part.startsWith('.') || part !== part.trim() ||
      /[\\\p{Cc}\p{Cf}\p{Zl}\p{Zp}]/u.test(part))) return
  return {workspace, folder}
}

const gate = document.querySelector<HTMLElement>('#gate')!
const form = document.querySelector<HTMLFormElement>('#credentials')!
const password = document.querySelector<HTMLInputElement>('#password')!
const submit = document.querySelector<HTMLButtonElement>('#submit')!
const notice = document.querySelector('#notice')!
const folder = document.querySelector('#folder')!
const pathLabel = document.querySelector('#location')!
const shell = document.querySelector<HTMLElement>('#shell')!
const host = document.querySelector<HTMLElement>('#terminal')!
const controller = new AbortController()
const {signal} = controller
const expired = 'Sign in to Vesper again, then open a new terminal from your workspace.'
const lost = 'The terminal connection was interrupted. Open a new terminal from your workspace.'
let target = consumeTarget()
let session: Session | undefined
let id = ''
let terminal: Terminal | undefined
let expires: number | undefined
let lastActivity = 0
let checking = 0

async function post(operation: 'open' | 'input' | 'close', payload: object) {
  if (!session) throw new Error(expired)
  const closing = operation === 'close'
  // Bound the wait for response headers without timing out a live PTY.
  const timeout = closing ? undefined : window.setTimeout(() => finish(lost), 20000)
  try {
    const response = await fetch('/api/terminal/' + operation, {
      method: 'POST', credentials: 'same-origin', redirect: 'error', cache: 'no-store',
      headers: {'Content-Type': 'application/json', 'X-Vesper': session.token},
      body: JSON.stringify(payload), keepalive: closing, signal: closing ? undefined : signal
    })
    if (!response.ok) {
      const data = await response.json().catch(() => null)
      throw new ApiError(typeof data?.error === 'string' ? data.error : lost, response.status)
    }
    const type = response.headers.get('content-type')?.split(';')[0]
    if (response.status !== 200 || type !== (operation === 'open' ? 'application/octet-stream' : 'application/json'))
      throw new Error(lost)
    if (operation !== 'open' && await response.json() !== null) throw new Error(lost)
    return response
  } finally {
    clearTimeout(timeout)
  }
}

function finish(message: string) {
  if (signal.aborted) return
  if (id) void post('close', {id}).catch(() => {})
  controller.abort()
  clearTimeout(expires)
  setToken('')
  session = target = undefined
  id = password.value = ''
  terminal?.dispose()
  terminal = undefined
  host.replaceChildren()
  shell.hidden = true
  form.remove()
  pathLabel.textContent = folder.textContent = ''
  document.querySelector('#title')!.textContent = 'Terminal closed'
  document.querySelector('#description')!.textContent = message
  document.querySelector<HTMLElement>('#return')!.hidden = false
  gate.hidden = false
  document.body.removeAttribute('data-private')
}

function pendingLogout() {
  try { return localStorage.getItem('vesper-logout-pending') === '1' } catch { return false }
}

// A terminal is bound to the exact notes session that authorized it. Resuming
// with a replacement session requires a new terminal and password confirmation.
async function validate(active = false) {
  const attempt = ++checking
  try {
    const fresh = await (active ? api.activity() : api.session())
    if (signal.aborted || attempt !== checking) return
    if (pendingLogout() || fresh.expiresAt <= Date.now() || (session && session.token !== fresh.token))
      return finish(expired)
    if (!session && target) {
      folder.textContent = pathLabel.textContent = '/data/' + target.workspace + (target.folder ? '/' + target.folder : '')
      submit.disabled = false
    }
    session = fresh
    setToken(session.token)
    clearTimeout(expires)
    expires = window.setTimeout(() => finish(expired), session.expiresAt - Date.now())
    if (!document.hidden && document.body.hasAttribute('data-private')) {
      document.body.removeAttribute('data-private')
      if (terminal) terminal.focus()
      else password.focus()
    }
  } catch {
    if (attempt === checking) finish(expired)
  }
}

function activity(event: Event) {
  if (!event.isTrusted || !session || document.hidden || document.body.hasAttribute('data-private')) return
  const now = Date.now()
  if (now >= session.expiresAt) return finish(expired)
  if (now - lastActivity < 60000) return
  lastActivity = now
  void validate(true)
}
for (const type of ['keydown', 'pointerdown', 'wheel', 'paste', 'input'])
  window.addEventListener(type, activity, {signal, capture: true, passive: true})
document.addEventListener('visibilitychange', () => {
  document.body.setAttribute('data-private', '')
  if (!document.hidden) void validate()
}, {signal})
window.addEventListener('storage', event => {
  if (event.key === 'vesper-logout-pending') finish(expired)
}, {signal})
if (typeof BroadcastChannel === 'function') {
  const channel = new BroadcastChannel('vesper-lock')
  channel.onmessage = () => finish(expired)
  signal.addEventListener('abort', () => channel.close())
}
window.addEventListener('pagehide', () => finish('This terminal is no longer connected.'), {signal})
document.querySelector('#disconnect')!.addEventListener('click', () => finish('You disconnected from the notes container.'), {signal})

type Size = {cols: number; rows: number}
function limits({cols, rows}: Size) {
  return {cols: Math.min(300, Math.max(2, cols)), rows: Math.min(100, Math.max(2, rows))}
}

function connectInput(term: Terminal, fit: FitAddon) {
  // Serialize input and coalesce both typing bursts and window resizing.
  // encodeInto stops at a UTF-8 boundary, including in a large pasted string.
  const encoder = new TextEncoder()
  const chunk = new Uint8Array(8192)
  let text = ''
  let resize: Size | undefined
  let sending = false
  let timer: number | undefined
  function schedule() {
    if (!signal.aborted && !sending && timer === undefined && (resize || text))
      timer = window.setTimeout(send, 20)
  }
  async function send() {
    timer = undefined
    sending = true
    try {
      if (resize) {
        const size = resize
        resize = undefined
        await post('input', {id, ...size})
      } else {
        const {read} = encoder.encodeInto(text, chunk)
        const data = text.slice(0, read)
        text = text.slice(read)
        await post('input', {id, data})
      }
    } catch (error) {
      finish(error instanceof ApiError && error.status === 401 ? expired : lost)
    } finally {
      sending = false
      schedule()
    }
  }
  term.onData(data => {
    if (text.length + data.length > 1024 * 1024) return finish('Input was too large. Paste a smaller selection.')
    text += data
    schedule()
  })
  term.onResize(size => { resize = size; schedule() })
  const observer = new ResizeObserver(() => {
    const size = fit.proposeDimensions()
    if (!size || signal.aborted) return
    const {cols, rows} = limits(size)
    if (cols !== term.cols || rows !== term.rows) term.resize(cols, rows)
  })
  observer.observe(host)
  signal.addEventListener('abort', () => {
    clearTimeout(timer)
    text = ''
    observer.disconnect()
  })
}

async function stream(response: Response, size: Size) {
  const key = response.headers.get('X-Terminal-Id')
  if (!key || !/^[\w-]{43}$/.test(key) || !response.body) return finish(lost)
  id = key
  gate.hidden = true
  shell.hidden = false
  const term = terminal = new Terminal({
    ...size, scrollback: 2500, fontSize: 15, cursorBlink: true,
    fontFamily: 'ui-monospace, Consolas, monospace',
    theme: {background: '#171717', foreground: '#e5e5e5', cursor: '#b69bff', selectionBackground: '#7158ac88'},
    // Terminal output must not launch browser links or protocol handlers.
    linkHandler: {activate() {}}
  })
  const fit = new FitAddon()
  term.loadAddon(fit)
  term.open(host)
  connectInput(term, fit)
  term.focus()
  const reader = response.body.getReader()
  while (!signal.aborted) {
    const {done, value} = await reader.read()
    if (done || signal.aborted) break
    // Wait for xterm to parse the bytes before requesting another chunk.
    await new Promise<void>(resolve => term.write(value, resolve))
  }
  finish('The shell session ended.')
}

form.onsubmit = async event => {
  event.preventDefault()
  if (!target || !session || submit.disabled || signal.aborted || document.body.hasAttribute('data-private')) return
  if (Date.now() >= session.expiresAt) return finish(expired)
  submit.disabled = password.disabled = true
  notice.textContent = ''
  const size = limits({cols: Math.floor((innerWidth - 30) / 9), rows: Math.floor((innerHeight - 75) / 18)})
  const request = post('open', {...target, password: password.value, ...size})
  password.value = ''
  try {
    const response = await request
    if (!signal.aborted) await stream(response, size)
  } catch (error) {
    if (signal.aborted) return
    if (!id && error instanceof ApiError && [403, 429].includes(error.status)) {
      notice.textContent = error.message
      submit.disabled = password.disabled = false
      password.focus()
    } else if (!id && error instanceof ApiError && error.status === 503) {
      finish('Unable to start an isolated shell. Check that the folder still exists and the Docker host supports Linux Landlock ABI 3 or newer.')
    } else finish(error instanceof ApiError && error.status === 401 ? expired : lost)
  }
}

if (!target) finish('Choose Open in terminal from a file or folder in Vesper.')
else if (pendingLogout()) finish(expired)
else void validate()
