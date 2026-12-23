import { spawn } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { createInterface } from 'node:readline'

const executable = fileURLToPath(new URL('../build/vesper-core', import.meta.url))

// Keep the credentials used to sign into Vesper out of the Git environment.
function environment() {
  const env = { LANG: 'C.UTF-8' }
  for (const name of ['PATH', 'HOME', 'USER', 'GH_CONFIG_DIR', 'TMPDIR', 'XDG_CONFIG_HOME', 'SSH_AUTH_SOCK']) {
    if (process.env[name]) env[name] = process.env[name]
  }
  return env
}

export class RequestError extends Error {
  constructor(message, status = 400) { super(message); this.status = status }
}

class Worker {
  constructor() {
    this.child = spawn(executable, [], { env: environment(), stdio: ['pipe', 'pipe', 'inherit'] })
    const fail = () => {
      this.dead = true
      this.pending?.reject(new RequestError('The workspace worker stopped. Retry the operation.', 503))
    }
    this.child.on('error', fail).on('exit', fail)
    this.child.stdin.on('error', fail)
    createInterface({ input: this.child.stdout }).on('line', line => {
      try {
        const response = JSON.parse(line)
        if (response.error) this.pending?.reject(new RequestError(response.error))
        else this.pending?.resolve(response.data)
      } catch {
        fail()
      }
    })
  }
  request(payload) {
    return new Promise((resolve, reject) => {
      this.pending = { resolve, reject }
      this.child.stdin.write(JSON.stringify(payload) + '\n')
    }).finally(() => { this.pending = null })
  }
  close() { this.child.stdin.end() }
}

// The replacement worker owns the desktop engine's bounded undo journal.
// Other tasks use short-lived workers so slow Git transports never stall other vaults.
let journal
let pending = Promise.resolve()
export function core(root, op, args = {}) {
  const payload = { ...args, root, op }
  if (op === 'replace' || op === 'undo') {
    const job = pending.then(() => {
      if (!journal || journal.dead) journal = new Worker()
      return journal.request(payload)
    })
    pending = job.catch(() => {})
    return job
  }
  const worker = new Worker()
  const result = worker.request(payload)
  worker.close()
  return result
}
export async function stopCore() {
  await pending
  journal?.close()
  journal = null
}
