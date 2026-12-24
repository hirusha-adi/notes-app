import { api, setToken } from './api'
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
let loaded = false

async function options() {
  retryOptions.hidden = true
  submit.disabled = true
  try {
    const { totp } = await api.authOptions()
    otpField.hidden = otp.disabled = !totp
    otp.required = totp
    submit.disabled = false
  } catch {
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

function lock(message = '') {
  document.body.setAttribute('data-private', '')
  forgetNavigation()
  setToken('')
  password.value = otp.value = ''
  showPassword(false)
  notice.textContent = message
  document.title = 'Sign in · Vesper'
  if (!dialog.open) dialog.showModal()
  if (username.value) password.focus()
  void options()
}

async function unlock({token}: {token: string}) {
  setToken(token)
  password.value = otp.value = ''
  showPassword(false)
  document.body.removeAttribute('data-private')
  dialog.close()
  document.title = 'Vesper'
  if (!loaded) {
    const { start } = await import('./app')
    await start(host, async () => {
      const request = api.logout()
      lock()
      try { await request }
      finally { location.reload() }
    })
    loaded = true
  }
}

dialog.oncancel = event => event.preventDefault()
window.addEventListener('vesper-locked', () => lock('Your session expired. Sign in again to continue.'))
window.addEventListener('pageshow', event => { if (event.persisted) location.reload() })
reveal.onclick = () => showPassword(password.type === 'password')
form.onsubmit = async event => {
  event.preventDefault()
  if (submit.disabled) return
  submit.disabled = true
  notice.textContent = ''
  try { await unlock(await api.login(username.value, password.value, otp.disabled ? undefined : otp.value)) }
  catch (err) { lock(err instanceof Error ? err.message : 'Unable to sign in.') }
}
api.session().then(unlock).catch(() => lock())
