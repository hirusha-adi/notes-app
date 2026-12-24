import {api,type LocalVersion} from './api'
import type {Shell} from './app'
import {ask,box,button,el,modal,notify,pressed,tool} from './ui'

const timestamp=(version:LocalVersion)=>new Date(version.created).toLocaleString()

export async function localHistory(shell:Shell,path:string){
    if(!path){notify('Open a note to see its file history.');return}
    const d=modal('File history','file-history')
    const name=box('cut explain',path)
    name.title=path
    const close=tool('x','Close file history',()=>d.close())
    const versions=box('scroll revisions')
    const preview=el('pre','scroll grow')
    preview.tabIndex=0
    preview.setAttribute('aria-label','Version preview')
    const status=box('explain grow','Loading previous versions…')
    status.setAttribute('role','status')
    const restore=button('Restore version',restoreVersion,'primary','rotate-ccw')
    restore.disabled=true
    d.append(box('vrow',box('vcol grow',el('h2','','File history'),name),close),
        box('history-body grow',versions,preview),box('vrow',status,restore))
    d.showModal()
    let request=0,revision='',selected:LocalVersion|undefined
    let restoring=false
    d.oncancel=event=>{if(restoring)event.preventDefault()}

    function error(reason:unknown){
        status.classList.add('problem')
        status.textContent=reason instanceof Error?reason.message:String(reason)
    }
    async function show(version:LocalVersion,item:HTMLButtonElement){
        const attempt=++request
        selected=undefined
        restore.disabled=true
        status.classList.remove('problem')
        status.textContent='Loading preview…'
        preview.textContent=''
        for(const row of versions.children)pressed(row as HTMLElement,row===item)
        try{
            const data=await api.localPreview(path,version.id)
            if(!d.open||attempt!==request)return
            selected=version
            preview.textContent=data.text
            preview.scrollTop=0
            status.textContent=data.truncated?'Partial preview. Restore applies the full note.':
                data.text?'Previous versions stay on this server.':'This version is empty.'
            restore.disabled=false
        }catch(e){if(attempt===request)error(e)}
    }
    async function restoreVersion(){
        const version=selected
        if(!version||restoring)return
        if(!await ask('Restore this version?',
            `Replace ${path} with the version from ${timestamp(version)}? Your current note will be kept in file history.`,
            'Restore',undefined,true)||!d.open)return
        restoring=d.inert=true
        try{
            await shell.exclusive(async()=>{
                await api.localRestore(path,version.id,revision)
                d.close()
                const tab=shell.tabs.list.find(t=>t.path===path)
                if(tab?.loaded)await shell.tabs.reload(tab)
                shell.search.schedule()
                shell.details()
            })
            notify('Restored '+path)
        }catch(e){
            if(!d.open)throw e
            error(e)
        }finally{restoring=d.inert=false}
    }
    try{
        await shell.exclusive(async()=>{
            const history=await api.localHistory(path)
            if(!d.open)return
            revision=history.revision
            if(!history.versions.length){
                versions.append(box('vempty','No previous versions'))
                status.textContent='Previous versions appear here as you edit this note.'
                return
            }
            for(const version of history.versions){
                const item=button('',()=>show(version,item),'flat')
                item.append(el('span','',timestamp(version)),el('small','',version.bytes.toLocaleString()+' bytes'))
                versions.append(item)
            }
            await show(history.versions[0],versions.firstElementChild as HTMLButtonElement)
        })
    }catch(e){error(e)}
}
