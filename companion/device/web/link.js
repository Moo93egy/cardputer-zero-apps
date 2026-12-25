// The ZeroLink protocol of PROTOCOL.md over a WebSocket.
import { p256, sha256, hkdf, gcm } from './crypto.js'

const enc = new TextEncoder(), dec = new TextDecoder()

export const b64 = (b) => btoa(String.fromCharCode(...b)).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '')
export const unb64 = (s) => Uint8Array.from(atob(s.replace(/-/g, '+').replace(/_/g, '/')), (c) => c.charCodeAt(0))
const join = (...parts) => {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0))
  let at = 0
  for (const p of parts) { out.set(p, at); at += p.length }
  return out
}
const nonce = (n) => {
  const b = new Uint8Array(12)
  new DataView(b.buffer).setBigUint64(4, BigInt(n))
  return b
}

export class LinkError extends Error {
  constructor(code, msg) { super(msg); this.code = code }
}

export class Link {
  #ws; #in; #out; #inN = 0; #outN = 0; #id = 0; #waiting = new Map(); #ended = false
  onjob = () => {}
  onclose = () => {}

  /** Connects with a phone's id and key, or with "pair" and the secret of the QR code. */
  static open(url, id, key) {
    const l = new Link()
    return new Promise((done, fail) => {
      const ws = l.#ws = new WebSocket(url)
      ws.binaryType = 'arraybuffer'
      const priv = p256.utils.randomSecretKey()
      const hello = enc.encode(JSON.stringify({ v: 1, k: id, e: b64(p256.getPublicKey(priv, false)), n: b64(crypto.getRandomValues(new Uint8Array(16))) }))
      const timer = setTimeout(() => ws.close(), 10000)
      ws.onopen = () => ws.send(hello)
      ws.onclose = () => {
        clearTimeout(timer)
        fail(new LinkError('connection', 'No connection to your Zero.'))
        l.#end()
      }
      ws.onmessage = ({ data }) => {
        const b = new Uint8Array(data)
        try {
          if (l.#in) return l.#receive(b)
          const h = JSON.parse(dec.decode(b))
          if (h.err) {
            fail(new LinkError(h.err, 'The Zero does not know this phone.'))
            return ws.close()
          }
          const shared = p256.getSharedSecret(priv, unb64(h.e), false).slice(1, 33)
          const keys = hkdf(sha256, join(shared, key), sha256(join(hello, b)), enc.encode('zerolink v1'), 64)
          l.#out = keys.slice(0, 32)
          l.#in = keys.slice(32)
          clearTimeout(timer)
          done(l)
        } catch (e) { // not from the Zero
          fail(e)
          ws.close()
        }
      }
    })
  }

  #end() {
    if (this.#ended) return
    this.#ended = true
    for (const w of this.#waiting.values()) w.fail(new LinkError('connection', 'The connection to your Zero was lost.'))
    this.#waiting.clear()
    this.onclose()
  }

  close() { this.#ws.close(); this.#end() }

  #receive(sealed) {
    const b = gcm(this.#in, nonce(this.#inN)).decrypt(sealed)
    this.#inN++
    if (b[0] !== 0) return
    const m = JSON.parse(dec.decode(b.subarray(1)))
    if (m.ev === 'job') return this.onjob(m.p)
    const w = this.#waiting.get(m.id)
    this.#waiting.delete(m.id)
    if (m.e) w?.fail(new LinkError(m.e.code, m.e.msg))
    else w?.done(m.r)
  }

  #send(type, body) {
    if (this.#ended || this.#ws.readyState !== 1) throw new LinkError('connection', 'No connection to your Zero.')
    this.#ws.send(gcm(this.#out, nonce(this.#outN)).encrypt(join([type], body)))
    this.#outN++
  }

  call(m, p = {}, wait = 120000) {
    return new Promise((done, fail) => {
      const id = ++this.#id
      const timer = setTimeout(() => {
        this.#waiting.delete(id)
        fail(new LinkError('connection', 'Your Zero does not answer.'))
      }, wait)
      const over = (f) => (v) => { clearTimeout(timer); f(v) }
      this.#waiting.set(id, { done: over(done), fail: over(fail) })
      try { this.#send(0, enc.encode(JSON.stringify({ id, m, p }))) } catch (e) { this.#waiting.delete(id); over(fail)(e) }
    })
  }

  /** Sends a file and answers with the upload's id and checksum for upload.end. */
  async upload(kind, file, progress) {
    const { upload } = await this.call('upload.begin', { kind, name: file.name, size: file.size })
    const id = new Uint8Array(4)
    new DataView(id.buffer).setUint32(0, upload)
    const sum = sha256.create()
    const step = 128 << 10
    try {
      for (let at = 0; at < file.size; at += step) {
        const part = new Uint8Array(await file.slice(at, at + step).arrayBuffer())
        sum.update(part)
        while (this.#ws.bufferedAmount > 4 * step && !this.#ended) await new Promise((r) => setTimeout(r, 15))
        this.#send(1, join(id, part))
        progress(Math.min(1, (at + step) / file.size))
      }
    } catch (e) {
      this.call('upload.cancel', { upload }).catch(() => {})
      throw e
    }
    return { upload, sha256: Array.from(sum.digest(), (x) => x.toString(16).padStart(2, '0')).join('') }
  }
}
