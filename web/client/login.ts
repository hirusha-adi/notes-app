import { api, setToken } from './api'
import './login.css'

const host = document.querySelector<HTMLElement>('#app')!
const dialog = document.querySelector<HTMLDialogElement>('#login')!
const form = document.querySelector<HTMLFormElement>('#credentials')!
const username = document.querySelector<HTMLInputElement>('#username')!
const password = document.querySelector<HTMLInputElement>('#password')!
const submit = document.querySelector<HTMLButtonElement>('#submit')!
const reveal = document.querySelector<HTMLButtonElement>('#reveal')!
const notice = document.querySelector('#notice')!
let loaded = false

function showPassword(show: boolean) {
  password.type = show ? 'text' : 'password'
  reveal.setAttribute('aria-label', show ? 'Hide password' : 'Show password')
  reveal.setAttribute('aria-pressed', String(show))
}

function lock(message = '') {
  setToken('')
  password.value = ''
  showPassword(false)
  notice.textContent = message
  document.title = 'Sign in · Vesper'
  if (!dialog.open) dialog.showModal()
  if (username.value) password.focus()
}

async function unlock({token}: {token: string}) {
  setToken(token)
  password.value = ''
  dialog.close()
  document.title = 'Vesper'
  if (!loaded) {
    const { start } = await import('./app')
    await start(host, async () => {
      try { await api.logout() }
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
  submit.disabled = true
  notice.textContent = ''
  try { await unlock(await api.login(username.value, password.value)) }
  catch (err) { lock(err instanceof Error ? err.message : 'Unable to sign in.') }
  finally { submit.disabled = false }
}
api.session().then(unlock).catch(() => lock())
