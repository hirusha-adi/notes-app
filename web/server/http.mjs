import { createServer } from 'node:http'
import { readFile } from 'node:fs/promises'
import { extname } from 'node:path'
import { pipeline } from 'node:stream/promises'
import { gzipSync } from 'node:zlib'
import { RequestError } from './core.mjs'
import { expect } from './files.mjs'
import { Sessions } from './auth.mjs'
import { Terminals } from './terminal.mjs'

const types = {
  '.html':'text/html; charset=utf-8', '.css':'text/css', '.js':'text/javascript',
  '.ttf':'font/ttf', '.woff2':'font/woff2', '.svg':'image/svg+xml', '.png':'image/png'
}
const headers = {
  'Content-Security-Policy': "default-src 'none'; script-src 'self'; connect-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; font-src 'self'; worker-src 'self' blob:; base-uri 'none'; frame-ancestors 'none'; form-action 'self'",
  'X-Content-Type-Options': 'nosniff',
  'Referrer-Policy': 'no-referrer',
  'Cross-Origin-Resource-Policy': 'same-origin',
  'X-Frame-Options': 'DENY',
  'Cache-Control': 'no-store'
}

function send(res, status, data) {
  res.writeHead(status, { 'Content-Type':'application/json; charset=utf-8' })
  res.end(JSON.stringify(data))
}
async function read(req, size, image) {
  const type = req.headers['content-type']?.split(';')[0]
  expect(type === (image ? 'application/octet-stream' : 'application/json'), 'Unsupported content type.',415)
  const chunks = []
  let length = 0
  for await (const chunk of req) {
    length += chunk.length
    expect(length <= size, 'Request too large.',413)
    chunks.push(chunk)
  }
  const bytes = Buffer.concat(chunks)
  if (image) return bytes
  let data
  try { data = JSON.parse(bytes.toString('utf8')) }
  catch { throw new RequestError('Invalid JSON.') }
  expect(data && typeof data === 'object' && !Array.isArray(data), 'Expected a JSON object.')
  return data
}

const cache = new Map()
async function asset(req, res, pathname) {
  let path = pathname === '/' ? '/index.html' : pathname
  expect(req.method === 'GET' && /^\/(?:(?:index|terminal)\.html|vesper\.svg|(?:assets|icons|fonts)\/[a-zA-Z0-9_.-]+)$/.test(path)
    && Object.hasOwn(types, extname(path)), 'Not found.',404)
  let entry = cache.get(path)
  if (!entry) {
    const raw = await readFile(new URL('../dist' + path, import.meta.url))
    entry = { raw, gzip: raw.length > 1024 ? gzipSync(raw) : null }
    cache.set(path,entry)
  }
  const compress = entry.gzip && /\bgzip\b/.test(req.headers['accept-encoding'])
  if (compress) res.setHeader('Content-Encoding','gzip')
  res.setHeader('Vary','Accept-Encoding')
  if (path.startsWith('/assets/')) res.setHeader('Cache-Control','public,max-age=31536000,immutable')
  else if (!path.endsWith('.html')) res.setHeader('Cache-Control','public,max-age=300')
  res.writeHead(200,{ 'Content-Type':types[extname(path)] })
  res.end(compress ? entry.gzip : entry.raw)
}

export function server(workspaces, options) {
  const sessions = new Sessions(options)
  const terminals = new Terminals()
  const http = createServer({ requestTimeout: 90000, headersTimeout: 15000 }, async (req,res) => {
    try {
      for (const [key,value] of Object.entries(headers)) res.setHeader(key,value)
      const url = new URL(req.url,'http://localhost')
      if (url.pathname === '/healthz') return send(res,200,{ok:true})
      if (!url.pathname.startsWith('/api/')) return await asset(req,res,url.pathname)
      await sessions.sameOrigin(req)
      if (req.method === 'GET' && url.pathname === '/api/auth-options')
        return send(res,200,{ discord: !!sessions.codes })
      const image = url.pathname === '/api/image'
      if (req.method === 'GET' && url.pathname === '/api/backup') {
        sessions.require(req,res,'backupDownload')
        const file = await workspaces.dispatch('backupDownload',Object.fromEntries(url.searchParams))
        const name = encodeURIComponent(file.name).replaceAll("'", '%27')
        res.writeHead(200,{
          'Content-Type':'application/octet-stream', 'Content-Length':file.size,
          'Content-Disposition':"attachment; filename*=UTF-8''" + name
        })
        return await pipeline(file.stream,res)
      }
      const download = image && req.method === 'GET'
      const op = download ? 'getImage' : url.pathname.slice(5)
      expect(download || (req.method === 'POST' && op !== 'getImage' && op !== 'backupDownload'), 'Unsupported operation.',405)
      if (op === 'login')
        return send(res,sessions.codes ? 202 : 200,await sessions.login(req,res,await read(req,8192)))
      if (op === 'verify')
        return send(res,200,sessions.verify(req,res,await read(req,1024)))
      const session = sessions.require(req,res,op)
      if (op === 'session' || op === 'activity' || op === 'logout') return send(res,200,session)
      if (op.startsWith('terminal/')) {
        expect(options.containerTerminal && workspaces.containerTerminal, 'Terminal unavailable.',404)
        const body = await read(req,64 * 1024)
        sessions.require(req,res,op)
        if (op === 'terminal/open') {
          const signal = await sessions.confirmPassword(req,res,body.password)
          delete body.password
          return await terminals.open(res,workspaces.data,session.token,signal,body)
        }
        terminals.update(session.token,op,body)
        return send(res,200,null)
      }
      const body = image ? Object.fromEntries(url.searchParams) :
        await read(req,op === 'save' ? 50 * 1024 * 1024 : 1024 * 1024)
      const upload = image && !download ? await read(req,32 * 1024 * 1024,true) : undefined
      // A long upload may have outlived the session or a concurrent sign-out.
      if (!download) sessions.require(req,res,op)
      const result = await workspaces.dispatch(op,body,upload)
      if (download) {
        res.writeHead(200,{ 'Content-Type':result.type, 'Content-Length':result.bytes.length })
        return res.end(result.bytes)
      }
      send(res,200,result)
    } catch (e) {
      if (res.headersSent || res.destroyed) return
      if (e instanceof RequestError) return send(res,e.status,{error:e.message})
      if (e.code === 'ENOENT') return send(res,404,{error:'File or folder not found.'})
      if (e.code === 'EEXIST') return send(res,409,{error:'That name already exists.'})
      console.error('Workspace request failed:', e.code || e.name)
      send(res,500,{ error:'The server could not complete the operation. Check permissions and available space.' })
    }
  })
  http.closeTerminals = () => terminals.close()
  return http
}
