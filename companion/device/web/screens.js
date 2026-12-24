// The page's start, and the screens of the Android app for a browser.
import { newer } from './version.js'
import { picks } from './store.js'
import * as github from './github.js'
import { $, el, s, icon, pill, tile, panel, section, strip, empty, wait, bar, fact, line, meter, usage, secret, dialog, toast, picture, size, unit, duration, day, lang } from './ui.js'
import { S, screens, call, draw, open, back, home, keep, setLook, run, withPassword, problem, retryNow, unpair, install, updates, updateAll, remove, fetchFile, send, over, taskText, refreshStore, loadPhones, start } from './app.js'

const outside = (href, ...c) => el('a', { href, target: '_blank', rel: 'noopener noreferrer', class: 'pill grey big wide' }, ...c)
const title = (text, badge, end) => el('header.title', {}, el('h1', { dir: 'auto' }, text), badge && el('span.badge', {}, badge), el('span.grow'), end)
const page = (text, end) => el('header.page', {}, el('button.back', { type: 'button', onclick: back, 'aria-label': s('back') }, icon('chevron_left', 'flip')), el('h1', { dir: 'auto' }, text), end)
const group = (name, ...c) => panel(el('h2', {}, s(name)), ...c)
const lines = (...c) => el('div.panel.lines', {}, ...c)
const offline = () => !S.online && S.status && strip(s('error_connection'), s('retry'), retryNow)
const pickFiles = () => $('files').click()
const part = (free, total) => total > 0 ? 1 - free / total : -1

// ---- My Zero ----

screens.stop = () => S.stop.wait ? [el('div.hero.center', {}, picture(false), wait())] : [
  el('div.hero.center', {}, picture(false), el('h2', {}, S.stop.title), el('p', {}, S.stop.text), S.stop.again && pill(s('retry'), 'solid big', () => location.reload())),
]

screens.zero = () => {
  const st = S.status, ups = updates().length
  if (!st) return [title(s('tab_device')), el('div.hero.center', {}, picture(false), el('h2', {}, s('looking')), el('p', {}, s('looking_text')), wait())]
  const tool = (ic, color, name, sub, onclick, cls = '') => el('button', { type: 'button', class: 'panel tool ' + cls, onclick }, tile(ic, color), el('b', {}, name), el('small', { dir: 'auto' }, sub))
  const step = (n, ic, color, name, sub, onclick) => el('button', { type: 'button', class: 'panel step', onclick }, el('span', { class: 'art ' + color }, el('b', {}, n), icon(ic)), el('b', {}, name), el('small', {}, sub))
  return [
    title(s('tab_device')),
    offline(),
    ups > 0 && el('button.strip.good', { type: 'button', onclick: () => open('shelf', 'updates') }, icon('refresh_cw'), el('p', {}, s('updates_ready', ups)), el('span.link', {}, s('open'))),
    el('div.hero', {}, picture(S.online),
      el('div.row', {}, el('div.grow', {}, el('h2', { dir: 'auto' }, st.name), el('small', { role: 'status', class: 'state ' + (S.online ? 'on' : 'off') }, S.online ? s('online_wifi') : s('connecting'))),
        st.battery >= 0 && el('b', { class: 'battery ' + (st.battery > 20 ? 'green' : 'red') }, icon('battery'), `${st.battery}%${st.charging ? ' ⚡' : ''}`)),
      el('div.three', {},
        meter('hard_drive', s('disk'), s('free', size(st.diskFree)), part(st.diskFree, st.diskTotal)),
        meter('memory_stick', s('memory'), s('free', size(st.memFree)), part(st.memFree, st.memTotal)),
        meter('thermometer', s('temperature'), st.temp > 0 ? unit(Math.round(st.temp), '°C') : '–'),
        meter('cpu', s('processor'), st.cpu >= 0 ? `${st.cpu}%` : '–', st.cpu / 100),
        meter('layout_grid', s('swap'), st.swapTotal > 0 ? s('free', size(st.swapFree)) : '–', part(st.swapFree, st.swapTotal)),
        meter('history', s('uptime'), duration(st.uptime))),
      el('button.more', { type: 'button', onclick: () => open('resources') }, el('small', {}, [st.os, st.ip].filter(Boolean).join(' · ')), el('span.link', {}, s('details'), icon('chevron_right', 'flip')))),
    ...activity(),
    section(s('quick_start')),
    el('div.scroll', {},
      step('1', 'wifi', 'cyan', s('quick_wifi'), s('quick_wifi_sub'), openWifi),
      step('2', 'download', 'green', s('quick_apps'), s('quick_apps_sub'), () => home('apps')),
      step('3', 'cpu', 'purple', s('quick_resources'), s('quick_resources_sub'), () => open('resources')),
      step('4', 'send', 'amber', s('quick_share'), s('quick_share_sub'), pickFiles)),
    section(s('tools')),
    el('div.two', {},
      tool('wifi', 'cyan', s('tool_wifi'), st.ssid || s('tool_wifi_sub'), openWifi),
      tool('send', 'green', s('tool_send'), s('tool_send_sub'), pickFiles),
      tool('cpu', 'purple', s('resources'), s('resources_sub'), () => open('resources')),
      tool('package', 'blue', s('tool_apps'), s('tool_apps_sub'), () => open('shelf', 'installed')),
      tool('power', 'red', s('tool_power'), s('tool_power_sub'), power, 'whole')),
  ].filter(Boolean)
}

/** What is being sent or installed: the running one first, then those that wait, then the finished ones. */
function activity() {
  if (!S.tasks.length) return []
  const rank = (t) => over(t) ? 2 : t.state === 'queued' ? 1 : 0
  const list = [...S.tasks].reverse().filter(over).concat(S.tasks.filter((t) => !over(t))).sort((a, b) => rank(a) - rank(b))
  return [el('div.panel.activity', { key: 'activity' },
    el('div.row', {}, el('h2.grow', {}, s('activity')), S.tasks.some(over) && el('button.link', { type: 'button', onclick: () => { S.tasks = S.tasks.filter((t) => !over(t)); draw() } }, s('clear'))),
    ...list.slice(0, 6).map((t) => el('div.task', {}, el('b', { dir: 'auto' }, t.title), taskLine(t))),
    list.length > 6 && el('small', {}, s('tasks_more', list.length - 6)))]
}

const taskLine = (t) => el('div', {}, el('small', { class: t.state === 'failed' ? 'red' : t.state === 'done' ? 'green' : '' }, taskText(t)),
  !over(t) && t.state !== 'queued' && bar(t.state === 'downloading' || t.state === 'sending' ? t.percent / 100 : null))

async function power() {
  const go = (action) => {
    $('dialog').close()
    run('power', async () => {
      await withPassword((sudo) => call('power', { action, sudo }))
      toast(s('power_done'))
    })
  }
  await dialog(s('tool_power'), [el('p', {}, s('power_text')), pill(s('restart'), 'tint big wide', () => go('reboot'), { ic: 'rotate_cw' }), pill(s('power_off'), 'bad big wide', () => go('poweroff'), { ic: 'power' })])
}

screens.resources = () => {
  const st = S.status, d = S.details
  const used = (free, total) => s('used_of', size(total - free), size(total))
  return [page(s('resources')), offline(), ...(!d ? [wait()] : [
    el('div.three', {}, meter('package', s('packages'), String(d.packages)), meter('layout_grid', s('tab_apps'), String(d.apps)), meter('history', s('uptime'), duration(st.uptime))),
    group('processor', usage(s('load_now'), st.cpu >= 0 ? `${st.cpu}%` : '–', st.cpu / 100),
      fact(s('load_average'), d.load.map((n) => n.toFixed(2)).join('  ')), fact(s('cores'), String(d.cores)),
      d.freq > 0 && fact(s('speed'), d.freqMax > 0 ? unit(`${d.freq} / ${d.freqMax}`, 'MHz') : unit(d.freq, 'MHz')),
      st.temp > 0 && fact(s('temperature'), unit(st.temp.toFixed(1), '°C')), fact(s('processes'), String(d.processes))),
    group('memory', usage(s('memory'), used(st.memFree, st.memTotal), part(st.memFree, st.memTotal)),
      st.swapTotal > 0 ? usage(s('swap'), used(st.swapFree, st.swapTotal), part(st.swapFree, st.swapTotal)) : fact(s('swap'), '–')),
    d.top?.length > 0 && group('top_memory', ...d.top.map((p) => el('div', {}, fact(p.name, size(p.memory)), bar(p.memory / Math.max(1, d.top[0].memory))))),
    group('disk', ...(d.disks || []).map((x) => usage(x.path === '/' ? s('system_disk') : x.path.split('/').pop(), used(x.free, x.total), part(x.free, x.total)))),
    group('perm_network', fact(s('tool_wifi'), st.ssid ? st.ssid + (st.signal > 0 ? ` (${st.signal}%)` : '') : '–'), fact(s('ip_address'), st.ip || '–'),
      fact(s('received'), size(d.received)), fact(s('sent'), size(d.sent))),
    group('system', st.battery >= 0 && fact(s('battery'), `${st.battery}%${st.charging ? ' ⚡' : ''}${d.volts > 0 ? `  ${d.volts.toFixed(2)} V` : ''}`),
      fact(s('model'), st.model), fact(s('os'), st.os), fact(s('kernel'), d.kernel), fact('ZeroLink', st.version)),
  ])].filter(Boolean)
}

// ---- Wi-Fi ----

let networks = null, wifiError = ''

function openWifi() {
  open('wifi')
  scan()
}

const scan = () => run('scan', async () => {
  networks = null
  wifiError = ''
  try {
    let r
    try { r = await withPassword((sudo) => call('wifi.scan', { sudo })) } catch (e) {
      if (e.code !== 'cancelled') throw e
      r = await call('wifi.scan', { cached: true }) // no password: what the Zero saw last has to do
    }
    networks = (r.networks || []).sort((a, b) => b.active - a.active || b.signal - a.signal)
  } catch (e) { wifiError = problem(e) }
})

const join = (ssid, psk, hidden) => run('join', async () => {
  try {
    await withPassword((sudo) => call('wifi.connect', { ssid, psk, hidden, sudo }))
  } catch (e) {
    if (e.code === 'connection') throw new Error('error_wifi_switching') // the old network took the connection with it
    throw e
  }
  toast(s('wifi_done'))
  scan()
})

async function askWifi(name) {
  const ssid = el('input', { type: 'text', autocapitalize: 'off', autocorrect: 'off', maxlength: 32, placeholder: s('wifi_name'), 'aria-label': s('wifi_name') })
  const field = secret(s('wifi_password')), psk = field.firstChild
  const hidden = el('input', { type: 'checkbox' })
  const ready = () => name ? psk.value.length >= 8 : ssid.value.trim() !== '' && (psk.value === '' || psk.value.length >= 8)
  if (await dialog(name || s('wifi_other'), name ? [field] : [ssid, field, el('label.check', {}, hidden, s('wifi_hidden'))], s('connect'), { ready })) join(name || ssid.value, psk.value, hidden.checked)
}

screens.wifi = () => {
  const ssid = S.status?.ssid, busy = S.busy.has('join') || S.busy.has('scan')
  return [page(s('tool_wifi'), pill(s('refresh'), 'outline', scan, { ic: 'rotate_cw', busy })),
    offline(),
    el('div.panel.good', {}, el('b', { dir: 'auto' }, ssid ? s('wifi_on', ssid) : s('wifi_none')), el('p', {}, s('wifi_text') + ' ' + s('wifi_moves'))),
    wifiError && strip(wifiError, s('retry'), scan),
    !networks && !wifiError && wait(),
    networks && lines(...networks.map((n) => {
      const locked = n.active || n.security === 'enterprise'
      return line('wifi', n.signal > 65 ? 'green' : n.signal > 35 ? 'amber' : 'red', n.ssid, {
        sub: s(n.active ? 'wifi_connected' : n.security === 'enterprise' ? 'wifi_enterprise' : n.saved ? 'wifi_saved' : n.security === 'open' ? 'wifi_open' : 'wifi_secured'),
        value: `${n.signal}%`, end: n.active ? icon('check', 'green') : n.security === 'open' ? null : icon('lock', 'faint'),
        onclick: locked || busy ? undefined : () => n.saved || n.security === 'open' ? join(n.ssid, '', false) : askWifi(n.ssid),
      })
    })),
    networks && pill(s('wifi_other'), 'grey big wide', () => askWifi(''), { ic: 'plus', disabled: busy }),
  ].filter(Boolean)
}

screens.send = () => {
  const list = S.files || []
  return [page(s('tool_send')), el('p', {}, s('send_text', S.status?.name || 'Zero') + ' ' + s('send_open')),
    lines(...list.map((f) => {
      const deb = /\.deb$/i.test(f.name)
      return line(deb ? 'package' : 'send', deb ? 'green' : 'cyan', f.name, { sub: size(f.size) + (deb ? ' · ' + s('send_deb') : '') })
    })),
    pill(s('send'), 'solid big wide', () => { S.files = null; send(list); home('zero') }, { ic: 'send', disabled: !list.length || !S.online })]
}

// ---- Apps ----

const category = { 'System Tools': ['cat_system', 'settings'], 'Radio & Comms': ['cat_radio', 'radio'], Media: ['cat_media', 'music'], 'Hardware & IoT': ['cat_hardware', 'cpu'],
  Games: ['cat_games', 'gamepad_2'], Lifestyle: ['cat_lifestyle', 'coffee'], Security: ['cat_security', 'shield'], 'Creative & Office': ['cat_creative', 'palette'],
  AI: ['cat_ai', 'sparkles'], Development: ['cat_development', 'code'], Education: ['cat_education', 'graduation_cap'], Emulators: ['cat_emulators', 'joystick'], Other: ['cat_other', 'circle_ellipsis'] }
const categoryName = (n) => category[n] ? s(category[n][0]) : n
const permission = { camera: 'perm_camera', microphone: 'perm_microphone', imu: 'perm_motion', network: 'perm_network', additional_hardware: 'perm_hardware', background_service: 'perm_background', external_display: 'perm_display' }

const picture2 = (src, cls) => src && !S.broken.has(src) && el('img', { src, class: cls, alt: '', loading: 'lazy', decoding: 'async', onerror: () => { S.broken.add(src); draw() } })
const appIcon = (a, cls = '') => el('span', { class: 'appicon ' + cls }, picture2(a.icon) || icon(category[a.categories[0]]?.[1] || 'circle_ellipsis'))

function initial(name, cls = '') {
  let h = 0
  for (let i = 0; i < name.length; i++) h = (Math.imul(h, 31) + name.charCodeAt(i)) | 0
  return el('span', { class: `initial ${['green', 'cyan', 'purple', 'amber', 'blue', 'red'][((h % 6) + 6) % 6]} ${cls}` }, name.slice(0, 1).toUpperCase())
}

const taskOf = (test) => S.tasks.filter((t) => !over(t) && test(t)).pop() || S.tasks.filter(test).pop()

/** Install, Update, Installed, or how far it is. */
function state(key, task, have, version, go, big, again) {
  const cls = big ? ' big wide' : ''
  if (task && !over(task)) return task.state === 'queued' ? pill(s('task_waiting'), 'tint' + cls, null, { disabled: true })
    : pill(big ? taskText(task) : task.state === 'downloading' ? `${task.percent}%` : '…', 'tint' + cls, null, { busy: true })
  const busy = S.busy.has(key)
  if (!have) return pill(s('install'), (big ? 'solid' : 'tint') + cls, go, { busy })
  if (newer(version, have)) return pill(s('update'), 'solid' + cls, go, { busy })
  return again ? pill(s('install_again'), 'tint', go, { busy }) : pill(s('installed'), 'grey' + cls, null, { ic: 'check', disabled: true })
}

const have = (pkg) => S.installed?.find((a) => a.pkg === pkg)
const appState = (a, big) => state(a.pkg, taskOf((t) => t.pkg === a.pkg), have(a.pkg)?.version, a.version, () => install(a.pkg), big)
const failed = (t) => t && t.state !== 'done' && taskLine(t)

const card = (a) => el('article.panel.card', { key: a.pkg },
  el('div.row', {}, appIcon(a), el('div.grow', {}, el('button.cover', { type: 'button', dir: 'auto', onclick: () => open('detail', a.pkg) }, a.title), el('p', { dir: 'auto' }, a.summary),
    el('small', {}, el('span.cut', {}, a.maker), ` v${a.version}`, a.installs > 0 && [icon('download'), String(a.installs)])), appState(a)),
  failed(taskOf((t) => t.pkg === a.pkg)))

const cover = (a) => el('article.panel.shot', { key: a.pkg }, el('span.art', {}, picture2(a.shots[0]), el('span.pick', {}, s('pick'))),
  el('button.cover', { type: 'button', dir: 'auto', onclick: () => open('detail', a.pkg) }, a.title), el('small.maker', {}, initial(a.maker), el('span.cut', {}, a.maker)), appState(a))

let query = '', cat = '', sort = 'latest'
const change = (step) => () => { step(); S.count = 40; draw() }

screens.apps = () => {
  const all = S.store, q = query.trim().toLowerCase(), plain = !q && !cat
  const count = new Map()
  for (const a of all) for (const c of a.categories) count.set(c, (count.get(c) || 0) + 1)
  const list = all.filter((a) => (!cat || a.categories.includes(cat)) && (!q || [a.title, a.summary, a.pkg, a.code, a.maker, a.github].some((t) => t.toLowerCase().includes(q))))
  const latest = (a, b) => a.updated < b.updated ? 1 : a.updated > b.updated ? -1 : 0
  list.sort({ latest, downloads: (a, b) => b.installs - a.installs || latest(a, b), name: (a, b) => a.title.localeCompare(b.title, 'en', { sensitivity: 'base' }) }[sort])
  const top = plain ? picks(all) : []
  const chip = (text, n, on, set) => el('button.chip', { type: 'button', 'aria-pressed': String(on), onclick: change(set) }, text, el('small', {}, String(n)))
  return [title(s('all_apps'), all.length ? String(all.length) : '', all.length > 0 && !S.limited && pill(s('makers'), 'outline', () => open('makers'), { ic: 'trophy' })),
    offline(),
    S.storeError && strip(s('error_internet'), s('retry'), () => refreshStore(true)),
    S.limited && strip(s('store_limited'), s('retry'), () => refreshStore(true)),
    plain && el('a.panel.good.row', { href: 'https://cardputer.cc', target: '_blank', rel: 'noopener noreferrer' }, tile('sparkles', 'green'),
      el('span.grow', {}, el('b', {}, s('banner_title'), ' ', el('span.tag.amber', {}, s('banner_tag'))), el('small', {}, s('banner_text'))), el('span.link', {}, s('open'))),
    plain && lines(line('code', 'purple', s('github'), { sub: s('github_sub'), onclick: () => open('repos') }),
      line('hammer', 'green', s('build_app'), { sub: s('build_app_sub'), onclick: () => window.open('https://cardputer.cc/#/documents', '_blank', 'noopener') })),
    el('label.search', { key: 'search' }, icon('search'), el('input', { type: 'search', value: query, placeholder: s('search_hint'), 'aria-label': s('search_hint'), enterkeyhint: 'search', oninput: (e) => change(() => { query = e.target.value })() })),
    !all.length && S.storeBusy && wait(),
    ...(top.length ? [section(s('picks'), s('past_picks'), () => open('past')), el('div.scroll', { key: 'picks' }, ...top.map(cover))] : []),
    ...(all.length ? [
      count.size > 0 && el('div.scroll.chips', { key: 'chips' }, chip(s('all'), all.length, !cat, () => { cat = '' }),
        ...[...count].sort((a, b) => b[1] - a[1]).map(([name, n]) => chip(categoryName(name), n, cat === name, () => { cat = cat === name ? '' : name }))),
      el('div.sorts', { key: 'sorts' }, ...['latest', 'downloads', 'name'].map((o) => el('button', { type: 'button', 'aria-pressed': String(sort === o), onclick: change(() => { sort = o }) }, s('sort_' + o)))),
      !list.length && empty('search', s('nothing_found'), s('nothing_found_text')),
      ...list.slice(0, S.count).map(card),
      list.length > S.count && el('div', { id: 'more', key: 'more' }, wait()),
    ] : []),
  ].filter(Boolean)
}

screens.detail = (pkg) => {
  const a = S.store.find((x) => x.pkg === pkg), on = S.saved.includes(pkg)
  const heart = el('button', { type: 'button', class: 'back ' + (on ? 'red' : ''), 'aria-label': s(on ? 'unsave' : 'save'), 'aria-pressed': String(on), onclick: () => keep('saved', on ? S.saved.filter((p) => p !== pkg) : [pkg, ...S.saved]) }, icon('heart', on ? 'full' : ''))
  if (!a) return [page(pkg, heart), S.storeBusy ? wait() : empty('package', pkg, s('not_in_store'))]
  const h = have(pkg), t = taskOf((x) => x.pkg === pkg)
  return [page(a.title, heart), offline(),
    el('div.row.head', {}, appIcon(a, 'large'), el('div.grow', {}, el('h2', { dir: 'auto' }, a.title),
      a.maker && el('button.link.maker', { type: 'button', onclick: () => open('maker', a.github) }, initial(a.maker), a.maker), el('div', {}, ...a.categories.slice(0, 2).map((c) => el('span.tag', {}, categoryName(c)))))),
    appState(a, true),
    t?.state === 'failed' && taskLine(t),
    h?.removable && pill(s('remove'), 'grey big wide', () => remove(pkg, a.title), { ic: 'trash_2', disabled: S.busy.has(pkg) || (t && !over(t)) }),
    a.shots.length > 0 && el('div.scroll', {}, ...a.shots.map((u) => picture2(u, 'full')).filter(Boolean)),
    panel(el('b', { dir: 'auto' }, a.summary), a.description && a.description !== a.summary && el('p.text', { dir: 'auto' }, a.description)),
    panel(fact(s('version'), a.version + (h && h.version !== a.version ? ` (${s('on_device', h.version)})` : '')),
      a.size > 0 && fact(s('size'), size(a.size)), a.updated && fact(s('updated'), day(a.updated)), fact(s('license'), a.license), fact(s('share_code'), a.code),
      !S.limited && fact(s('uses'), a.uses.map((p) => permission[p] ? s(permission[p]) : p).join(', ') || s('uses_nothing'))),
    a.source && outside(a.source, icon('external_link'), s('source')),
  ].filter(Boolean)
}

screens.shelf = (kind) => {
  const by = new Map(S.store.map((a) => [a.pkg, a]))
  const from = { installed: (S.installed || []).map((a) => a.pkg), saved: S.saved, history: S.history, updates: updates().map((a) => a.pkg) }[kind]
  const list = from.map((p) => by.get(p)).filter(Boolean)
  const others = kind === 'installed' ? (S.installed || []).filter((a) => !by.has(a.pkg)) : []
  const loading = (kind === 'installed' || kind === 'updates') && S.online && !S.installed
  const open_ = list.filter((a) => !S.tasks.some((t) => t.pkg === a.pkg && !over(t)))
  return [page(s({ installed: 'on_your_zero', saved: 'saved', history: 'history', updates: 'updates' }[kind]),
    kind === 'history' && list.length > 0 && pill(s('clear'), 'outline', () => keep('history', []))),
  offline(),
  loading ? wait() : !list.length && !others.length && empty('package', s('empty'), s(!S.installed && kind !== 'saved' && kind !== 'history' ? 'empty_offline' : 'empty_' + kind)),
  kind === 'updates' && list.length > 1 && pill(s('update_all'), 'solid big wide', updateAll, { ic: 'refresh_cw', disabled: !open_.length, busy: S.busy.has('all') }),
  ...list.map(card),
  ...(others.length ? [section(s('not_from_store')), lines(...others.map((o) => line('package', 'blue', o.title || o.pkg, { key: o.pkg, sub: `${o.pkg} ${o.version}`,
    end: o.removable && pill(s('remove'), 'grey', () => remove(o.pkg, o.title || o.pkg), { busy: S.busy.has(o.pkg) || S.tasks.some((t) => t.pkg === o.pkg && !over(t)) }) })))] : []),
  ].filter(Boolean)
}

screens.past = () => [page(s('past_picks')), ...[1, 2, 3, 4].flatMap((ago) => [section(s('weeks_ago', ago)), ...picks(S.store, ago).map(card)])]

screens.makers = () => {
  const by = Map.groupBy ? Map.groupBy(S.store.filter((a) => a.github), (a) => a.github) : S.store.filter((a) => a.github).reduce((m, a) => m.set(a.github, [...(m.get(a.github) || []), a]), new Map())
  return [page(s('makers')), el('p', {}, s('makers_text')), lines(...[...by.values()].sort((a, b) => b.length - a.length).slice(0, 50).map((l, i) =>
    el('button.line', { type: 'button', onclick: () => open('maker', l[0].github) }, el('b', { class: 'rank ' + (i < 3 ? 'amber' : '') }, String(i + 1)), initial(l[0].maker, 'large'),
      el('span.grow', {}, el('b', { dir: 'auto' }, l[0].maker), el('small', { dir: 'auto' }, l.slice(0, 3).map((a) => a.title).join(', '))), el('b.green', {}, String(l.length)))))]
}

screens.maker = (id) => {
  const list = S.store.filter((a) => a.github === id).sort((a, b) => a.updated < b.updated ? 1 : -1)
  return [page(list[0]?.maker || id), ...list.map(card)]
}

// ---- GitHub repositories ----

const tokens = new Map() // only in memory: this page comes over plain http, so nothing secret of others is kept in the browser
let found = null, foundError = ''

const same = (a, b) => a.toLowerCase() === b.toLowerCase()

async function askRepo(old) {
  const address = el('input', { type: 'text', autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false', placeholder: s('github_address'), 'aria-label': s('github_address') })
  const field = secret(s('github_token')), token = field.firstChild
  const ready = () => old ? token.value.trim() !== '' : !!github.parse(address.value)
  const text = [!old && address, field, el('p', {}, s('github_token_text')), el('a.link', { href: 'https://github.com/settings/personal-access-tokens/new', target: '_blank', rel: 'noopener noreferrer' }, s('github_token_new'))].filter(Boolean)
  if (!await dialog(s(old ? 'github_token_change' : 'github_add'), text, s('save'), { ready })) return
  const r = old || github.parse(address.value), key = token.value.trim()
  run('repo', async () => {
    await github.check(r, key)
    if (key) tokens.set(r.full.toLowerCase(), key)
    const before = S.repos.find((x) => same(x.full, r.full))
    keep('repos', [{ full: r.full, branch: r.branch || before?.branch || '', private: !!key || !!before?.private }, ...S.repos.filter((x) => !same(x.full, r.full))])
    if (!old) open('repo', r.full)
    look(r.full)
  })
}

async function look(full) {
  const r = S.repos.find((x) => x.full === full)
  found = null
  foundError = ''
  draw()
  try { found = { full, ...await github.look(r, tokens.get(full.toLowerCase())) } } catch (e) { foundError = problem(e) }
  draw()
}

screens.repos = () => [page(s('github')), el('p', {}, s('github_text')), pill(s('github_add'), 'solid big wide', () => askRepo(null), { ic: 'plus', busy: S.busy.has('repo') }),
  S.repos.length ? lines(...S.repos.map((r) => line(r.private ? 'lock' : 'code', 'green', r.full, { sub: [r.branch, s(r.private ? 'github_with_token' : 'github_public')].filter(Boolean).join(' · '),
    onclick: () => { open('repo', r.full); look(r.full) } }))) : empty('code', s('empty'), s('github_empty')),
  strip(s('github_trust'))]

screens.repo = (full) => {
  const r = S.repos.find((x) => x.full === full)
  if (!r) return [page(full)]
  const token = tokens.get(full.toLowerCase()), f = found?.full === full && found
  const file = (x) => {
    const h = x.pkg && have(x.pkg)?.version, t = taskOf((j) => j.source === x.api)
    return el('article.panel.card', { key: x.api }, el('div.row', {}, tile('package', 'blue'), el('div.grow', {}, el('b', { dir: 'auto' }, x.pkg || x.name), el('small', {}, [x.version, size(x.size)].filter(Boolean).join(' · ')), h && el('small', {}, s('on_device', h))),
      state(x.api, t, h, x.version, () => fetchFile(x, token), false, true)), failed(t))
  }
  const choose = () => run('branches', async () => {
    const l = await github.branches(r, token)
    dialog(s('github_branches'), [el('div.choices', {}, ...l.map((b) => el('button', { type: 'button', 'aria-current': b === f?.branch && 'true', onclick: () => {
      $('dialog').close()
      keep('repos', S.repos.map((x) => x === r ? { ...r, branch: b } : x))
      look(full)
    } }, b)))])
  })
  const forget = async () => {
    if (!await dialog(s('github_forget', full), [el('p', {}, s('github_forget_text'))], s('remove'), { bad: true })) return
    tokens.delete(full.toLowerCase())
    keep('repos', S.repos.filter((x) => x !== r))
    back()
  }
  return [page(full, el('button.back', { type: 'button', 'aria-label': s('refresh'), onclick: () => look(full) }, icon('refresh_cw'))),
    foundError && strip(foundError, s('retry'), () => look(full)),
    !f && !foundError && wait(),
    ...(f ? [...f.releases.flatMap((x) => [section(s('github_release', x.tag)), x.date && el('small', {}, day(x.date)), ...x.files.map(file)]),
      section(s('github_branch', f.branch), s('github_change'), choose), !f.files.length && el('p', {}, s('github_no_debs')), ...f.files.map(file)] : []),
    el('div.pair', {}, pill(s(token ? 'github_token_change' : 'github_token_add'), 'grey big', () => askRepo(r), { ic: 'lock' }), pill(s('remove'), 'grey big', forget, { ic: 'trash_2' })),
  ].filter(Boolean)
}

// ---- Me ----

screens.me = () => {
  const box = (ic, color, name, n, onclick) => el('button.panel.row', { type: 'button', onclick }, tile(ic, color), el('span.grow', {}, el('b', {}, name), el('small', {}, n === undefined ? '–' : String(n))))
  const looks = ['system', 'dark', 'light']
  return [title(s('tab_me')), offline(),
    el('div.two', {},
      box('package', 'green', s('my_apps'), S.installed?.length, () => open('shelf', 'installed')),
      box('refresh_cw', 'cyan', s('updates'), S.installed ? updates().length : undefined, () => open('shelf', 'updates')),
      box('heart', 'red', s('saved'), S.saved.length, () => open('shelf', 'saved')),
      box('history', 'amber', s('history'), S.history.length, () => open('shelf', 'history'))),
    lines(line('smartphone', 'green', s('devices'), { onclick: () => open('phones') })),
    lines(
      line('globe', 'blue', s('language'), { value: s('language_name'), onclick: () => { localStorage.setItem('lang', lang === 'ar' ? 'en' : 'ar'); location.reload() } }),
      line('moon', 'purple', s('appearance'), { value: s('look_' + S.look), onclick: () => setLook(looks[(looks.indexOf(S.look) + 1) % 3]) }),
      line('book_open', 'cyan', s('guide'), { onclick: () => open('guide') }),
      line('shield', 'green', s('about'), { value: S.status?.version, onclick: () => open('about') })),
  ].filter(Boolean)
}

screens.phones = () => [page(s('devices')), offline(),
  lines(line('smartphone', 'green', S.status?.name || 'Zero', { sub: location.hostname, end: pill(s('forget'), 'grey', () => run('forget', unpair), { disabled: !S.online }) })),
  section(s('phones')), el('p', {}, s('phones_text')),
  S.phones ? lines(...S.phones.map((p) => line('smartphone', 'cyan', p.name, { key: p.id, sub: p.self ? s('this_phone') : p.added > 0 && day(new Date(p.added * 1000).toISOString()),
    end: p.self ? null : pill(s('remove'), 'grey', () => run(p.id, async () => { await call('phones.remove', { phone: p.id }); await loadPhones() }), { busy: S.busy.has(p.id) }) }))) : wait(),
].filter(Boolean)

screens.guide = () => [page(s('guide')), ...[1, 2, 3, 4].map((n) => el('div.panel.row.guide', {}, el('b.green', {}, String(n)), el('div', {}, el('b', {}, s('guide_' + n)), el('p', {}, s(`guide_${n}_text`)))))]

screens.about = () => [page(s('about')),
  panel(el('h2', {}, 'ZeroLink ' + (S.status?.version || '')), el('p', {}, s('about_text'))),
  panel(el('h2', {}, s('privacy')), el('p', {}, s('privacy_text'))),
  panel(el('h2', {}, s('licenses')), el('p', {}, s('licenses_text'))),
  outside('https://github.com/Moo93egy/cardputer-zero-apps/tree/main/companion', icon('external_link'), s('source'))]

start()
