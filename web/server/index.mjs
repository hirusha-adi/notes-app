import { existsSync, readFileSync } from 'node:fs'
import { parseEnv } from 'node:util'
import { config } from './config.mjs'
import { Workspaces } from './workspaces.mjs'
import { server } from './http.mjs'

process.umask(0o077)
const data = process.env.NOTES_DATA_DIR
if (!data) throw new Error('Set NOTES_DATA_DIR to a directory containing only note workspaces.')
const host = process.env.NOTES_BIND || '127.0.0.1'
const bind = host === 'localhost' ? '127.0.0.1' : host === '[::1]' ? '::1' : host
function createService() {
  // Compose mounts the login file separately. Its host paths must never
  // override the data volume, bind address, executable search path or port.
  const file = '/run/secrets/vesper_login'
  const login = existsSync(file) ? parseEnv(readFileSync(file, 'utf8')) : process.env
  const containerTerminal = data === '/data' && existsSync('/.dockerenv') &&
    (login.NOTES_CONTAINER_TERMINAL ?? 'true') === 'true'
  const workspaces = new Workspaces(data, {
    containerTerminal,
    hostDirectory: process.env.NOTES_HOST_DIRECTORY, githubRepositories: login.NOTES_GITHUB_REPOSITORIES
  })
  const auth = config(login, { bind, production: process.env.NODE_ENV === 'production' })
  const http = server(workspaces, { ...auth, containerTerminal })
  return { workspaces, http }
}
const { workspaces, http } = createService()
delete process.env.NOTES_PASSWORD
delete process.env.NOTES_DISCORD_WEBHOOK_URL
await workspaces.init()
http.listen(Number(process.env.PORT || 8080), bind, () =>
  console.log('Vesper listening on port', http.address().port))
let stopping = false
async function close() {
  if (stopping) return
  stopping = true
  http.closeTerminals()
  await new Promise(resolve => http.close(resolve))
  await workspaces.close()
}
process.on('SIGTERM',close)
process.on('SIGINT',close)
