import test from 'node:test'
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdtemp, mkdir, readFile, rm, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { core } from '../server/core.mjs'
import { Workspaces } from '../server/workspaces.mjs'

const git = (cwd,...args) => execFileSync('git',args,{cwd,encoding:'utf8'}).trim()
const workspace = 'Personal'
const path = 'Home/Travel.md'

async function fixture(t) {
  const root = await mkdtemp(join(tmpdir(),'vesper-sync-'))
  let store
  t.after(async () => {
    await store?.close()
    await rm(root,{recursive:true,force:true})
  })
  const home = join(root,'desktop')
  const data = join(root,'web')
  const remote = join(root,'bare.git')
  const away = join(data,workspace)
  await mkdir(join(home,'Home'),{recursive:true})
  await mkdir(data)
  git(root,'init','--quiet','--bare','--initial-branch=main',remote)
  await writeFile(join(home,path),'# Plans\n')
  await core(home,'initialize')
  await core(home,'setOrigin',{arg:remote})
  async function push(text) {
    if (text) await writeFile(join(home,path),text)
    await core(home,'commit',{arg:'Home edits'})
    await core(home,'push',{arg:remote})
  }
  await push()
  git(data,'clone','--quiet',remote,workspace)
  const start = async () => {
    await store?.close()
    store = new Workspaces(data,{localRemotes:root})
    await store.init()
  }
  await start()
  const api = (op,body={},upload) => store.dispatch(op,{name:workspace,workspace,path,...body},upload)
  const action = (action,argument=remote) => api('action',{action,argument})
  const save = async text => api('save',{...await api('read'),text})
  return {api,home,away,remote,action,push,save,start,tick:now=>store.tick(now)}
}

test('home → fresh web clone → home preserves Markdown, relative images, tags and branch history',async t=>{
  const {api,home,away,remote,action,push,start,save} = await fixture(t)
  await push('# Home\n\nTake the train\n')
  assert.equal((await api('open')).canPull,true)
  const initial = await api('history')
  assert.equal(initial.lastPush,'')
  assert.equal(initial.nextPush,'')
  assert.equal(initial.canPull,true)
  await action('pull')
  assert.equal((await api('read')).text,'# Home\n\nTake the train\n')
  const bytes = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=','base64')
  const ref = await api('image',{name:'map.png'},bytes)
  assert.match(ref,/^\.\.\/_images\/[a-f\d]{64}-map\.png$/i)
  assert.equal(await api('image',{name:'again.png'},bytes),ref)
  assert.deepEqual((await api('getImage',{ref})).bytes,bytes)
  const note = await save('# Away\n\n![Map]('+ref+')\n')
  await api('tags',{revision:note.revision,tags:['trips','trips/rail']})
  await action('backup','')
  await action('push')
  const firstPush = (await api('history')).lastPush
  assert.ok(Date.parse(firstPush))
  await start()
  assert.equal((await api('open')).lastPush,firstPush)
  assert.equal((await api('history',{offset:1})).commits[0].id,git(away,'rev-parse','HEAD~1'))
  await core(home,'pull',{arg:remote})
  assert.equal(git(home,'rev-parse','HEAD'),git(away,'rev-parse','HEAD'))
  assert.equal(git(home,'status','--porcelain'),'')
  assert.equal(git(home,'ls-files','_backups'),'')
  assert.match(await readFile(join(home,path),'utf8'),/trips\/rail/)
  assert.deepEqual(await readFile(join(home,'Home',ref)),bytes)
  await push('# Back home\n')
  await action('pull')
  assert.equal((await api('read')).text,'# Back home\n')
})

test('dirty, divergent and stale destinations never overwrite either copy',async t=>{
  const {api,away,remote,action,push,save} = await fixture(t)
  await push('Home changed')
  await save('Browser changed')
  await assert.rejects(action('pull'),/local changes/)
  await assert.rejects(action('push'),/refused/)
  const local = git(away,'rev-parse','HEAD')
  await assert.rejects(action('pull'),/diverged/)
  assert.equal(git(away,'rev-parse','HEAD'),local)
  assert.equal((await api('read')).text,'Browser changed')
  assert.equal((await api('history')).lastPush,'')
  assert.equal(git(remote,'show','main:'+path),'Home changed')
  await assert.rejects(action('pull',remote+'.old'),/remote changed/)
  const safe = new Workspaces(away)
  for (const arg of [remote,'file:///tmp/test','https://user:pass@github.com/user/name',
                     'https://github.com.example.org/user/name','http://localhost/test.git'])
    assert.throws(()=>safe.validateRemote(arg))
  for (const arg of ['git@github.com:user/name.git','ssh://git@github.com/user/name.git',
                     'https://github.com/user/name.git']) safe.validateRemote(arg)
})

test('automatic uploads require local confirmation, run hourly and stop when the origin changes',async t=>{
  const {api,tick,home,away,remote,action,save,push} = await fixture(t)
  await core(home,'settings',{changes:{'git/pushEnabled':true,'backup/keepDays':2}})
  await push()
  await action('pull')
  const opened = await api('open')
  assert.equal(opened.settings['git/pushEnabled'],false)
  const patch = changes => api('settings',{changes,revision:opened.revision})
  await assert.rejects(patch({'git/pushEnabled':true}),/Confirm/)
  await assert.rejects(patch({'backup/hours':0}),/Invalid schedule/)
  await patch({'git/pushEnabled':true,'git/approvedOrigin':remote,'git/pushHours':1})
  await save('An hour later')
  const {nextPush,nextBackup} = await api('history')
  await tick(Math.max(Date.parse(nextPush),Date.parse(nextBackup))+100)
  assert.equal(git(remote,'show','main:'+path),'An hour later')
  const h = await api('history')
  assert.ok(h.copies.some(s=>s.kind==='automatic'))
  git(away,'remote','set-url','origin',remote+'.changed')
  await save('Hold this')
  await tick(Date.parse(h.nextPush)+100)
  const after = await api('history')
  assert.equal(after.lastPush,h.lastPush)
  assert.match(after.error,/remote changed/i)
  assert.equal(git(remote,'show','main:'+path),'An hour later')
})

test('detect external changes in managed repositories and pause on dirty restarts',async t=>{
  const {api,away,remote,action,start,tick} = await fixture(t)
  const workspaceFile = join(away,'outside.txt')
  const clock = Date.now()
  await action('commit','Manage checkout')
  await writeFile(workspaceFile,'Other editor')
  await tick(clock+61000)
  assert.equal(git(away,'show','HEAD:outside.txt'),'Other editor')
  await writeFile(workspaceFile,'Review this before sending')
  await start()
  assert.match((await api('history')).error,/paused/)
  const {revision} = await api('open')
  await api('settings',{revision,changes:{'git/pushEnabled':true,'git/approvedOrigin':remote}})
  await tick(clock+7300000)
  assert.equal(git(away,'show','HEAD:outside.txt'),'Other editor')
  assert.equal((await api('history')).lastPush,'')
  await action('commit','Reviewed')
  assert.equal((await api('history')).error,'')
  await action('push')
  assert.equal(git(remote,'show','main:outside.txt'),'Review this before sending')
})

test('a new checkout at a reused path receives no old push approval',async t=>{
  const {api,away,remote,action} = await fixture(t)
  const {revision} = await api('open')
  await api('settings',{revision, changes:{'git/pushEnabled':true,'git/approvedOrigin':remote}})
  await action('push')
  assert.ok((await api('history')).nextPush)
  await rm(away,{force:true,recursive:true})
  git(join(away,'..'),'clone','--quiet',remote,away)
  const replacement = await api('history')
  assert.equal(replacement.lastPush,'')
  assert.equal(replacement.nextPush,'')
  assert.equal(replacement.canPull,true)
})

test('server repository policy applies to GitHub URLs, manual actions and scheduled pushes',async () => {
  const options = {githubRepositories:'user/Notes, other/Private.git'}
  const store = new Workspaces('/unused', options)
  for (const url of ['git@github.com:User/notes.git','https://github.com/USER/Notes',
                     'ssh://git@github.com/other/private.git']) store.validateRemote(url)
  const denied = 'https://github.com/user/Other.git'
  for (const value of [denied,'https://github.com/other/notes','git@github.com:user/Notes-2',
                       'https://github.com/user/notes.git.git', 'user/notes', 'https://github.com/user/../Notes'])
    assert.equal(store.supportsRemote(value),false)
  for (const value of ['*','user/*','user/..','user/name,','https://github.com/user/name'])
    assert.throws(()=>new Workspaces('/unused',{githubRepositories:value}), /NOTES_GITHUB_REPOSITORIES/)
  const ctx = {settings:{'git/pushEnabled':true}, state:{approvedOrigin:denied,since:1}}
  assert.equal(store.schedule(ctx).nextPush,'')
  for (const action of ['setOrigin','push','pull'])
    await assert.rejects(store.action(ctx,action,denied), /permitted/)
  await assert.rejects(store.action(ctx,'push',denied,true), /permitted/)
})
