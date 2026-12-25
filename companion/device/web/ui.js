// Drawing: elements, icons, texts, dialogs, and the parts that the screens are made of.
import icons from './icons.js'
import own from './text.js'

export const $ = (id) => document.getElementById(id)

// ---- elements ----

const SVG = 'http://www.w3.org/2000/svg'
const handlers = ['onclick', 'oninput', 'onchange', 'onerror', 'onsubmit']

/** Makes an element. Text always goes in as text, because names come from the store and from files. */
export function el(tag, props = {}, ...children) {
  const [name, ...classes] = tag.split('.')
  const e = document.createElement(name || 'div')
  if (classes.length) e.className = classes.join(' ')
  for (const [k, v] of Object.entries(props)) {
    if (v === undefined || v === null || v === false) continue
    if (k.startsWith('on')) e[k] = v
    else e.setAttribute(k, v === true ? '' : v)
  }
  e.append(...children.flat(3).filter((c) => c !== null && c !== undefined && c !== false && c !== ''))
  return e
}

export function svg(tag, props, ...children) {
  const e = document.createElementNS(SVG, tag)
  for (const [k, v] of Object.entries(props)) e.setAttribute(k, v)
  e.append(...children)
  return e
}

export const icon = (name, cls = '') => svg('svg', { class: 'ic ' + cls, viewBox: '0 0 24 24', 'aria-hidden': 'true' }, ...icons[name].split('|').map((d) => svg('path', { d })))

/**
 * Makes the children of `at` look like `nodes`, and keeps the elements that are already there: a button under a
 * finger does not lose its tap, a field its text, or a row its position. Elements with another `key` are not reused.
 */
export function morph(at, nodes) {
  nodes.forEach((n, i) => {
    const o = at.childNodes[i]
    if (!o) at.append(n)
    else if (o.nodeName !== n.nodeName || o.getAttribute?.('key') !== n.getAttribute?.('key')) o.replaceWith(n)
    else if (o.nodeType === Node.TEXT_NODE) { if (o.data !== n.data) o.data = n.data } else {
      for (const a of [...o.attributes]) if (!n.hasAttribute(a.name)) o.removeAttribute(a.name)
      for (const a of n.attributes) if (o.getAttribute(a.name) !== a.value) o.setAttribute(a.name, a.value)
      for (const h of handlers) if (o[h] !== n[h]) o[h] = n[h]
      morph(o, [...n.childNodes])
    }
  })
  while (at.childNodes.length > nodes.length) at.lastChild.remove()
}

// ---- texts ----

export const lang = localStorage.getItem('lang') || (/^ar/i.test(navigator.language) ? 'ar' : 'en')
const texts = { ...(await import(`./text-${lang}.js`)).default, ...own[lang] }
document.documentElement.lang = lang
document.documentElement.dir = lang === 'ar' ? 'rtl' : 'ltr'

/** The text with this name. Its places are filled with the arguments, and the first one chooses the plural. */
export function s(name, ...args) {
  let t = texts[name] ?? name
  if (typeof t === 'object') t = (args[0] === 0 && t.zero) || t[new Intl.PluralRules(lang).select(args[0])] || t.other
  return args.length ? t.replace(/%(?:(\d)\$)?[sd]|%%/g, (m, n) => m === '%%' ? '%' : String(args[(n || 1) - 1])) : t
}

/** A number with its unit, which keeps its order in Arabic. */
export const unit = (n, u) => lang === 'ar' ? `\u2066${n} ${u}\u2069` : `${n} ${u}`
export const size = (b) => b >= 2 ** 30 ? unit((b / 2 ** 30).toFixed(1), 'GB') : b >= 2 ** 20 ? unit((b / 2 ** 20).toFixed(1), 'MB') : b >= 1024 ? unit(Math.round(b / 1024), 'KB') : unit(b, 'B')
export const duration = (t) => t >= 86400 ? s('days_hours', Math.floor(t / 86400), Math.floor(t % 86400 / 3600))
  : t >= 3600 ? s('hours_minutes', Math.floor(t / 3600), Math.floor(t % 3600 / 60)) : s('minutes', Math.floor(t / 60))
export function day(iso) {
  const d = new Date(iso)
  return isNaN(d) ? iso.slice(0, 10) : new Intl.DateTimeFormat(lang, { dateStyle: 'medium' }).format(d)
}

// ---- parts ----

/** `style` is solid, tint, outline or grey, and may add big and wide. */
export const pill = (text, style, onclick, { ic, busy, disabled, label } = {}) =>
  el('button', { type: 'button', class: 'pill ' + style + (busy ? ' busy' : ''), onclick, disabled: disabled || busy, 'aria-label': label }, busy ? el('span.spin') : ic && icon(ic), text)
export const tile = (ic, color, cls = '') => el('span', { class: `tile ${color} ${cls}` }, icon(ic))
export const panel = (...c) => el('div.panel', {}, ...c)
export const section = (text, link, onclick) => el('div.section', {}, el('h2', {}, text), link && el('button.link', { type: 'button', onclick }, link, icon('chevron_right', 'flip')))
export const strip = (text, action, onclick) => el('div.strip', {}, icon('triangle_alert'), el('p', {}, text), action && el('button.link', { type: 'button', onclick }, action))
export const empty = (ic, title, text) => el('div.empty', {}, tile(ic, 'green', 'large'), el('h2', {}, title), el('p', {}, text))
export const wait = () => el('div.wait', { role: 'status' }, el('span.spin'))
export const bar = (part, color = '') => el('progress', { class: color, max: 1, value: part === null ? undefined : Math.min(1, Math.max(0, part)).toFixed(3) })
export const fact = (name, value) => value === '' || value === null ? null : el('div.fact', {}, el('span', {}, name), el('span', { dir: 'auto' }, value))

/** One line of a grouped list. `end` stands in place of the arrow. */
export const line = (ic, color, title, { sub, value, end, onclick, key } = {}) => el(onclick ? 'button.line' : 'div.line', { type: onclick && 'button', onclick, key },
  tile(ic, color), el('span.grow', {}, el('b', { dir: 'auto' }, title), sub && el('small', { dir: 'auto' }, sub)), value && el('small', {}, value), end ?? (onclick && icon('chevron_right', 'faint flip')))

export const meter = (ic, label, value, used = -1) => el('div.meter', {}, el('small', {}, icon(ic), label), el('b', {}, value), used >= 0 && bar(used, used > 0.85 ? 'amber' : ''))
export const usage = (name, value, part) => el('div', {}, fact(name, value), bar(part, part > 0.85 ? 'amber' : ''))

export function secret(label, id) {
  const input = el('input', { type: 'password', id, autocomplete: 'off', autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false', placeholder: label, 'aria-label': label })
  const eye = el('button.eye', { type: 'button', 'aria-label': s('show_password'), onclick: () => {
    input.type = input.type === 'password' ? 'text' : 'password'
    eye.replaceChildren(icon(input.type === 'password' ? 'eye' : 'eye_off'))
  } }, icon('eye'))
  return el('div.secret', {}, input, eye)
}

// ---- dialogs ----

let toastTimer
export function toast(text) {
  $('toast').textContent = text
  $('toast').classList.add('show')
  clearTimeout(toastTimer)
  toastTimer = setTimeout(() => $('toast').classList.remove('show'), 5000)
}

/** Asks, and answers with true or false. Fields in `body` are read by the caller, `ready` says when they are filled in. */
export function dialog(title, body, yes, { bad, ready = () => true } = {}) {
  const d = $('dialog')
  const go = yes && el('button', { class: 'pill big ' + (bad ? 'bad' : 'solid'), value: 'yes' }, yes)
  const check = () => { if (go) go.disabled = !ready() }
  d.replaceChildren(el('form', { method: 'dialog', oninput: check }, el('h2', {}, title), ...body,
    el('div.pair', {}, el('button.pill.grey.big', { type: 'button', onclick: () => d.close() }, s('cancel')), go)))
  check()
  d.returnValue = ''
  if (!d.open) d.showModal()
  return new Promise((done) => d.addEventListener('close', () => {
    d.replaceChildren()
    done(d.returnValue === 'yes')
  }, { once: true }))
}

/** Our own drawing of the device, a small screen above a keyboard, as in the Android app. */
export function picture(live) {
  const h = 100, w = 150
  const box = (color, x, y, bw, bh, r) => svg('rect', { fill: color, x, y, width: bw, height: bh, rx: r })
  const p = svg('svg', { class: 'picture', viewBox: '-75 -10 300 120', 'aria-hidden': 'true' })
  for (let i = 1; i <= 3; i++) p.append(svg('circle', { class: 'ring', cx: w / 2, cy: h / 2, r: h * (0.52 + 0.16 * i), 'stroke-opacity': 0.16 / i }))
  p.append(box('#2a2e2c', 0, 0, w, h, 9), box('#3a403d', 2, 2, w - 4, 93, 8), box('#050807', 10, 9, w * 0.68, 44, 3))
  if (live) [0.35, 0.6, 0.45, 0.8, 0.55, 0.95, 0.7].forEach((l, i) => p.append(box('#20e47c', 15 + i * 12, 48 - 30 * l, 7.5, 30 * l, 1.5)))
  else [55, 80, 40].forEach((l, i) => p.append(box('#1d5a38', 15, 17 + 11 * i, l, 5, 2)))
  p.append(box('#20e47c', w - 30, 13, 15, 15, 4))
  for (let r = 0; r < 4; r++) for (let c = 0; c < 12; c++) p.append(box(r === 3 && c === 11 ? '#ffb547' : '#d9deda', 10 + c * 130 / 12, 59 + r * 8.8, 130 / 12 - 2.2, 6.4, 1.4))
  return p
}
