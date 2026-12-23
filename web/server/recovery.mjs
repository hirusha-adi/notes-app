// Recovery files never enter the editable workspace namespace. Multiple
// snapshots can share a regular file through a hard link.
import { constants, open, readdir } from 'node:fs/promises'
import { join } from 'node:path'
import { core } from './core.mjs'
import { directory, expect, stat, string } from './files.mjs'

async function folder(root, id) {
  expect(/^\d{8}-\d{6}-\d{3}-[0-9a-f]{32}$/.test(string(id)), 'Invalid backup.')
  const base = await directory(join(root, '_backups'))
  const snapshot = await directory(join(base, id))
  return directory(join(snapshot, 'files'))
}

export async function backupFiles(root, { id }) {
  const files = await folder(root, id)
  await core(root, 'verify', { arg: id })
  const list = []
  async function walk(subdir) {
    for (const entry of await readdir(join(files,subdir), { withFileTypes: true })) {
      const path = subdir + entry.name
      if (entry.isDirectory()) await walk(path + '/')
      if (entry.isFile()) list.push(path)
    }
  }
  await walk('')
  return list.sort()
}

export async function backupDownload(root, { id, path }) {
  let parent = await folder(root, id)
  const parts = string(path).split('/')
  for (const p of parts)
    expect(p && p !== '.' && p !== '..' && !/[\\\x00-\x1f]/.test(p), 'Invalid path in backup.')
  const name = parts.pop()
  for (const p of parts) parent = await directory(join(parent,p))
  const file = join(parent,name)
  expect((await stat(file))?.isFile(), 'File not found in backup.',404)
  const handle = await open(file, constants.O_RDONLY | constants.O_NOFOLLOW | constants.O_NONBLOCK)
  try {
    const info = await handle.stat()
    expect(info.isFile(), 'Invalid backup file.')
    return { stream: handle.createReadStream(), name, size: info.size }
  } catch (error) {
    await handle.close()
    throw error
  }
}
