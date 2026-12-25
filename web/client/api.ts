export interface Workspace {
  name: string
  hostDirectory?: string
  containerTerminal?: boolean
  notes: string[]
  folders: string[]
  settings: Record<string, any>
  revision: string
  canPull: boolean
  lastPush: string
}
export interface Note {
  text: string
  revision: string
  start: number
  end: number
  size: number
  position?: number
  firstLine?: number
  startsMidLine?: boolean
}
export interface Section {
  revision?: string
  offset?: number
  direction?: 1 | -1
  boundary?: number
  lines?: boolean
  locate?: boolean
}
export interface Query {
  text: string
  mode?: 'glob' | 'literal' | 'regex'
  quick?: boolean
  include?: string
  exclude?: string
  tags?: string
  caseSensitive?: boolean
  wholeWord?: boolean
  path?: string
}
export interface Hit {
  path: string
  offset: number
  length: number
  line: number
  column: number
  snippet: string
  start: number
  span: number
  characters: number
  actualTags: string[]
  digest: string
}
export interface Report { snapshot?: string; hits: Hit[]; truncated: boolean; skipped: number }
export interface LocalVersion { id: string; created: string; bytes: number }
export interface History {
  branch: string
  origin: string
  hasMore: boolean
  commits: { id: string; created: string; subject: string }[]
  copies: { id: string; created: string; kind: 'manual' | 'safety' | 'automatic'; files: number; bytes: number }[]
  canPull: boolean
  lastPush: string
  nextCommit: string
  nextPush: string
  nextBackup: string
  error: string
}


let workspace = ''
let csrf = ''
export function setWorkspace(name: string) { workspace = name }
export function setToken(token: string) { csrf = token }
export class ApiError extends Error {
  constructor(message: string, readonly status = 0) { super(message) }
}
export class Unauthorized extends ApiError {}
export interface Session { token: string; expiresAt: number }
export interface Challenge { challenge: string; expiresAt: number }
const invalid = 'Unexpected server response. Check your connection and try again.'
const validId = (value: unknown) => typeof value === 'string' && /^[\w-]{43}$/.test(value)

async function json(response: Response, expectedStatus = 200) {
  if (response.headers.get('content-type')?.split(';')[0] !== 'application/json') throw new Error(invalid)
  const data = await response.json().catch(() => { throw new Error(invalid) })
  if (!response.ok) {
    const message = typeof data?.error === 'string' ? data.error : 'The server could not complete the request.'
    if (response.status === 401) throw new Unauthorized(message, 401)
    throw new ApiError(message, response.status)
  }
  if (response.status !== expectedStatus) throw new Error(invalid)
  return data
}
async function post<T>(route: string, values: Record<string, unknown> = {}, file?: File, token = csrf, expectedStatus = 200): Promise<T> {
  const auth = ['login', 'verify', 'session', 'logout', 'activity'].includes(route)
  if (!auth && !token) throw new Unauthorized('Sign in to continue.')
  const body = auth ? values : { ...values, workspace }
  const suffix = file ? '?' + new URLSearchParams(body as Record<string, string>) : ''
  const response = await fetch('/api/' + route + suffix, {
    method: 'POST', credentials: 'same-origin', redirect: 'error',
    signal: auth ? AbortSignal.timeout(15000) : undefined,
    headers: { 'Content-Type': file ? 'application/octet-stream' : 'application/json', 'X-Vesper': token },
    body: file ?? JSON.stringify(body)
  })
  if (!auth && token === csrf && response.status === 401)
    window.dispatchEvent(new Event('vesper-locked'))
  const data = await json(response, expectedStatus)
  if (!auth && token !== csrf) throw new Unauthorized('Your session changed. Try again.')
  return data
}
async function session(route: 'session' | 'login' | 'verify' | 'activity', values?: Record<string, string>): Promise<Session> {
  // Start the clock before the request, so network delays cannot extend the lock deadline.
  const start = Date.now()
  const data = await post<{token: string; expiresInMs: number}>(route, values)
  if (!validId(data?.token) || 'challenge' in data ||
      !Number.isSafeInteger(data.expiresInMs) || data.expiresInMs <= 0) throw new Error(invalid)
  return {token: data.token, expiresAt: start + data.expiresInMs}
}
export const api = {
  async authOptions(): Promise<{discord: boolean}> {
    const data = await json(await fetch('/api/auth-options', {
      credentials: 'same-origin', redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(15000)
    }))
    if (typeof data?.discord !== 'boolean') throw new Error(invalid)
    return data
  },
  session: () => session('session'),
  activity: () => session('activity'),
  login: (username: string, password: string) => session('login', { username, password }),
  async challenge(username: string, password: string): Promise<Challenge> {
    const start = Date.now()
    const data = await post<{challenge: string; expiresInMs: number}>('login', { username, password }, undefined, '', 202)
    if (!validId(data?.challenge) || 'token' in data || 'code' in data || !Number.isSafeInteger(data.expiresInMs) ||
        data.expiresInMs <= 0 || data.expiresInMs > 180000) throw new Error(invalid)
    return {challenge: data.challenge, expiresAt: start + data.expiresInMs}
  },
  verify: (challenge: string, code: string) => session('verify', { challenge, code }),
  async logout(token = csrf) {
    if (await post('logout', {}, undefined, token) !== null) throw new Error(invalid)
  },
  workspaces: () => post<string[]>('workspaces'),
  createWorkspace: (name: string) => post<string>('new', { name }),
  open: (name: string) => post<Workspace>('open', { name }),
  read: (path: string, section: Section = {}) => post<Note>('read', { path, ...section }),
  save: (path: string, text: string, revision: string, checkpoint?: boolean) =>
    post<Note>('save', { path, text, revision, checkpoint }),
  localHistory: (path: string) => post<{ versions: LocalVersion[]; revision: string }>('localHistory', { path }),
  localPreview: (path: string, id: string) => post<{ text: string; truncated: boolean }>('localPreview', { path, id }),
  localRestore: (path: string, id: string, revision: string) => post<null>('localRestore', { path, id, revision }),
  create: (path: string, folder: boolean) => post<void>('create', { path, folder }),
  rename: (path: string, to: string) => post<{warning:string}|null>('rename', { path, to }),
  trash: (path: string) => post<void>('trash', { path }),
  image: (path: string, file: File) => post<string>('image', { path, name: file.name }, file),
  imageUrl: (path: string, ref: string) => '/api/image?' + new URLSearchParams({ workspace, path, ref }),
  tags: (path: string) => post<string[]>('tags', { path }),
  updateTags: (path: string, tags: string[], revision: string) =>
    post<Note>('tags', { path, tags, revision, returnNote: true }),
  settings: (changes: Record<string, any>, revision: string) => post<Workspace>('settings', { changes, revision }),
  async search(query: Query): Promise<Report> {
    const report = await post<Report>("search", { query })
    return report
  },
  replace: (query: Query, replacement: string, specific?: Hit, snapshot?: string) =>
    post<{ paths: string[]; transaction: string }>('replace', { query, replacement, specific, snapshot }),
  undo: (transaction: string, redo = false) => post<string[]>('undo', { transaction, redo }),
  backupFiles: (id: string) => post<string[]>('backupFiles', { id }),
  downloadBackupFile(id: string, path: string) {
    const link = document.createElement('a')
    link.href = '/api/backup?' + new URLSearchParams({ workspace, id, path })
    link.download = path.split('/').pop()!
    link.click()
  },
  history: (offset = 0) => post<History>('history', { offset }),
  action: (action: string, argument = '') => post<{ message: string; lastPush?: string }>('action', { action, argument })
}
