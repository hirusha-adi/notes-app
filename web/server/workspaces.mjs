import { copyFile, mkdir, readdir, realpath } from 'node:fs/promises'
import { join, resolve, parse } from 'node:path'
import { fileURLToPath } from 'node:url'
import { backupFiles, backupDownload } from './recovery.mjs'
import { core, stopCore, RequestError } from './core.mjs'
import {
  atomic, checkRevision, createEntry, directory, expect, getImage, hash, importImage,
  locate, moveEntry, readBytes, readNote, saveNote, stat, string, tags, trashEntry, validName
} from './files.mjs'

const starters = fileURLToPath(new URL('../../desktop/resources/', import.meta.url))
const defaults = { 'backup/enabled': true, 'backup/hours': 1, 'backup/keepDays': 2, 'git/autoCommit': true }
const hour = 3600000
const iso = ms => ms ? new Date(ms).toISOString() : ''
const bounded = (n, fallback, limit = 8760) => Number.isInteger(n) ? Math.max(1, Math.min(n, limit)) : fallback
const message = () => 'Workspace update ' + iso(Date.now())
const writes = new Set(['save', 'create', 'trash', 'image', 'rename', 'replace', 'undo', 'settings'])

function repository(value) {
  const name = value.replace(/\.git$/i, '')
  return /^[a-zA-Z0-9][a-zA-Z0-9-]*\/[\w.-]+$/.test(name) && !/\/\.{1,2}$/.test(name)
    ? name.toLowerCase() : ''
}

function allowedRepositories(value) {
  if (!value) return null
  const names = value.split(',').map(part => repository(part.trim()))
  if (names.includes('')) throw new Error('Set NOTES_GITHUB_REPOSITORIES to comma-separated owner/repository names.')
  return new Set(names)
}

async function jsonFile(path) {
  const bytes = await stat(path) ? await readBytes(path, 1024 * 1024) : Buffer.alloc(0)
  try {
    const data = bytes.length ? JSON.parse(bytes.toString('utf8')) : {}
    if (!data || Array.isArray(data) || typeof data !== 'object') throw new Error()
    return { data, revision: hash(bytes) }
  } catch { throw new RequestError('Invalid JSON in ' + parse(path).base + '. Fix the file before saving.') }
}
async function config(root) {
  const { data, revision } = await jsonFile(join(root,'config.json'))
  const settings = data.vesper ?? {}
  expect(typeof settings === 'object' && !Array.isArray(settings), 'Invalid workspace settings.')
  return { settings, revision }
}

function validateQuery(q) {
  expect(q && typeof q === 'object', 'Specify a query.')
  for (const key of ['text','include','exclude','tags']) string(q[key] ?? '')
  expect(!q.mode || ['glob','literal','regex'].includes(q.mode), 'Unknown search mode.')
  return q
}

export class Workspaces {
  constructor(dataDir, options = {}) {
    this.data = resolve(dataDir)
    this.containerTerminal = options.containerTerminal === true
    this.hostDirectory = options.hostDirectory || this.data
    this.private = join(this.data, '.vesper')
    this.trash = join(this.private, 'trash')
    this.pending = new Map()
    this.saves = new Map()
    this.retry = new Map()
    this.reviewed = new Map()
    this.nextCheck = new Map()
    this.localRemotes = options.localRemotes // only when explicitly configured for integration tests
    this.repositories = allowedRepositories(options.githubRepositories)
  }

  async init() {
    expect(this.data !== parse(this.data).root, 'Select a dedicated directory for your workspaces.')
    await mkdir(this.data, { recursive: true })
    expect(await realpath(this.data) === this.data, 'Use a real directory for the workspace volume.')
    expect(!await stat(join(this.data,'.git')), 'Mount the parent of your Git workspaces as NOTES_DATA_DIR.')
    for (const path of [this.private, this.trash]) {
      if (!await stat(path)) await mkdir(path, { mode: 0o700 })
      await directory(path)
    }
    if (!(await this.list()).length) await this.create('Vesper Notes', true)
    await this.tick()
    this.timer = setInterval(() => this.tick().catch(() => console.error('Could not check schedules.')), 30000)
    this.timer.unref()
  }

  async list() {
    return (await readdir(this.data, { withFileTypes: true }))
      .filter(item => item.isDirectory() && !item.name.startsWith('.') && !/^_(images|backups)$/i.test(item.name))
      .map(item => item.name).sort((a,b) => a.localeCompare(b))
  }

  // A file save, a backup, a replacement and a Git checkout must never interleave.
  serial(name, fn) {
    validName(name)
    const job = (this.pending.get(name) ?? Promise.resolve()).then(fn)
    const tail = job.catch(() => {}).finally(() => {
      if (this.pending.get(name) === tail) this.pending.delete(name)
    })
    this.pending.set(name, tail)
    return job
  }

  async create(name, starter = false) {
    return this.serial(name, async () => {
      const root = join(this.data, name)
      expect(!await stat(root), 'A workspace with this name already exists.', 409)
      await mkdir(root)
      if (starter) {
        await mkdir(join(root, 'Daily notes'))
        for (const dest of ['Welcome.md', 'Markdown guide.md', 'Daily notes/First entry.md'])
          await copyFile(join(starters, parse(dest).base), join(root, dest))
      }
      await core(root, 'settings', { changes: defaults })
      await core(root, 'initialize')
      return name
    })
  }

  async context(name) {
    const root = await directory(join(this.data, name))
    let metadata = await stat(join(root,'.git'))
    if (!metadata) {
      await core(root, 'initialize')
      metadata = await stat(join(root,'.git'))
    }
    expect(metadata?.isDirectory(), 'Each workspace must be a standalone Git repository.')
    const { settings, revision } = await config(root)
    const stateFile = join(this.private, hash(name) + '.json')
    // A checkout replaced under the same folder name must never inherit
    // another repository's upload consent, push dates or timers.
    const identity = metadata.ino + ':' + metadata.birthtimeMs
    const stored = (await jsonFile(stateFile)).data
    const state = stored.identity === identity ? stored : {}
    const save = async changes => {
      Object.assign(state, changes)
      await atomic(stateFile, JSON.stringify(state))
    }
    if (!state.since || this.reviewed.get(name) !== identity) {
      const repo = await core(root,'detect')
      await save({ identity, since: state.since || Date.now(), needsReview: repo.dirty })
      this.reviewed.set(name,identity)
      this.nextCheck.set(name,Date.now()+60000)
    }
    return { name, root, settings, revision, state, save }
  }

  schedule({ state:s, settings:c }) {
    const auto = c['backup/enabled'] !== false
    const push = c['git/pushEnabled'] && this.supportsRemote(s.approvedOrigin)
    return {
      lastPush: iso(s.lastPush),
      nextBackup: auto ? iso((s.lastBackup || s.since) + bounded(c['backup/hours'],1)*hour) : '',
      nextPush: push ? iso(Math.max(s.lastPush || 0, s.approvedAt || s.since) + bounded(c['git/pushHours'],1)*hour) : ''
    }
  }

  async open(ctx) {
    const { name, root, settings, revision, state } = ctx
    const { origin } = await core(root,'inspect').catch(() => ({}))
    return { name, containerTerminal:this.containerTerminal, hostDirectory: join(this.hostDirectory, name), canPull: this.supportsRemote(origin),
      settings: { ...settings, 'git/pushEnabled': !!(settings['git/pushEnabled'] &&
        this.supportsRemote(origin) && state.approvedOrigin === origin) },
      revision, ...this.schedule(ctx), ...await core(root,'scan') }
  }

  async settings(ctx, body) {
    const { root, revision, state, save } = ctx
    checkRevision(revision, body.revision)
    const patch = body.changes
    expect(patch && typeof patch === 'object' && !Array.isArray(patch), 'Invalid settings.')
    for (const [key,value] of Object.entries(patch)) {
      expect(/^(?:mode|autosaveMs|showExtensions|reopenTabs|editor\/[a-zA-Z]+|appearance\/scheme|backup\/(enabled|hours|keepDays)|git\/(autoCommit|pushEnabled|pushHours|approvedOrigin))$/.test(key)
        && ['string','number','boolean'].includes(typeof value), 'Invalid preference ' + key)
    }
    const next = {}
    if (patch['git/pushEnabled'] === true) {
      const { origin } = await core(root, 'inspect')
      expect(origin && (patch['git/approvedOrigin'] || state.approvedOrigin) === origin,
        'Confirm the current remote before enabling scheduled pushes.')
      this.validateRemote(origin)
      if (origin !== state.approvedOrigin) Object.assign(next, { approvedAt: Date.now(), approvedOrigin: origin })
    } else if (patch['git/pushEnabled'] === false) next.approvedOrigin = ''
    delete patch['git/approvedOrigin']
    for (const k of ['backup/hours','git/pushHours','backup/keepDays']) {
      if (k in patch) expect(patch[k] === bounded(patch[k], 0, k.endsWith('Days') ? 3650 : 8760) && patch[k] > 0, 'Invalid schedule.')
    }
    ctx.settings = await core(root, 'settings', { changes: patch })
    ctx.revision = (await config(root)).revision
    await save(next)
    return this.open(ctx)
  }

  supportsRemote(origin) {
    if (!origin) return false
    // The deployed service never turns arbitrary browser input into a server-side URL.
    if (this.localRemotes && resolve(origin).startsWith(this.localRemotes + '/')) return true
    const github = /^(?:https:\/\/github\.com\/|git@github\.com:|ssh:\/\/git@github\.com\/)(.+)$/.exec(origin)
    const name = github && repository(github[1])
    return !!name && (!this.repositories || this.repositories.has(name))
  }

  validateRemote(origin) {
    expect(this.supportsRemote(origin),
      'Use a GitHub HTTPS or SSH repository URL permitted by this server, without credentials.')
  }

  async action(ctx, operation, arg, scheduled = false) {
    const { root, save, settings } = ctx
    const days = bounded(settings['backup/keepDays'], 2, 3650)
    if (operation === 'backup' || operation === 'automatic' && scheduled) {
      const result = await core(root, operation, { days })
      if (scheduled) await save({ lastBackup: Date.now(), backupError: '' })
      return result
    }
    if (['verify','deleteBackup','restoreBackup','restoreCommit'].includes(operation)) {
      const result = await core(root, operation, { arg })
      if (operation === 'restoreBackup') this.changed(ctx.name)
      if (operation === 'restoreCommit') await save({ managed: true, needsReview: false, commitError: '' })
      return result
    }
    if (operation === 'commit') {
      const result = await core(root,'commit',{ arg: arg.trim() || message() })
      await save({ managed: true, needsReview: false, commitError: '' })
      return result
    }
    if (operation === 'setOrigin') {
      if (arg) this.validateRemote(arg)
      const result = await core(root, 'setOrigin', { arg })
      await save({ approvedOrigin: '', pushError: '' })
      return result
    }
    expect(operation === 'push' || operation === 'pull', 'Unknown action.')
    this.validateRemote(arg)
    const { origin } = await core(root,'inspect')
    expect(arg && origin === arg, 'The remote changed. Review the Git settings.')
    // A fresh clone can pull immediately. Permission to push on a timer is separate.
    if (operation === 'pull') return core(root,'pull',{ arg })
    await core(root, scheduled ? 'autoCommit' : 'commit', { arg: message() })
    const result = await core(root, 'push', { arg })
    await save({ lastPush: Date.now(), managed: true, needsReview: false, pushError: '', commitError: '' })
    return result
  }

  async dispatch(op, body, upload) {
    if (op === 'workspaces') return this.list()
    if (op === 'new') return this.create(body.name)
    const name = op === 'open' ? body.name : body.workspace
    return this.serial(name, async () => {
      const ctx = await this.context(name)
      const { root, state } = ctx
      let result
      switch (op) {
        case 'open': return this.open(ctx)
        case 'backupFiles': return backupFiles(root,body)
        case 'backupDownload': return backupDownload(root,body)
        case 'read': return (await readNote(root, body.path, body)).note
        case 'save': result = await saveNote(root,body); break
        case 'create': await createEntry(root,body.path,body.folder === true); break
        case 'trash': await trashEntry(root, body.path, this.trash); break
        case 'rename': await moveEntry(root, body.path, body.to); break
        case 'image': result = await importImage(root,body,upload); break
        case 'getImage': return getImage(root,body)
        case 'tags': result = await tags(root,body); break
        case 'settings': result = await this.settings(ctx,body); break
        case 'search':
        case 'replace': {
          const query = validateQuery(body.query)
          if (query.path) await locate(root,query.path)
          const args = { query }
          if (op === 'replace') Object.assign(args, { replacement: string(body.replacement,65536),
            specific: body.specific, snapshot: body.snapshot })
          result = await core(root,op,args)
          break
        }
        case 'undo': result = await core(root,'undo',{ arg: string(body.transaction), redo: body.redo === true }); break
        case 'action': return this.action(ctx, body.action, string(body.argument ?? ''))
        case 'history': {
          const offset = body.offset ?? 0
          expect(Number.isInteger(offset) && offset >= 0 && offset < 2147483647, 'Invalid history offset.')
          const data = await core(root, 'history', { offset })
          const warning = state.needsReview ? 'Automatic commits paused. Review existing changes and commit them to resume.' : ''
          return { ...data, ...this.schedule(ctx),
            canPull: this.supportsRemote(data.origin),
            error: [data.error,warning,state.backupError,state.commitError,state.pushError].filter(Boolean).join(' ') }
        }
        default: throw new RequestError('Unknown request.',404)
      }
      if (writes.has(op) || op === 'tags' && body.tags !== undefined) this.changed(name)
      return result ?? null
    })
  }

  async autoCommit({ root, settings, save, state }) {
    if (settings['git/autoCommit'] === false || state.needsReview) return
    try {
      await core(root,'autoCommit',{arg:message()})
      if (!state.managed || state.commitError) await save({ managed: true, commitError: '' })
    } catch (err) { await save({ commitError: err.message }) }
  }
  async commit(name) {
    return this.serial(name, async () => this.autoCommit(await this.context(name)))
  }
  changed(name) {
    clearTimeout(this.saves.get(name))
    this.saves.set(name, setTimeout(() => {
      this.saves.delete(name)
      this.commit(name).catch(() => console.error('Could not save workspace history.'))
    }, 5000))
  }
  async tick(now = Date.now()) {
    for (const name of await this.list()) {
      if (this.pending.has(name)) continue
      try {
        await this.serial(name, async () => {
          const ctx = await this.context(name)
          if (ctx.state.managed && !this.saves.has(name) && now >= this.nextCheck.get(name)) {
            this.nextCheck.set(name,now+60000)
            await this.autoCommit(ctx)
          }
          const { nextBackup, nextPush } = this.schedule(ctx)
          for (const [time,action,key] of [[nextBackup,'automatic','backupError'],[nextPush,'push','pushError']]) {
            if (!time || Date.parse(time) > now || action === 'push' && ctx.state.needsReview) continue
            const id = name + '/' + key
            if (this.retry.get(id) > now) continue
            try {
              await this.action(ctx,action,ctx.state.approvedOrigin,true)
              this.retry.delete(id)
            } catch (err) {
              this.retry.set(id,now+300000)
              await ctx.save({[key]: err.message})
            }
          }
        })
      } catch (e) {
        console.warn('Workspace schedule unavailable:', e instanceof RequestError ? e.message : e.code)
      }
    }
  }
  async close() {
    clearInterval(this.timer)
    await Promise.all([...this.pending.values()])
    for (const [name,timer] of this.saves) {
      clearTimeout(timer)
      await this.commit(name).catch(() => console.error('Closing with uncommitted changes.'))
    }
    await stopCore()
  }
}
