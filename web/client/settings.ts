
import {api,type History} from './api'
import {themes,applyTheme} from './colors'
import type {Shell} from './app'
import {ask,box,button,el,icon,input,modal,notify,palette,pressed,run,select,tip,tool,views} from './ui'

const date=(when:string)=>when?new Date(when).toLocaleString():'Never'
const pages=[['General','settings'],['Editor','pencil-line'],['Backups','history'],['Git history','git'],['Appearance','palette']]
const schemeKey='appearance/scheme'
const pushQuestion=(h:History)=>`Stage all workspace changes, commit and push ${h.branch||'the current branch'} to ${h.origin}? This can include private notes and deleted files in Git history.`
export async function sync(s:Shell,operation:'pull'|'push',fromSettings=false){
    let completed=false
    await s.exclusive(async()=>{
        s.syncStatus(operation)
        try{
            const latest=await api.history()
            if(!s.node.isConnected)return
            if(!latest.canPull||!latest.origin){
                if(fromSettings)throw Error('Set a valid remote in Git history first.')
                return s.settings('Git history')
            }
            const pulling=operation==='pull'
            const question=pulling?`Update ${latest.branch} from ${latest.origin}? This requires a clean workspace and a fast-forward. Local changes are never discarded.`:pushQuestion(latest)
            if(!await ask(pulling?'Pull from origin?':'Push to origin?',question,pulling?'Pull':'Push'))return
            const result=await api.action(operation,latest.origin)
            if(pulling){
                s.search.reset()
                await s.refresh(true)
            }else{
                s.workspace.canPull=true
                if(result.lastPush)s.workspace.lastPush=result.lastPush
            }
            notify(result.message||(pulling?'Pull complete':'Push complete'))
            completed=true
        }finally{s.syncStatus()}
    })
    return completed
}

export function settings(s:Shell,page:string){
    const d=modal('Settings','vsettings')
    const title=el('h2','',page),nav=box('vcol sidenav'),body=box('vcol grow scroll settings-body')
    const status=box('grow explain'),buttons=box('vrow dialog-footer')
    d.append(nav,box('vcol grow settings-page',box('vrow',title,box('grow'),tool('x','Close settings',()=>d.close())),body,buttons))
    let history:History|undefined
    let changes:Record<string,unknown>={}
    let selected='',busy=false,offset=0
    const setting=(key:string,fallback:any)=>changes[key]??s.workspace.settings[key]??fallback
    function toggle(label:string,key:string,fallback=true){
        const c=el('input','toggle')
        c.type='checkbox';c.checked=setting(key,fallback)
        tip(c,label)
        c.oninput=()=>{changes[key]=c.checked}
        return c
    }
    function number(key:string,label:string,min:number,max:number,fallback:number){
        const c=input(label,String(setting(key,fallback)))
        c.type='number';c.min=String(min);c.max=String(max)
        c.onchange=()=>{
            const value=Math.max(min,Math.min(max,Math.round(Number(c.value)||fallback)))
            changes[key]=value;c.value=String(value)
        }
        return c
    }
    function combo(key:string,label:string,options:[string,string][],fallback=0){
        const c=select(label,options,String(setting(key,fallback)))
        c.onchange=()=>{changes[key]=Number(c.value)}
        return c
    }
    function row(label:string,hint:string,control:HTMLElement){
        return box('vrow setting',box('grow',el('strong','',label),box('explain',hint)),control)
    }
    function feedback(message:string,failed=false){
        status.classList.toggle('problem',failed)
        status.textContent=message
        status.title=message
    }
    function general(){
        body.append(
            row('Workspace',s.workspace.name,button('Open workspace',()=>{d.close();return s.workspaces()})),
            row('Default view for new tabs','Existing tabs keep their current view.',
                combo('mode','Default view for new tabs',views.map(([v,label])=>[String(v),label]))),
            row('Show file extensions','Include .md and .markdown in the sidebar.',toggle('Show file extensions','showExtensions')),
            row('Reopen tabs','Restore open notes when returning to this workspace.',toggle('Reopen tabs','reopenTabs')),
            row('Autosave delay','Milliseconds after typing. Large notes wait at least 1.8 seconds.',number('autosaveMs','Autosave delay',300,10000,650)),
            box('explain','Preferences are saved in this workspace’s config.json.'))
    }
    function editor(){
        body.append(
            row('Text size','Live Preview, Source and Reading view.',number('editor/fontSize','Text size',12,24,16)),
            row('Markdown only text size','Monospace font size for plain Markdown.',number('editor/monoSize','Markdown only text size',11,24,15)),
            row('Indentation','Spaces per tab.',number('editor/tabWidth','Indentation',2,8,4)),
            row('Line numbers','Show line numbers in Markdown only.',toggle('Line numbers','editor/lineNumbers')),
            row('Text width','Full width keeps a small inset as the pane grows.',combo('editor/textWidth','Text width',[['0','Full width'],['740','740 px'],['960','960 px'],['1200','1200 px']])),
            row('Continue lists','Press Enter to add an item in Live Preview or Source.',toggle('Continue lists','editor/continueLists')))
    }
    function appearance(){
        const grid=box('schemes')
        body.append(box('explain','Choose a color scheme to preview it across this workspace.'),grid)
        for(const [id,theme] of Object.entries(themes)){
            const b=button('',()=>{
                changes[schemeKey]=id
                applyTheme(id)
                for(const other of grid.children)pressed(other as HTMLElement,other===b)
            },'scheme')
            tip(b,theme.label)
            const preview=box('scheme-preview',box('sample-strip',box('sample-tab')),
                box('sample-side',icon('folder'),icon('file-text')),
                box('sample-note',el('strong','','Aa'),box('sample-line'),box('sample-line link')))
            applyTheme(id,preview)
            b.append(preview,box('vrow',el('strong','grow',theme.label),icon('check')))
            pressed(b,setting(schemeKey,'iris')===id)
            grid.append(b)
        }
    }
    function updateHistory(h:History,start=0){
        offset=start
        history=h
        s.workspace.canPull=h.canPull;s.workspace.lastPush=h.lastPush
        s.syncStatus()
    }
    async function task(label:string,fn:()=>Promise<void>){
        if(busy)return
        busy=true
        d.inert=true
        feedback(label)
        try{await fn()}
        catch(e){feedback(e instanceof Error?e.message:String(e),true)}
        finally{busy=false;d.inert=false}
    }
    async function action(name:string,arg='',confirmation='',question='',danger=false){
        if(confirmation&&!await ask(confirmation,question,confirmation,undefined,danger))return
        await task('Working…',async()=>{
            await s.exclusive(async()=>{
                const result=await api.action(name,arg)
                if(['restoreCommit','restoreBackup'].includes(name)){
                    changes={}
                    s.search.reset()
                    await s.refresh(true)
                }else if(name==='setOrigin'){
                    delete changes['git/pushEnabled']
                    s.workspace.settings['git/pushEnabled']=false
                }
                selected=''
                updateHistory(await api.history())
                draw()
                feedback(result.message||'Done')
            })
        })
    }
    function picker(items:{id:string;name:string;hint:string}[],empty:string){
        const list=box('versions scroll')
        if(!items.length)list.append(box('vempty',empty))
        for(const item of items){
            const b=button('',()=>{
                selected=item.id
                for(const row of list.children)pressed(row as HTMLElement,row===b)
                for(const btn of body.querySelectorAll<HTMLButtonElement>('.needs-selection'))btn.disabled=false
            },'flat')
            b.append(el('span','grow cut',item.name),el('small','',item.hint))
            b.title=item.name;pressed(b,item.id===selected)
            list.append(b)
        }
        body.append(list)
    }
    function refreshButton(){
        return tool('rotate-ccw','Refresh history',()=>task('Refreshing…',async()=>{
            selected='';updateHistory(await api.history(offset),offset);draw();feedback('')
        }))
    }
    function changePage(start:number){
        return task('Loading history…',async()=>{
            updateHistory(await api.history(start),start)
            selected=''
            draw()
            feedback('')
        })
    }
    async function browseBackup(){
        const id=selected
        await task('Verifying files…',async()=>{
            const files=await api.backupFiles(id)
            feedback(files.length?'Select a file to download a copy.':'This backup is empty.')
            if(files.length)palette('Download a file from backup',async filter=>
                files.filter(path=>path.toLowerCase().includes(filter.toLowerCase())).slice(0,200)
                    .map(path=>[path,'file-text',()=>api.downloadBackupFile(id,path)]))
        })
    }
    function backups(h:History){
        body.append(
            row('Automatic backups','Save a copy in _backups at regular intervals.',toggle('Automatic backups','backup/enabled')),
            row('Back up every','Hours between scheduled copies.',number('backup/hours','Back up every',1,8760,1)),
            row('Keep automatic backups','Days. Manual and safety copies are kept until you delete them.',number('backup/keepDays','Keep automatic backups',1,3650,2)),
            box('vrow',box('grow explain','Next backup · '+(h.nextBackup?date(h.nextBackup):'Off')),refreshButton(),button('Back up now',()=>action('backup'),'','history')))
        picker(h.copies.map(c=>({id:c.id,name:date(c.created)+' · '+c.kind,hint:`${c.files} files · ${(c.bytes/1048576).toFixed(1)} MB`})),'No backups yet')
        body.append(box('vrow end',
            tool('folder-open','Browse backup files',browseBackup,'needs-selection'),
            tool('square-terminal',s.workspace.containerTerminal?'Open backup folder in terminal':'Copy terminal command for backup folder',
                ()=>s.explorer.terminal(selected?'_backups/'+selected+'/files':'_backups')),
            box('grow'),
            button('Verify',()=>action('verify',selected),'needs-selection'),
            button('Restore',()=>action('restoreBackup',selected,'Restore backup','Replace workspace files with this backup? A safety copy will be made first.',true),'needs-selection'),
            button('Delete',()=>action('deleteBackup',selected,'Delete backup','This will permanently remove the selected backup.',true),'needs-selection')))
    }
    function git(h:History){
        const message=input('Commit message')
        const remote=input('Remote URL',h.origin)
        remote.placeholder='https://github.com/owner/notes.git'
        const saveRemote=button('Save remote',()=>action('setOrigin',remote.value.trim()))
        function schedule(label:string,key:string,hoursKey:string,hint:string){
            const auto=toggle(label+' automatically',key,false)
            const hours=number(hoursKey,label+' every',1,8760,1)
            hours.disabled=!auto.checked
            auto.addEventListener('input',()=>{
                hours.disabled=!auto.checked
                if(auto.checked)changes[hoursKey]=Number(hours.value)
            })
            return row(label+' automatically',hint,
                box('vrow git-hours',el('span','explain','Every'),hours,el('span','explain','h'),auto))
        }
        body.append(
            box('explain','Use Pull and Push to sync devices. File history keeps previous versions locally.'),
            box('vrow',message,button('Commit changes',()=>action('commit',message.value))),
            box('vrow',remote,saveRemote),
            schedule('Commit','git/autoCommit','git/commitHours','Stage and commit changes locally.'+(h.nextCommit?' Next commit · '+date(h.nextCommit):'')),
            schedule('Push','git/pushEnabled','git/pushHours','Stage, commit and send changes to origin, even with automatic commits off.'))
        const push=button('Push now',()=>action('push',h.origin,'Push now',pushQuestion(h)),'','arrow-up-to-line')
        const update=button('Pull',()=>task('Pulling…',async()=>{
            if(await sync(s,'pull',true)){
                selected=''
                updateHistory(await api.history())
                draw()
            }
            feedback('')
        }),'','arrow-down-to-line')
        update.hidden=!h.canPull
        const validateRemote=()=>{
            const changed=remote.value.trim()!==h.origin
            saveRemote.disabled=!changed
            update.disabled=push.disabled=changed||!h.canPull
            feedback(changed?'Save the new remote before pulling or pushing.':'')
        }
        remote.oninput=validateRemote
        validateRemote()
        const newer=button('Newer',()=>changePage(Math.max(0,offset-200)),'flat','arrow-left')
        const older=button('Older',()=>changePage(offset+200),'flat','arrow-right')
        newer.disabled=offset===0
        older.disabled=!h.hasMore
        newer.hidden=older.hidden=!offset&&!h.hasMore
        body.append(box('vrow',box('explain grow','Last push · '+date(h.lastPush)+'\nNext push · '+(h.nextPush?date(h.nextPush):'Off')),update,push),
            box('vrow',el('strong','grow cut','History · '+(h.branch||'main')),newer,older,refreshButton()))
        picker(h.commits.map(c=>({id:c.id,name:c.subject,hint:date(c.created)+' · '+c.id.slice(0,7)})),'No commits yet')
        body.append(box('vrow end',button('Restore commit',()=>action('restoreCommit',selected,'Restore commit','Create a safety copy and restore these tracked files in a new commit?',true),'needs-selection')))
    }
    function draw(){
        title.textContent=page
        for(const b of nav.querySelectorAll('button'))pressed(b,b.title===page)
        body.replaceChildren()
        if(page==='General')general()
        else if(page==='Editor')editor()
        else if(page==='Appearance')appearance()
        else if(history){
            if(history.error)body.append(box('problem',history.error))
            if(page==='Backups')backups(history)
            else git(history)
            for(const b of body.querySelectorAll<HTMLButtonElement>('.needs-selection'))b.disabled=!selected
        }else body.append(box('explain','Loading history…'))
    }
    async function choose(name:string){
        page=name;selected='';feedback('')
        draw();body.scrollTop=0
        if(!history&&(page==='Backups'||page==='Git history')){
            try{updateHistory(await api.history());if(d.open&&name===page)draw()}
            catch(e){feedback(String(e),true)}
        }
    }
    async function save(close:boolean){
        // Browsing history and closing settings after a push must not introduce
        // another local commit in a freshly cloned workspace.
        if(close&&!Object.keys(changes).length){d.close();return}
        if(changes['git/pushEnabled']===true&&!s.workspace.settings['git/pushEnabled']){
            const origin=history?.origin
            if(!origin){feedback('Save a remote before enabling automatic pushes.',true);return}
            if(!await ask('Allow automatic pushes?',`Send this workspace and its Git history to ${origin} on a schedule?`,'Enable'))return
            changes['git/approvedOrigin']=origin
        }
        await task('Saving…',async()=>{
            const ws=await api.settings(changes,s.workspace.revision)
            s.apply(ws)
            s.update()
            changes={}
            if(close)d.close()
            else{
                if(history)updateHistory(await api.history())
                draw()
                feedback('Settings saved')
            }
        })
    }
    nav.append(el('strong','caption','SETTINGS'))
    for(const [label,glyph] of pages){
        const b=button(label,()=>choose(label),'flat',glyph)
        b.title=label
        nav.append(b)
    }
    buttons.append(status,button('Cancel',()=>d.close()),button('Apply',()=>save(false)),button('Done',()=>save(true),'primary'))
    d.oncancel=e=>{if(busy)e.preventDefault()}
    d.addEventListener('close',()=>applyTheme(s.workspace.settings[schemeKey]))
    d.showModal()
    run(()=>choose(page))
}
