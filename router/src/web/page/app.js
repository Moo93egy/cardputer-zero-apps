'use strict';
// The router's page. Texts from the network (machine names and so on) only ever become text nodes, never HTML.
const $ = (id) => document.getElementById(id);
let config = null, status = null, tab = 'Overview', timer = 0;

function el(tag, attrs, ...children) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k in e && k !== 'list') e[k] = v;
    else e.setAttribute(k, v);
  }
  e.append(...children.flat().filter((c) => c !== null && c !== undefined && c !== false));
  return e;
}
function svg(tag, attrs, ...children) {
  const e = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const [k, v] of Object.entries(attrs || {})) e.setAttribute(k, v);
  e.append(...children);
  return e;
}
const shapes = {
  overview: 'M4 4h7v7H4z M13 4h7v4h-7z M13 11h7v9h-7z M4 14h7v6H4z', machines: 'M5 5h14v10H5z M2 19h20', setup: 'M4 20 14 10 M17 3v6 M14 6h6 M7 4v4 M5 6h4 M19 14v4 M17 16h4', settings: 'M3 6h9 M18 6h3 M15 3v6 M3 12h3 M12 12h9 M9 9v6 M3 18h9 M18 18h3 M15 15v6',
  ports: 'M3 6h18v12H3z M7 10h3v4H7z M14 10h3v4h-3z', networks: 'M9 3h6v5H9z M2 16h7v5H2z M15 16h7v5h-7z M12 8v4 M5.5 16v-4h13v4', rules: 'M12 3l8 3v6c0 5-4 7.500-8 9-4-1.500-8-4-8-9V6z M8.500 12l2.500 2.500L16 9.500', routes: 'M5 19h10a3.500 3.500 0 0 0 0-7H9a3.500 3.500 0 0 1 0-7h10 M16 2l3 3-3 3',
  events: 'M9 6h12 M9 12h12 M9 18h12 M4 6h.01 M4 12h.01 M4 18h.01', globe: 'M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M3 12h18 M12 3c-5 5-5 13 0 18 M12 3c5 5 5 13 0 18', wifi: 'M2 9a14 14 0 0 1 20 0 M5.500 12.500a9 9 0 0 1 13 0 M9 16a4.500 4.500 0 0 1 6 0 M12 19.500h.01',
  router: 'M3 12h18v8H3z M7 12 5 4 M17 12l2-8 M7 16h.01 M11 16h.01 M15 16h3', usb: 'M8 9h8v12H8z M9.500 3h5v6h-5z M12 15h.01', warn: 'M12 3l10 17.500H2z M12 9.500v5 M12 17.500h.01', bulb: 'M9 18h6 M10 21h4 M8 15a7 7 0 1 1 8 0v3H8z', power: 'M12 3v9 M7 6a8 8 0 1 0 10 0', sun: 'M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8z M12 2v2 M12 20v2 M2 12h2 M20 12h2 M5 5l1.500 1.500 M17.500 17.500 19 19 M5 19l1.500-1.500 M17.500 6.500 19 5',
  down: 'M12 4v16 M6 14l6 6 6-6', up: 'M12 20V4 M6 10l6-6 6 6',
};
const icon = (name) => svg('svg', { class: 'i', viewBox: '0 0 24 24', 'aria-hidden': 'true' }, svg('path', { d: shapes[name] }));
const copy = (v) => JSON.parse(JSON.stringify(v));
const section = (title, text, ...rest) => el('section', {}, title && el('h2', {}, title), text && el('p', {}, text), ...rest);
const table = (heads, rows) => el('div', { className: 'scroll' }, el('table', {}, el('thead', {}, el('tr', {}, heads.map((h) => el('th', { className: h[0] === '>' ? 'num' : '' }, h.replace(/^>/, ''))))), el('tbody', {}, rows)));

function toast(text, error) {
  $('toast').textContent = text;
  $('toast').className = error ? 'error' : '';
  $('toast').hidden = false;
  clearTimeout(toast.timer);
  toast.timer = setTimeout(() => { $('toast').hidden = true; }, error ? 7000 : 2500);
}

async function ask(request) {
  let answer;
  try {
    const r = await fetch('/api', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-ZeroRouter': '1' }, body: JSON.stringify(request) });
    answer = await r.json();
    if (r.status === 401 && request.do !== 'login') showLogin();
  } catch (e) {
    answer = { ok: false, lost: true, error: 'The router does not answer. Is it still switched on?' };
  }
  return answer;
}

// Changes a copy of the newest settings and saves it.
async function save(edit, done = 'Saved') {
  const now = await ask({ do: 'config' });
  if (!now.ok) return toast(now.error, true), false;
  const c = copy(now.config);
  edit(c);
  const a = await ask({ do: 'set', config: c });
  if (!a.ok) return toast(a.error, true), false;
  config = a.config;
  toast(done);
  closeDrawer();
  await refresh();
  draw();
  return true;
}

// ---------- the panel on the right ----------

let opener = null;
function openDrawer(title, ...nodes) {
  opener = document.activeElement;
  $('drawer').replaceChildren(el('div', { className: 'head' }, el('h2', {}, title), el('button', { className: 'quiet', onclick: closeDrawer }, 'Close')), ...nodes.flat().filter(Boolean));
  $('drawer').setAttribute('aria-label', title);
  $('drawer').hidden = $('shade').hidden = false;
  $('drawer').querySelector('input, select, button').focus();
}
function closeDrawer() {
  if ($('drawer').hidden) return;
  $('drawer').hidden = $('shade').hidden = true;
  opener?.focus?.();
}
$('shade').addEventListener('click', closeDrawer);
document.addEventListener('keydown', (e) => { if (e.key === 'Escape') closeDrawer(); });
const facts = (list) => el('dl', {}, list.filter(([, v]) => v !== '' && v !== null && v !== undefined).flatMap(([k, v]) => [el('dt', {}, k), el('dd', {}, v)]));

// ---------- fields ----------

const text = (label, value, more) => { const i = el('input', Object.assign({ value: value ?? '', spellcheck: false, autocomplete: 'off' }, more)); return { node: el('label', {}, label, i), get: () => i.value.trim(), input: i }; };
const number = (label, value) => { const f = text(label, value, { inputMode: 'numeric' }); return { node: f.node, input: f.input, get: () => (/^\d{1,10}$/.test(f.input.value.trim()) ? Number(f.input.value) : 0) }; };
const check = (label, value) => { const i = el('input', { type: 'checkbox', checked: !!value }); return { node: el('label', { className: 'check' }, i, label), get: () => i.checked, input: i }; };
const choice = (label, value, options) => { const s = el('select', {}, options.map(([v, t]) => el('option', { value: v, selected: v === value }, t))); return { node: el('label', {}, label, s), get: () => s.value, input: s }; };
const grid = (fields) => el('div', { className: 'grid' }, Object.values(fields).map((f) => f.node));
const take = (fields, into) => { for (const [k, f] of Object.entries(fields)) into[k] = f.get(); };
const cell = (field, name) => { field.input.setAttribute('aria-label', name); return el('td', {}, field.input); };

const speed = (v) => { const b = v * 8; return b >= 1e7 ? Math.round(b / 1e6) + ' Mbit/s' : b >= 1e6 ? (b / 1e6).toFixed(1) + ' Mbit/s' : b >= 1000 ? Math.round(b / 1000) + ' kbit/s' : '0 kbit/s'; };
const size = (v) => (v >= 1e9 ? (v / 1e9).toFixed(1) + ' GB' : v >= 1e6 ? Math.round(v / 1e6) + ' MB' : Math.round(v / 1e3) + ' kB');
const lasts = (s) => (s < 90 ? Math.round(s) + ' s' : s < 5400 ? Math.round(s / 60) + ' min' : s < 172800 ? Math.round(s / 3600) + ' h' : Math.round(s / 86400) + ' days');
const clock = (t) => new Date(t * 1000).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
const day = (t) => new Date(t * 1000).toLocaleDateString([], { day: 'numeric', month: 'short', year: 'numeric' });
const dot = (kind) => el('span', { className: 'dot ' + kind });
const nameOf = (m) => m.name || m.own_name || (m.maker ? m.maker + ' ' + m.mac.slice(9) : m.mac);
const jobName = (job) => (job === 'out' ? 'Internet' : job === 'backup' ? 'Backup internet' : config.networks.find((n) => String(n.id) === job)?.name || 'Not used');
const newPassword = () => { const l = 'abcdefghjkmnpqrstuvwxyz23456789'; return Array.from(crypto.getRandomValues(new Uint32Array(8)), (n, i) => l[n % l.length] + (i === 3 ? '-' : '')).join(''); };

// ---------- graphs ----------

function spark(values, most) {
  const seen = values.slice(-40), top = Math.max(most || 0, ...seen, 1), g = svg('svg', { class: 'spark', viewBox: '0 0 160 26', preserveAspectRatio: 'none', 'aria-hidden': 'true' });
  let d = '', gap = true;
  seen.forEach((v, i) => { if (v < 0) { gap = true; return; } d += `${gap ? 'M' : 'L'}${(i / Math.max(1, seen.length - 1) * 160).toFixed(1)} ${(24 - v / top * 21).toFixed(1)}`; gap = false; });
  g.append(svg('path', { d, fill: 'none', stroke: 'var(--down)', 'stroke-width': 2, 'vector-effect': 'non-scaling-stroke' }));
  return g;
}

// Two lines over the last minutes: download and upload, in bytes per second, one value a second.
function trafficChart(down, up) {
  const box = el('div', { className: 'chart' }), W = Math.max(260, $('main').clientWidth - 82), H = 220, left = 4, right = 46, topY = 10, bottom = 22;
  const n = Math.max(60, Math.min(300, down.length)), pad = (l) => [...Array(Math.max(0, n - l.length)).fill(null), ...l.slice(-n)];
  // Five seconds together, so that the line can be read.
  const calm = (l) => l.map((v, i) => { if (v === null) return null; const w = l.slice(Math.max(0, i - 4), i + 1).filter((x) => x !== null); return w.reduce((a, b) => a + b, 0) / w.length; });
  const d = calm(pad(down)), u = calm(pad(up)), most = Math.max(...d, ...u, 1) * 8;
  let limit = 1e5;
  for (const f of [1, 2, 5]) for (let e = 5; e < 11; ++e) { const v = f * 10 ** e; if (v >= most && (limit < most || v < limit)) limit = v; }
  const x = (i) => left + i / (n - 1) * (W - left - right), y = (v) => H - bottom - v * 8 / limit * (H - topY - bottom);
  const line = (l) => { let p = '', gap = true; l.forEach((v, i) => { if (v === null) { gap = true; return; } p += `${gap ? 'M' : 'L'}${x(i).toFixed(1)} ${y(v).toFixed(1)}`; gap = false; }); return p; };
  const g = svg('svg', { viewBox: `0 0 ${W} ${H}`, preserveAspectRatio: 'none', role: 'img', 'aria-label': 'Download and upload over the last minutes' });
  const words = [];
  for (const part of [0, .5, 1]) {
    g.append(svg('line', { class: 'g', x1: left, x2: W - right, y1: y(limit / 8 * part), y2: y(limit / 8 * part) }));
    words.push([W - right + 6, y(limit / 8 * part) + 4, part ? speed(limit / 8 * part).replace('.0 ', ' ').replace('bit/s', '') : '0']);
  }
  words.push([left, H - 5, lasts(n) + ' ago'], [W - right - 24, H - 5, 'now']);
  g.append(svg('path', { d: line(d), stroke: 'var(--down)' }), svg('path', { d: line(u), stroke: 'var(--up)' }));
  const cross = svg('line', { class: 'cross', y1: topY, y2: H - bottom, visibility: 'hidden' });
  g.append(cross);
  for (const [tx, ty, t] of words) g.append(svg('text', { x: tx, y: ty }, t));
  g.addEventListener('pointermove', (e) => {
    const r = g.getBoundingClientRect(), i = Math.max(0, Math.min(n - 1, Math.round(((e.clientX - r.left) / r.width * W - left) / (W - left - right) * (n - 1))));
    cross.setAttribute('x1', x(i)), cross.setAttribute('x2', x(i)), cross.setAttribute('visibility', 'visible');
    $('tip').replaceChildren(el('div', { className: 'dim' }, n - 1 - i ? lasts(n - 1 - i) + ' ago' : 'now'), el('div', {}, 'Download ' + (d[i] === null ? '-' : speed(d[i]))), el('div', {}, 'Upload ' + (u[i] === null ? '-' : speed(u[i]))));
    $('tip').hidden = false;
    $('tip').style.left = Math.min(e.clientX + 14, innerWidth - 170) + 'px', $('tip').style.top = e.clientY + 14 + 'px';
  });
  g.addEventListener('pointerleave', () => { $('tip').hidden = true; cross.setAttribute('visibility', 'hidden'); });
  box.append(g);
  return box;
}
const legend = () => el('div', { className: 'legend' }, el('span', {}, el('i', { style: 'background: var(--down)' }), 'Download'), el('span', {}, el('i', { style: 'background: var(--up)' }), 'Upload'));

// ---------- parts of pages ----------

const leftText = (r) => (r.left ? 'for ' : '') + r.left_text;
const homeNote = () => status.remote.open && el('div', { className: 'notice warn' }, icon('globe'), el('span', {}, 'Open from home ' + leftText(status.remote)), el('button', { onclick: async () => {
  const a = await ask({ do: 'remote_switch', on: false });
  toast(a.ok ? 'Closed' : a.error, !a.ok);
  await refresh(true);
  draw();
} }, 'Close it'));
// Access from home, through Tailscale.
function homeSection(r, machines) {
  if (!r.ok) return null;
  const code = (t) => el('pre', { className: 'scroll' }, t), known = machines.filter((m) => m.ip && m.network);
  const options = [['', 'Choose...'], ...known.map((m) => ['m' + m.mac, nameOf(m) + ', ' + m.ip]), ...config.networks.map((n) => ['n' + n.id, `All of ${n.name}, ${n.address}`]), ['p', 'One port of a machine']];
  const what = choice('Share', '', options), door = { ip: text('Machine', '', { placeholder: '192.168.10.20' }), port: number('Its port', ''), at: number('Port at the Zero', ''), udp: check('UDP', false) }, box = grid(door);
  box.hidden = true;
  what.input.addEventListener('change', () => { box.hidden = what.get() !== 'p'; });
  const hours = choice('Close by itself after', String(config.remote.hours), [['1', '1 hour'], ['4', '4 hours'], ['8', '8 hours'], ['24', '1 day'], ['168', '1 week'], ['0', 'Never, I close it']]), keep = check('Open again after a restart of the Zero', config.remote.keep);
  const steps = { install: [el('p', {}, 'Install Tailscale on the Zero and at home, from tailscale.com/download.')], login: [el('p', {}, r.text + '. In a terminal on the Zero:'), code('sudo tailscale up')],
    allow: [el('p', {}, 'Tailscale lets only the administrator change what is shared. In a terminal on the Zero, either only for this list:'), code(r.command), el('p', {}, 'or for good. ZeroRouter then does it by itself and takes it back when you close the access, but every program of your user on the Zero can then change Tailscale\'s settings:'), code('sudo tailscale set --operator=$USER')],
    approve: [el('p', {}, 'One step is left, only the first time: open ', el('a', { href: 'https://console.tailscale.com/admin/machines', target: '_blank', rel: 'noreferrer' }, 'your machines in Tailscale'), `, then the menu of ${r.name.split('.')[0] || 'the Zero'}, "Edit subnet routes", tick the new entries and save.`)] }[r.step] || [];
  const away = config.networks.map((n) => [n, text(n.name + ' (' + n.address + ')', n.away, { placeholder: `10.77.${n.id}.0/${n.address.split('/')[1]}` })]);
  return section('Access from home', 'Reach machines behind this Zero from anywhere, through your own Tailscale network. Only what is in the list can be reached.',
    el('div', { className: 'notice' + (r.on && r.step !== 'ready' ? ' warn' : '') }, icon(r.on ? 'globe' : 'power'), el('span', {}, r.step === 'ready' ? 'Open ' + leftText(r) : r.text), el('button', { onclick: async () => {
      const a = await ask({ do: 'remote_switch', on: !r.on });
      toast(!a.ok ? a.error : a.on ? 'Opened' : 'Closed', !a.ok);
      await refresh(true);
      draw();
    } }, r.on ? 'Close it' : 'Open it')), ...steps,
    r.shares.length > 0 && table(['Shared', 'Address at home', ''], r.shares.map((s) => el('tr', {}, el('td', {}, dot(s.ready ? 'good' : ''), s.name), el('td', {}, s.reach), el('td', { className: 'fit' }, el('button', { className: 'remove', 'aria-label': 'Stop sharing ' + s.name, onclick: () => save((c) => { c.remote.shares = c.remote.shares.filter((x) => !(x.net === s.net && x.ip === s.ip && x.port === s.port && x.udp === s.udp)); }, 'Removed') }, 'Remove'))))),
    what.node, box, el('div', { className: 'row' }, el('button', { className: 'quiet', onclick: () => {
      const w = what.get();
      if (!w) return toast('Choose what to share', true);
      if (w[0] === 'n' && !confirm('Everybody in your Tailscale network can then reach every machine in it. Share it?')) return;
      return save((c) => {
        if (w === 'p') { const s = { net: 0 }; take(door, s); c.remote.shares.push(s); } else if (w[0] === 'n') c.remote.shares.push({ net: Number(w.slice(1)) });
        else {
          // The machine keeps this address, so that another one can't take its place.
          const m = known.find((x) => x.mac === w.slice(1)), old = c.machines.find((x) => x.mac === m.mac);
          if (!old) c.machines.push({ mac: m.mac, name: '', ip: m.ip, blocked: false }); else if (!old.ip) old.ip = m.ip;
          c.remote.shares.push({ ip: m.ip });
        }
      }, 'Shared');
    } }, 'Share it')),
    more(el('div', { className: 'grid' }, hours.node, keep.node), config.advanced && [el('p', {}, 'Does home use the same addresses? Give the network other ones for the way from home:'), el('div', { className: 'grid' }, away.map(([, f]) => f.node))],
      r.routes && el('p', { className: 'dim' }, 'A Linux computer at home needs this once: sudo tailscale set --accept-routes'), r.key_ends && el('p', { className: 'dim' }, `The Zero's Tailscale sign-in ends on ${r.key_ends}. For a Zero that stays on site, switch key expiry off in Tailscale.`),
      el('button', { onclick: () => save((c) => { c.remote.hours = Number(hours.get()); c.remote.keep = keep.get(); if (c.remote.keep) c.boot = true; if (c.advanced) for (const [n, f] of away) c.networks.find((x) => x.id === n.id).away = f.get(); }) }, 'Save')));
}

const hintFixes = { setup: () => go('Set up'), wifi: () => go('Set up') };
function notices() {
  return [...status.problems.map((p) => el('div', { className: 'notice warn' }, icon('warn'), el('span', {}, p))),
    ...status.hints.map((h) => el('div', { className: 'notice' }, icon('bulb'), el('span', {}, h.text), h.fix && el('button', { onclick: async () => {
      if (hintFixes[h.id]) return hintFixes[h.id]();
      const a = await ask({ do: 'fix', id: h.id });
      toast(a.ok ? 'Done' : a.error, !a.ok);
      await refresh(true);
      draw();
    } }, h.fix)))];
}

function faceplate() {
  return el('div', { className: 'plate' }, status.ports.filter((p) => !p.vlan).map((p) => {
    const vlans = status.ports.filter((v) => v.vlan && v.key.startsWith(p.key + '/')).length;
    const link = p.wifi ? p.here && p.address !== '' : p.cable;
    return el('button', { className: 'port', onclick: () => portDrawer(p) }, el('span', { className: 'socket ' + (!p.here ? 'gone' : !link ? '' : !p.wifi && p.speed < 1000 ? 'slow' : 'link') }, icon(p.wifi ? 'wifi' : p.built_in ? 'ports' : 'usb')),
      el('b', {}, p.label), el('span', { className: 'job' + (p.job ? '' : ' free') }, jobName(p.job)),
      el('span', { className: 'dim' }, !p.here ? 'not plugged in' : p.wifi ? p.network || 'ready' : p.cable ? (p.speed >= 1000 ? p.speed / 1000 + ' Gbit/s' : p.speed + ' Mbit/s') : 'no cable', vlans ? `, ${vlans} VLAN${vlans > 1 ? 's' : ''}` : ''),
      el('span', { className: 'dim' }, p.in + p.out > 100 ? '↓ ' + speed(p.in) : '\u00a0'));
  }));
}

function takePort(c, key) {
  if (c.out.port === key) c.out.port = '';
  if (c.out.backup === key) c.out.backup = '';
  for (const n of c.networks) n.ports = n.ports.filter((k) => k !== key);
}

function portDrawer(p) {
  const jobs = [['', 'Not used'], ['out', 'Internet side'], ['backup', 'Backup internet'], ...config.networks.map((n) => [String(n.id), n.name])];
  const job = choice('Job', p.job, jobs), h = config.hotspots.find((x) => x.port === p.key) || { name: 'ZeroRouter', password: newPassword(), five: false, channel: 0, hidden: false };
  const spot = { name: text('Wi-Fi name', h.name), password: text('Password, 8 characters or more', h.password), channel: number('Channel, 0 for automatic', h.channel), five: check('5 GHz', h.five), hidden: check('Hide the name', h.hidden) };
  const join = { wifi_name: text('Wi-Fi to join', config.out.wifi_name, { placeholder: p.network || 'the one the Zero is in' }), wifi_password: text('Its password', config.out.wifi_password, { type: 'password' }) };
  const found = el('div', { className: 'chips' }), box = el('div', {});
  const look = el('button', { className: 'quiet', onclick: async () => {
    look.disabled = true;
    const a = await ask({ do: 'scan', port: p.key });
    look.disabled = false;
    found.replaceChildren(...(a.ok ? a.networks.map((n) => el('button', { className: 'chip quiet', onclick: () => { join.wifi_name.input.value = n.name; join.wifi_password.input.value = ''; join.wifi_password.input.focus(); } }, `${n.name}, ${n.signal}%`)) : [a.error]));
  } }, 'Look for Wi-Fi networks');
  const show = () => box.replaceChildren(...(!p.wifi || !job.get() ? [] : job.get() === 'out' || job.get() === 'backup' ? [grid(join), look, found] : p.ap === 0 ? [el('p', {}, 'This Wi-Fi can only join others. It can\'t be a hotspot.')] : [grid(spot), p.built_in && el('p', {}, 'As a hotspot it leaves the Wi-Fi it is in now.')].filter(Boolean)));
  job.input.addEventListener('change', show);
  show();
  const id = number('VLAN number', '');
  openDrawer(p.label, facts([['Device', p.model], ['Driver', p.driver], ['Interface', p.iface], ['Hardware address', p.wifi ? '' : p.key.split('/')[0]], ['Address', p.address], ['Wi-Fi', p.network], ['Speed', p.speed && !p.wifi ? p.speed + ' Mbit/s' : ''], ['In', p.here ? speed(p.in) : ''], ['Out', p.here ? speed(p.out) : ''], ['Can be a hotspot', !p.wifi || p.ap === undefined || p.ap < 0 ? '' : p.ap ? 'yes' : 'no'], ['5 GHz', p.wifi && p.five !== undefined ? (p.five ? 'yes' : 'no') : '']]),
    job.node, box, el('p', { className: 'dim' }, 'Changing the port you are connected through can cut off this page.'),
    el('div', { className: 'row' }, el('button', { onclick: () => save((c) => {
      const j = job.get();
      takePort(c, p.key);
      if (j === 'out' || j === 'backup') { c.out[j === 'out' ? 'port' : 'backup'] = p.key; if (p.wifi) take(join, c.out); } else if (j) {
        if (p.wifi) { const s = { port: p.key }; take(spot, s); c.hotspots = [...c.hotspots.filter((x) => x.port !== p.key), s]; }
        c.networks.find((n) => String(n.id) === j).ports.push(p.key);
      }
    }) }, 'Save'),
    p.vlan > 0 && el('button', { className: 'remove', onclick: () => save((c) => { takePort(c, p.key); c.vlans = c.vlans.filter((v) => v !== p.key); }, 'VLAN removed') }, 'Remove this VLAN')),
    !p.wifi && !p.vlan && config.advanced && [el('h2', { style: 'margin-top: 24px' }, 'Add a VLAN'), el('p', {}, 'A tagged VLAN on this port acts like a port of its own.'), id.node, el('div', { className: 'row' }, el('button', { className: 'quiet', onclick: () => save((c) => { c.vlans.push(p.key + '/' + id.get()); }, 'VLAN added') }, 'Add'))]);
}

function machineDrawer(m) {
  const f = { name: text('Name', m.name, { placeholder: m.own_name || 'no name' }), ip: text('Fixed address', m.fixed, { placeholder: m.ip || 'any free one' }), blocked: check('Block: it gets nothing through the Zero', m.blocked) };
  const said = el('p', {});
  openDrawer(nameOf(m), facts([['Now', m.here ? 'here' : 'not here'], ['Address', m.ip], ['Hardware address', m.mac], ['Maker', m.maker], ['Calls itself', m.own_name], ['Network', config.networks.find((n) => n.id === m.network)?.name], ['First seen', m.first ? day(m.first) : ''], ['Downloaded', m.down ? size(m.down) : ''], ['Uploaded', m.up ? size(m.up) : '']]),
    f.name.node, el('div', { style: 'height: 10px' }), f.ip.node, el('div', { style: 'height: 12px' }), f.blocked.node,
    el('div', { className: 'row' }, el('button', { onclick: () => save((c) => {
      c.machines = c.machines.filter((x) => x.mac !== m.mac);
      const n = { mac: m.mac };
      take(f, n);
      if (n.name || n.ip || n.blocked) c.machines.push(n);
    }) }, 'Save'),
    m.ip && el('button', { className: 'quiet', onclick: async () => { said.textContent = 'Asking...'; const a = await ask({ do: 'ping', to: m.ip }); said.textContent = !a.ok ? a.error : a.answers ? 'It answers' + (/= [\d.]+\/([\d.]+)/.exec(a.text) ? ' in ' + /= [\d.]+\/([\d.]+)/.exec(a.text)[1] + ' ms' : '') : 'It does not answer'; } }, 'Ping'),
    !m.here && el('button', { className: 'quiet', onclick: async () => { const a = await ask({ do: 'wake', mac: m.mac }); said.textContent = a.ok ? 'Called. The machine needs Wake on LAN switched on.' : a.error; } }, 'Wake it up')),
    said, el('p', { className: 'dim' }, 'A fixed address counts from the machine\'s next DHCP request on.'));
}

const eventIcon = { internet: 'globe', port: 'ports', power: 'power', new: 'machines', joined: 'machines' };
const eventList = (events) => (events.length ? el('ul', { className: 'log' }, events.map((e) => el('li', {}, icon(eventIcon[e.kind] || 'events'), el('span', {}, e.text), el('time', {}, clock(e.at))))) : el('p', {}, 'Nothing happened yet.'));

// ---------- pages ----------

const simple = ['Overview', 'Machines', 'Set up', 'Settings'];
const pick = (o, ...keys) => Object.fromEntries(keys.map((k) => [k, o[k]]));
// What few people need stays folded away.
const more = (...parts) => el('details', {}, el('summary', {}, 'More settings'), ...parts);
const look = { Overview: 'overview', Machines: 'machines', 'Set up': 'setup', Settings: 'settings', Ports: 'ports', Networks: 'networks', Rules: 'rules', Routes: 'routes', Events: 'events' };
let search = '', asTable = false;

const pages = {
  async Overview() {
    const [h, m, e] = await Promise.all([ask({ do: 'history' }), ask({ do: 'machines' }), ask({ do: 'events' })]);
    if (!h.ok || !m.ok || !e.ok || !status) return null;
    const o = status.outside, line = h.series.outside || { in: [], out: [] }, on = o.online || {}, here = m.machines.filter((x) => x.here);
    const health = !status.on ? ['Off', ''] : on.state === 'yes' ? ['Online', 'good'] : on.state === 'none' ? ['No answer', 'bad'] : on.state === 'unchecked' ? [o.address ? 'Connected' : 'No address', o.address ? 'good' : 'warn'] : [o.port ? 'Looking' : 'No port', 'warn'];
    const tile = (label, i, big, small, more) => el('div', { className: 'tile' }, el('div', { className: 'label' }, icon(i), label), el('div', { className: 'big' }, big), el('div', { className: 'dim' }, small || '\u00a0'), more);
    const total = (l) => size(l.reduce((a, b) => a + b, 0));
    const busy = [...m.machines].filter((x) => (x.down || 0) + (x.up || 0) > 0).sort((a, b) => b.down + b.up - a.down - a.up).slice(0, 6), most = busy[0] ? busy[0].down + busy[0].up : 1;
    const chart = asTable ? table(['Ago', '>Download', '>Upload'], line.in.map((v, i) => [line.in.length - 1 - i, v, line.out[i]]).filter(([a]) => a % 15 === 0).reverse().map(([a, v, w]) => el('tr', {}, el('td', {}, a ? lasts(a) : 'now'), el('td', { className: 'num' }, speed(v)), el('td', { className: 'num' }, speed(w))))) : trafficChart(line.in, line.out);
    return [homeNote(), ...notices(),
      el('div', { className: 'tiles' },
        tile('Internet', 'globe', [dot(health[1]), health[0]], [on.ms >= 0 && on.state === 'yes' ? on.ms + ' ms' : '', on.since > 0 && status.on ? 'for ' + lasts(on.since) : ''].filter(Boolean).join(', ') || o.label, (on.past || []).length > 1 && spark(on.past)),
        tile('Download', 'down', speed(o.in), line.in.length ? total(line.in) + ' in ' + lasts(line.in.length) : ''), tile('Upload', 'up', speed(o.out), line.out.length ? total(line.out) + ' in ' + lasts(line.out.length) : ''),
        tile('Machines', 'machines', String(here.length), m.machines.length + ' known')),
      el('section', {}, el('div', { className: 'head' }, el('h2', {}, 'Internet traffic'), legend(), el('button', { className: 'link', onclick: () => { asTable = !asTable; draw(); } }, asTable ? 'Show the graph' : 'Show as a table')), chart),
      el('section', {}, el('div', { className: 'head' }, el('h2', {}, 'Your network')), el('div', { className: 'map' },
        el('div', { className: 'node' + (o.address && on.state !== 'none' ? ' on' : '') }, icon(o.wifi ? 'wifi' : 'globe'), el('b', {}, o.label || 'No internet port'), el('span', { className: 'dim' }, o.address.split('/')[0] || '-'), o.on_backup && el('span', { className: 'dim' }, 'backup')),
        el('div', { className: 'wire' + (o.address && on.state !== 'none' ? ' on' : '') }), el('div', { className: 'node own' }, icon('router'), el('b', {}, 'This Zero'), el('span', { className: 'dim' }, status.on ? 'on for ' + lasts(status.since) : 'off')),
        el('div', { className: 'wire' + (status.networks.some((n) => n.machines) ? ' on' : '') }),
        el('div', { className: 'nets' }, status.networks.map((n) => { const own = here.filter((x) => x.network === n.id); return el('div', { className: 'net' }, el('div', { className: 'head', style: 'margin: 0' }, el('span', {}, dot(n.up && n.cables ? 'good' : 'warn'), el('b', {}, n.name), n.guest && ' (guests)'), el('span', { className: 'dim' }, n.address)), el('div', { className: 'chips' }, own.slice(0, 8).map((x) => el('span', { className: 'chip' }, nameOf(x))), own.length > 8 && el('span', { className: 'chip' }, '+' + (own.length - 8)), !own.length && el('span', { className: 'dim' }, 'Nobody here'))); })))),
      el('section', {}, el('div', { className: 'head' }, el('h2', {}, 'Ports'), el('span', { className: 'dim' }, 'Click one to change it')), faceplate()),
      el('div', { className: 'two' },
        section('Who uses the most', '', busy.length ? el('div', { className: 'bars' }, busy.map((x) => el('button', { onclick: () => machineDrawer(x), title: `Down ${size(x.down)}, up ${size(x.up)}` }, el('span', {}, nameOf(x)), el('span', { className: 'dim' }, size(x.down + x.up)), el('span', { className: 'track' }, el('i', { style: `width: ${Math.max(1, (x.down + x.up) / most * 100)}%` }))))) : el('p', {}, 'No traffic yet.')),
        section('What happened', '', eventList(e.events.slice(0, 6))))];
  },

  async Machines() {
    const a = await ask({ do: 'machines' });
    if (!a.ok) return [el('p', {}, a.error)];
    const body = el('div', {}), find = el('input', { value: search, placeholder: 'Search by name, address or maker', 'aria-label': 'Search', oninput: () => { search = find.value; show(); } });
    const show = () => {
      const want = search.toLowerCase(), list = a.machines.filter((m) => [nameOf(m), m.ip, m.mac, m.maker].join(' ').toLowerCase().includes(want)).sort((x, y) => y.here - x.here || (y.down || 0) - (x.down || 0) || nameOf(x).localeCompare(nameOf(y)));
      body.replaceChildren(list.length ? table(['Machine', 'Address', 'Network', '>Now', '>Downloaded', '>Uploaded', ''], list.map((m) => el('tr', { className: 'open', onclick: () => machineDrawer(m) },
        el('td', {}, dot(m.blocked ? 'bad' : m.here ? 'good' : ''), nameOf(m), m.blocked && ' (blocked)', el('div', { className: 'dim' }, m.mac + (m.maker ? ', ' + m.maker : ''))), el('td', {}, m.ip || '-', m.fixed && el('div', { className: 'dim' }, 'fixed')), el('td', {}, config.networks.find((n) => n.id === m.network)?.name || '-'),
        el('td', { className: 'num' }, m.here ? speed(m.down_rate || 0) : '-'), el('td', { className: 'num' }, m.down ? size(m.down) : '-'), el('td', { className: 'num' }, m.up ? size(m.up) : '-'), el('td', { className: 'fit' }, el('button', { className: 'quiet', 'aria-label': 'Open ' + nameOf(m) }, 'Open'))))) : el('p', {}, a.machines.length ? 'Nothing found.' : 'Nobody was seen yet.'));
    };
    pages.Machines.again = async () => { const n = await ask({ do: 'machines' }); if (n.ok) a.machines = n.machines, show(); };
    show();
    const f = { mac: text('Hardware address', '', { placeholder: '00:1b:1b:12:34:56' }), name: text('Name', ''), ip: text('Fixed address', '') };
    return [el('section', {}, find, el('div', { style: 'height: 10px' }), body),
      config.advanced && section('Add a machine by hand', '', grid(f), el('button', { className: 'quiet', onclick: () => save((c) => { const m = { blocked: false }; take(f, m); c.machines.push(m); }, 'Machine added') }, 'Add'))];
  },

  'Set up'() {
    const s = status.suggestion || { from: '', to: [] }, ports = status.ports.filter((p) => p.here && !p.vlan);
    const pick = (type, p, on, note) => el('label', {}, el('input', { type, name: type === 'radio' ? 'from' : 'to', value: p.key, checked: on }), icon(p.wifi ? 'wifi' : p.built_in ? 'ports' : 'usb'), p.label, el('span', { className: 'dim' }, note));
    const asleep = (status.asleep || []).map((a) => el('p', { className: 'dim' }, icon('wifi'), ` USB Wi-Fi ${a.name}: ` + (a.driver ? 'plugged in, but it didn\'t start' : 'no driver on this Zero')));
    const from = el('div', { className: 'pick' }, ports.map((p) => pick('radio', p, p.key === s.from, p.internet ? p.network || 'internet found' : p.wifi ? 'not connected' : p.cable ? 'no internet yet' : 'no cable')));
    const to = el('div', { className: 'pick' }), box = el('div', {}), wifi = el('div', {});
    const old = config.hotspots[0] || {}, spot = { name: text('Wi-Fi name', old.name || 'ZeroRouter'), password: text('Password, 8 characters or more', old.password || newPassword()), five: check('5 GHz: faster, but not as far', old.five) };
    const join = { wifi_name: text('Wi-Fi to join', config.out.wifi_name), wifi_password: text('Its password', config.out.wifi_password, { type: 'password' }) };
    let chosen = new Set(s.to);
    const source = () => ports.find((p) => p.key === from.querySelector('input:checked')?.value);
    const extra = () => box.replaceChildren(...(ports.some((p) => p.wifi && chosen.has(p.key)) ? [el('h2', {}, 'Your hotspot'), grid(spot)] : []));
    const show = () => {
      const f = source();
      if (f) chosen.delete(f.key);
      wifi.replaceChildren(...(f?.wifi ? [el('p', {}, f.internet ? `It is in "${f.network}". Leave this empty to stay there.` : 'Which Wi-Fi shall it join?'), grid(join)] : []));
      to.replaceChildren(...ports.filter((p) => p !== f).map((p) => pick('checkbox', p, chosen.has(p.key), p.wifi ? (p.ap === 0 ? 'can\'t be a hotspot' : 'as a hotspot') : p.cable ? 'cable in' : 'no cable yet')));
      for (const i of to.querySelectorAll('input')) { i.disabled = ports.find((p) => p.key === i.value).ap === 0 && ports.find((p) => p.key === i.value).wifi; i.addEventListener('change', () => { if (i.checked) chosen.add(i.value); else chosen.delete(i.value); extra(); }); }
      extra();
    };
    from.addEventListener('change', show);
    show();
    const step = (n, t) => el('div', { className: 'step' }, el('i', {}, String(n)), el('h2', {}, t));
    return [el('section', {}, step(1, 'Where does the internet come from?'), from, ...asleep, wifi), el('section', {}, step(2, 'Where are your machines?'), to, box),
      el('section', {}, step(3, 'Start'), el('p', { style: 'margin-top: 10px' }, 'The Zero gives your machines addresses and lets them use the internet. Your other settings stay. If you change the port you are connected through, this page can go away.'), el('button', { onclick: async () => {
        const f = source(), r = { do: 'setup', from: f?.key || '', to: [...chosen] };
        if (f?.wifi) take(join, r);
        if (ports.some((p) => p.wifi && chosen.has(p.key))) { r.hotspot = {}; take(spot, r.hotspot); }
        const a = await ask(r);
        if (!a.ok) return toast(a.error, true);
        toast('The router is set up');
        await refresh(true);
        go('Overview');
      } }, 'Set it up'))];
  },

  async Ports() {
    const o = config.out;
    const f = { fixed: check('Fixed address (cable only)', o.fixed), address: text('Address', o.address, { placeholder: '10.0.0.5/24' }), gateway: text('Router', o.gateway), dns: text('Name server', o.dns) };
    const g = { nat: check('Machines share the Zero\'s address (NAT)', o.nat), main: check('The Zero itself uses this internet too', o.main), ssh: check('SSH to the Zero from this side', o.ssh) };
    const state = (p) => (!p.here ? 'not plugged in' : p.wifi ? (p.address ? 'connected' : 'ready') : p.cable ? p.speed + ' Mbit/s' : 'no cable');
    return [section('Ports', 'Click one to change its job. Green: a fast cable, orange: 100 Mbit/s or less.', faceplate()),
      section('All ports and VLANs', '', table(['Port', 'Link', 'Address', 'Job', '>In', '>Out'], status.ports.map((p) => el('tr', { className: 'open', onclick: () => portDrawer(p) }, el('td', {}, dot(p.cable && p.here ? 'good' : ''), p.label, el('div', { className: 'dim' }, [p.model, p.driver, p.iface].filter(Boolean).join(', '))), el('td', {}, state(p)), el('td', {}, p.address || '-'), el('td', {}, jobName(p.job)), el('td', { className: 'num' }, speed(p.in)), el('td', { className: 'num' }, speed(p.out)))))),
      section('Internet side', 'Without a fixed address the Zero gets one by DHCP. For a backup, give a second port the job "Backup internet".', grid(f), more(grid(g)), el('div', { className: 'row' }, el('button', { onclick: () => save((c) => { take(f, c.out); take(g, c.out); }) }, 'Save')))];
  },

  Networks() {
    const list = config.networks.map((n) => {
      const a = { name: text('Name', n.name), address: text('Address of the Zero', n.address), first: text('First address by DHCP', n.first, { placeholder: 'automatic' }), last: text('Last address by DHCP', n.last, { placeholder: 'automatic' }), limit: number('Download limit in Mbit/s, 0 for none', n.limit), limit_up: number('Upload limit in Mbit/s, 0 for none', n.limit_up) };
      const b = { dhcp: check('Hand out addresses (DHCP)', n.dhcp), internet: check('Machines may use the internet side', n.internet), guest: check('For guests: only the internet', n.guest), reach: check('Machines may reach the other networks', n.reach), open: check('The internet side may reach the machines', n.open), no_gateway: check('Machines have no router set', n.no_gateway) };
      const s = status.networks.find((x) => x.id === n.id);
      return section(n.name, s && `${s.machines} machine${s.machines === 1 ? '' : 's'} here, ${n.ports.length} port${n.ports.length === 1 ? '' : 's'}`, grid(pick(a, 'name', 'address')), grid(pick(b, 'dhcp', 'internet', 'guest')),
        more(grid(pick(a, 'first', 'last', 'limit', 'limit_up')), grid(pick(b, 'reach', 'open', 'no_gateway'))), el('div', { className: 'row' },
        el('button', { onclick: () => save((c) => { const x = c.networks.find((y) => y.id === n.id); take(a, x); take(b, x); }) }, 'Save'),
        el('button', { className: 'remove', onclick: () => confirm('Remove ' + n.name + '?') && save((c) => { c.networks = c.networks.filter((x) => x.id !== n.id); }, 'Network removed') }, 'Remove')));
    });
    return [...list, el('div', { className: 'row' }, el('button', { className: 'quiet', onclick: () => save((c) => {
      const id = [1, 2, 3, 4, 5, 6, 7, 8, 9].find((i) => !c.networks.some((n) => n.id === i));
      const net = [10, 20, 30, 40, 50, 60, 70, 80, 90].find((i) => !c.networks.some((n) => n.address.startsWith(`192.168.${i}.`)));
      c.networks.push({ id, name: 'Network ' + id, address: `192.168.${net}.1/24`, ports: [] });
    }, 'Network added') }, 'Add a network'))];
  },

  async Events() {
    const a = await ask({ do: 'events' });
    return [section('What happened', 'The last 100 events since the router\'s service started.', a.ok ? eventList(a.events) : el('p', {}, a.error))];
  },

  Rules() {
    // One editable list: `fields` makes the inputs of one row, `key` is its place in the settings.
    const editor = (title, text_, key, heads, fields) => {
      const line = (v, i) => {
        const f = fields(v);
        return el('tr', {}, Object.values(f).map((x, k) => cell(x, heads[k])), el('td', { className: 'fit' }, i < 0
          ? el('button', { className: 'quiet', onclick: () => save((c) => { const n = {}; take(f, n); fix(n); c[key].push(n); }, 'Added') }, 'Add')
          : [el('button', { className: 'quiet', onclick: () => save((c) => { const n = {}; take(f, n); fix(n); c[key][i] = n; }) }, 'Save'), ' ',
            el('button', { className: 'remove', onclick: () => save((c) => { c[key].splice(i, 1); }, 'Removed') }, 'Remove')]));
      };
      const fix = (n) => { if ('udp' in n) n.udp = n.udp === 'udp'; };
      return section(title, text_, table([...heads, ''], [...config[key].map(line), line({}, -1)]));
    };
    return [
      editor('Port forwards', 'A port on the internet side leads to one machine.', 'forwards', ['Name', 'Kind', 'Port', 'Machine', 'Its port'],
        (v) => ({ name: text('', v.name), udp: choice('', v.udp ? 'udp' : 'tcp', [['tcp', 'TCP'], ['udp', 'UDP']]), port: number('', v.port || ''), ip: text('', v.ip), to: number('', v.to || '') })),
      editor('1:1 addresses', 'Every address outside stands for one machine inside. Good for several machines with the same built-in addresses. One address, or a whole network like 10.0.50.0/24.', 'maps', ['Outside', 'Inside'],
        (v) => ({ outside: text('', v.outside), inside: text('', v.inside) })),
      editor('Names', 'The Zero answers these names for the machines.', 'names', ['Name', 'Address'], (v) => ({ name: text('', v.name), ip: text('', v.ip) })),
    ];
  },

  async Routes() {
    const a = await ask({ do: 'routes' });
    const d = config.dyn;
    const f = { protocol: choice('Protocol', d.protocol, [['off', 'Off'], ['ospf', 'OSPF'], ['bgp', 'BGP'], ['rip', 'RIP']]) };
    const g = { announce: check('Announce the networks behind the Zero', d.announce), inside: check('Look for neighbours behind the Zero too', d.inside) };
    const per = {
      ospf: { area: text('Area', d.area), key: text('Key, empty for none', d.key), hello: number('Hello, seconds', d.hello), dead: number('Dead, seconds', d.dead) },
      bgp: { own_as: number('Own AS', d.own_as), peer: text('Neighbour', d.peer), peer_as: number('Neighbour\'s AS', d.peer_as), key: text('Key, empty for none', d.key) },
      rip: { key: text('Key, empty for none', d.key) },
    };
    const box = el('div', {});
    const show = () => box.replaceChildren(...(per[f.protocol.get()] ? [grid(per[f.protocol.get()]), grid(g)] : []));
    f.protocol.input.addEventListener('change', show);
    show();
    const to = text('', '', { placeholder: '10.20.0.0/16' }), via = text('', '', { placeholder: '192.168.10.2' });
    return [
      section('Fixed routes', '', table(['Network', 'Next router', ''], [...config.routes.map((r, i) => el('tr', {}, el('td', {}, r.to), el('td', {}, r.via), el('td', { className: 'fit' }, el('button', { className: 'remove', onclick: () => save((c) => { c.routes.splice(i, 1); }, 'Route removed') }, 'Remove')))),
        el('tr', {}, cell(to, 'Network'), cell(via, 'Next router'), el('td', { className: 'fit' }, el('button', { className: 'quiet', onclick: () => save((c) => { c.routes.push({ to: to.get(), via: via.get() }); }, 'Route added') }, 'Add')))])),
      section('Routing protocol', 'By FRRouting. It has to be installed on the Zero once: sudo /usr/share/zerorouter/setup-frr', a.note && el('p', { className: 'problem' }, a.note), grid(f), box,
        el('button', { onclick: () => save((c) => { take(f, c.dyn); const p = per[f.protocol.get()]; if (p) { take(p, c.dyn); take(g, c.dyn); } }) }, 'Save'),
        a.ok && a.neighbours.length > 0 && table(['Neighbour', 'State'], a.neighbours.map((n) => el('tr', {}, el('td', {}, dot(n.good ? 'good' : 'warn'), n.who), el('td', {}, n.state))))),
      section('Routes in use', '', table(['Network', 'Next router', 'Port', 'From'], (a.routes || []).map((r) => el('tr', {}, el('td', {}, r.to), el('td', {}, r.via || '-'), el('td', {}, r.dev), el('td', {}, r.how))))),
    ];
  },

  async Settings() {
    const [r, m] = await Promise.all([ask({ do: 'remote' }), ask({ do: 'machines' })]);
    const servers = [['', 'Of the internet side'], ['9.9.9.9, 149.112.112.112', 'Quad9, blocks malware'], ['1.1.1.1, 1.0.0.1', 'Cloudflare'], ['1.1.1.3, 1.0.0.3', 'Cloudflare for families'], ['own', 'My own']];
    const known = servers.some(([v]) => v === config.dns), dns = choice('Name servers', known ? config.dns : 'own', servers), own = text('My own, one to three addresses', known ? '' : config.dns, { placeholder: '9.9.9.9' });
    const boot = check('Start with the Zero', config.boot), more = { probe: check('Look every 30 seconds whether the internet answers (1.1.1.1)', config.probe), tailnet: check('My Tailscale network may reach the machines', config.tailnet) };
    const show = () => { own.node.hidden = dns.get() !== 'own'; };
    dns.input.addEventListener('change', show);
    show();
    const w = { port: number('Port of this page', config.web.port), outside: check('Open this page to the internet side', config.web.outside), tailscale: check('Open this page to my Tailscale network', config.web.tailscale) };
    const p = text('New password, 8 characters or more', '', { type: 'password', autocomplete: 'new-password' }), q = text('Again', '', { type: 'password', autocomplete: 'new-password' });
    const rules = el('pre', { className: 'scroll dim' }), file = el('input', { type: 'file', accept: '.json', hidden: true, 'aria-label': 'Backup file', onchange: async () => {
      let c;
      try { c = JSON.parse(await file.files[0].text()); } catch (e) { return toast('This is not a backup of ZeroRouter', true); }
      if (!c || !Array.isArray(c.networks) || !c.out) return toast('This is not a backup of ZeroRouter', true);
      if (!confirm('Replace all settings by the ones in this file?')) return;
      save((now) => { const { revision, web } = now; for (const k of Object.keys(now)) delete now[k]; Object.assign(now, c, { revision, web: { ...c.web, on: web.on } }); }, 'Settings restored');
    } });
    return [
      section('Router', '', el('div', { className: 'grid' }, dns.node, own.node), el('div', { className: 'grid' }, boot.node, config.advanced && Object.values(more).map((f) => f.node)), el('button', { onclick: () => save((c) => { c.boot = boot.get(); c.dns = dns.get() === 'own' ? own.get() : dns.get(); if (c.advanced) take(more, c); }) }, 'Save')),
      config.advanced && section('This page', 'It is not encrypted, so open it only to networks you trust.', grid(w), el('button', { onclick: () => save((c) => take(w, c.web)) }, 'Save')),
      homeSection(r, m.machines || []),
      section('Password', 'Signs out everybody else.', grid({ p, q }), el('button', { onclick: async () => {
        if (p.input.value !== q.input.value) return toast('The two passwords differ', true);
        const a = await ask({ do: 'password', password: p.input.value });
        toast(a.ok ? 'Password changed' : a.error, !a.ok);
        if (a.ok) p.input.value = q.input.value = '';
      } }, 'Change')),
      section('Backup', 'All settings in one file. It has the passwords of your Wi-Fi in it, but not the one of this page.', el('div', { className: 'row' }, el('button', { className: 'quiet', onclick: async () => {
        const a = await ask({ do: 'config' });
        if (!a.ok) return toast(a.error, true);
        const url = URL.createObjectURL(new Blob([JSON.stringify(a.config, null, 2)], { type: 'application/json' }));
        el('a', { href: url, download: 'zerorouter-settings.json' }).click();
        setTimeout(() => URL.revokeObjectURL(url), 10000);
      } }, 'Save a backup'), el('button', { className: 'quiet', onclick: () => file.click() }, 'Restore'), file)),
      config.advanced && section('Firewall rules', 'As the Zero uses them (nftables).', el('button', { className: 'quiet', onclick: async () => { const a = await ask({ do: 'rules' }); rules.textContent = a.ok ? a.text : a.error; } }, 'Show'), rules),
      el('p', { className: 'dim' }, 'ZeroRouter ' + status.version),
    ];
  },
};

// ---------- frame ----------

const order = ['Overview', 'Machines', 'Ports', 'Networks', 'Rules', 'Routes', 'Events', 'Set up', 'Settings'];
function go(name) { tab = name; frame(); draw(); scrollTo(0, 0); }
function frame() {
  const names = order.filter((n) => config.advanced || simple.includes(n));
  if (!names.includes(tab)) tab = 'Overview';
  $('title').textContent = tab;
  $('state').replaceChildren(dot({ on: 'good', off: '', waiting: 'warn', problem: 'bad' }[status.state] || ''), status.text);
  $('power').textContent = status.on ? 'Switch off' : 'Switch on';
  $('power').className = status.on ? 'stop' : '';
  if ($('tabs').dataset.now !== tab + names.length) {
    $('tabs').dataset.now = tab + names.length;
    $('tabs').replaceChildren(...names.map((name) => el('button', Object.assign({ onclick: () => go(name) }, name === tab ? { 'aria-current': 'page' } : {}), icon(look[name]), name)));
    const mode = (label, on) => el('button', { 'aria-pressed': String(config.advanced === on), onclick: () => config.advanced !== on && save((c) => { c.advanced = on; }, on ? 'Everything is shown' : 'Only what most people need') }, label);
    $('mode').replaceChildren(el('div', { className: 'switch', role: 'group', 'aria-label': 'How much to show' }, mode('Simple', false), mode('Advanced', true)));
  }
}
let drawing = 0;
async function draw() {
  const mine = ++drawing, nodes = await pages[tab]();
  if (mine === drawing && status && nodes) $('main').replaceChildren(...nodes.filter(Boolean)), $('tip').hidden = true;
}
async function refresh(all) {
  if (all) { const c = await ask({ do: 'config' }); if (c.ok) config = c.config; }
  const a = await ask({ do: 'status' });
  if (a.ok && a.revision !== config?.revision && !all) return refresh(true);
  if (a.ok) status = a, frame();
  else if (a.lost && status) $('state').replaceChildren(dot('bad'), a.error);
  return a.ok;
}
async function start() {
  const a = await ask({ do: 'config' });
  if (!a.ok) return a.lost && toast(a.error, true);
  config = a.config;
  if (!await refresh()) return;
  $('top').hidden = $('side').hidden = false;
  clearInterval(timer);
  let busy = false;
  timer = setInterval(async () => {
    if (document.hidden || busy) return;
    busy = true;
    // What somebody may be typing in is left alone, and so is a graph that somebody looks at.
    if (await refresh() && $('drawer').hidden && $('tip').hidden) { if (tab === 'Overview') await draw(); else if (tab === 'Machines') await pages.Machines.again?.(); }
    busy = false;
  }, 2500);
  draw();
}
function showLogin() {
  clearInterval(timer);
  closeDrawer();
  status = config = null;
  $('top').hidden = $('side').hidden = true;
  const p = text('Password', '', { type: 'password', autocomplete: 'current-password' });
  $('main').replaceChildren(el('form', { className: 'login', onsubmit: async (e) => {
    e.preventDefault();
    const a = await ask({ do: 'login', password: p.input.value });
    if (a.ok) return start();
    toast(a.error, true);
    p.input.select();
  } }, section('ZeroRouter', 'Sign in with the password shown or set on the Zero.', p.node, el('div', { className: 'row' }, el('button', { type: 'submit' }, 'Sign in')))));
  p.input.focus();
}
$('power').addEventListener('click', async () => {
  const on = !status.on;
  if (!on && !confirm('Switch the router off? The machines lose their network, and this page closes until you switch it on again on the Zero.')) return;
  $('state').replaceChildren(dot('warn'), on ? 'Switching on...' : 'Switching off...');
  const a = await ask({ do: 'switch', on });
  if (!a.ok) toast(a.error, true);
  refresh();
});
$('logout').addEventListener('click', async () => { await ask({ do: 'logout' }); showLogin(); });
const theme = (name) => { document.documentElement.dataset.theme = name; try { localStorage.theme = name; } catch (e) { /* not kept */ } };
let stored = '';
try { stored = localStorage.theme; } catch (e) { /* private window */ }
theme(stored === 'light' || stored === 'dark' ? stored : matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark');
$('theme').append(icon('sun'));
$('theme').addEventListener('click', () => theme(document.documentElement.dataset.theme === 'light' ? 'dark' : 'light'));
$('brand').append(icon('router'), 'ZeroRouter');
start();
