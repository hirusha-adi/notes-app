
import {api,type Hit,type Query,type Report} from './api'
import type {Shell} from './app'
import type {NoteEditor} from './editor'
import {ask,box,button,el,fail,icon,input,modal,notify,pressed,run,select,tip,tool} from './ui'

interface Transaction {id:string;steps:WeakMap<NoteEditor,number>}
export class SearchPanel {
    node=box('vcol grow vsearch')
    private term=input('Search Markdown')
    private replacement=input('Replace with')
    private include=input('Include files')
    private exclude=input('Exclude files')
    private tags=input('Tags')
    private mode=select('Pattern type',[['glob','Shell'],['literal','Literal'],['regex','Regex']],'glob')
    private others=el('input')
    private exact=false
    private whole=false
    private filters=box('vcol')
    private replacements=box('vcol')
    private results=box('vresults scroll grow')
    private total=box('grow')
    private back:Transaction[]=[]
    private forward:Transaction[]=[]
    private report?:Report
    private lastQuery?:Query
    private choice=-1
    private generation=0
    private timer?:number
    private count=0
    private one=button('Replace',()=>this.replace(false),'grow')
    private all=button('Replace all',()=>this.replace(true),'grow primary')
    private undoButton=tool('rotate-ccw','Undo replacement',()=>this.undo(false))
    private redoButton=tool('rotate-ccw','Redo replacement',()=>this.undo(true),'redo')
    private expand=button('Replace',()=>this.toggleReplace(!!this.replacements.hidden),'flat','chevron-down')
    private filter=button('Filters',()=>this.toggleFilters(),'flat','filters')
    constructor(private shell:Shell){
        this.node.hidden=true
        const header=box('vrow vtop',el('strong','grow','Search'),
            tool('circle-help','Pattern cheat sheet',()=>this.help()),
            tool('rotate-ccw','Refresh results',()=>this.refresh()),
            tool('x','Close search  Esc',()=>this.hide()))
        const sensitive=button('Aa',()=>{this.exact=!this.exact;pressed(sensitive,this.exact);this.schedule()},'vt')
        const word=button('W',()=>{this.whole=!this.whole;pressed(word,this.whole);this.schedule()},'vt')
        tip(sensitive,'Match case');tip(word,'Whole words')
        this.others.type='checkbox'
        this.filters.append(this.include,this.exclude,this.tags)
        this.replacements.append(this.replacement,box('vrow',this.one,this.all))
        this.filters.hidden=this.replacements.hidden=true
        const previous=tool('chevron-up','Previous match  Shift+F3',()=>this.step(-1))
        const next=tool('chevron-down','Next match  F3',()=>this.step(1))
        this.node.append(header,box('vcol findform',this.term,
            box('vrow',this.expand,box('grow'),this.mode,sensitive,word),
            this.replacements,
            box('vrow',el('label','vrow grow',this.others,'Search in other files'),this.filter),
            this.filters,box('vrow toolbar',this.total,this.undoButton,this.redoButton,previous,next)),this.results)
        for(const control of [this.term,this.include,this.exclude,this.tags,this.mode,this.others]){
            control.oninput=()=>this.schedule()
        }
        this.results.onscroll=()=>{
            const r=this.results
            if(r.scrollTop+r.clientHeight>r.scrollHeight-200)this.renderMore()
        }
        this.term.onkeydown=e=>{
            if(e.key==='Enter'&&!e.isComposing){e.preventDefault();run(()=>this.step(e.shiftKey?-1:1))}
        }
        this.replacement.onkeydown=e=>{
            if(e.key==='Enter'&&!e.isComposing)run(()=>this.replace(false))
        }
        this.controls()
    }
    private toggleFilters(){
        this.filters.hidden=!this.filters.hidden
        pressed(this.filter,!this.filters.hidden)
        if(this.filters.hidden){
            this.include.value=this.exclude.value=this.tags.value=''
            this.schedule()
        }else this.include.focus()
    }
    private toggleReplace(visible:boolean){
        this.replacements.hidden=!visible
        pressed(this.expand,visible)
    }
    show(other:boolean,replace:boolean){
        this.shell.right('search')
        this.others.checked=other||!this.shell.tabs.path
        this.toggleReplace(replace)
        const editor=this.shell.tabs.editor
        if(editor){
            const {from,to}=editor.selected()
            if(to>from&&to-from<512){
                const text=editor.text().slice(from,to)
                if(!text.includes('\n'))this.term.value=text
            }
        }
        this.term.focus();this.term.select()
        this.schedule()
    }
    hide(){
        this.generation++
        clearTimeout(this.timer)
        this.shell.right('restore')
        this.shell.tabs.editor?.focus()
    }
    private query():Query{
        return {
            text:this.term.value, mode:this.mode.value as Query['mode'],caseSensitive:this.exact,wholeWord:this.whole,
            include:this.include.value,exclude:this.exclude.value,tags:this.tags.value,
            path:this.others.checked?undefined:this.shell.tabs.path
        }
    }
    noteChanged(){if(!this.others.checked)this.schedule()}
    schedule(){
        if(this.node.hidden)return
        this.generation++
        this.report=undefined;this.choice=-1
        this.controls()
        clearTimeout(this.timer)
        this.timer=window.setTimeout(()=>run(()=>this.refresh()),180)
    }
    private controls(){
        this.one.disabled=!this.report?.hits[0]?.length
        this.all.disabled=this.one.disabled||!!this.report?.truncated||!!this.report?.skipped
        this.undoButton.disabled=!this.back.length
        this.redoButton.disabled=!this.forward.length
    }
    private async refresh(){
        clearTimeout(this.timer)
        const id=++this.generation
        this.choice=-1
        this.total.textContent='Searching…'
        this.results.replaceChildren()
        this.count=0
        const q=this.query()
        this.report=undefined
        this.controls()
        if(!q.text&&!q.include&&!q.exclude&&!q.tags){
            this.total.textContent='Enter text or filters'
            return
        }
        if(!this.others.checked&&!q.path){
            this.total.textContent='Open a note first'
            return
        }
        if(this.shell.tabs.dirty){
            this.total.textContent='Waiting for save…'
            return
        }
        try{
            const data=await api.search(q)
            if(id!==this.generation)return
            this.report=data;this.lastQuery=q
            const n=data.hits.length
            this.total.textContent=`${n}${data.truncated?'+':''} result${n===1?'':'s'}`+(data.skipped?` · ${data.skipped} skipped`:'')
            this.renderMore()
        }catch(e){if(id===this.generation){
            this.total.textContent='Search failed'
            this.results.append(box('vempty',e instanceof Error?e.message:String(e)))
        }}finally{this.controls()}
    }
    private renderMore(){
        const hits=this.report?.hits
        if(!hits)return
        const end=Math.min(this.count+150,hits.length)
        const fragment=document.createDocumentFragment()
        for(let i=this.count;i<end;i++){
            const h=hits[i]
            if(h.line&&hits[i-1]?.path!==h.path){
                const name=box('cut group',h.path)
                name.title=h.path
                fragment.append(name)
            }
            const row=button('',()=>this.go(i),'flat')
            row.dataset.index=String(i)
            row.title=h.path+(h.line?' · '+h.line+'\n'+h.snippet:'')
            if(h.line){
                const {start,span,snippet}=h
                const left=snippet.slice(Math.max(0,start-18),start)
                row.append(el('small','',String(h.line)),el('span','cut',left,
                    el('mark','',snippet.slice(start,start+span)),snippet.slice(start+span)))
            }else row.append(icon('file-text'),el('span','cut',h.path))
            fragment.append(row)
        }
        this.count=end
        this.results.append(fragment)
    }
    async step(direction:number){
        if(this.node.hidden){this.show(false,false);return}
        if(!this.report)await this.refresh()
        const n=this.report?.hits.length??0
        if(n)await this.go(this.choice<0?(direction>0?0:n-1):(this.choice+direction+n)%n)
    }
    private async go(index:number){
        const hit=this.report?.hits[index]
        if(!hit)return
        this.choice=index
        while(index>=this.count)this.renderMore()
        this.results.querySelector('.selected')?.classList.remove('selected')
        const row=this.results.querySelector(`[data-index="${index}"]`)
        row?.classList.add('selected')
        row?.scrollIntoView({block:'nearest'})
        const keep=this.term===document.activeElement
        await this.shell.jump(hit)
        if(keep&&this.node.isConnected&&!this.node.hidden)this.term.focus()
    }
    private async replaced(paths:string[]){
        for(const t of this.shell.tabs.list)if(paths.includes(t.path))await this.shell.tabs.reload(t).catch(fail)
        if(!this.node.hidden)await this.refresh()
        else this.controls()
        this.shell.details()
    }
    // Preserve the boundary between a workspace transaction and unrelated
    // edits in other tabs. Weak keys let evicted editors be collected.
    private remember(id:string){
        const steps=new WeakMap<NoteEditor,number>()
        for(const t of this.shell.tabs.list){
            const editor=t.loaded?.editor
            if(editor)steps.set(editor,editor.undoDepth())
        }
        return {id,steps}
    }
    private async replace(all:boolean){
        if(!this.report||!this.lastQuery||!this.report.hits.length||this.shell.busy)return
        const {hits,snapshot}=this.report
        const q=this.lastQuery
        const count=new Set(hits.map(h=>h.path)).size
        const selection=hits[Math.max(this.choice,0)]
        if(all&&count>1&&!await ask('Replace all matches?',`Change ${hits.length} matches in ${count} files?`,'Replace all'))return
        await this.shell.exclusive(async()=>{
            const out=await api.replace(q,this.replacement.value,all?undefined:selection,snapshot)
            if(!out.paths.length){notify('No matches changed.');return}
            this.forward=[]
            await this.replaced(out.paths)
            this.back.push(this.remember(out.transaction))
            this.back=this.back.slice(-20)
            this.controls()
        })
        if(!all&&this.report?.hits.length){
            const next=this.report.hits.findIndex(h=>h.path===selection.path&&h.offset>selection.offset)
            const at=this.report.hits.findIndex(h=>h.path>selection.path)
            await this.go(next>=0?next:Math.max(0,at))
        }
    }
    canUndo(redo:boolean){
        return !!(redo?this.forward:this.back).length
    }
    useEditorHistory(editor:NoteEditor,redo:boolean){
        const last=(redo?this.forward:this.back).at(-1)?.steps.get(editor)
        return redo?last===undefined||editor.undoDepth()<last:editor.undoDepth()>(last??0)
    }
    async undo(redo:boolean){
        const stack=redo?this.forward:this.back
        const current=stack.at(-1)
        if(!current||this.shell.busy)return
        await this.shell.exclusive(async()=>{
            const paths=await api.undo(current.id,redo)
            stack.pop()
            await this.replaced(paths)
            ;(redo?this.back:this.forward).push(this.remember(current.id))
            this.controls()
            notify((redo?'Redid':'Undid')+' replacement')
        })
    }
    reset(){
        this.back=[];this.forward=[]
        this.report=undefined
        this.generation++
        clearTimeout(this.timer)
        this.total.textContent='Enter text or filters'
        this.term.value=this.replacement.value=this.tags.value=this.include.value=this.exclude.value=''
        this.results.replaceChildren()
        this.controls()
    }
    help(){
        const d=modal('Pattern cheat sheet')
        d.append(el('h2','','Search patterns'),box('explain','Shell searches plain text anywhere. Wildcards match whole words. Literal treats punctuation as text. Regex accepts regular expressions.'))
        for(const [a,b] of [['*est','Words ending in est'],['{t,l}est','test or lest'],['t?st','One word character in the middle'],['[a-z]est','A range of letters'],['Docs/**/*.md','All Markdown files under Docs'],['*.md, *.markdown','Either file pattern'],['#work, #idea','Both tags in frontmatter']])
            d.append(box('vrow',el('code','grow',a),b))
        d.append(button('Done',()=>d.close(),'primary'))
        d.showModal()
    }
}
