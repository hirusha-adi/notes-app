import { Workspaces } from './workspaces.mjs'
import { server } from './http.mjs'

process.umask(0o077)
const data = process.env.NOTES_DATA_DIR
if (!data) throw new Error('Set NOTES_DATA_DIR to a directory containing only note workspaces.')
const workspaces = new Workspaces(data)
const http = server(workspaces, {
  username: process.env.NOTES_USERNAME,
  password: process.env.NOTES_PASSWORD,
  secure: process.env.NOTES_COOKIE_SECURE !== 'false',
  origin: process.env.NOTES_PUBLIC_ORIGIN
})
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
