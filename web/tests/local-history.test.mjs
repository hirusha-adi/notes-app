import test from 'node:test'
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { Workspaces } from '../server/workspaces.mjs'

async function fixture(t) {
  const data = await mkdtemp(join(tmpdir(),'vesper-versions-'))
  const store = new Workspaces(data)
  t.after(async () => {
    await store.close()
    await rm(data,{recursive:true,force:true})
  })
  await store.init()
  const workspace = 'Vesper Notes'
  const root = join(data,workspace)
  const git = (...args) => execFileSync('git',args,{cwd:root,encoding:'utf8'}).trim()
  const api = (op,body={}) => store.dispatch(op,{workspace,path:'Welcome.md',...body})
  const save = async (text,checkpoint=false) => api('save',{revision:(await api('read')).revision,text,checkpoint})
  return {api,root,git,save}
}

test('ordinary edits group previous versions and file restore is safe, reversible and private',async t=>{
  const {api,root,git,save} = await fixture(t)
  const original = (await api('read')).text
  await save('Draft A')
  await save('Draft B')
  assert.equal((await api('localHistory')).versions.length,1)
  await save('Draft C',true)
  const {versions,revision} = await api('localHistory')
  assert.equal(versions.length,2)
  const id = versions[0].id
  assert.deepEqual(await api('localPreview',{id}),{text:'Draft B',truncated:false})
  assert.equal((await api('localPreview',{id:versions[1].id})).text,original)
  await assert.rejects(api('localPreview',{id:'../../config.json'}))
  await assert.rejects(api('localPreview',{path:'Markdown guide.md',id}))
  await assert.rejects(api('localHistory',{path:'_backups/.history/Welcome.md/'+id+'.md'}))
  await writeFile(join(root,'Welcome.md'),'Newer work')
  await assert.rejects(api('localRestore',{id,revision}),/changed/i)
  assert.equal((await api('read')).text,'Newer work')
  await api('localRestore',{id,revision:(await api('localHistory')).revision})
  assert.equal((await api('read')).text,'Draft B')
  const head = await api('localHistory')
  assert.equal((await api('localPreview',{id:head.versions[0].id})).text,'Newer work')
  assert.equal(git('ls-files'),'')
  assert.equal((await api('history')).commits.length,0)
  await api('action',{action:'commit',argument:'Selected notes only'})
  assert.equal(git('ls-files','_backups'),'')
  assert.equal(git('status','--porcelain'),'')
  await api('rename',{to:'Diary.md'})
  const renamed = await api('localHistory',{path:'Diary.md'})
  assert.deepEqual(renamed,head)
  assert.equal((await api('localPreview',{path:'Diary.md',id})).text,'Draft B')
})

test('cross-file replacement and section edits preserve complete original notes',async t=>{
  const {api,root} = await fixture(t)
  const path = 'Markdown guide.md'
  const first = 'Original content\n'
  const large = 'Original content\r\n'+'More Markdown\r\n'.repeat(42000)
  await writeFile(join(root,path),large)
  await writeFile(join(root,'Welcome.md'),first)
  const query = {text:'Original content',mode:'literal'}
  const {snapshot} = await api('search',{query})
  await api('replace',{query,snapshot,replacement:'Changed'})
  assert.equal((await api('localHistory')).versions[0].bytes,Buffer.byteLength(first))
  const {versions} = await api('localHistory',{path})
  const id = versions[0].id
  const preview = await api('localPreview',{path,id})
  assert.equal(preview.truncated,true)
  assert.match(preview.text,/^Original content/)
  const note = await api('read',{path,offset:550000})
  await api('save',{path,revision:note.revision,text:note.text+'End',checkpoint:true})
  const history = await api('localHistory',{path})
  assert.equal(history.versions.length,2)
  await api('localRestore',{path,id,revision:history.revision})
  assert.equal(await readFile(join(root,path),'utf8'),large)
})
