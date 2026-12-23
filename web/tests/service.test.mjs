import { test } from 'node:test'
import assert from 'node:assert/strict'
import { mkdtemp, readFile, mkdir, rm, symlink, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { Workspaces } from '../server/workspaces.mjs'
import { server } from '../server/http.mjs'

async function temporary(t) {
  const data = await mkdtemp(join(tmpdir(),'vesper-web-'))
  const store = new Workspaces(data)
  t.after(async () => {
    await store.close()
    await rm(data,{recursive:true,force:true})
  })
  await store.init()
  return store
}

test('temporary sessions, origin checks, CSRF, private assets and logout',async t=>{
  const store = await temporary(t)
  const credentials = {username:'one',password:'pass phrase $ #'}
  assert.throws(()=>server(store,{}),/NOTES_USERNAME/)
  const origin = 'https://notes.example.org'
  const http = server(store,{...credentials,origin})
  await new Promise(resolve=>http.listen(0,'127.0.0.1',resolve))
  t.after(()=>new Promise(resolve=>http.close(resolve)))
  const url = 'http://127.0.0.1:'+http.address().port
  let cookie = '', token = ''
  const post = (name,body={},headers={})=>fetch(url+'/api/'+name,{
    method:'POST',headers:{'Content-Type':'application/json',origin,cookie,'X-Vesper':token,...headers},
    body:JSON.stringify(body)
  })
  assert.equal((await fetch(url+'/healthz')).status,200)
  for(const path of ['/.env','/server/index.mjs','/data/Personal/Secret.md','/.git/config'])
    assert.equal((await fetch(url+path)).status,404)
  assert.equal((await fetch(url+'/api/image')).status,401)
  assert.equal((await fetch(url+'/api/backup')).status,401)
  assert.equal((await post('workspaces')).status,401)
  assert.equal((await post('login',credentials,{origin:'https://other.example.org'})).status,403)
  assert.equal((await post('login',{...credentials,password:'incorrect'})).status,401)
  const login = await post('login',credentials)
  assert.equal(login.status,200)
  const set = login.headers.get('set-cookie')
  assert.match(set,/^__Host-vesper=.*HttpOnly; SameSite=Strict; Secure/)
  cookie = set.split(';')[0]
  assert.equal((await post('workspaces')).status,401)
  token = (await login.json()).token
  assert.equal((await (await post('session')).json()).token,token)
  assert.deepEqual(await (await post('workspaces')).json(),['Vesper Notes'])
  assert.equal((await post('logout')).status,200)
  assert.equal((await post('session')).status,401)
  for(let i=0;i<10;i++)assert.equal((await post('login',{})).status,401)
  assert.equal((await post('login',credentials)).status,429)
})

test('workspace access stays inside regular Markdown folders and preserves conflicting edits',async t=>{
  const store = await temporary(t)
  const workspace = 'Travel'
  await store.dispatch('new',{name:workspace})
  const root = join(store.data,workspace)
  const api = (op,path,other={})=>store.dispatch(op,{workspace,path,...other})
  assert.match(await readFile(join(root,'.gitignore'),'utf8'),/_backups/)
  await symlink(join(store.data,'Vesper Notes'),join(root,'link'))
  for(const path of ['.git/config','../Vesper Notes/Welcome.md','/etc/passwd','link/Welcome.md',
                     'config.json','_backups/one.md','_images/x.md','dir\\file.md']){
    await assert.rejects(api('read',path))
    await assert.rejects(api('create',path))
  }
  await assert.rejects(store.dispatch('open',{name:'..'}))
  await api('create','Folder',{folder:true})
  const path = 'Folder/Draft.md'
  await api('create',path)
  const first = await api('read',path)
  await api('save',path,{...first,text:'browser draft'})
  await assert.rejects(api('save',path,{...first,text:'second tab'}),{status:409})
  assert.equal((await api('read',path)).text,'browser draft')
  await api('rename',path,{to:'Renamed.markdown'})
  await api('trash','Renamed.markdown')
  assert.deepEqual((await store.dispatch('open',{name:workspace})).notes,[])
})

test('tag-filtered shell search, cross-file replacement, undo and recoverable snapshots',async t=>{
  const store = await temporary(t)
  const workspace = 'Writing'
  await store.dispatch('new',{name:workspace})
  const api = (op,body={})=>store.dispatch(op,{workspace,...body})
  const action = (action,argument='')=>api('action',{action,argument})
  for(const path of ['test.md','lest.md','rest.md']) {
    await api('create',{path})
    const {revision} = await api('read',{path})
    await api('save',{path,revision,text:'---\ntags: [home]\n---\nTrain to the city\n'})
  }
  await action('commit','Before changes')
  await action('backup')
  const before = await api('history')
  const copy = before.copies[0].id
  await action('verify',copy)
  assert.ok((await api('backupFiles',{id:copy})).includes('test.md'))
  await assert.rejects(api('backupDownload',{id:copy,path:'../../.git/config'}))
  await assert.rejects(api('backupDownload',{id:'../'+copy,path:'test.md'}))
  const query={text:'Tr*',mode:'glob',include:'{t,l}est.md',tags:'home'}
  const report = await api('search',{query})
  assert.deepEqual(report.hits.map(h=>h.path).sort(),['lest.md','test.md'])
  const {transaction} = await api('replace',{query,snapshot:report.snapshot,replacement:'Bus'})
  const read = async ()=> (await api('read',{path:'test.md'})).text
  assert.match(await read(),/Bus to/)
  await api('undo',{transaction})
  assert.match(await read(),/Train to/)
  await api('undo',{transaction,redo:true})
  assert.match(await read(),/Bus to/)
  await assert.rejects(api('replace',{query,snapshot:report.snapshot,replacement:'Car'}),/changed/)
  await action('commit','After changes')
  await action('restoreCommit',before.commits[0].id)
  assert.match(await read(),/Train to/)
  await api('trash',{path:'test.md'})
  await action('restoreBackup',copy)
  assert.match(await read(),/Train to/)
  assert.ok((await api('history')).copies.some(c=>c.kind==='safety'))
  await action('deleteBackup',copy)
  assert.ok(!(await api('history')).copies.some(c=>c.id===copy))
})

test('do not initialize nested repositories when a single clone is mounted as the data volume',async t=>{
  const root = await mkdtemp(join(tmpdir(),'vesper-root-'))
  t.after(()=>rm(root,{recursive:true,force:true}))
  await mkdir(join(root,'.git'))
  await mkdir(join(root,'Projects'))
  await writeFile(join(root,'Projects','a.md'),'hello')
  await assert.rejects(new Workspaces(root).init(),/parent/)
})
