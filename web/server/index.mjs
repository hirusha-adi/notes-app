import { existsSync, readFileSync } from 'node:fs'
import { parseEnv } from 'node:util'
import { Workspaces } from './workspaces.mjs'
import { server } from './http.mjs'

process.umask(0o077)
const data = process.env.NOTES_DATA_DIR
if (!data) throw new Error('Set NOTES_DATA_DIR to a directory containing only note workspaces.')
const workspaces = new Workspaces(data, { hostDirectory: process.env.NOTES_HOST_DIRECTORY })
function createService() {
  // Compose mounts the login file separately. Its host paths must never
  // override the data volume, bind address, executable search path or port.
  const file = '/run/secrets/vesper_login'
  const login = existsSync(file) ? parseEnv(readFileSync(file, 'utf8')) : process.env
  return server(workspaces, {
    username: login.NOTES_USERNAME,
    password: login.NOTES_PASSWORD,
    secure: login.NOTES_COOKIE_SECURE !== 'false',
    origin: login.NOTES_PUBLIC_ORIGIN
  })
}
const http = createService()
delete process.env.NOTES_PASSWORD
await workspaces.init()
http.listen(Number(process.env.PORT || 8080), process.env.NOTES_BIND || '127.0.0.1', () =>
  console.log('Vesper listening on port', http.address().port))
let stopping = false
async function close() {
  if (stopping) return
  stopping = true
  await new Promise(resolve => http.close(resolve))
  await workspaces.close()
}
process.on('SIGTERM',close)
process.on('SIGINT',close)
