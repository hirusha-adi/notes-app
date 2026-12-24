// Keep the corpus and the browser disposable. This measures indexing, typing
// and saving the active document, not repository creation or Git compression.
import { execFileSync } from 'node:child_process'
import { mkdir, mkdtemp, open, rm, stat, writeFile } from 'node:fs/promises'
import { once } from 'node:events'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { chromium } from '@playwright/test'
import { Workspaces } from '../server/workspaces.mjs'
import { server } from '../server/http.mjs'

const data = await mkdtemp(join(tmpdir(),'vesper-bench-'))
const root = join(data,'Field notes')
const note = join(root,'Welcome.md')
const store = new Workspaces(data)
const http = server(store,{username:'bench',password:'fixture',secure:false})
let browser
try {
  await mkdir(root)
  execFileSync('git',['init','--quiet','--initial-branch=main',root])
  const text = '# Field notes\n\nA few **observations** from today’s walk by the river. Three swifts, a little egret and a heron.\n\n- [ ] Catalogue photographs\n\n'
  const chunk = Buffer.from(text.repeat(Math.floor(1048576/Buffer.byteLength(text))))
  const file = await open(note,'wx')
  try { for(let i=0;i<128;i++) await file.writeFile(chunk) }
  finally { await file.close() }
  for(let i=0;i<10;i++){
    const folder = join(root,'Group '+i)
    await mkdir(folder)
    for(let j=0;j<500;j++)await writeFile(join(folder,j+'.md'),text)
  }
  await store.init()
  http.listen(0,'127.0.0.1')
  await once(http,'listening')
  browser = await chromium.launch()
  const page = await browser.newPage()
  await page.goto('http://127.0.0.1:'+http.address().port)
  await page.fill('#username','bench')
  await page.fill('#password','fixture')
  const started = performance.now()
  await page.click('#submit')
  const content = page.locator('.cm-content:visible')
  await content.waitFor()
  await page.locator('.ve-sections:visible').waitFor()
  await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))))
  const ready = performance.now()
  const size = (await stat(note)).size
  console.log('5,001 paths, active note (MiB)',(size/1048576).toFixed(1))
  console.log('Login to painted first section (ms)',Math.round(ready-started))
  console.log('Node RSS excluding browser and helpers (MiB)',Math.round(process.memoryUsage().rss/1048576))
  console.log('Chromium JS heap (MiB)', await page.evaluate(()=>Math.round(performance.memory.usedJSHeapSize/1048576)))
  await content.focus()
  const samples = []
  for (let i=0;i<100;i++){
    const before = performance.now()
    await page.keyboard.press('a')
    samples.push(performance.now()-before)
  }
  samples.sort((a,b)=>a-b)
  console.log('Playwright key round trip median / p95 (ms)',samples[49].toFixed(2),samples[94].toFixed(2))
  const save = page.waitForResponse(r=>r.url().endsWith('/api/save') && r.ok())
  const beforeSave = performance.now()
  await page.keyboard.press('Control+s')
  await save
  if((await stat(note)).size!==size+100) throw Error('Unexpected number of saved bytes')
  console.log('Ctrl+S including local history and atomic save (ms)',Math.round(performance.now()-beforeSave))
  const history = await store.dispatch('localHistory',{workspace:'Field notes',path:'Welcome.md'})
  if(history.versions.length!==1 || history.versions[0].bytes!==size)
    throw Error('Missing full-note checkpoint')
  if(execFileSync('git',['ls-files'],{cwd:root}).length) throw Error('Unexpected staging during save')
  const navigate = page.waitForResponse(r=>r.url().endsWith('/api/read') && r.ok() && r.request().postDataJSON().direction===1)
  const beforeJump = performance.now()
  await page.keyboard.press('Control+Alt+ArrowRight')
  await navigate
  console.log('Next section response (ms)',Math.round(performance.now()-beforeJump))
} finally {
  await browser?.close()
  if(http.listening) await new Promise(resolve=>http.close(resolve))
  await store.close()
  await rm(data,{recursive:true,force:true})
}
