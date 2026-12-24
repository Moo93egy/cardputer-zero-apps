// The connection to the Zero, and what is known about it. The screens are in screens.js.
import { Link, LinkError, unb64 } from './link.js'
import { newer } from './version.js'
import { loadStore, fromZero } from './store.js'
import { $, el, s, morph, icon, toast, dialog, secret } from './ui.js'

const ws = `ws://${location.host}/ws`
export const device = /iPhone/.test(navigator.userAgent) ? 'iPhone'
  : /iPad/.test(navigator.userAgent) || (/Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints > 1) ? 'iPad'
  : /Android/.test(navigator.userAgent) ? 'Android browser' : 'Browser'

/** Draws each screen, by its name. Filled in screens.js. */
export const screens = {}

/** Everything that the screens show. */
export const S = {
  stop: null, online: false, status: null, details: null, installed: null,
  store: [], limited: false, storeError: false, storeBusy: false,
  tasks: [], busy: new Set(), broken: new Set(),
  tab: 'zero', stack: [], count: 40, // of the apps in the list, which grows on the way down
}

// ---- kept on this device ----

const read = (key, other) => { try { return JSON.parse(localStorage.getItem(key)) ?? other } catch { return other } }
export const keep = (key, value) => { S[key] = value; localStorage.setItem(key, JSON.stringify(value)); draw() }
S.saved = read('saved', [])
S.history = read('history', [])
S.repos = read('repos', [])
S.look = read('look', 'system')
export const me = () => read('zerolink', null)

export function setLook(look) {
  document.documentElement.dataset.look = look
  if (look !== S.look) keep('look', look)
}
setLook(S.look)

// ---- drawing ----

let queued = false, last = 0
const more = new IntersectionObserver((l) => { if (l.some((e) => e.isIntersecting)) { S.count += 40; draw() } }, { rootMargin: '900px' })

/** Draws soon, and not more than about seven times a second. */
export function draw() {
  if (queued) return
  queued = true
  setTimeout(() => requestAnimationFrame(() => { queued = false; last = Date.now(); drawNow() }), Math.max(0, last + 150 - Date.now()))
}

const top = () => S.stack.at(-1)

function drawNow() {
  const t = S.stop ? null : top()
  const key = S.stop ? 'stop' : t ? `${S.stack.length} ${t.name} ${t.arg}` : S.tab
  morph($('page'), [el('div.view', { key }, ...(S.stop ? screens.stop() : screens[t ? t.name : S.tab](t?.arg)))])
  $('tabs').hidden = !!(S.stop || t)
  morph($('tabs'), [['zero', 'smartphone', 'tab_short_device'], ['apps', 'layout_grid', 'tab_apps'], ['me', 'user', 'tab_me']].map(([id, ic, label]) =>
    el('button', { type: 'button', 'aria-current': S.tab === id && 'page', onclick: () => home(id) }, icon(ic), s(label))))
  more.disconnect()
  if ($('more')) more.observe($('more'))
}

const at = {} // how far each tab is scrolled

export function open(name, arg = '') {
  if (top()?.name === name && top().arg === arg) return
  const y = scrollY
  if (!S.stack.length) at[S.tab] = y
  else top().y = y
  S.stack.push({ name, arg, y: 0 })
  history.pushState({ n: S.stack.length }, '')
  opened(name, arg)
  drawNow()
  scrollTo(0, 0)
}

export const back = () => history.back()

export function home(tab) {
  if (!S.stack.length) at[S.tab] = scrollY
  S.tab = tab
  if (tab === 'apps') refreshStore()
  if (S.stack.length) return history.go(-S.stack.length)
  drawNow()
  scrollTo(0, at[tab] || 0)
}

addEventListener('popstate', (e) => {
  const n = e.state?.n || 0
  if (n >= S.stack.length) return
  S.stack.length = n
  $('dialog').close()
  drawNow()
  scrollTo(0, (top() ? top().y : at[S.tab]) || 0)
})
history.scrollRestoration = 'manual'

function opened(name, arg) {
  if (name === 'detail') keep('history', [arg, ...S.history.filter((p) => p !== arg)].slice(0, 60))
  if (name === 'resources') { S.details = null; poll() }
  if (name === 'phones') { S.phones = null; loadPhones() }
}

// ---- asking the Zero ----

let link = null

export const call = (m, p, wait) => link ? link.call(m, p, wait) : Promise.reject(new LinkError('connection', ''))

const codes = {
  wrong_password: 'error_password', need_password: 'error_password', needs_wifi: 'error_internet', wrong_wifi_password: 'error_wifi_password',
  wifi_failed: 'error_wifi', unsupported: 'error_old_zerolink', busy: 'error_busy', connection: 'error_connection',
}
/** What to say about a problem. The Zero's own words are used where they say more. */
export const problem = (e) => e.code === 'needs_wifi' && e.message ? e.message : codes[e.code] ? s(codes[e.code]) : e.name === 'GitHubError' || /^error_/.test(e.message) ? s(e.message) : e.message || s('error_failed')

/** Runs a step that may need the password of the Zero's user, and asks for it then. Several steps ask only once. */
let asking = null
export async function withPassword(step) {
  let sudo = ''
  for (;;) {
    try { return await step(sudo) } catch (e) {
      if (e.code !== 'need_password' && e.code !== 'wrong_password') throw e
      if (asking) { // for another step, and the Zero remembers it for this one
        await asking
        continue
      }
      const wrong = e.code === 'wrong_password'
      const field = secret(s('password'))
      const input = field.firstChild
      asking = dialog(s('password_title'), [el('p', {}, s('password_text')), field, wrong && el('p.wrong', {}, s('error_password'))].filter(Boolean), s('next'), { ready: () => input.value !== '' })
      const ok = await asking
      asking = null
      if (!ok) throw new LinkError('cancelled', '')
      sudo = input.value
    }
  }
}

/** Runs the step of a button. `key` marks it as busy until then, and problems are shown. */
export async function run(key, step) {
  if (S.busy.has(key)) return
  S.busy.add(key)
  draw()
  try { await step() } catch (e) { if (e.code !== 'cancelled') toast(problem(e)) } finally {
    S.busy.delete(key)
    draw()
  }
}

// ---- connection ----

function stop(title, text, again) {
  S.stop = { title, text, again }
  draw()
}

async function pair(code) {
  S.stop = { wait: true }
  draw()
  let l
  for (let left = 3; !l; left--) {
    try { l = await Link.open(ws, 'pair', unb64(code)) } catch (e) {
      if (e.code === 'unknown_key') return stop(s('old_code'), s('old_code_text') + ' ' + s('connect_text'))
      if (left === 1) return stop(s('no_answer'), s('no_answer_text'), true)
      await new Promise((r) => setTimeout(r, 700))
    }
  }
  try {
    const old = me()
    const p = await l.call('pair', { name: device }, 15000)
    localStorage.setItem('zerolink', JSON.stringify({ phone: p.phone, key: p.key, name: p.name }))
    l.close()
    S.stop = null
    await connect()
    if (old) call('phones.remove', { phone: old.phone }).catch(() => {}) // this phone's pairing from before
    toast(s('paired', p.name))
  } catch (e) {
    stop(s('error_failed'), problem(e) + ' ' + s('connect_text'))
  }
}

let connecting = false, retry = 0, retryTimer
export async function connect() {
  const m = me()
  if (!m) return stop(s('connect_title'), s('connect_text'))
  if (connecting || link) return
  connecting = true
  clearTimeout(retryTimer)
  try {
    const l = await Link.open(ws, m.phone, unb64(m.key))
    l.onjob = job
    l.onclose = () => { if (link === l) { link = null; S.online = false; draw(); again() } }
    S.status = await l.call('status', {}, 10000) // proves that it is the Zero
    link = l
    S.online = true
    retry = 0
    const jobs = (await l.call('jobs')).jobs
    S.tasks = S.tasks.filter((t) => over(t) || t.kind === 'send')
    for (const j of jobs) if (!over(j)) S.tasks.push({ ...j, job: j.id })
    draw()
    refreshApps()
    refreshStore()
    poll()
  } catch (e) {
    if (e.code === 'unknown_key') {
      localStorage.removeItem('zerolink')
      connecting = false
      return stop(s('not_paired'), s('connect_text'))
    }
    if (!link) again()
  } finally {
    connecting = false
  }
}

function again() {
  draw()
  clearTimeout(retryTimer)
  if (!document.hidden) retryTimer = setTimeout(connect, Math.min(10000, 500 * 2 ** retry++))
}
export const retryNow = () => { retry = 0; connect() }

export async function unpair() {
  if (!await dialog(s('unpair'), [el('p', {}, s('unpair_text'))], s('forget'), { bad: true })) return
  await call('phones.remove', { phone: me().phone })
  localStorage.removeItem('zerolink')
  const l = link
  link = null
  l.close()
  S.online = false
  stop(s('unpaired'), s('connect_text'))
}

// Safari cuts connections of pages in the background, sometimes without telling.
document.addEventListener('visibilitychange', () => {
  if (document.hidden) return
  const l = link
  if (l) l.call('status', {}, 3000).then((st) => { S.status = st; draw(); poll() }, () => l.close())
  else if (!S.stop) retryNow()
})

/** Asks for the numbers again and again: often while they are looked at, and never in the background. */
let pollTimer
async function poll() {
  clearTimeout(pollTimer)
  const l = link
  if (!l || document.hidden) return
  const full = top()?.name === 'resources'
  try {
    S.status = await l.call('status', {}, 15000)
    if (full) S.details = await l.call('details', {}, 15000)
    draw()
  } catch (e) { if (e.code === 'connection') l.close() }
  clearTimeout(pollTimer)
  if (link === l) pollTimer = setTimeout(poll, full ? 3000 : 5000)
}

export async function refreshApps() {
  try { S.installed = (await call('apps.list')).apps } catch (e) { if (e.code !== 'connection') toast(problem(e)) }
  draw()
}

export async function loadPhones() {
  try { S.phones = (await call('phones')).phones } catch { S.phones = [] }
  draw()
}

let fetched = 0
export async function refreshStore(force) {
  if (S.storeBusy || (!force && Date.now() - fetched < 15 * 60000)) return
  S.storeBusy = true
  S.storeError = false
  draw()
  try {
    S.store = await loadStore()
    S.limited = false
    fetched = Date.now()
  } catch {
    if (!S.store.length || S.limited) {
      try {
        S.store = fromZero((await call('store')).apps)
        S.limited = true
      } catch { S.storeError = true }
    }
  }
  S.storeBusy = false
  draw()
}

// ---- jobs of the Zero, and files that are sent ----

export const over = (t) => t.state === 'done' || t.state === 'failed'
let taskNumber = 0

function job(j) {
  let t = S.tasks.find((x) => x.job === j.id && !over(x))
  if (!t) {
    // An old problem with the same app is of no interest any more.
    S.tasks = S.tasks.filter((x) => !(x.state === 'failed' && x.pkg && x.pkg === j.pkg))
    S.tasks.push(t = {})
  }
  Object.assign(t, j, { job: j.id })
  t.source ??= sources.get(j.id)
  if (over(t)) {
    if (t.state === 'failed') toast(`${t.title}: ${t.error}`)
    else toast(`${t.title}: ${taskText(t)}`)
    sources.delete(j.id)
    refreshApps()
  }
  draw()
}

export function taskText(t) {
  switch (t.state) {
    case 'failed': return t.error
    case 'done': return s({ remove: 'task_removed', send: 'task_sent' }[t.kind] || 'task_installed')
    case 'queued': return s('task_waiting')
    case 'removing': return s('task_removing')
    case 'sending': return s('task_sending', t.percent)
    case 'downloading': return s('task_downloading', t.percent)
    default: return s('task_installing')
  }
}

export const install = (pkg) => run(pkg, () => withPassword((sudo) => call('apps.install', { pkg, sudo })))
export const updates = () => {
  const have = new Map((S.installed || []).map((a) => [a.pkg, a.version]))
  return S.store.filter((a) => have.has(a.pkg) && newer(a.version, have.get(a.pkg)))
}
export const updateAll = () => run('all', async () => {
  // The Zero keeps 32 in its queue.
  for (const a of updates().filter((u) => !S.tasks.some((t) => t.pkg === u.pkg && !over(t))).slice(0, 30)) await withPassword((sudo) => call('apps.install', { pkg: a.pkg, sudo }))
})
export async function remove(pkg, title) {
  if (await dialog(s('remove_title', title), [el('p', {}, s('remove_text'))], s('remove'), { bad: true })) run(pkg, () => withPassword((sudo) => call('apps.remove', { pkg, sudo })))
}

const sources = new Map() // the job for a file of a repository
/** Lets the Zero install a file of a GitHub repository. */
export const fetchFile = (f, token) => run(f.api, async () => {
  const from = token ? { url: f.api, token } : { url: f.web }
  const { job: j } = await withPassword((sudo) => call('apps.fetch', { ...from, name: f.name, pkg: f.pkg, size: f.size, sha256: f.sha256, sudo }))
  const t = S.tasks.find((x) => x.job === j.id)
  if (t) t.source = f.api
  else sources.set(j.id, f.api)
})

let sending = false
export async function send(files) {
  for (const file of files) S.tasks.push({ id: 's' + taskNumber++, kind: 'send', title: file.name, state: 'queued', percent: 0, file })
  draw()
  if (sending) return
  sending = true
  for (let t; (t = S.tasks.find((x) => x.file)); draw()) {
    const { file } = t
    const deb = /\.deb$/i.test(file.name), l = link
    let up
    t.state = 'sending'
    try {
      if (!l) throw new LinkError('connection', '')
      up = await l.upload(deb ? 'deb' : 'file', file, (p) => { t.percent = Math.floor(p * 100); draw() })
      await withPassword((sudo) => l.call('upload.end', { ...up, sudo }))
      t.state = 'done'
      if (deb) S.tasks = S.tasks.filter((x) => x !== t) // goes on as a job of the Zero
      else toast(`${t.title}: ${taskText(t)}`)
    } catch (e) {
      if (up) l.call('upload.cancel', { upload: up.upload }).catch(() => {})
      t.state = 'failed'
      t.error = e.code === 'cancelled' ? s('cancel') : e.name === 'NotReadableError' || e.name === 'NotFoundError' ? s('error_file') : problem(e)
      if (e.code !== 'cancelled') toast(`${t.title}: ${t.error}`)
    }
    delete t.file
  }
  sending = false
}
$('files').onchange = () => {
  S.files = [...$('files').files]
  $('files').value = ''
  if (S.files.length) open('send')
}

// ---- start ----

export function start() {
  const code = location.hash.slice(1)
  history.replaceState({ n: 0 }, '', location.pathname) // the code is not kept in the history
  if (/^[\w-]{22}$/.test(code)) pair(code)
  else connect()
  draw()
  // Scanning while this page is open changes only the part behind the #.
  addEventListener('hashchange', () => { if (location.hash.length > 1) location.reload() })
}
