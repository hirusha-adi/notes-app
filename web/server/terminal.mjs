import { spawn } from 'node:child_process'
import { randomBytes } from 'node:crypto'
import { fileURLToPath } from 'node:url'
import { RequestError } from './core.mjs'
import { expect, string, validName } from './files.mjs'

const helper = fileURLToPath(new URL('../build/vesper-terminal',import.meta.url))
const environment = {
  TERM:'xterm-256color', LANG:'C.UTF-8', PATH:'/usr/bin:/bin', HOME:'/nonexistent',
  GIT_CONFIG_NOSYSTEM:'1', HISTFILE:'/dev/null', PS1:'vesper $ ',
  // No job-control groups. All children end with their parent terminal.
  PROMPT_COMMAND:'set +m; unset PROMPT_COMMAND'
}

function size({cols,rows}) {
  expect(Number.isInteger(cols) && cols >= 2 && cols <= 300 &&
    Number.isInteger(rows) && rows >= 2 && rows <= 100,'Invalid terminal size.')
  const frame = Buffer.alloc(4)
  frame.writeUInt16BE(cols,0)
  frame.writeUInt16BE(rows,2)
  return frame
}

function validate({workspace,folder,cols,rows}) {
  validName(workspace)
  string(folder)
  if (folder && !/^_backups(?:\/\d{8}-\d{6}-\d{3}-[0-9a-f]{32}\/files)?$/.test(folder))
    for (const part of folder.split('/')) validName(part)
  size({cols,rows})
  return [workspace,folder,String(cols),String(rows)]
}

export class Terminals {
  active = new Map()
  stopping = false

  close() {
    this.stopping = true
    for (const item of this.active.values()) item.close()
  }

  async open(res, root, owner, signal, target) {
    const args = validate(target)
    expect(!signal.aborted && !this.stopping && !res.destroyed, 'Session ended.',401)
    expect(this.active.size < 3,'Close another terminal first.',429)
    const id = randomBytes(32).toString('base64url')
    // The supervisor resolves the directory under root with openat2 and
    // launches one fixed interactive shell. No command line comes from HTTP.
    const child = spawn(helper, args, {cwd:root, env:environment, stdio:['pipe','pipe','ignore','pipe']})
    const control = child.stdio[3]
    const ready = Promise.withResolvers()
    let failure = 'The terminal failed to start. Try opening it again from your workspace.'
    const timeout = setTimeout(() => close(),5000)
    const close = () => {
      if (!this.active.delete(id)) return
      clearTimeout(timeout)
      signal.removeEventListener('abort',close)
      ready.reject(new RequestError(failure,503))
      child.stdout.unpipe(res)
      child.stdout.destroy()
      child.stdin.destroy()
      control.destroy()
      if (child.exitCode === null && !child.signalCode) child.kill()
      if (res.headersSent && !res.writableEnded) res.end()
    }
    this.active.set(id,{owner, input:child.stdin, control, close})
    signal.addEventListener('abort',close,{once:true})
    res.once('close',close)
    for (const stream of [child,child.stdin,child.stdout,control]) stream.on('error',close)
    child.once('close',close)
    control.once('data', data => {
      // Only a fixed startup code from the supervisor can select a diagnostic.
      const code = data.toString()
      if (code === 'R') return ready.resolve()
      if (code === 'F') failure = 'The workspace or folder is missing or inaccessible. Check the folder in Vesper and try again.'
      if (code === 'S') failure = 'Could not isolate the shell. Check that the Docker host and container allow Landlock ABI 2 or newer and seccomp.'
      close()
    })
    await ready.promise
    clearTimeout(timeout)
    expect(this.active.has(id) && !signal.aborted,'Session ended.',401)
    res.writeHead(200, {
      'Content-Type':'application/octet-stream', 'X-Terminal-Id':id,
      'Cache-Control':'no-store, no-transform', 'X-Accel-Buffering':'no'
    })
    res.flushHeaders()
    child.stdout.pipe(res)
  }

  update(owner, op, body) {
    const entry = this.active.get(body.id)
    expect(entry && entry.owner === owner,'Terminal closed.',410)
    if (op === 'terminal/close') return entry.close()
    expect(op === 'terminal/input','Unknown terminal operation.',404)
    const resize = body.data === undefined
    const bytes = resize ? size(body) : Buffer.from(string(body.data,8192))
    expect(bytes.length > 0 && bytes.length <= 8192,'Invalid terminal input.',413)
    const destination = resize ? entry.control : entry.input
    expect(destination.writable && destination.writableLength < 65536,'Terminal is busy.',429)
    destination.write(bytes)
  }
}
