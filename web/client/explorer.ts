
import {api, type Hit} from './api'
import type {Shell} from './app'
import {basename,box,button,dir,el,icon,input,menu,modal,notify,pressed,run,tip,tool,type Entry} from './ui'

type Row={path:string; folder:boolean;depth:number}
const rowHeight=31
const collate=new Intl.Collator(undefined,{numeric:true,sensitivity:'base'})
const delimiter=/[/\\]/
export function attachSplitter(side:HTMLElement,left:boolean,save:()=>void){
    const grip=box('vsplit')
    grip.onpointerdown=e=>{
        const rect=side.getBoundingClientRect()
        const key=left?'--left-width':side.classList.contains('finding')?'--find-width':'--right-width'
        grip.setPointerCapture(e.pointerId)
        grip.onpointermove=ev=>{
            const max=Math.min(innerWidth-315,left?540:660)
            const width=Math.max(key==='--find-width'?305:194,Math.min(max,rect.width+(ev.clientX-e.clientX)*(left?1:-1)))
            side.style.setProperty(key,width+'px')
        }
        grip.onlostpointercapture=()=>{grip.onpointermove=null;save()}
    }
    side.append(grip)
}

export class Explorer {
    node=el('aside','vsidebar')
    private tree=box('vfiles scroll grow')
    private caption=box('vrow caption')
    private profile=button('',()=>this.shell.workspaceMenu(this.profile),'workspace flat')
    private pins=button('Bookmarks',()=>this.togglePins(),'flat','bookmark')
    private query=input('Notes, globs or #tags')
    private results:Hit[]=[]
    private branches=new Map<string,Row[]>()
    private flat:Row[]=[]
    private selected=''
    private descending=false
    private timer?:number
    private generation=0
    private pinned=false
    private expanded=new Set<string>()
    bookmarks=new Set<string>()
    constructor(private shell:Shell){
        const s=shell
        const create=button('New note',()=>s.newItem(),'new grow primary','plus')
        create.append(el('small','','Ctrl+N'))
        this.query.type='search'
        this.query.oninput=()=>this.updateQuery()
        this.query.onkeydown=e=>{
            if(e.key==='Escape')this.showTree()
            if(e.key==='Enter'&&this.results.length)run(()=>s.jump(this.results[0]))
        }
        const nav=box('nav vcol',this.profile,
            box('creation vrow',create,tool('folder-plus','New folder  Ctrl+Shift+N',()=>s.newItem(true))),
            box('quick',icon('search'),this.query,tool('filters','Search and replace',()=>s.search.show(true,false))),
            this.pins)
        const foot=box('foot vcol',
            button('Backups',()=>s.settings('Backups'),'flat','history'),
            button('Git history',()=>s.settings('Git history'),'flat','git'),
            box('vrow',button('Settings',()=>s.settings(),'flat grow','settings'),
            tool('palette','Appearance',()=>s.settings('Appearance')),tool('circle-help','Keyboard shortcuts  F1',()=>s.help())))
        const files=box('files vcol grow',this.caption,this.tree)
        this.node.append(nav,files,foot)
        this.enableMoves(files)
        this.tree.onclick=()=>this.select('')
        this.tree.oncontextmenu=e=>this.context(e)
        this.tree.onscroll=()=>{if(this.treeMode&&this.flat.length>400)this.paint()}
        attachSplitter(this.node,true,()=>s.persist())
        new ResizeObserver(()=>{if(this.treeMode&&this.flat.length>400)this.paint()}).observe(this.tree)
    }
    private get treeMode(){return !this.pinned&&!this.query.value.trim()}
    private enableMoves(files:HTMLElement){
        const type='application/x-vesper-entry'
        let source='',target:HTMLElement|undefined,expandTimer:number|undefined
        const highlight=(row?:HTMLElement)=>{
            if(target===row)return
            clearTimeout(expandTimer)
            target?.classList.remove('drop-target')
            target=row
            row?.classList.add('drop-target')
            const path=row?.dataset.path
            if(path&&row.classList.contains('folder')&&!this.expanded.has(path)){
                expandTimer=window.setTimeout(()=>{
                    if(!row.isConnected)return
                    this.expanded.add(path)
                    this.build(row)
                },650)
            }
        }
        const finish=()=>{
            source=''
            highlight()
            this.caption.classList.remove('root-drop')
        }
        files.ondragstart=e=>{
            const row=e.target as HTMLElement
            if(!row.dataset.path||!e.dataTransfer||!this.treeMode)return
            source=row.dataset.path
            e.dataTransfer.effectAllowed='move'
            e.dataTransfer.setData(type,source)
            this.caption.classList.toggle('root-drop',!!dir(source))
            // The original row may leave the virtualized tree while scrolling.
            row.ondragend=finish
        }
        files.ondragleave=e=>{
            if(!files.contains(e.relatedTarget as Node|null))highlight()
        }
        files.ondragover=files.ondrop=e=>{
            const data=e.dataTransfer
            if(!source||!data?.types.includes(type)||!this.treeMode)return
            const row=(e.target as Element).closest('.branch')?.querySelector<HTMLElement>('[data-path]')
            const path=row?.dataset.path??''
            const parent=row?.classList.contains('folder')?path:dir(path)
            const valid=parent!==dir(source)&&parent!==source&&!parent.startsWith(source+'/')
            e.preventDefault()
            if(e.type==='drop'){
                const from=source
                finish()
                if(valid&&data.getData(type)===from)run(()=>this.shell.move(from,parent))
            }else{
                data.dropEffect=valid?'move':'none'
                highlight(valid?(row??this.caption):undefined)
            }
        }
    }
    get parent(){
        return this.shell.workspace.folders.includes(this.selected)?this.selected:dir(this.shell.tabs.path)
    }
    reset(pins:string[]){
        this.bookmarks=new Set(pins)
        this.expanded.clear()
        this.query.value=''
        this.results=[]
        this.generation++
        this.selected=''
        this.pinned=false
        this.descending=false
        this.refresh()
    }
    relocate(path:string,to:string){
        for(const paths of [this.bookmarks,this.expanded]){
            for(const entry of [...paths])if(entry===path||entry.startsWith(path+'/')){
                paths.delete(entry)
                if(to)paths.add(to+entry.slice(path.length))
            }
        }
    }
    refresh(){
        const {notes,folders,name}=this.shell.workspace
        const logo=el('img')
        logo.src='/vesper.svg';logo.alt=''
        this.profile.replaceChildren(logo,el('span','cut grow',name),icon('chevrons-up-down'))
        tip(this.profile,name+'  Workspace options')
        if(this.bookmarks.size){
            const present=new Set(notes)
            for(const path of this.bookmarks)if(!present.has(path))this.bookmarks.delete(path)
        }
        this.branches.clear()
        for(const folder of [true,false]){
            for(const path of folder?folders:notes){
                const parent=dir(path)
                const children=this.branches.get(parent)??[]
                children.push({path,folder,depth:path.split(delimiter).length-1})
                this.branches.set(parent,children)
            }
        }
        for(const children of this.branches.values())children.sort((a,b)=>Number(b.folder)-Number(a.folder)||collate.compare(basename(a.path),basename(b.path)))
        if(this.pinned)this.showPins()
        else this.updateQuery()
    }
    private select(path:string){
        this.selected=path
        if(this.treeMode){
            for(const row of this.tree.querySelectorAll<HTMLButtonElement>('button[data-path]')){
                row.setAttribute('aria-current',String(row.dataset.path===path))
            }
        }
    }
    reveal(path:string){
        this.selected=path
        if(!this.treeMode)return
        let changed=false
        for(let parent=dir(path);parent;parent=dir(parent)){
            if(!this.expanded.has(parent)){this.expanded.add(parent);changed=true}
        }
        if(changed)this.build()
        else this.select(path)
        const top=this.flat.findIndex(r=>r.path===path)*rowHeight
        if(top<0)return
        if(top<this.tree.scrollTop)this.tree.scrollTop=top
        else if(top+rowHeight>this.tree.scrollTop+this.tree.clientHeight)
            this.tree.scrollTop=top+rowHeight-this.tree.clientHeight
        if(this.flat.length>400)this.paint()
    }
    showTree(){
        this.query.value=''
        this.pinned=false
        this.updateQuery()
        this.reveal(this.shell.tabs.path)
    }
    quick(value=''){
        this.shell.left(true)
        this.query.value=value
        this.updateQuery()
        this.query.focus();this.query.select()
    }
    private updateQuery(){
        this.pinned=false;pressed(this.pins,false)
        const text=this.query.value.trim()
        const id=++this.generation
        clearTimeout(this.timer)
        this.results=[]
        if(!text){this.build();return}
        this.caption.replaceChildren(el('span','','Searching…'))
        this.tree.replaceChildren()
        this.timer=window.setTimeout(()=>run(async()=>{
            try{
                const {hits}=await api.search({text,quick:true})
                if(id!==this.generation)return
                this.results=hits
                this.caption.replaceChildren(el('span','grow',`${hits.length} result${hits.length===1?'':'s'}`),
                    tool('x','Show files',()=>this.showTree()))
                this.tree.replaceChildren(...hits.slice(0,200).map(h=>this.result(h.path,h)))
            }catch(e){if(id===this.generation)this.caption.replaceChildren(el('span','cut',String(e)))}
        }),190)
    }
    private togglePins(){
        if(this.pinned){this.showTree();return}
        this.generation++;clearTimeout(this.timer)
        this.pinned=true;this.query.value='';this.results=[];this.showPins()
    }
    private showPins(){
        pressed(this.pins,true)
        this.caption.replaceChildren(el('b','grow','BOOKMARKS'),tool('x','Show files',()=>this.showTree()))
        this.tree.replaceChildren(...Array.from(this.bookmarks,p=>this.result(p)))
        if(!this.bookmarks.size)this.tree.append(box('vempty','No bookmarks yet'))
    }
    bookmark(path=this.shell.tabs.path){
        if(!path)return
        if(this.bookmarks.has(path))this.bookmarks.delete(path)
        else this.bookmarks.add(path)
        if(this.pinned)this.showPins()
        this.shell.persist()
    }
    private label(path:string){
        return this.shell.workspace.settings.showExtensions===false?path.replace(/\.(md|markdown)$/i,''):path
    }
    private result(path:string,hit?:Hit){
        const icon=hit?'file-text':'bookmark'
        const b=button('',()=>hit?this.shell.jump(hit):this.shell.open(path),'flat',icon)
        const label=this.label(hit?.snippet?basename(path):path)+(hit?.snippet?' — '+hit.snippet:'')
        b.append(el('span','cut',label))
        b.title=path
        b.oncontextmenu=e=>this.context(e,path)
        return b
    }
    private build(expanding?:HTMLElement){
        const reverse=tool('arrow-down-a-z','Reverse name order',()=>{this.descending=!this.descending;this.build()})
        pressed(reverse,this.descending)
        this.caption.replaceChildren(el('b','','FILES'),el('span','grow',String(this.shell.workspace.notes.length)),
            reverse,tool('chevrons-down-up','Collapse all folders',()=>{this.expanded.clear();this.build()}))
        this.flat=[]
        const walk=(parent:string)=>{
            const children=this.branches.get(parent)??[]
            for(const row of this.descending?[...children].reverse():children){
                this.flat.push(row)
                if(row.folder&&this.expanded.has(row.path))walk(row.path)
            }
        }
        walk('')
        this.paint(expanding)
    }
    private paint(expanding?:HTMLElement){
        // Keep a small buffer of rows on either side of the viewport for large vaults.
        const clipped=this.flat.length>400
        const first=clipped?Math.max(0,Math.floor(this.tree.scrollTop/rowHeight)-8):0
        const last=clipped?first+Math.ceil(this.tree.clientHeight/rowHeight)+16:this.flat.length
        // A browser can send the drop to the last hovered node even after it
        // expands. Keep that branch attached until the pointer moves away.
        const branch=expanding?.closest<HTMLElement>('.branch')
        const container=branch?.parentElement??box('')
        let before=branch??null
        if(branch){
            for(const child of [...container.children])if(child!==branch)child.remove()
            const arrow=branch.querySelector<HTMLElement>('.vt')!
            arrow.style.transform=''
            tip(arrow,'Collapse folder')
        }
        if(clipped){
            container.style.height=this.flat.length*rowHeight+'px'
            container.style.paddingTop=first*rowHeight+'px'
        }
        for(const {path,folder,depth} of this.flat.slice(first,last)){
            if(expanding?.dataset.path===path){before=null;continue}
            const activate=()=>{
                if(folder){
                    this.selected=path
                    if(this.expanded.has(path))this.expanded.delete(path)
                    else this.expanded.add(path)
                    this.build()
                }else return this.shell.open(path)
            }
            const glyph=folder?'folder':'file-text'
            const row=button('',activate,'flat grow'+(folder?' folder':''),glyph)
            row.append(el('span','cut',folder?basename(path):this.label(basename(path))))
            row.dataset.path=path;row.title=path
            row.draggable=true
            row.setAttribute('aria-current',String(this.selected===path))
            const arrow=folder?tool('chevron-down',this.expanded.has(path)?'Collapse folder':'Expand folder',activate):box('vt')
            if(folder&&!this.expanded.has(path))arrow.style.transform='rotate(-90deg)'
            const line=box('vrow branch',arrow,row)
            line.style.setProperty('--depth',String(depth))
            line.onclick=e=>e.stopPropagation()
            line.oncontextmenu=e=>this.context(e,path,folder)
            container.insertBefore(line,before)
        }
        if(!branch)this.tree.replaceChildren(container)
        if(!this.flat.length)this.tree.append(box('vempty','Create a note to get started.'))
    }
    async terminal(parent:string){
        const {name,hostDirectory,containerTerminal}=this.shell.workspace
        if(containerTerminal){
            // The new tab consumes this fragment once. It gets neither an
            // opener nor a copy of this tab's private navigation storage.
            const target=new URLSearchParams({workspace:name,folder:parent})
            window.open('/terminal.html#'+target,'_blank','noopener,noreferrer')
            return
        }
        // Outside Docker, keep the existing copy-for-SSH action.
        const root=hostDirectory||'/srv/hirusha-notes-data/'+name
        const path=parent?root+'/'+parent:root
        if(/[\x00-\x1f\x7f]/.test(path))throw Error('This folder name cannot be copied safely.')
        const command="cd -- '"+path.replaceAll("'","'\\''")+"'"
        try{
            await navigator.clipboard.writeText(command)
            notify('Copied. Paste in your SSH terminal to open this folder.')
        }catch{
            const d=modal('Terminal command'),field=input('Terminal command',command)
            field.readOnly=true
            d.append(el('h2','','Terminal command'),box('explain','Copy this command into a terminal on your server.'),
                field,button('Done',()=>d.close(),'primary'))
            d.showModal()
            field.select()
        }
    }
    private localTerminal(folder:string){
        const workspace=this.shell.workspace.name
        const target='vesper-notes://terminal?'+new URLSearchParams({workspace,folder})
        const d=modal('Open in local terminal')
        d.append(el('h2','','Open in local terminal'),
            box('explain','Vesper desktop can open this folder in your local copy of the workspace. Open that copy in the desktop app first.'),
            el('strong','explain',folder?workspace+'/'+folder:workspace),
            box('explain','To work on the server instead, copy the command and paste it into your SSH terminal.'),
            box('vrow end',button('Cancel',()=>d.close()),
                button('Copy command',()=>{d.close();return this.terminal(folder)}),
                button('Open terminal',()=>{window.location.assign(target);d.close()},'primary')))
        d.showModal()
    }
    private context(e:MouseEvent,path='',folder=false){
        e.preventDefault();e.stopPropagation()
        this.select(path)
        const parent=folder?path:dir(path)
        const s=this.shell
        const choices:Entry[]=[
            ['New note','square-pen',()=>s.newItem(false,parent)],
            ['New folder','folder-plus',()=>s.newItem(true,parent)]]
        if(s.workspace.containerTerminal)
            choices.push(['Open in terminal','square-terminal',()=>this.terminal(parent)])
        else choices.push(
            ['Open in local terminal','square-terminal',()=>this.localTerminal(parent)],
            ['Copy terminal command','copy',()=>this.terminal(parent)])
        if(path&&!folder)choices.push(
            ['Edit tags…','tag',()=>s.tags(path)],
            ['File history','history',()=>s.fileHistory(path)],
            [this.bookmarks.has(path)?'Remove bookmark':'Bookmark','bookmark',()=>this.bookmark(path)])
        if(path)choices.push(
            ['Rename…','pencil-line',()=>s.rename(path)],
            ['Move to trash','trash-2',()=>s.trash(path)])
        choices.push(['Refresh','rotate-ccw',()=>s.refresh()])
        menu(e,choices)
    }
}
