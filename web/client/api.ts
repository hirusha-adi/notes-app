export interface Workspace {
  name: string
  hostDirectory?: string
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
export interface History {
  branch: string
  origin: string
  hasMore: boolean
  commits: { id: string; created: string; subject: string }[]
  copies: { id: string; created: string; kind: 'manual' | 'safety' | 'automatic'; files: number; bytes: number }[]
  canPull: boolean
  lastPush: string
  nextPush: string
  nextBackup: string
  error: string
}


let workspace = ''
let csrf = ''
export function setWorkspace(name: string) { workspace = name }
export function setToken(token: string) { csrf = token }
async function post<T>(route: string, values: Record<string, unknown> = {}, file?: File): Promise<T> {
  const body = { ...values, workspace }
  const suffix = file ? '?' + new URLSearchParams(body as Record<string, string>) : ''
  const response = await fetch('/api/' + route + suffix, {
    method: 'POST', credentials: 'same-origin',
    headers: { 'Content-Type': file ? 'application/octet-stream' : 'application/json', 'X-Vesper': csrf },
    body: file ?? JSON.stringify(body)
  })
  if (response.status === 401 && route !== 'login' && route !== 'session')
    window.dispatchEvent(new Event('vesper-locked'))
  const data = await response.json().catch(() => ({}))
  if (!response.ok) throw new Error(data.error || 'The server could not complete the request.')
  return data as T
}
export const api = {
  session: () => post<{ token: string }>('session'),
  login: (username: string, password: string) => post<{ token: string }>('login', { username, password }),
  logout: () => post<void>('logout'),
  workspaces: () => post<string[]>('workspaces'),
  createWorkspace: (name: string) => post<string>('new', { name }),
  open: (name: string) => post<Workspace>('open', { name }),
  read: (path: string, section: Section = {}) => post<Note>('read', { path, ...section }),
  save: (path: string, text: string, revision: string) => post<Note>('save', { path, text, revision }),
  create: (path: string, folder: boolean) => post<void>('create', { path, folder }),
  rename: (path: string, to: string) => post<void>('rename', { path, to }),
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
  action: (action: string, argument = '') => post<{ message: string }>('action', { action, argument })
}
