import { createHash, randomUUID } from 'node:crypto'
import { constants, lstat, mkdir, mkdtemp, open, rename, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { basename, dirname, join, posix } from 'node:path'
import { core, RequestError } from './core.mjs'

export const hash = bytes => createHash('sha256').update(bytes).digest('hex')
export function expect(condition, message, status) {
  if (!condition) throw new RequestError(message, status)
}
export function string(value, limit = 4096) {
  expect(typeof value === 'string' && value.length <= limit && !value.includes('\0') && value.isWellFormed(),
    'Expected valid text within the size limit.')
  return value
}
export async function stat(path) {
  try { return await lstat(path) }
  catch (e) { if (e.code === 'ENOENT') return null; throw e }
}

export function validName(name) {
  string(name, 250)
  expect(name && Buffer.byteLength(name) <= 250 && name.trim() === name &&
    !/^(\.|_backups$|_images$|(?:con|prn|aux|nul|com\d|lpt\d)(?:\.|$))|[\\/:*?"<>|\x00-\x1f]|\.$/i.test(name),
    'Use a file or folder name without path separators or reserved characters.')
  return name
}

export async function directory(path) {
  const info = await stat(path)
  expect(info?.isDirectory(), 'The folder is unavailable or is a symbolic link.', 404)
  return path
}

// Walk each component, including missing destinations. No hidden files,
// symlinks or backup paths are available through the browser file API.
export async function locate(root, relative, kind = 'note') {
  const parts = string(relative).split('/')
  let path = root
  for (const [i, name] of parts.entries()) {
    if (!(kind === 'image' && name === '_images' && i === 0)) validName(name)
    path = join(path, name)
    if (i < parts.length - 1) await directory(path)
  }
  const info = await stat(path)
  if (kind === 'new') {
    expect(!info, 'That name already exists.', 409)
  } else if (kind === 'entry' && info?.isDirectory()) {
    return path
  } else {
    expect(info?.isFile() && info.nlink === 1, 'File not found or linked outside this folder.', 404)
    if (kind !== 'image') markdown(relative)
  }
  return path
}

function markdown(name) {
  expect(/\.(?:md|markdown)$/i.test(name), 'Only Markdown notes can be edited.')
}

export async function readBytes(file, limit = 64 * 1024 * 1024) {
  const handle = await open(file, constants.O_RDONLY | constants.O_NOFOLLOW | constants.O_NONBLOCK)
  try {
    const info = await handle.stat()
    expect(info.isFile() && info.nlink === 1, 'Expected a regular, unlinked file.')
    expect(info.size <= limit, 'This file exceeds the web size limit. Open it in Vesper desktop.', 413)
    return await handle.readFile()
  } finally { await handle.close() }
}

export async function atomic(file, bytes, beforePublish = async () => {}) {
  const tmp = join(dirname(file), '.vesper-' + randomUUID())
  const original = await stat(file)
  const handle = await open(tmp, 'wx', original ? original.mode & 0o777 : 0o600)
  try {
    try { await handle.writeFile(bytes); await handle.sync() }
    finally { await handle.close() }
    await beforePublish()
    await rename(tmp, file)
  } finally { await rm(tmp, { force: true }) }
}

function offset(value) {
  expect(Number.isSafeInteger(value) && value >= 0, 'Invalid section offset.')
  return value
}

function snapshot(revision) {
  expect(typeof revision === 'string' && /^\d{1,16}:\d{1,16}:[a-f0-9]{64}$/.test(revision),
    'This section is out of date. Reopen the note before editing.', 409)
  const [start,end] = revision.split(':')
  return { revision, start: offset(Number(start)), end: offset(Number(end)) }
}

function current(note) {
  expect(!note.stale, 'Changed on disk. Your edits were not written. Copy them before reloading.', 409)
  return note
}

export async function readNote(root, path, options = {}) {
  const file = await locate(root, path)
  const { revision, direction, boundary, lines, locate: locateCursor } = options
  const args = { note: file, offset: offset(options.offset ?? 0),
    lines: lines === true, locate: locateCursor === true }
  if (revision !== undefined) Object.assign(args, snapshot(revision))
  if (direction !== undefined) {
    expect(direction === 1 || direction === -1, 'Invalid section direction.')
    args.direction = direction
    if (boundary !== undefined) args.boundary = offset(boundary)
  }
  return { file, note: current(await core(root, 'section', args)) }
}

export function checkRevision(actual, expected) {
  expect(actual === expected, 'Changed on disk. Your edits were not written. Copy them before reloading.', 409)
}

export async function saveNote(root, { path, text, revision, checkpoint }) {
  const note = await locate(root, path)
  string(text, 8 * 1024 * 1024)
  expect(Buffer.byteLength(text) <= 8 * 1024 * 1024, 'A single edited section can contain at most 8 MiB.', 413)
  return current(await core(root, 'section', { note, text, checkpoint: checkpoint === true, ...snapshot(revision) }))
}

export async function createEntry(root, path, folder) {
  const file = await locate(root, path, 'new')
  if (folder) await mkdir(file)
  else {
    markdown(path)
    await writeFile(file, '', { flag: 'wx', mode: 0o600 })
  }
}

export async function moveEntry(root, path, to) {
  const file = await locate(root, path, 'entry')
  const target = await locate(root, to, 'new')
  if ((await lstat(file)).isFile()) markdown(to)
  await rename(file, target)
  const { warning } = await core(root, 'moveHistory', { note:file, arg:target })
  return warning ? { warning } : null
}

export async function trashEntry(root, path, trash) {
  const file = await locate(root, path, 'entry')
  const container = await mkdtemp(join(trash, Date.now() + '-'))
  const destination = join(container, basename(root), path)
  await mkdir(dirname(destination), { recursive: true })
  await rename(file, destination)
}

export async function tags(root, body) {
  const write = body.tags !== undefined
  const { note } = await readNote(root, body.path, write ? { revision: body.revision } : {})
  if (write) {
    checkRevision(note.revision, body.revision)
    expect(!note.start, 'Open the first section to edit the tags.')
    expect(Array.isArray(body.tags) && body.tags.length <= 1000, 'Invalid tag list.')
    for (const tag of body.tags) string(tag, 256)
  }
  const result = await core(root, 'tags', { text: note.text, tags: body.tags })
  if (write) {
    const saved = await saveNote(root, { path: body.path, revision: body.revision, text: result.text, checkpoint:true })
    // Reopening at offset zero could select a different page boundary. Return
    // the exact changed section so undo cannot duplicate or drop its tail.
    if (body.returnNote === true) return saved
  }
  return result.tags
}

export async function importImage(root, { path, name }, bytes) {
  const note = await locate(root, path)
  const dir = await mkdtemp(join(tmpdir(), 'vesper-upload-'))
  try {
    const filename = basename(string(name) || 'clipboard.png').replace(/[\\\x00-\x1f]/g, '_')
    expect(!filename.startsWith('.') && Buffer.byteLength(filename) < 255, 'Invalid image name.')
    const file = join(dir, filename)
    await writeFile(file, bytes, { flag: 'wx', mode: 0o600 })
    return await core(root, 'image', { note, arg: file })
  } finally { await rm(dir, { recursive: true, force: true }) }
}

const imageTypes = new Map(Object.entries({
  png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', webp: 'image/webp',
  gif: 'image/gif', bmp: 'image/bmp', avif: 'image/avif', tiff: 'image/tiff', tif: 'image/tiff'
}))
export async function getImage(root, { path, ref }) {
  await locate(root, path)
  let target
  try { target = decodeURIComponent(string(ref)) }
  catch { throw new RequestError('Invalid relative image path.') }
  expect(!/^(?:\/|[a-z]+:)|\\/i.test(target), 'Expected a relative image path.')
  const file = await locate(root, posix.join(posix.dirname(path), target), 'image')
  const type = imageTypes.get(file.split('.').pop().toLowerCase())
  expect(type, 'Unsupported image type.', 415)
  return { bytes: await readBytes(file), type }
}
