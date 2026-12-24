
type Child=Node|string|false|null|undefined
export type Action = ()=>unknown
export type Entry = [label:string, icon:string, action:Action, key?:string]
export const views:EntryView[]=[[0,'Live Preview','pencil-line'],[1,'Source mode','file-text'],[3,'Markdown only','code-xml'],[2,'Reading view','book-open']]
type EntryView=[number,string,string]
export const dir=(p:string)=>p.slice(0,Math.max(0,p.lastIndexOf('/')))
export const basename=(p:string)=>p.slice(p.lastIndexOf('/')+1)
export const title=(p:string)=>basename(p).replace(/\.(md|markdown)$/i,'')
export const join=(root:string,path:string)=>root?root+'/'+path:path
export function el<K extends keyof HTMLElementTagNameMap>(tag:K,cls='',...children:Child[]){
    const item=document.createElement(tag)
    item.className=cls
    for(const c of children)if(c)item.append(c)
    return item
}
export function box(cls:string,...children:Child[]){return el('div',cls,...children)}
export function icon(name:string){
    const item=el('i','vi')
    item.style.maskImage=`url("/icons/${name}.svg")`
    item.setAttribute('aria-hidden','true')
    return item
}
export function tip(item:HTMLElement,text:string){
    item.title=text
    item.setAttribute('aria-label',text.split('  ')[0])
}
export function input(label:string,value=''){
    const item=el('input','vf')
    item.value=value;item.placeholder=label
    item.setAttribute('aria-label',label)
    return item
}
export function select(label:string,values:[string,string][],value:string){
    const item=el('select','vf')
    for(const [key,text] of values)item.add(new Option(text,key))
    item.value=value
    item.setAttribute('aria-label',label)
    return item
}
export function button(label:string, action:Action,cls='',glyph=''){
    const b=el('button','vb '+cls,glyph&&icon(glyph),label)
    b.type='button'
    b.onclick=()=>run(action)
    return b
}
export function tool(glyph:string,label:string,action:Action,cls=''){
    const b=button('',action,'vt '+cls,glyph)
    tip(b,label)
    return b
}
export function pressed(button:HTMLElement,state:boolean){
    button.setAttribute('aria-pressed',String(state))
}
export function run(action:Action) {
    void Promise.resolve().then(action).catch(fail)
}
export function fail(error:unknown){notify(error instanceof Error ? error.message : String(error),true)}
export function notify(message:string,error=false){
    if(document.body.hasAttribute('data-private'))return
    const host=document.querySelector('dialog[open]:last-of-type')??document.body
    document.querySelectorAll('.vnotice').forEach(n=>n.remove())
    const n=el('div','vnotice'+(error?' error':''),icon(error?'circle-help':'check'),message)
    n.setAttribute('role',error?'alert':'status')
    n.onclick=()=>n.remove()
    host.append(n)
    setTimeout(()=>n.remove(),error?8500:3200)
}
export function modal(name:string,cls=''){
    const dialog=el('dialog','vmodal '+cls)
    dialog.setAttribute('aria-label',name)
    dialog.onclose=()=>dialog.remove()
    dialog.onclick=e=>{
        if(e.target!==dialog)return
        const r=dialog.getBoundingClientRect()
        if(e.clientX<r.left||e.clientX>r.right||e.clientY<r.top||e.clientY>r.bottom)dialog.requestClose()
    }
    document.body.append(dialog)
    return dialog
}
export async function ask(name:string,message:string,ok:string,value?:string,danger=false):Promise<string|null>{
    const d=modal(name)
    const entry=value===undefined?null:input(name,value)
    const confirm=button(ok,()=>d.close('ok'),danger?'danger':'primary')
    const actions=box('vrow end',button('Cancel',()=>d.close()),confirm)
    d.append(el('h2','',name),box('explain',message))
    if(entry){
        d.append(entry)
        entry.onkeydown=e=>{if(e.key==='Enter'&&!e.isComposing)confirm.click()}
    }
    d.append(actions);d.showModal()
    if(entry){entry.focus();entry.select()}else if(!danger)confirm.focus()
    return new Promise(resolve=>d.addEventListener('close',()=>resolve(d.returnValue==='ok'?entry?.value.trim()??'ok':null)))
}
export function menu(anchor:HTMLElement|MouseEvent,items:Entry[]){
    const d=modal('Menu','vmenu')
    const r=anchor instanceof MouseEvent ? {left:anchor.clientX,bottom:anchor.clientY}:anchor.getBoundingClientRect()
    for(const [label,glyph,fn,key] of items){
        const b=button(label,()=>{ d.close(); return fn() },'flat',glyph)
        if(key)b.append(el('small','',key))
        d.append(b)
    }
    d.showModal()
    d.style.left=Math.max(4,Math.min(r.left,innerWidth-d.offsetWidth-5))+'px'
    d.style.top=Math.max(4,Math.min(r.bottom,innerHeight-d.offsetHeight-5))+'px'
    d.onkeydown=e=>{
        if(e.key==='ArrowDown'||e.key==='ArrowUp'){
            e.preventDefault()
            const i=[...d.children].indexOf(document.activeElement!)
            ;(d.children[(i+(e.key==='ArrowDown'?1:-1)+items.length)%items.length] as HTMLElement)?.focus()
        }
    }
}
export function palette(hint:string,options:(filter:string)=>Promise<Entry[]>){
    const d=modal(hint,'vpalette'),q=input(hint),list=box('scroll')
    d.append(q,list); d.showModal();q.focus()
    let selected=0,request=0
    function focus(i:number){
        selected=(i+list.children.length)%list.children.length||0
        ;[...list.children].forEach((node,k)=>node.classList.toggle('current',k===selected))
        list.children[selected]?.scrollIntoView({block:'nearest'})
    }
    async function update(){
        const id=++request
        const results=await options(q.value.trim())
        if(id!==request||!d.open)return
        list.replaceChildren()
        for(const [label,glyph,fn,key] of results.slice(0,200)){
            const b=button(label,()=>{d.close();return fn()},'flat',glyph)
            if(key)b.append(el('small','',key))
            list.append(b)
        }
        if(!list.childElementCount)list.append(box('vempty','No matches'))
        focus(0)
    }
    q.oninput=()=>run(update)
    q.onkeydown=e=>{
        if(e.key==='ArrowUp'||e.key==='ArrowDown'){e.preventDefault();focus(selected+(e.key==='ArrowUp'?-1:1))}
        if(e.key==='Enter') (list.children[selected] as HTMLElement)?.click()
    }
    run(update)
}
