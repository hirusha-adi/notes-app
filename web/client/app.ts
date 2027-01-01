
import './shell.css'
import './panels.css'
import {api,setWorkspace,type Workspace,type Hit} from './api'
import {applyTheme} from './colors'
import {stored,remember} from './navigation'
import {Tabs,validMode,type Tab} from './tabs'
import {Explorer,attachSplitter} from './explorer'
import {SearchPanel} from './search'
import {settings,sync} from './settings'
import {localHistory} from './local-history'
import {editTags,follow,structure} from './note-tools'
import {ask,basename,box,button,dir,el,fail,icon,input,join,menu,modal,notify,palette,pressed,run,tip,title,tool,views,type Entry} from './ui'

const narrow=()=>innerWidth<=760

export class Shell {
    workspace!:Workspace
    busy=false
    readonly node=box('vesper')
    private documents=box('veditor grow')
    private strip=box('vtabs')
    private header=box('vrow vheader')
    private status=box('vrow vstatus')
    private starter=box('vstarter')
    private aside=el('aside','vright')
    private outline=box('vcol grow')
    private detailList=box('vdetails scroll grow')
    private links=false
    private showDetails=false
    private counts=box('vrow count')
    private currentPath=''
    private pendingStats?:number
    private modeName=box('vrow')
    private lastWidth=innerWidth
    private pullLabel=el('span','','Pull')
    private pullButton=button('',()=>sync(this,'pull'),'sync flat','arrow-down-to-line')
    private pushLabel=el('span','','Push')
    private pushButton=button('',()=>sync(this,'push'),'sync flat','arrow-up-to-line')
    private refreshId=0
    private events=new AbortController()
    private rightButton=tool('panel-right','Toggle right sidebar  Ctrl+Shift+\\',()=>this.right('toggle'))
    readonly tabs=new Tabs(this.documents,{
        changed:()=>this.changed(),
        navigated:()=>this.update(),
        saved:()=>this.search.schedule(),
        status:()=>this.saveStatus(),
        link:target=>run(()=>follow(this,target)),
        workspace:()=>this.workspace
    })
    readonly explorer=new Explorer(this)
    readonly search=new SearchPanel(this)
    constructor(private host:HTMLElement,private logout:()=>void){}
    async init(){
        applyTheme('iris')
        this.pullButton.append(this.pullLabel)
        this.pushButton.append(this.pushLabel)
        this.strip.setAttribute('role','tablist')
        this.strip.onwheel=e=>{
            if(this.strip.scrollWidth<=this.strip.clientWidth)return
            this.strip.scrollLeft+=Math.abs(e.deltaX)>Math.abs(e.deltaY)?e.deltaX:e.deltaY*(e.deltaMode===1?24:1)
            e.preventDefault()
        }
        const dropdown=tool('chevron-down','Open tabs',()=>menu(dropdown,this.tabs.list.length?
            this.tabs.list.map(t=>[t.path,t===this.tabs.current?'check':'file-text',()=>this.open(t.path)]):
            [['New note','plus',()=>this.newItem()]]))
        const top=box('vrow vstrip',
            tool('panel-left','Toggle left sidebar  Ctrl+\\',()=>this.left()),
            this.strip,tool('plus','New note  Ctrl+N',()=>this.newItem()),box('grow'),this.pullButton,this.pushButton,
            tool('text-search','Search workspace  Ctrl+Shift+F',()=>this.search.show(true,false),'hide-small'),
            tool('file-search','Find a note  Ctrl+O',()=>this.switcher(),'hide-small'),
            tool('square-terminal','Command palette  Ctrl+P',()=>this.commands()),dropdown,this.rightButton)
        const logo=el('img');logo.src='/vesper.svg';logo.alt=''
        this.starter.append(logo,el('h2','','Vesper'),button('New note',()=>this.newItem(),'primary ready','plus'),
            button('Find a note',()=>this.switcher(),'ready','file-search'),button('Open workspace',()=>this.workspaces(),'','folder-open'),
            button('New workspace',()=>this.newWorkspace(),'welcome','folder-plus'),button('Sign out',()=>this.logout(),'welcome','arrow-right'))
        this.documents.append(this.starter)
        this.outline.append(this.detailList)
        this.aside.append(this.outline,this.search.node)
        attachSplitter(this.aside,false,()=>this.persist())
        const center=box('vpage',top,this.header,this.documents,this.status)
        this.node.append(this.explorer.node,center,this.aside)
        this.node.classList.add('choose-workspace')
        this.host.replaceChildren(this.node)
        this.aside.hidden=true
        try{
            const spaces=await api.workspaces()
            const last=stored('last')
            if(spaces.length)await this.switchWorkspace(spaces.includes(last)?last:spaces[0])
            else await this.newWorkspace()
        }catch(error){
            // A broken repository must leave the other workspaces accessible.
            fail(error)
        }
        const {signal}=this.events
        document.addEventListener('keydown',e=>this.key(e),{capture:true,signal})
        document.addEventListener('pointerdown',e=>{
            if(!this.workspace||!narrow()||!center.contains(e.target as Node))return
            if(!this.explorer.node.hidden||!this.aside.hidden){
                this.left(false);this.right('off')
                e.preventDefault()
            }
        },{capture:true,signal})
        window.addEventListener('resize',()=>{
            if(innerWidth<=760&&this.lastWidth>760){this.left(false);this.right('off')}
            this.lastWidth=innerWidth
        },{signal})
        window.addEventListener('beforeunload',e=>{
            if(this.tabs.dirty||this.busy){e.preventDefault();e.returnValue=true}
        },{signal})
    }
    // Only unsaved drafts need to survive a lock. Keep them detached from
    // the document and retain the unload warning until they are saved.
    suspend(){
        ++this.refreshId
        this.node.remove()
        this.search.reset()
        window.clearTimeout(this.pendingStats)
        this.tabs.reset(true)
        if(this.tabs.dirty)return true
        this.events.abort()
        return false
    }
    resume(){
        if(!this.node.isConnected)this.host.replaceChildren(this.node)
        if(!this.workspace||this.busy)return
        remember('last',this.workspace.name)
        this.update()
        if(!document.querySelector('dialog[open]'))run(()=>this.refresh())
    }
    async exclusive(fn:()=>Promise<void>){
        if(this.busy)throw Error('Another workspace operation is still running.')
        ++this.refreshId
        this.busy=true
        this.node.inert=true
        const active=document.activeElement
        try{
            await this.tabs.flush()
            await fn()
        }finally{
            this.busy=false
            this.node.inert=false
            if(active instanceof HTMLElement&&active.isConnected&&document.activeElement===document.body)active.focus({preventScroll:true})
        }
    }
    persist(){
        if(!this.workspace||!this.node.isConnected)return
        const tabs=this.tabs.list.map(({path,mode,editing})=>({path,mode,editing}))
        remember('workspace:'+this.workspace.name,{
            tabs,path:this.tabs.path,pins:[...this.explorer.bookmarks],wordWrap:this.tabs.wordWrap,
            hideLeft:this.explorer.node.hidden&&!narrow(),right:this.showDetails&&!narrow(),
            leftWidth:this.explorer.node.style.getPropertyValue('--left-width'),
            rightWidth:this.aside.style.getPropertyValue('--right-width'),
            findWidth:this.aside.style.getPropertyValue('--find-width')
        })
    }
    private async switchWorkspace(name:string){
        await this.exclusive(async()=>{
            this.persist()
            const ws=await api.open(name)
            if(!this.node.isConnected)return
            setWorkspace(ws.name)
            this.workspace=ws
            this.node.classList.remove('choose-workspace')
            remember('last',ws.name)
            applyTheme(ws.settings['appearance/scheme'])
            this.tabs.reset()
            this.search.reset()
            const state=stored('workspace:'+ws.name)??{}
            this.tabs.setWordWrap(state.wordWrap!==false)
            const files=new Set(ws.notes)
            this.explorer.reset((Array.isArray(state.pins)?state.pins:[]).filter((p:string)=>files.has(p)))
            this.explorer.node.hidden=narrow()||!!state.hideLeft
            this.explorer.node.style.setProperty('--left-width',state.leftWidth||'')
            this.aside.style.setProperty('--right-width',state.rightWidth||'')
            this.aside.style.setProperty('--find-width',state.findWidth||'')
            this.showDetails=!narrow()&&!!state.right
            if(ws.settings.reopenTabs!==false&&Array.isArray(state.tabs)){
                for(const t of state.tabs)if(t&&files.has(t.path))
                    this.tabs.list.push({path:t.path,mode:validMode(t.mode),editing:validMode(t.editing)})
            }
            this.right('restore')
            const path=this.tabs.list.find(t=>t.path===state.path)?.path??this.tabs.list[0]?.path??
                (files.has('Welcome.md')?'Welcome.md':ws.notes[0])
            if(path)try{
                if(await this.tabs.open(path,true,false))return
            }catch(error){fail(error)}
            this.update()
        })
    }
    workspaceMenu(anchor:HTMLElement){
        menu(anchor,[
            ['Open workspace…','folder-open',()=>this.workspaces()],
            ['New workspace…','folder-plus',()=>this.newWorkspace()],
            ['Settings','settings',()=>this.settings()],
            ['Sign out','arrow-right',()=>this.logout()]
        ])
    }
    async workspaces(){
        const list=await api.workspaces()
        palette('Open workspace',async filter=>{
            const entries:Entry[]=list.filter(name=>name.toLowerCase().includes(filter.toLowerCase()))
                .map(name=>[name,name===this.workspace?.name?'check':'folder',()=>this.switchWorkspace(name)])
            return [...entries,['New workspace…','folder-plus',()=>this.newWorkspace()]]
        })
    }
    private async newWorkspace(){
        const name=await ask('New workspace','Choose a name for your workspace.','Create','')
        if(name)await this.switchWorkspace(await api.createWorkspace(name))
    }
    async refresh(reloadAll=false){
        const id=++this.refreshId
        const name=this.workspace.name
        const ws=await api.open(name)
        if(id!==this.refreshId||name!==this.workspace.name)return
        this.apply(ws)
        for(const t of [...this.tabs.list]){
            if(id!==this.refreshId)return
            if(!ws.notes.includes(t.path)){
                if(!t.loaded?.dirty)this.tabs.remove(t.path)
                continue
            }
            if(reloadAll||t===this.tabs.current)await this.tabs.reload(t)
        }
        if(id!==this.refreshId)return
        if(this.tabs.current)this.update()
        else if(reloadAll&&!this.tabs.list.length&&ws.notes.length)
            await this.tabs.open(ws.notes.includes('Welcome.md')?'Welcome.md':ws.notes[0])
        else await this.tabs.resume()
    }
    apply(ws:Workspace){
        const prefs=JSON.stringify(ws.settings)!==JSON.stringify(this.workspace.settings)
        this.workspace=ws
        applyTheme(ws.settings['appearance/scheme'])
        if(prefs)this.tabs.configure()
        this.explorer.refresh()
        this.syncStatus()
    }
    syncStatus(working?:'push'|'pull'){
        const ws=this.workspace
        this.pullButton.disabled=this.pushButton.disabled=!!working
        this.pullLabel.textContent=working==='pull'?'Pulling…':'Pull'
        this.pushLabel.textContent=working==='push'?'Pushing…':'Push'
        const setup='Set a remote in Git history'
        const last=ws.lastPush?' • Last push '+new Date(ws.lastPush).toLocaleString():''
        tip(this.pullButton,'Pull from origin  '+(ws.canPull?'Fast-forward only':setup)+last)
        tip(this.pushButton,'Push to origin  '+(ws.canPull?'Stage, commit and push workspace changes':setup)+last)
    }
    left(visible=!!this.explorer.node.hidden){
        this.explorer.node.hidden=!visible
        if(narrow()&&visible)this.right('off')
        this.persist()
    }
    right(action:'toggle'|'search'|'restore'|'off'){
        if(action==='toggle')this.showDetails=!!this.aside.hidden
        if(action==='off')this.showDetails=false
        this.search.node.hidden=action!=='search'
        this.outline.hidden=!this.search.node.hidden
        this.aside.classList.toggle('finding',action==='search')
        this.aside.hidden=action!=='search'&&!this.showDetails
        pressed(this.rightButton,!this.aside.hidden)
        if(narrow()&&!this.aside.hidden)this.left(false)
        this.details()
        this.persist()
    }
    async open(path:string){
        if(narrow())this.left(false)
        await this.tabs.open(path)
    }
    async jump(hit:Hit){
        if(narrow()){this.left(false);this.right('off')}
        if(!await this.tabs.open(hit.path))return
        if(hit.line||hit.snippet)await this.tabs.reveal(hit)
    }
    async newItem(folder=false,parent=this.explorer.parent){
        const label=folder?'New folder':'New note'
        let name=await ask(label,'Create in '+join(this.workspace.name,parent),'Create','Untitled')
        if(!name)return
        if(!folder&&!/\.(md|markdown)$/i.test(name))name+='.md'
        const path=join(parent,name)
        await this.exclusive(async()=>{await api.create(path,folder);await this.refresh()})
        this.explorer.showTree()
        if(folder)this.explorer.reveal(path)
        else await this.open(path)
    }
    async daily(){
        const now=new Date()
        const day=new Date(now.getTime()-now.getTimezoneOffset()*60000).toISOString().slice(0,10)
        const parent='Daily notes',path=parent+'/'+day+'.md'
        if(!this.workspace.notes.includes(path)){
            await this.exclusive(async()=>{
                if(!this.workspace.folders.includes(parent))await api.create(parent,true)
                await api.create(path,false)
                const note=await api.read(path)
                if(!note.text)await api.save(path,'# '+day+'\n\n',note.revision)
                await this.refresh()
            })
        }
        await this.open(path)
    }
    private async relocate(path:string,to:string){
        await this.exclusive(async()=>{
            if(to){
                const response=await api.rename(path,to)
                if(response?.warning)notify(response.warning,true)
            }else await api.trash(path)
            this.tabs.remove(path,to)
            this.explorer.relocate(path,to)
            await this.refresh()
            this.search.schedule()
        })
    }
    async move(path:string,parent:string){
        const to=join(parent,basename(path))
        await this.relocate(path,to)
        this.explorer.reveal(to)
    }
    async rename(path=this.tabs.path){
        if(!path)return
        let to=await ask('Rename','Use a workspace-relative path to move this item.','Rename',path)
        if(!to||to===path)return
        if(this.workspace.notes.includes(path)&&!/\.(md|markdown)$/i.test(to))to+='.md'
        if(to!==path)await this.relocate(path,to)
    }
    async trash(path=this.tabs.path){
        if(path&&await ask('Move to trash?',path,'Move to trash',undefined,true))await this.relocate(path,'')
    }
    tags(path=this.tabs.path){return editTags(this,path)}
    fileHistory(path=this.tabs.path){return localHistory(this,path)}
    settings(page='General'){return settings(this,page)}
    private showTabs(){
        const before=this.strip.scrollLeft
        const fragment=document.createDocumentFragment()
        for(const tab of this.tabs.list){
            const item=box('vtab',icon('file-text'),el('span','cut',title(tab.path)))
            item.tabIndex=tab===this.tabs.current?0:-1
            item.setAttribute('role','tab')
            item.setAttribute('aria-selected',String(tab===this.tabs.current))
            item.title=tab.path
            item.append(tool('x','Close tab  Ctrl+W',()=>this.tabs.close(tab)))
            item.onclick=e=>{
                if(!(e.target as HTMLElement).closest('button'))run(()=>this.open(tab.path))
            }
            item.onauxclick=e=>{if(e.button===1)run(()=>this.tabs.close(tab))}
            item.ondblclick=()=>run(()=>this.rename(tab.path))
            item.oncontextmenu=e=>{
                e.preventDefault()
                run(async()=>{await this.tabs.open(tab.path);this.actions(e)})
            }
            item.onkeydown=e=>{
                if(e.key==='ArrowLeft'||e.key==='ArrowRight')run(()=>this.next(e.key==='ArrowLeft'?-1:1))
            }
            item.draggable=true
            item.ondragstart=e=>e.dataTransfer?.setData('application/x-vesper-tab',tab.path)
            item.ondragover=e=>{if(e.dataTransfer?.types.includes('application/x-vesper-tab'))e.preventDefault()}
            item.ondrop=e=>{
                const moved=this.tabs.list.find(t=>t.path===e.dataTransfer?.getData('application/x-vesper-tab'))
                if(!moved)return
                e.preventDefault()
                const index=this.tabs.list.indexOf(tab)
                this.tabs.list.splice(this.tabs.list.indexOf(moved),1)
                this.tabs.list.splice(index,0,moved)
                this.showTabs();this.persist()
            }
            fragment.append(item)
        }
        this.strip.replaceChildren(fragment)
        this.strip.scrollLeft=before
        this.strip.querySelector('[aria-selected="true"]')?.scrollIntoView({block:'nearest',inline:'nearest'})
    }
    private next(dir:number){
        const n=this.tabs.list.length
        const i=this.tabs.current?this.tabs.list.indexOf(this.tabs.current):0
        if(n)return this.open(this.tabs.list[(i+dir+n)%n].path)
    }
    private mode(mode:number){
        const t=this.tabs.current
        if(t)this.tabs.setMode(mode===t.mode?(mode===2?t.editing:0):mode)
    }
    update(){
        const {path,current}=this.tabs
        const ws=this.workspace
        this.showTabs();this.syncStatus()
        this.starter.hidden=!!current
        this.header.hidden=this.status.hidden=!current
        if(this.node.isConnected&&!document.body.hasAttribute('data-private'))
            document.title=(path?title(path)+'  —  ':'')+ws.name+'  —  Vesper'
        if(current){
            const back=tool('arrow-left','Back  Alt+Left',()=>this.tabs.step(-1))
            const forward=tool('arrow-right','Forward  Alt+Right',()=>this.tabs.step(1))
            back.disabled=!this.tabs.back;forward.disabled=!this.tabs.forward
            const wrap=tool('text-wrap','Word Wrap',()=>{
                this.tabs.setWordWrap(!this.tabs.wordWrap)
                pressed(wrap,this.tabs.wordWrap)
                this.persist()
                this.tabs.editor?.focus()
            },'word-wrap')
            wrap.append(el('span','','Word Wrap'))
            pressed(wrap,this.tabs.wordWrap)
            const modeButtons=box('vrow modes')
            for(const [mode,label,glyph] of views){
                const b=tool(glyph,label,()=>this.mode(mode))
                pressed(b,mode===current.mode)
                modeButtons.append(b)
            }
            const options=tool('ellipsis','More options',()=>this.actions(options))
            const display=[ws.name,...dir(path).split('/').filter(Boolean),title(path)].join('   /   ')
            const crumb=box('grow cut crumb',display);crumb.title=path
            this.header.replaceChildren(back,forward,crumb,wrap,modeButtons,tool('tag','Edit tags  Ctrl+Alt+T',()=>this.tags()),options)
            const view=views.find(v=>v[0]===current.mode)!
            this.modeName.replaceChildren(icon(view[2]),view[1])
        }
        this.explorer.reveal(path)
        this.saveStatus()
        this.details()
        this.persist()
        if(path!==this.currentPath){this.currentPath=path;this.search.noteChanged()}
    }
    private saveStatus(){
        const s=this.tabs.current?.loaded
        const state=s?.failure?'Save failed':s?.pending?'Saving…':s?.dirty?'Unsaved':'Saved on server'
        const label=button(state,()=>s?.failure?this.conflict(label):this.tabs.saveNow(),'flat '+(s?.failure?'problem':s?.dirty?'changed':'saved'),
            s?.failure?'circle-help':s?.dirty?'rotate-ccw':'check')
        label.title=s?.failure??'Save to this workspace  Ctrl+S\nUse Push to send changes to your Git remote.'
        this.status.replaceChildren(label,box('grow'),this.counts,this.modeName,tool('maximize-2','Full screen  F11',()=>this.fullscreen()))
        this.tabs.list.forEach((tab,i)=>{
            const name=this.strip.children[i]?.querySelector('span')
            if(name)name.textContent=title(tab.path)+(tab.loaded?.dirty?' •':'')
        })
    }
    private conflict(anchor:HTMLElement){
        menu(anchor,[
            ['Retry saving','check',()=>this.tabs.saveNow()],
            ['Save a copy…','copy',async()=>{
                const path=await this.tabs.copyUnsaved()
                if(path){await this.refresh();await this.open(path)}
            }],
            ['Reload from disk…','rotate-ccw',()=>this.tabs.discard()]
        ])
    }
    private changed(){
        clearTimeout(this.pendingStats)
        this.pendingStats=window.setTimeout(()=>this.details(),230)
    }
    details(){
        const text=this.tabs.editor?.text()??''
        const words=text.match(/\S+/g)?.length??0
        this.counts.replaceChildren(el('span','',words.toLocaleString()+' words'),el('span','',text.length.toLocaleString()+' characters'))
        if(this.aside.hidden||this.outline.hidden)return
        const nav=box('vtop vrow')
        for(const [mode,glyph] of [['Outline','list'],['Links','link-2']]){
            const b=button(mode,()=>{this.links=mode==='Links';this.details()},'grow flat',glyph)
            pressed(b,this.links===(mode==='Links'))
            nav.append(b)
        }
        this.outline.replaceChildren(nav,this.detailList)
        const items=structure(text,this.links)
        this.detailList.replaceChildren()
        for(const {target,label,indent,line} of items){
            const b=button('',()=>{
                if(narrow())this.right('off')
                if(target)return follow(this,target)
                this.tabs.editor?.reveal(line)
            },'flat')
            b.title=target||label;b.append(el('span','cut',label))
            b.style.paddingLeft=(8+indent*9)+'px'
            this.detailList.append(b)
        }
        if(!items.length)this.detailList.append(box('vempty',this.links?'No outgoing links':'No headings'))
    }
    private actions(anchor:HTMLElement|MouseEvent){
        if(!this.tabs.current)return
        const choices:Entry[]=views.map(([mode,label,glyph])=>[label,glyph,()=>this.tabs.setMode(mode)])
        const pin=this.explorer.bookmarks.has(this.tabs.path)
        choices.push(['Insert image…','image',()=>this.insertImage()],['Edit tags…','tag',()=>this.tags()],
            ['Find in note','search',()=>this.search.show(false,false)],['Replace in note…','text-search',()=>this.search.show(false,true)],
            [pin?'Remove bookmark':'Bookmark','bookmark',()=>this.explorer.bookmark()],
            ['File history','history',()=>this.fileHistory()],
            ['Rename…','pencil-line',()=>this.rename()],['Copy file path','copy',()=>navigator.clipboard.writeText(this.tabs.path)],
            ['Reload from disk…','rotate-ccw',()=>this.tabs.discard()],['Move to trash…','trash-2',()=>this.trash()])
        menu(anchor,choices)
    }
    private insertImage(){
        if(!this.tabs.current)return
        const pick=input('Insert image')
        pick.type='file';pick.accept='image/*';pick.multiple=true
        pick.onchange=()=>run(()=>this.tabs.editable()?.importImages([...pick.files??[]]))
        pick.click()
    }
    private fullscreen(){
        return document.fullscreenElement?document.exitFullscreen():document.documentElement.requestFullscreen()
    }
    private switcher(){
        palette('Find a note',async filter=>{
            const names=filter?(await api.search({text:filter,quick:true})).hits.map(h=>h.path):this.workspace.notes
            return [...new Set(names)].slice(0,200).map(p=>[p,'file-text',()=>this.open(p)])
        })
    }
    private commands(){
        palette('Type a command',async filter=>this.shortcuts().filter(([name])=>name.toLowerCase().includes(filter.toLowerCase())))
    }
    help(){
        const d=modal('Keyboard shortcuts','shortcuts')
        const list=box('scroll')
        for(const [name,,,key] of this.shortcuts())if(key)list.append(box('vrow',el('span','grow',name),el('kbd','',key)))
        for(const [name,key] of [['Bold','Ctrl+B'],['Italic','Ctrl+I'],['Link','Ctrl+K'],['Strikethrough','Ctrl+Shift+X'],
            ['Toggle task','Ctrl+Enter'],['Indent / outdent','Tab / Shift+Tab'],['Undo / redo','Ctrl+Z / Ctrl+Shift+Z']])
            list.append(box('vrow',el('span','grow',name),el('kbd','',key)))
        d.append(el('h2','','Keyboard shortcuts'),box('explain','Browsers reserve some shortcuts. Use the command palette for any unavailable action.'),list,button('Done',()=>d.close(),'primary'))
        d.showModal()
    }
    private shortcuts():Entry[]{
        return [
            ['New note','square-pen',()=>this.newItem(),'Ctrl+N'],
            ['New folder','folder-plus',()=>this.newItem(true),'Ctrl+Shift+N'],
            ['New workspace','folder-plus',()=>this.newWorkspace()],
            ['Open workspace','folder-open',()=>this.workspaces(),'Ctrl+Shift+O'],
            ['Quick switcher','file-search',()=>this.switcher(),'Ctrl+O'],
            ['Command palette','square-terminal',()=>this.commands(),'Ctrl+P'],
            ['Manage backups','history',()=>this.settings('Backups')],
            ['File history','history',()=>this.fileHistory()],
            ['Git history and push','git',()=>this.settings('Git history')],
            ['Pull from origin','arrow-down-to-line',()=>sync(this,'pull')],
            ['Push to origin','arrow-up-to-line',()=>sync(this,'push')],
            ['Search workspace','text-search',()=>this.search.show(true,false),'Ctrl+Shift+F'],
            ['Replace in workspace','text-search',()=>this.search.show(true,true),'Ctrl+Shift+H'],
            ['Find in note','search',()=>this.search.show(false,false),'Ctrl+F'],
            ['Replace in note','search',()=>this.search.show(false,true),'Ctrl+H'],
            ['Search pattern cheat sheet','circle-help',()=>this.search.help()],
            ['Undo replacement','rotate-ccw',()=>this.search.undo(false)],
            ['Redo replacement','rotate-ccw',()=>this.search.undo(true)],
            ['Find next','chevron-down',()=>this.search.step(1),'F3'],
            ['Find previous','chevron-up',()=>this.search.step(-1),'Shift+F3'],
            ['Edit tags','tag',()=>this.tags(),'Ctrl+Alt+T'],
            ['Quick search files and tags','search',()=>this.explorer.quick(),'Ctrl+Alt+F'],
            ['Show files','files',()=>{this.left(true);this.explorer.showTree()},'Ctrl+Shift+L'],
            ["Today's note",'calendar-days',()=>this.daily(),'Ctrl+Alt+D'],
            ['Save current note','check',()=>this.tabs.saveNow(),'Ctrl+S'],
            ['Live Preview','pencil-line',()=>this.mode(0)],
            ['Toggle reading view','book-open',()=>this.mode(2),'Ctrl+E'],
            ['Toggle source mode','file-text',()=>this.mode(1),'Ctrl+Shift+E'],
            ['Toggle Markdown only','code-xml',()=>this.mode(3),'Ctrl+Shift+M'],
            ['Insert image','image',()=>this.insertImage(),'Ctrl+Shift+I'],
            ['Rename note','pencil-line',()=>this.rename(),'F2'],
            ['Toggle bookmark','bookmark',()=>this.explorer.bookmark(),'Ctrl+D'],
            ['Toggle left sidebar','panel-left',()=>this.left(),'Ctrl+\\'],
            ['Toggle right sidebar','panel-right',()=>this.right('toggle'),'Ctrl+Shift+\\'],
            ['Back','arrow-left',()=>this.tabs.step(-1),'Alt+Left'],
            ['Forward','arrow-right',()=>this.tabs.step(1),'Alt+Right'],
            ['Previous section','arrow-left',()=>this.tabs.adjacent(false),'Ctrl+Alt+Left'],
            ['Next section','arrow-right',()=>this.tabs.adjacent(true),'Ctrl+Alt+Right'],
            ['Close tab','x',()=>this.tabs.close(),'Ctrl+W'],
            ['Next tab','arrow-right',()=>this.next(1),'Ctrl+Tab'],
            ['Previous tab','arrow-left',()=>this.next(-1),'Ctrl+Shift+Tab'],
            ['Refresh files','rotate-ccw',()=>this.refresh(),'F5'],
            ['Toggle full screen','maximize-2',()=>this.fullscreen(),'F11'],
            ['Appearance and color scheme','palette',()=>this.settings('Appearance')],
            ['Settings','settings',()=>this.settings(),'Ctrl+,'],
            ['Keyboard shortcuts','circle-help',()=>this.help(),'F1'],
            ['Sign out','arrow-right',()=>this.logout()]
        ]
    }
    private key(e:KeyboardEvent){
        if(document.body.hasAttribute('data-private')||e.isComposing||document.querySelector('dialog[open]')||!this.node.isConnected||this.busy||!this.workspace)return
        if(e.key==='Escape'){
            if(!this.search.node.hidden){
                // Closing the search panel must leave the highlighted match
                // selected. CodeMirror would collapse the selection on Escape.
                e.preventDefault()
                e.stopPropagation()
                this.search.hide()
            }
            else if(this.explorer.node.contains(document.activeElement))this.explorer.showTree()
            else if(narrow()){this.left(false);this.right('off')}
            return
        }
        if(!e.ctrlKey&&!e.metaKey&&!e.altKey&&!/^F\d+$/.test(e.key))return
        const key=[e.ctrlKey||e.metaKey?'Ctrl':'',e.altKey?'Alt':'',e.shiftKey?'Shift':'',
            e.code==='Backslash'?'\\':e.key.replace(/^Arrow/,'')].filter(Boolean).join('+').toLowerCase()
        if(['ctrl+z','ctrl+y','ctrl+shift+z'].includes(key)&&!(e.target instanceof HTMLInputElement||e.target instanceof HTMLTextAreaElement)){
            const redo=key!=='ctrl+z'
            if(!this.search.canUndo(redo))return
            e.preventDefault();e.stopPropagation()
            const editor=this.tabs.editor
            if(editor&&this.search.useEditorHistory(editor,redo)&&(redo?editor.redo():editor.undo()))return
            run(()=>this.search.undo(redo))
            return
        }
        const found=this.shortcuts().find(entry=>entry[3]?.toLowerCase()===key)
        if(found){
            e.preventDefault();e.stopPropagation()
            run(found[2])
        }
    }
}
