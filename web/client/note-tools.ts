
import {api} from './api'
import type {Shell} from './app'
import {ask,basename,box,button,dir,el,input,join,modal,run,tool} from './ui'

export function structure(text:string,links=false){
    const items:{label:string;line:number;indent:number;target:string}[]=[]
    let fence=''
    for(const m of text.matchAll(/^.*$/gm)){
        const line=m[0],number=items.length
        if(number>=2500)break
        const ticks=/^ {0,3}(`{3,}|~{3,})/.exec(line)?.[1]
        if(ticks&&!fence){fence=ticks;continue}
        if(fence){
            if(ticks?.startsWith(fence)&&line.trim()===ticks)fence=''
            continue
        }
        if(links){
            for(const link of line.matchAll(/(?<!!)\[\[([^\]|]+)(?:\|([^\]]+))?\]\]|(?<!!)\[([^\]]+)\]\(([^)]+)\)/g)){
                items.push({line:0,indent:0,label:link[2]||link[3]||link[1],target:link[1]||link[4]})
            }
        }else{
            const heading=/^ {0,3}(#{1,6})\s+(.+)$/.exec(line)
            if(heading)items.push({line:m.index!,indent:heading[1].length-1,label:heading[2],target:''})
        }
    }
    let prev=0,num=1
    for(const entry of items){
        if(links)break
        for(;prev<entry.line;prev++)if(text[prev]==='\n')num++
        entry.line=num
    }
    return items
}

export async function follow(s:Shell,target:string){
    if(/^(https?:\/\/|mailto:)/i.test(target)){
        window.open(target,'_blank','noopener,noreferrer')
        return
    }
    const [encoded,fragment]=target.split('#')
    let name=decodeURIComponent(encoded)
    if(/^[\\/]|[\u0000-\u001f\\]|^[a-z]+:/i.test(name))throw Error('Use a relative Markdown link.')
    if(name){
        if(!/\.(md|markdown)$/i.test(name))name+='.md'
        const parts=join(dir(s.tabs.path),name).split('/')
        const path:string[]=[]
        for(const seg of parts){
            if(seg==='..'){if(!path.pop())throw Error('Links must stay inside this workspace.')}
            else if(seg&&seg!=='.')path.push(seg)
        }
        const notes=s.workspace.notes
        const relative=path.join('/')
        const same=(p:string)=>p.toLowerCase()===name.toLowerCase()
        const match=notes.includes(relative)?relative:notes.find(same)??notes.find(p=>same(basename(p)))
        if(!match){
            if(!await ask('Create linked note?',relative,'Create'))return
            await s.exclusive(()=>api.create(relative,false))
            await s.refresh()
        }
        await s.open(match??relative)
    }
    if(fragment&&s.tabs.editor){
        const label=decodeURIComponent(fragment).toLowerCase()
        const item=structure(s.tabs.editor.text()).find(h=>h.label.toLowerCase()===label||h.label.toLowerCase().replace(/\s+/g,'-')===label)
        if(item)s.tabs.editor.reveal(item.line)
    }
}

// Server validates and updates the frontmatter. Mirror only the changed range
// in CodeMirror, keeping the previous history available to Undo.
export async function editTags(s:Shell,path:string){
    if(!path)return
    if(path!==s.tabs.path)await s.open(path)
    await s.tabs.flush()
    await s.tabs.section(0)
    const session=s.tabs.current?.loaded
    if(!session||path!==s.tabs.path)return
    const original=session.saved
    const existing=await api.tags(path)
    if(path!==s.tabs.path||session.dirty||session.saved!==original)throw Error('This note changed. Reopen Edit tags.')
    const tags=[...existing]
    const d=modal('Edit tags'),entry=input('Add tags, separated by commas')
    const list=box('vcol scroll'),error=box('problem')
    function render(){
        list.replaceChildren()
        if(!tags.length)list.append(box('vempty','No tags yet'))
        tags.forEach((tag,index)=>{
            const find=button('#'+tag,()=>commit(tag),'grow flat','tag')
            const remove=tool('x','Remove '+tag,()=>{tags.splice(index,1);render()})
            list.append(box('vrow',find,remove))
        })
    }
    function stage(){
        const pending=entry.value.split(',').map(t=>t.trim().replace(/^#/,'')).filter(Boolean)
        if(pending.some(t=>!/^[-\p{L}\p{M}\p{N}._+]+(?:\/[-\p{L}\p{M}\p{N}._+]+)*$/u.test(t))){
            error.textContent='Use letters, numbers, dots, dashes, + or _. Separate groups with /.'
            return false
        }
        for(const tag of pending)if(!tags.some(t=>t.toLowerCase()===tag.toLowerCase()))tags.push(tag)
        error.textContent='';entry.value='';render();entry.focus()
        return true
    }
    async function commit(find=''){
        if(!session||!stage()||d.inert)return
        d.inert=true
        try{
            if(tags.join('\n')!==existing.join('\n')){
                const note=await api.updateTags(path,tags,original.revision)
                if(session!==s.tabs.current?.loaded||session.dirty||session.saved!==original)
                    throw Error('Tags were saved. Reload this note to see the changes.')
                const text=note.text.replace(/\r\n/g,'\n')
                const editor=s.tabs.editable()!
                const prior=editor.text()
                let common=0
                while(common<Math.min(text.length,prior.length)&&text[text.length-1-common]===prior[prior.length-1-common])common++
                editor.replace(0,prior.length-common,text.slice(0,text.length-common))
                window.clearTimeout(session.timer)
                session.saved=note
                session.dirty=false
                s.tabs.updateSection()
                s.update()
            }
            d.close()
            if(find)s.explorer.quick('#'+find)
        }finally{d.inert=false}
    }
    entry.onkeydown=e=>{if(e.key==='Enter'&&!e.isComposing)stage()}
    d.append(el('h2','','Edit tags'),box('cut explain',path),
        box('vrow',entry,button('Add',stage)),error,list,
        box('explain','Select a tag to find matching notes. Changes are saved in Markdown frontmatter.'),
        box('vrow end',button('Cancel',()=>d.close()),button('Done',()=>commit(),'primary')))
    render();d.showModal();entry.focus()
}

