import type { Shell } from './app'
import { api, ApiError, setToken, setWorkspace, Unauthorized, type Session } from './api'
import { forgetNavigation } from './navigation'
import './login.css'

const host = document.querySelector<HTMLElement>('#app')!
const dialog = document.querySelector<HTMLDialogElement>('#login')!
const form = document.querySelector<HTMLFormElement>('#credentials')!
const username = document.querySelector<HTMLInputElement>('#username')!
const password = document.querySelector<HTMLInputElement>('#password')!
const otp = document.querySelector<HTMLInputElement>('#otp')!
const otpField = document.querySelector<HTMLElement>('#otp-field')!
const retryOptions = document.querySelector<HTMLButtonElement>('#retry-options')!
const submit = document.querySelector<HTMLButtonElement>('#submit')!
const reveal = document.querySelector<HTMLButtonElement>('#reveal')!
const notice = document.querySelector('#notice')!
const fields = document.querySelector<HTMLElement>('#signin-fields')!
const heading = document.querySelector<HTMLElement>('#title')!
const retryLogout = document.querySelector<HTMLButtonElement>('#retry-logout')!
const pendingKey = 'vesper-logout-pending'
const expired = 'Your session expired. Sign in again to continue.'
const unconfirmed = 'Locked on this device. Retry sign-out to confirm the server session has ended.'
let shell: Shell | undefined
let current: Session | undefined
let deadline: number | undefined
let lastActivity = 0
let generation = 0
let signingOut = false

async function options() {
  const attempt = generation
  retryOptions.hidden = true
  submit.disabled = true
  try {
    const { totp } = await api.authOptions()
    if (attempt !== generation) return
    otpField.hidden = otp.disabled = !totp
    otp.required = totp
    submit.disabled = false
  } catch {
    if (attempt !== generation) return
    retryOptions.hidden = false
    notice.textContent = 'Could not load sign-in options. Check your connection and try again.'
  }
}

retryOptions.onclick = () => {
  notice.textContent = ''
  void options()
}

function showPassword(show: boolean) {
  password.type = show ? 'text' : 'password'
  reveal.setAttribute('aria-label', show ? 'Hide password' : 'Show password')
  reveal.setAttribute('aria-pressed', String(show))
}

function conceal() {
  document.body.setAttribute('data-private', '')
  document.title = 'Vesper'
}

function lock(message = '', pending = false) {
  ++generation
  current = undefined
  clearTimeout(deadline)
  conceal()
  forgetNavigation()
  setToken('')
  if (shell && !shell.suspend()) {
    shell = undefined
    setWorkspace('')
  }
  document.querySelectorAll<HTMLDialogElement>('.vmodal[open]').forEach(d => d.close())
  document.querySelectorAll('.vnotice').forEach(n => n.remove())
  password.value = otp.value = ''
  showPassword(false)
  fields.hidden = submit.hidden = pending
  submit.disabled = retryOptions.hidden = true
  retryLogout.hidden = !pending
  retryLogout.disabled = signingOut
  heading.textContent = pending ? 'Finish signing out' : 'Sign in to your notes'
  notice.textContent = message
  if (shell) notice.textContent += ' Unsaved edits are still in this tab. Sign in to recover them before closing it.'
  document.title = 'Sign in · Vesper'
  if (!dialog.open) dialog.showModal()
  if (!pending) {
    if (username.value) password.focus()
    void options()
  }
}

function schedule(session: Session) {
  if (session.expiresAt <= Date.now() || (current && current.token !== session.token))
    throw new Unauthorized(expired)
  current = session
  clearTimeout(deadline)
  deadline = window.setTimeout(() => lock(expired), session.expiresAt - Date.now())
}

// A late response must never reopen notes after a lock or sign-out.
async function unlock(request: Promise<Session>, login = false) {
  const attempt = ++generation
  try {
    const session = await request
    if (attempt !== generation) return
    const { Shell } = await import('./app')
    if (attempt !== generation) return
    if (pendingLogout()) return lock(unconfirmed, true)
    schedule(session)
    setToken(session.token)
    password.value = otp.value = ''
    showPassword(false)
    dialog.close()
    if (document.hidden) return
    document.body.removeAttribute('data-private')
    document.title = 'Vesper'
    if (shell) shell.resume()
    else {
      shell = new Shell(host, signOut)
      await shell.init()
    }
  } catch (error) {
    if (attempt !== generation) return
    if (login && error instanceof ApiError) lock(error.message)
    else if (error instanceof Unauthorized) lock(current ? expired : '')
    else lock('Could not confirm your session. Check your connection and sign in again.')
  }
}

// Persist only the intent to sign out. A reload after a failed request must
// not automatically unlock the app with the browser's still-valid cookie.
function pendingLogout() {
  try { return localStorage.getItem(pendingKey) === '1' } catch {
    try { return sessionStorage.getItem(pendingKey) === '1' } catch { return false }
  }
}

const channel = typeof BroadcastChannel === 'function' ? new BroadcastChannel('vesper-lock') : null
function announce(pending: boolean) {
  try {
    if (pending) localStorage.setItem(pendingKey, '1')
    else localStorage.removeItem(pendingKey)
  } catch {
    try {
      if (pending) sessionStorage.setItem(pendingKey, '1')
      else sessionStorage.removeItem(pendingKey)
    } catch { /* Browser storage is unavailable. */ }
    channel?.postMessage(pending)
  }
}

function otherTab(pending: boolean) {
  if (!signingOut) lock(pending ? unconfirmed : '', pending)
}
window.addEventListener('storage', event => {
  if (event.key === pendingKey) otherTab(event.newValue === '1')
})
if (channel) channel.onmessage = event => otherTab(event.data === true)

async function signOut() {
  if (signingOut) return
  signingOut = true
  const token = current?.token
  ++generation
  clearTimeout(deadline)
  conceal()
  forgetNavigation()
  announce(true)
  // Allow a final save but never let a failed save prevent revocation.
  if (token && shell) {
    await Promise.race([
      shell.tabs.flush().catch(() => {}),
      new Promise(resolve => setTimeout(resolve, 3000))
    ])
  }
  lock('Signing out…', true)
  try {
    // After reload only retrieve a token for revocation. Never mount the app.
    const active = token ?? await api.session().then(s => s.token).catch(error => {
      if (error instanceof Unauthorized) return undefined
      throw error
    })
    if (active) await api.logout(active)
    announce(false)
    signingOut = false
    lock()
  } catch {
    signingOut = false
    lock(unconfirmed, true)
  }
}

async function activity(event: Event) {
  if (!event.isTrusted || !current || document.hidden || document.body.hasAttribute('data-private')) return
  const now = Date.now()
  if (now >= current.expiresAt) return lock(expired)
  if (now - lastActivity < 60000) return
  lastActivity = now
  const attempt = generation
  try {
    const session = await api.activity()
    if (attempt === generation) schedule(session)
  } catch {
    if (attempt === generation) lock('Could not confirm your session. Sign in again to continue.')
  }
}

function resume() {
  if (!current || signingOut) return
  conceal()
  if (current.expiresAt <= Date.now()) return lock(expired)
  void unlock(api.session())
}

for (const type of ['pointerdown', 'keydown', 'wheel', 'input'])
  window.addEventListener(type, activity, {capture: true, passive: true})
window.addEventListener('vesper-locked', () => { if (!signingOut) lock(expired) })
window.addEventListener('pagehide', conceal)
window.addEventListener('pageshow', event => { if (event.persisted) resume() })
document.addEventListener('visibilitychange', () => {
  if (!document.hidden) return resume()
  showPassword(false)
  if (!current || signingOut) return
  conceal()
  if (shell && !shell.busy) void shell.tabs.flush().catch(() => {})
})

dialog.oncancel = event => event.preventDefault()
reveal.onclick = () => showPassword(password.type === 'password')
retryLogout.onclick = signOut
form.onsubmit = event => {
  event.preventDefault()
  if (submit.disabled || signingOut) return
  submit.disabled = true
  notice.textContent = ''
  void unlock(api.login(username.value, password.value, otp.disabled ? undefined : otp.value), true)
}
if (pendingLogout()) lock(unconfirmed, true)
else void unlock(api.session())
