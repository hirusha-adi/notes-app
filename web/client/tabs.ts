
import { api, type Hit, type Note, type Workspace } from './api'
import { NoteEditor } from './editor'
import { paged, Sections } from './sections'
import { ask, box, fail, notify, run, views } from './ui'

export interface Tab {
    path:string
    mode:number
    editing:number
    loaded?:Session
}
interface Session {
    pane:HTMLElement
    editor:NoteEditor
    saved:Note
    sections:Sections
    timer?:number
    pending?:Promise<void>
    checkpoint?:boolean
    failure?:string
    dirty:boolean
    used:number
}
export function validMode(mode:unknown):number {
    return views.find(([id])=>id===mode)?.[0]??0
}

interface Hooks {
    changed():void
    navigated():void
    saved():void
    status():void
    link(target:string):void
    workspace():Workspace
}

// Loading a tab never discards a dirty editor. Only six recently visited notes
// keep a live CodeMirror instance, with one independent save queue per note.
export class Tabs {
    list:Tab[]=[]
    current?:Tab
    wordWrap=true
    private history:string[]=[]
    private index=-1
    private navigation=0
    private clock=0
    constructor(private host:HTMLElement, private hooks:Hooks){}
    get editor(){return this.current?.loaded?.editor}
    get path(){return this.current?.path??''}
    get back(){return this.index>0}
    get forward(){return this.index+1<this.history.length}
    get dirty(){return this.list.some(t=>t.loaded?.dirty)}

    private mount(tab:Tab,note:Note){
        const pane=box('veditor grow')
        this.host.append(pane)
        const editor=new NoteEditor(pane,{
            image:file=>api.image(tab.path,file),
            url:ref=>api.imageUrl(tab.path,ref),
            link:this.hooks.link,
            error:fail,
            change:()=>{
                const session=tab.loaded
                if(!session)return
                const before=session.dirty
                session.dirty=true
                window.clearTimeout(session.timer)
                if(!session.failure){
                    const delay=Math.max(paged(session.saved)?1800:300,Number(this.hooks.workspace().settings.autosaveMs)||650)
                    session.timer=window.setTimeout(()=>run(()=>this.save(tab)),delay)
                }
                if(!before)this.hooks.status()
                if(this.current===tab)this.hooks.changed()
            }
        })
        editor.configure(this.hooks.workspace().settings)
        if(!this.wordWrap)editor.setWordWrap(false)
        const sections=new Sections(pane,forward=>this.adjacent(forward),offset=>this.section(offset))
        tab.loaded={pane,editor,saved:note,sections,dirty:false,used:0}
        this.display(tab,tab.loaded,note)
    }
    private release(tab:Tab){
        const s=tab.loaded
        if(!s)return
        window.clearTimeout(s.timer)
        s.editor.destroy()
        s.pane.remove()
        tab.loaded=undefined
    }
    private trim(){
        const loaded=this.list.filter(t=>t.loaded).sort((a,b)=>b.loaded!.used-a.loaded!.used)
        for(const t of loaded.slice(6))if(t!==this.current&&!t.loaded!.dirty&&!t.loaded!.pending)this.release(t)
    }
    async open(path:string,remember=true,focus=true){
        const id=++this.navigation
        await this.editor?.finishImports()
        if(id!==this.navigation)return false
        let tab=this.list.find(t=>t.path===path)
        if(!tab?.loaded){
            const note=await api.read(path)
            if(id!==this.navigation)return false
            if(!tab){
                const mode=validMode(this.hooks.workspace().settings.mode)
                tab={path,mode,editing:mode===2?0:mode}
                this.list.push(tab)
            }
            this.mount(tab,note)
        }
        if(this.current?.loaded)this.current.loaded.pane.hidden=true
        this.current=tab
        tab.loaded!.pane.hidden=false
        tab.loaded!.used=++this.clock
        if(remember&&this.history[this.index]!==path){
            this.history=this.history.slice(0,this.index+1).concat(path).slice(-150)
            this.index=this.history.length-1
        }
        this.trim()
        this.hooks.navigated()
        if(focus)this.editor?.focus()
        return true
    }
    async step(delta:number){
        const path=this.history[this.index+delta]
        if(!path)return
        this.index+=delta
        try{await this.open(path,false)}catch(e){this.index-=delta;throw e}
    }
    setWordWrap(enabled:boolean){
        this.wordWrap=enabled
        for(const tab of this.list)tab.loaded?.editor.setWordWrap(enabled)
    }
    setMode(mode:number){
        const tab=this.current
        if(!tab)return
        if(mode!==2)tab.editing=mode
        tab.mode=mode
        this.editor?.setMode(mode)
        this.lineNumbers(tab)
        this.hooks.navigated()
        this.editor?.focus()
    }
    editable(){
        if(this.current?.mode===2)this.setMode(this.current.editing)
        return this.editor
    }
    configure(){
        for(const t of this.list){
            t.loaded?.editor.configure(this.hooks.workspace().settings)
            this.lineNumbers(t)
        }
    }
    private lineNumbers(tab:Tab){
        const s=tab.loaded
        if(!s||tab.mode!==3||this.hooks.workspace().settings['editor/lineNumbers']===false)return
        const note=s.saved
        if(note.firstLine||!note.start)return
        // A random jump can be gigabytes into the file. Paint the section
        // immediately and let the worker count the prefix in bounded chunks.
        run(async()=>{
            const result=await api.read(tab.path,{revision:note.revision,lines:true})
            if(tab.loaded!==s||s.saved!==note||!result.firstLine)return
            note.firstLine=result.firstLine
            s.editor.setFirstLine(result.firstLine)
        })
    }
    private display(tab:Tab,s:Session,note:Note,direction?:number){
        s.sections.move(s.saved,note,direction)
        if(!note.start)note.firstLine=1
        s.saved=note
        s.editor.load(note.text,tab.mode,note.firstLine??0,{
            hasNextSection:note.end<note.size, startsMidLine:note.startsMidLine
        })
        this.lineNumbers(tab)
    }
    updateSection(){
        const s=this.current?.loaded
        if(!s)return
        s.sections.reset()
        s.sections.show(s.saved)
    }
    private async navigate(offset?:number,forward?:boolean,locate=false){
        const tab=this.current,s=tab?.loaded
        if(!s||!tab)return
        const id=++this.navigation
        await s.editor.finishImports()
        if(id!==this.navigation||tab.loaded!==s)return
        await this.save(tab)
        if(id!==this.navigation||tab.loaded!==s)return
        const before=s.saved
        const within=offset!==undefined&&offset>=before.start&&offset<before.end
        if(forward!==undefined&&(forward?before.end>=before.size:!before.start))return
        if(within&&!locate){s.sections.show(before);return}
        const options=forward!==undefined?s.sections.adjacent(before,forward):
            {offset,locate,revision:within?before.revision:undefined}
        const note=await api.read(tab.path,options)
        await s.editor.finishImports()
        if(id!==this.navigation||tab.loaded!==s||s.saved!==before||s.pending||s.dirty)return
        if(note.revision!==before.revision){
            this.display(tab,s,note,forward===undefined?undefined:forward?1:-1)
            this.hooks.navigated()
        }
        s.editor.focus()
        return note.position
    }
    async adjacent(forward:boolean){
        await this.navigate(undefined,forward)
    }
    async section(offset:number){
        await this.navigate(offset)
    }
    async reveal(hit:Hit){
        const tab=this.current
        const editor=this.editable()
        if(!tab?.loaded||tab.path!==hit.path||!editor)return
        if(hit.line&&!paged(tab.loaded.saved)){
            editor.reveal(hit.line,hit.column,hit.characters)
            return
        }
        const position=await this.navigate(hit.offset,undefined,true)
        if(position!==undefined)editor.revealPosition(position,hit.characters)
    }
    saveNow(){return this.save(this.current,true)}
    async save(tab=this.current,checkpoint=false){
        const s=tab?.loaded
        if(!s||!tab)return
        window.clearTimeout(s.timer)
        if(!s.dirty)return
        // Preserve an explicit save requested during an earlier autosave.
        if(checkpoint)s.checkpoint=true
        if(s.pending)return s.pending
        const write=async()=>{
            s.failure=undefined
            while(s.dirty){
                const text=s.editor.text()
                if(text!==s.saved.text){
                    const before=s.saved
                    const force=s.checkpoint
                    s.checkpoint=undefined
                    s.saved=await api.save(tab.path,text,before.revision,force)
                    s.saved.firstLine=before.firstLine
                    s.sections.saved(before,s.saved)
                    this.lineNumbers(tab)
                }
                s.dirty=s.editor.text()!==text
            }
            this.hooks.saved()
        }
        s.pending=write().catch(error=>{
            s.failure=error instanceof Error?error.message:String(error)
            throw error
        }).finally(()=>{
            s.pending=undefined
            s.checkpoint=undefined
            this.hooks.status()
            this.trim()
        })
        this.hooks.status()
        return s.pending
    }
    async flush(){
        await this.editor?.finishImports()
        for(const t of this.list)await this.save(t)
    }
    async reload(tab=this.current,discard=false){
        const s=tab?.loaded
        if(!s||!tab||s.pending||s.dirty&&!discard)return
        const saved=s.saved
        const before=s.editor.text()
        const note=await api.read(tab.path,{revision:saved.revision,offset:saved.start})
        await s.editor.finishImports()
        if(s!==tab.loaded||s.saved!==saved||s.pending||s.editor.text()!==before)return
        s.failure=undefined
        s.dirty=false
        if(note.text!==before||note.start!==saved.start){
            this.display(tab,s,note)
            if(tab===this.current)this.hooks.navigated()
        }else if(note.revision!==saved.revision){
            s.saved=note
            s.sections.move(saved,note)
            this.lineNumbers(tab)
        }
        this.hooks.status()
    }
    async discard(){
        const t=this.current
        if(!t?.loaded)return
        if(t.loaded.dirty&&!await ask('Reload from disk?', 'Unsaved edits in this tab will be discarded.', 'Reload',undefined,true))return
        await this.reload(t,true)
    }
    async copyUnsaved(){
        const t=this.current
        if(!t?.loaded)return ''
        const prompt=paged(t.loaded.saved)?'Save the visible section as a new note in this workspace.':
            'Choose a new filename relative to this workspace.'
        const name=await ask('Save a copy',prompt,'Save copy',t.path.replace(/\.(md|markdown)$/i,' copy.md'))
        if(!name)return ''
        const path=/\.(md|markdown)$/i.test(name)?name:name+'.md'
        const text=t.loaded.editor.text()
        await api.create(path,false)
        const copy=await api.read(path)
        if(copy.text)throw Error('The new file is no longer empty. Choose another filename.')
        await api.save(path,text,copy.revision)
        notify('Saved '+path)
        return path
    }
    async close(tab=this.current){
        if(!tab)return
        if(tab===this.current)await this.editor?.finishImports()
        await this.save(tab)
        if(tab.loaded?.dirty)return
        const focused=tab===this.current
        this.remove(tab.path)
        if(focused)await this.resume()
        else this.hooks.navigated()
    }
    remove(path:string,to=''){
        ++this.navigation
        const map=(name:string)=> name===path||name.startsWith(path+'/') ? to?to+name.slice(path.length):'' : name
        const prev=this.history.slice(0,this.index+1).map(map).filter(Boolean)
        this.history=this.history.map(map).filter(Boolean)
        this.index=prev.length-1
        this.list=this.list.filter(tab=>{
            const next=map(tab.path)
            if(tab.path===next)return true
            if(!next){
                this.release(tab)
                if(tab===this.current)this.current=undefined
                return false
            }
            tab.path=next
            return true
        })
    }
    async resume(){
        const next=this.current?.path??this.history[this.index]??this.list[0]?.path
        if(next)await this.open(next)
        else this.hooks.navigated()
    }
    reset(keepDrafts=false){
        ++this.navigation
        this.list=this.list.filter(t=>{
            if(keepDrafts&&t.loaded?.dirty){
                window.clearTimeout(t.loaded.timer)
                return true
            }
            this.release(t)
            return false
        })
        if(!this.current?.loaded)this.current=this.list[0]
        if(this.current?.loaded)this.current.loaded.pane.hidden=false
        this.index=-1
        this.history=[]
    }
}
