import { Link, LinkError, unb64 } from './link.js'
import { newer } from './version.js'

const $ = (id) => document.getElementById(id)
const ws = `ws://${location.host}/ws`
const device = /iPhone/.test(navigator.userAgent) ? 'iPhone'
  : /iPad/.test(navigator.userAgent) || (/Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints > 1) ? 'iPad'
  : /Android/.test(navigator.userAgent) ? 'Android browser' : 'Browser'

let link = null, tab = 'zero', shelf = 'installed', query = ''
let status = null, details = null, apps = null, store = null
const jobs = new Map()

// ---- small helpers ----

/** Makes an element. Text always goes in as text, because names come from the store and from files. */
function el(tag, props = {}, ...children) {
  const e = document.createElement(tag)
  for (const [k, v] of Object.entries(props)) {
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v)
    else if (k in e) e[k] = v
    else e.setAttribute(k, v)
  }
  e.append(...children.filter((c) => c !== null && c !== undefined && c !== false))
  return e
}

const size = (n) => n >= 10 * 2 ** 30 ? `${Math.round(n / 2 ** 30)} GB` : n >= 2 ** 30 ? `${(n / 2 ** 30).toFixed(1)} GB` : `${Math.round(n / 2 ** 20)} MB`
const time = (s) => s >= 86400 ? `${Math.floor(s / 86400)}d ${Math.floor(s % 86400 / 3600)}h` : s >= 3600 ? `${Math.floor(s / 3600)}h ${Math.floor(s % 3600 / 60)}m` : `${Math.floor(s / 60)} min`

let toastTimer
function toast(text) {
  $('toast').textContent = text
  $('toast').classList.add('show')
  clearTimeout(toastTimer)
  toastTimer = setTimeout(() => $('toast').classList.remove('show'), 5000)
}

/** Asks and answers with the text, true without an input, or null when cancelled. */
function ask({ title, text, yes, bad, password, wrong }) {
  const d = $('dialog')
  const input = password && el('input', { type: 'password', autocomplete: 'off', autocapitalize: 'off', placeholder: 'Password', 'aria-label': 'Password' })
  const form = el('form', { method: 'dialog' },
    el('h2', {}, title), el('p', {}, text), wrong && el('p', { className: 'wrong' }, 'That password was not right. Try again.'), input,
    el('div', { className: 'row' }, el('button', { type: 'button', onclick: () => d.close() }, 'Cancel'),
      el('button', { className: bad ? 'bad' : 'main', value: 'yes' }, yes)))
  d.replaceChildren(form)
  d.returnValue = ''
  d.showModal()
  return new Promise((done) => d.addEventListener('close', () => {
    done(d.returnValue !== 'yes' ? null : password ? input.value : true)
    d.replaceChildren()
  }, { once: true }))
}

/** Runs a step that may need the password of the Zero's user, and asks for it then. */
async function withPassword(step) {
  let sudo = ''
  for (;;) {
    try { return await step(sudo) } catch (e) {
      if (e.code !== 'need_password' && e.code !== 'wrong_password') throw e
      sudo = await ask({
        title: 'Password of your Zero', yes: 'Continue', password: true, wrong: e.code === 'wrong_password',
        text: 'This step needs the password of the user on your Zero. It is sent encrypted and not saved here.',
      })
      if (sudo === null) throw new LinkError('cancelled', '')
    }
  }
}

const run = (step) => async () => { try { await step() } catch (e) { if (e.code !== 'cancelled') toast(e.message) } }

// ---- connection ----

const saved = () => { try { return JSON.parse(localStorage.getItem('zerolink')) } catch { return null } }

function online(on) {
  $('conn').textContent = on ? 'Connected' : 'Connecting'
  $('conn').className = on ? 'on' : 'off'
}

function stop(title, text, again) {
  $('conn').textContent = 'Not connected'
  $('tabs').hidden = true
  $('jobs').replaceChildren()
  $('page').replaceChildren(el('div', { className: 'center' }, el('h2', {}, title), el('p', {}, text),
    again && el('div', { className: 'row' }, el('button', { className: 'main', onclick: () => location.reload() }, 'Try again'))))
}

const scan = 'On your Zero, open ZeroLink, go to the pairing page, press ENTER until it says iPhone or iPad, and scan the code with the camera.'

async function pair(secret) {
  let l
  for (let left = 3; !l; left--) {
    try { l = await Link.open(ws, 'pair', unb64(secret)) } catch (e) {
      if (e.code === 'unknown_key') return stop('This code is too old', 'Each code works once and for 10 minutes. ' + scan)
      if (left === 1) return stop('Your Zero does not answer', 'Is this ' + device + ' on the same Wi-Fi as your Zero?', false)
      await new Promise((r) => setTimeout(r, 700))
    }
  }
  try {
    const old = saved()
    const p = await l.call('pair', { name: device }, 15000)
    localStorage.setItem('zerolink', JSON.stringify({ phone: p.phone, key: p.key, name: p.name }))
    l.close()
    await connect()
    if (old) link?.call('phones.remove', { phone: old.phone }).catch(() => {}) // this phone's pairing from before
    toast('Paired with ' + p.name)
  } catch (e) {
    stop('Pairing did not work', e.message + ' ' + scan)
  }
}

let connecting = false, retry = 0, retryTimer
async function connect() {
  const me = saved()
  if (!me) return stop('Pair this ' + device, scan)
  if (connecting || link) return
  connecting = true
  clearTimeout(retryTimer)
  $('name').textContent = me.name
  $('tabs').hidden = false
  online(false)
  try {
    const l = await Link.open(ws, me.phone, unb64(me.key))
    l.onjob = job
    l.onclose = () => { if (link === l) { link = null; online(false); again() } }
    status = await l.call('status', {}, 10000) // proves that it is the Zero
    link = l
    retry = 0
    online(true)
    jobs.clear()
    for (const j of (await l.call('jobs')).jobs) if (j.state !== 'done' && j.state !== 'failed') jobs.set(j.id, j)
    drawJobs()
    apps = null
    show(tab)
  } catch (e) {
    if (e.code === 'unknown_key') {
      localStorage.removeItem('zerolink')
      connecting = false
      return stop('This ' + device + ' is not paired any more', scan)
    }
    if (!link) again()
  } finally {
    connecting = false
  }
}

function again() {
  if (!status) {
    $('page').replaceChildren(el('div', { className: 'center' }, el('h2', {}, 'Looking for your Zero'),
      el('p', {}, 'Is it on, on the same Wi-Fi, and is ZeroLink running? If it was closed there, open it again.')))
  }
  clearTimeout(retryTimer)
  if (!document.hidden) retryTimer = setTimeout(connect, Math.min(10000, 500 * 2 ** retry++))
}

// Safari cuts connections of pages in the background, sometimes without telling.
document.addEventListener('visibilitychange', () => {
  if (document.hidden) return
  retry = 0
  const l = link
  if (l) l.call('status', {}, 3000).then((s) => { status = s; refresh() }, () => l.close())
  else connect()
})

setInterval(async () => {
  if (document.hidden || !link) return
  const l = link
  try {
    status = await l.call('status', {}, 15000)
    refresh()
  } catch { l.close() }
}, 5000)

// ---- jobs ----

const doing = { queued: 'Waiting', downloading: 'Downloading', installing: 'Installing', removing: 'Removing' }

function job(j) {
  if (j.state === 'done' || j.state === 'failed') {
    jobs.delete(j.id)
    toast(j.state === 'failed' ? `${j.title}: ${j.error}` : `${j.title} was ${j.kind === 'remove' ? 'removed' : 'installed'}`)
    apps = null
    if (tab === 'apps') loadApps()
  } else {
    const known = jobs.has(j.id)
    jobs.set(j.id, j)
    if (!known && tab === 'apps') drawApps()
  }
  drawJobs()
}

function drawJobs() {
  $('jobs').replaceChildren(...[...jobs.values()].map((j) => el('div', { className: 'card' }, el('b', {}, `${doing[j.state]} ${j.title}`),
    el('progress', j.state === 'downloading' ? { max: 100, value: j.percent } : { max: 100, value: j.state === 'queued' ? 0 : 100 }))))
}

// ---- pages ----

// Only the numbers change: a new button under a finger would lose the tap.
function refresh() { if (tab === 'zero' && status) $('numbers')?.replaceChildren(...numbers()) }

function show(name) {
  tab = name
  for (const b of $('tabs').children) b.dataset.tab === name ? b.setAttribute('aria-current', 'page') : b.removeAttribute('aria-current')
  if (status) $('page').replaceChildren(...{ zero, apps: appsPage, files }[name]())
}

for (const b of $('tabs').children) b.onclick = () => { show(b.dataset.tab); scrollTo(0, 0); if (tab === 'apps') loadApps() }

function cell(label, value, used) {
  return el('div', { className: 'card' }, el('span', {}, label), el('b', {}, value), used >= 0 && el('progress', { max: 1, value: used, 'aria-label': label + ' used' }))
}

function numbers() {
  const s = status, d = details
  const part = (free, total) => total > 0 ? 1 - free / total : -1
  return [
    cell('Battery', s.battery < 0 ? '-' : `${s.battery}%${s.charging ? ', charging' : ''}`, s.battery / 100),
    cell('Processor', s.cpu < 0 ? '-' : `${s.cpu}%`, s.cpu / 100),
    cell('Memory', size(s.memFree) + ' free', part(s.memFree, s.memTotal)),
    cell('Storage', size(s.diskFree) + ' free', part(s.diskFree, s.diskTotal)),
    cell('Temperature', s.temp > 0 ? `${Math.round(s.temp)} °C` : '-'),
    cell('Running for', time(s.uptime)),
    cell('Wi-Fi', s.ssid || '-'),
    cell('Address', s.ip || '-'),
    ...(d ? [cell('Packages', String(d.packages)), cell('Apps', String(d.apps)),
      cell('Swap', s.swapTotal ? size(s.swapFree) + ' free' : 'none', part(s.swapFree, s.swapTotal)), cell('Processes', String(d.processes))] : []),
  ]
}

function zero() {
  const d = details
  const power = (action, title, yes) => run(async () => {
    if (!await ask({ title, yes, bad: true, text: 'Anything open on your Zero is closed.' })) return
    await withPassword((sudo) => link.call('power', { action, sudo }))
    toast('Your Zero is ' + (action === 'reboot' ? 'restarting' : 'turning off'))
  })
  return [
    el('div', { className: 'grid', id: 'numbers' }, ...numbers()),
    ...(d ? [el('h2', {}, 'What uses the memory'), el('div', { className: 'card list' }, ...d.top.map((p) => el('div', { className: 'item' }, el('div', {}, p.name), size(p.memory))))]
      : [el('div', { className: 'row' }, el('button', { onclick: run(async () => { details = await link.call('details'); show('zero') }) }, 'More details'))]),
    el('h2', {}, 'Power'),
    el('div', { className: 'row' }, el('button', { onclick: power('reboot', 'Restart your Zero?', 'Restart') }, 'Restart'),
      el('button', { className: 'bad', onclick: power('poweroff', 'Turn your Zero off?', 'Turn off') }, 'Turn off')),
    el('h2', {}, 'This ' + device),
    el('div', { className: 'row' }, el('button', { className: 'bad', onclick: run(async () => {
      if (!await ask({ title: `Unpair this ${device}?`, yes: 'Unpair', bad: true, text: 'To use it again, scan a new code on your Zero.' })) return
      await link.call('phones.remove', { phone: saved().phone })
      localStorage.removeItem('zerolink')
      const l = link
      link = null
      l.close()
      stop('Unpaired', scan)
    }) }, 'Unpair')),
  ]
}

async function loadApps() {
  try {
    if (!apps) apps = (await link.call('apps.list')).apps
    if (tab === 'apps') drawApps()
    if (!store) store = (await link.call('store')).apps
  } catch (e) {
    toast(e.message)
    store ??= apps && []
  }
  if (tab === 'apps') drawApps()
  if (!store?.length) store = null // tried again next time
}

function appsPage() {
  const seg = (id, text) => el('button', { 'aria-pressed': String(shelf === id), onclick: () => { shelf = id; show('apps') } }, text)
  const search = el('input', { type: 'search', placeholder: 'Search', 'aria-label': 'Search apps', value: query, oninput: () => { query = search.value; drawApps() } })
  const out = [el('div', { className: 'segment' }, seg('installed', 'On your Zero'), seg('store', 'Store')), search, el('div', { id: 'list' })]
  queueMicrotask(drawApps)
  return out
}

function drawApps() {
  const box = $('list')
  if (!box) return
  if (!apps || (shelf === 'store' && !store)) return box.replaceChildren(el('p', { className: 'center' }, 'Loading...'))
  const here = new Map(apps.map((a) => [a.pkg, a])), there = new Map((store || []).map((a) => [a.pkg, a]))
  const busy = new Set([...jobs.values()].map((j) => j.pkg))
  const update = (pkg) => here.has(pkg) && there.has(pkg) && newer(there.get(pkg).version, here.get(pkg).version)
  const install = (pkg, text) => el('button', { className: 'main', disabled: busy.has(pkg), onclick: run(() => withPassword((sudo) => link.call('apps.install', { pkg, sudo }))) }, text)
  const remove = (a) => el('button', { className: 'bad', disabled: busy.has(a.pkg), onclick: run(async () => {
    if (await ask({ title: `Remove ${a.title}?`, yes: 'Remove', bad: true, text: 'The app is deleted from your Zero.' })) await withPassword((sudo) => link.call('apps.remove', { pkg: a.pkg, sudo }))
  }) }, 'Remove')
  const q = query.trim().toLowerCase()
  const list = (shelf === 'store' ? store : apps).filter((a) => !q || `${a.title} ${a.pkg} ${a.summary || ''}`.toLowerCase().includes(q))
  if (shelf === 'installed') list.sort((a, b) => update(b.pkg) - update(a.pkg))
  if (!list.length) return box.replaceChildren(el('p', { className: 'center' }, q ? 'Nothing found.' : 'Nothing here.'))
  box.replaceChildren(el('h2', {}, `${list.length} ${list.length === 1 ? 'app' : 'apps'}`), el('div', { className: 'card list' }, ...list.map((a) => {
    const icon = there.get(a.pkg)?.icon
    return el('div', { className: 'item' },
      icon?.startsWith('https://') ? el('img', { src: icon, alt: '', loading: 'lazy' }) : el('i', { 'aria-hidden': 'true' }, a.title.slice(0, 1).toUpperCase()),
      el('div', {}, el('b', {}, a.title), el('span', {}, shelf === 'store' ? a.summary : a.version + (update(a.pkg) ? `, new: ${there.get(a.pkg).version}` : ''))),
      update(a.pkg) ? install(a.pkg, 'Update')
        : shelf === 'store' ? (here.has(a.pkg) ? el('span', {}, 'Installed') : install(a.pkg, 'Install'))
        : a.removable && remove(a))
  })))
}

let sending = null
function files() {
  const input = el('input', { type: 'file', multiple: true, hidden: true, onchange: run(() => send([...input.files])) })
  return [
    el('div', { className: 'card' }, el('b', {}, 'Send files to your Zero'), el('p', {}, 'They are saved in the Downloads folder. A .deb file is installed instead.'),
      el('div', { className: 'row' }, el('button', { className: 'main', disabled: !!sending, onclick: () => input.click() }, 'Choose files')), input),
    sending && el('div', { className: 'card row' }, el('b', { id: 'sending' }, sending.name), el('progress', { id: 'sent', max: 1, value: sending.part })),
  ].filter(Boolean)
}

async function send(list) {
  if (sending || !list.length) return
  let done = 0
  try {
    for (const file of list) {
      sending = { name: file.name, part: 0 }
      if (tab === 'files') show(tab)
      const deb = /\.deb$/i.test(file.name), l = link
      if (!l) throw new LinkError('connection', 'No connection to your Zero.')
      const up = await l.upload(deb ? 'deb' : 'file', file, (p) => { sending.part = p; if ($('sent')) $('sent').value = p })
      try { await withPassword((sudo) => l.call('upload.end', { ...up, sudo })) } catch (e) {
        l.call('upload.cancel', { upload: up.upload }).catch(() => {})
        throw e
      }
      if (!deb) done++
    }
    if (done) toast(done === 1 && list.length === 1 ? `${list[0].name} is in Downloads` : `${done} ${done === 1 ? 'file is' : 'files are'} in Downloads`)
  } finally {
    sending = null
    if (tab === 'files') show(tab)
  }
}

// ---- start ----

const secret = location.hash.slice(1)
if (secret) history.replaceState(null, '', location.pathname) // the code is not kept in the history
if (/^[\w-]{22}$/.test(secret)) pair(secret)
else connect()
// Scanning while this page is open changes only the part behind the #.
addEventListener('hashchange', () => { if (location.hash.length > 1) location.reload() })
