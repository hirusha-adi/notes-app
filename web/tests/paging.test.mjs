import { test } from 'node:test'
import assert from 'node:assert/strict'
import { appendFile, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { readNote, saveNote, tags } from '../server/files.mjs'

const page = 512 * 1024

async function fixture(t, source) {
  const root = await mkdtemp(join(tmpdir(), 'vesper-section-'))
  t.after(() => rm(root, { recursive: true, force: true }))
  const path = 'Large.md'
  const file = join(root, path)
  await writeFile(file, source)
  return {
    root, path, file,
    read: async options => (await readNote(root, path, options)).note,
    save: async ({ revision }, text) => saveNote(root, { path, revision, text })
  }
}

test('read and edit a section, retain adjacent content and detect stale saves', async t => {
  const before = '\ufeff' + '甲\r\n'.repeat(110_000)
  const after = '🪴\r\n'.repeat(137_000)
  const { read, save, file } = await fixture(t, before + 'task\r\n' + after)
  const offset = Buffer.byteLength(before)
  const middle = await read({ offset, locate: true, lines: true })
  assert.ok(middle.start > 0 && middle.end < middle.size)
  assert.ok(middle.end - middle.start <= page + 16384)
  assert.equal(middle.text.slice(middle.position, middle.position + 4), 'task')
  assert.equal(middle.firstLine, 1 + (middle.start - 3) / 5)
  const first = await save(middle, middle.text.replace('task', 'next task'))
  assert.equal(first.end, middle.end + 5)
  const updated = await save(first, first.text.replace('next task', 'done'))
  assert.equal(await readFile(file, 'utf8'), before + 'done\r\n' + after)
  const next = await read({ revision: updated.revision, direction: 1 })
  assert.equal(next.start, updated.end)
  const back = await read({ revision: next.revision, direction: -1, boundary: updated.start })
  assert.equal(back.revision, updated.revision)
  await assert.rejects(save(middle, 'stale'), { status: 409 })
  await appendFile(file, 'outside the visible page')
  await assert.rejects(save(updated, 'conflict'), { status: 409 })
  await assert.rejects(read({ revision: updated.revision, direction: 1 }), { status: 409 })
  assert.equal(await readFile(file, 'utf8'), before + 'done\r\n' + after + 'outside the visible page')
})

test('long UTF-8 lines, BOM, tags and arbitrary byte offsets use bounded sections', async t => {
  const source = '\ufeff# Test\r\n\r\n' + '🍎'.repeat(300_000)
  const { root, path, file, read, save } = await fixture(t, source)
  const first = await read()
  const middle = await read({ offset: page + 38, lines: true })
  const end = await read({ offset: 5_000_000 })
  assert.equal(first.text + middle.text + end.text, source.slice(1).replaceAll('\r\n', '\n'))
  assert.equal(middle.firstLine, 3)
  assert.equal(middle.startsMidLine, true)
  assert.equal(end.end, end.size)
  await assert.rejects(read({ offset: -1 }), { status: 400 })
  await assert.rejects(save({ revision: '0:999999999999:' + '0'.repeat(64) }, 'x'), { status: 409 })
  await assert.rejects(tags(root, { path, revision: middle.revision, tags: ['bad'] }), { status: 400 })
  const tagged = await tags(root, { path, revision: first.revision, tags: ['work'], returnNote: true })
  assert.deepEqual(await tags(root, { path }), ['work'])
  const edited = await readFile(file, 'utf8')
  assert.ok(edited.startsWith('\ufeff---\r\n'))
  assert.ok(edited.endsWith(source.slice(1)))
  await save(tagged, first.text)
  assert.equal(await readFile(file, 'utf8'), source)
})
