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
const copy = (v) => JSON.parse(JSON.stringify(v));
const section = (title, text, ...rest) => el('section', {}, el('h2', {}, title), text && el('p', {}, text), ...rest);
const table = (heads, rows) => el('div', { className: 'scroll' }, el('table', {}, el('thead', {}, el('tr', {}, heads.map((h) => el('th', {}, h)))), el('tbody', {}, rows)));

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
  await refresh();
  draw();
  return true;
}

// ---------- fields ----------

const text = (label, value, more) => { const i = el('input', Object.assign({ value: value ?? '', spellcheck: false, autocomplete: 'off' }, more)); return { node: el('label', {}, label, i), get: () => i.value.trim(), input: i }; };
const number = (label, value) => { const f = text(label, value, { inputMode: 'numeric' }); return { node: f.node, input: f.input, get: () => (/^\d{1,10}$/.test(f.input.value.trim()) ? Number(f.input.value) : 0) }; };
const check = (label, value) => { const i = el('input', { type: 'checkbox', checked: !!value }); return { node: el('label', { className: 'check' }, i, label), get: () => i.checked, input: i }; };
const choice = (label, value, options) => { const s = el('select', {}, options.map(([v, t]) => el('option', { value: v, selected: v === value }, t))); return { node: el('label', {}, label, s), get: () => s.value, input: s }; };
const grid = (fields) => el('div', { className: 'grid' }, Object.values(fields).map((f) => f.node));
const take = (fields, into) => { for (const [k, f] of Object.entries(fields)) into[k] = f.get(); };
const cell = (field, name) => { field.input.setAttribute('aria-label', name); return el('td', {}, field.input); };

// ---------- pages ----------

const speed = (v) => { const b = v * 8; return b >= 1e6 ? (b / 1e6).toFixed(1) + ' Mbit/s' : b >= 1000 ? Math.round(b / 1000) + ' kbit/s' : '0'; };
const dot = (kind) => el('span', { className: 'dot ' + kind });
const wifiKey = (key) => !key.includes(':');

const pages = {
  Overview() {
    const o = status.outside;
    const online = o.address !== '';
    return [
      ...status.problems.map((p) => el('p', { className: 'problem' }, p)),
      section('Internet side', o.port ? o.label : 'No port chosen',
        o.port && table(['Address', 'Router', 'Name servers', 'In', 'Out'], [el('tr', {}, el('td', {}, dot(online ? 'good' : 'warn'), online ? o.address : 'none yet'), el('td', {}, o.gateway || '-'), el('td', {}, o.dns.join(', ') || '-'), el('td', {}, speed(o.in)), el('td', {}, speed(o.out)))])),
      section('Networks behind the Zero', '',
        table(['Network', 'Address', 'Cables', 'Addresses by DHCP', 'Machines', 'To them', 'From them'], status.networks.map((n) => el('tr', {},
          el('td', {}, dot(n.up ? 'good' : 'warn'), n.name), el('td', {}, n.address), el('td', {}, n.cables + ' of ' + n.ports), el('td', {}, { on: 'on', off: 'off', other: 'another server is there', looking: 'checking' }[n.dhcp]),
          el('td', {}, String(n.machines)), el('td', {}, speed(n.out)), el('td', {}, speed(n.in)))))),
    ];
  },

  Ports() {
    const jobs = [['', 'Not used'], ['out', 'Internet side'], ...config.networks.map((n) => [String(n.id), n.name])];
    const rows = status.ports.map((p) => {
      const pick = choice('', p.job, jobs);
      pick.input.setAttribute('aria-label', 'Job of ' + p.label);
      pick.input.addEventListener('change', async () => {
        const job = pick.get();
        if (p.wifi && job && job !== 'out' && !config.hotspots.some((h) => h.port === p.key)) { draw(); return toast('Set up the hotspot on the Networks page first', true); }
        if (!await save((c) => {
          if (c.out.port === p.key) c.out.port = '';
          for (const n of c.networks) n.ports = n.ports.filter((k) => k !== p.key);
          if (job === 'out') c.out.port = p.key;
          else if (job) c.networks.find((n) => String(n.id) === job).ports.push(p.key);
        })) draw();
      });
      return el('tr', {}, el('td', {}, dot(p.cable ? 'good' : ''), p.label, el('div', { className: 'dim' }, [p.model, p.iface].filter(Boolean).join(', '))),
        el('td', {}, !p.here ? 'not plugged in' : p.wifi ? (p.cable ? 'connected' : 'ready') : p.cable ? p.speed + ' Mbit/s' : 'no cable'), el('td', {}, pick.input),
        el('td', { className: 'fit' }, p.vlan ? el('button', { className: 'remove', onclick: () => save((c) => {
          c.vlans = c.vlans.filter((v) => v !== p.key);
          if (c.out.port === p.key) c.out.port = '';
          for (const n of c.networks) n.ports = n.ports.filter((k) => k !== p.key);
        }, 'VLAN removed') }, 'Remove') : null));
    });
    const wired = status.ports.filter((p) => !p.wifi && !p.vlan);
    const on = choice('Port', wired[0]?.key, wired.map((p) => [p.key, p.label])), id = number('VLAN number', '');
    const o = config.out;
    const f = { fixed: check('Fixed address (cable only)', o.fixed), address: text('Address', o.address, { placeholder: '10.0.0.5/24' }), gateway: text('Router', o.gateway), dns: text('Name server', o.dns) };
    const g = { nat: check('Machines share the Zero\'s address (NAT)', o.nat), main: check('The Zero itself uses this internet too', o.main), ssh: check('SSH to the Zero from this side', o.ssh) };
    return [
      section('Which port does what', 'Changing the port you are connected through can cut off this page.', table(['Port', 'Cable', 'Job', ''], rows)),
      section('Internet side', 'Without a fixed address the Zero gets one by DHCP.', grid(f), grid(g), el('div', { className: 'row' }, el('button', { onclick: () => save((c) => { take(f, c.out); take(g, c.out); }) }, 'Save'))),
      wired.length > 0 && section('Add a VLAN', 'A tagged VLAN on a port acts like a port of its own.', grid({ on, id }), el('button', { className: 'quiet', onclick: () => save((c) => { c.vlans.push(on.get() + '/' + id.get()); }, 'VLAN added') }, 'Add')),
    ];
  },

  Networks() {
    const list = config.networks.map((n) => {
      const a = { name: text('Name', n.name), address: text('Address of the Zero', n.address), first: text('First address by DHCP', n.first, { placeholder: 'automatic' }), last: text('Last address by DHCP', n.last, { placeholder: 'automatic' }), limit: number('Limit in Mbit/s, 0 for none', n.limit) };
      const b = { dhcp: check('Hand out addresses (DHCP)', n.dhcp), internet: check('Machines may use the internet side', n.internet), reach: check('Machines may reach the other networks', n.reach), open: check('The internet side may reach the machines', n.open), no_gateway: check('Machines have no router set', n.no_gateway) };
      return section(n.name, '', grid(a), grid(b), el('div', { className: 'row' },
        el('button', { onclick: () => save((c) => { const x = c.networks.find((y) => y.id === n.id); take(a, x); take(b, x); }) }, 'Save'),
        el('button', { className: 'remove', onclick: () => confirm('Remove ' + n.name + '?') && save((c) => { c.networks = c.networks.filter((x) => x.id !== n.id); }, 'Network removed') }, 'Remove')));
    });
    const add = el('button', { className: 'quiet', onclick: () => save((c) => {
      const id = [1, 2, 3, 4, 5, 6, 7, 8, 9].find((i) => !c.networks.some((n) => n.id === i));
      const net = [10, 20, 30, 40, 50, 60, 70, 80, 90].find((i) => !c.networks.some((n) => n.address.startsWith(`192.168.${i}.`)));
      c.networks.push({ id, name: 'Network ' + id, address: `192.168.${net}.1/24`, ports: [] });
    }, 'Network added') }, 'Add a network');
    const radios = status.ports.filter((p) => p.wifi).map((p) => {
      const h = config.hotspots.find((x) => x.port === p.key) || { name: 'ZeroRouter', password: '', five: false };
      const inside = config.networks.find((n) => n.ports.includes(p.key));
      const f = { name: text('Wi-Fi name', h.name), password: text('Password, 8 characters or more', h.password), net: choice('Network', String(inside?.id ?? config.networks[0]?.id), config.networks.map((n) => [String(n.id), n.name])), five: check('5 GHz', h.five) };
      return section('Hotspot on ' + p.label, p.job === 'out' ? 'This Wi-Fi is the internet side now, so it can\'t be a hotspot at the same time.' : inside ? 'On' : 'Off', p.job !== 'out' && [grid(f), el('div', { className: 'row' },
        el('button', { onclick: () => save((c) => {
          c.hotspots = c.hotspots.filter((x) => x.port !== p.key);
          c.hotspots.push({ port: p.key, name: f.name.get(), password: f.password.get(), five: f.five.get() });
          for (const n of c.networks) { n.ports = n.ports.filter((k) => k !== p.key); if (String(n.id) === f.net.get()) n.ports.push(p.key); }
        }) }, inside ? 'Save' : 'Switch on'),
        inside && el('button', { className: 'stop', onclick: () => save((c) => { for (const n of c.networks) n.ports = n.ports.filter((k) => k !== p.key); }, 'Hotspot is off') }, 'Switch off'))]);
    });
    return [...list, el('div', { className: 'row' }, add), el('br'), ...radios];
  },

  async Machines() {
    const a = await ask({ do: 'machines' });
    if (!a.ok) return [el('p', {}, a.error)];
    const rows = a.machines.map((m) => {
      const name = text('', m.name, { placeholder: m.own_name || 'no name' }), ip = text('', m.fixed, { placeholder: m.ip || 'none' }), blocked = check('', m.blocked);
      return el('tr', {}, el('td', {}, dot(m.here ? 'good' : ''), m.ip || '-', el('div', { className: 'dim' }, m.mac + (m.maker ? ', ' + m.maker : ''))),
        cell(name, 'Name of ' + m.mac), cell(ip, 'Fixed address of ' + m.mac), cell(blocked, 'Block ' + m.mac),
        el('td', { className: 'fit' }, el('button', { className: 'quiet', onclick: () => save((c) => {
          c.machines = c.machines.filter((x) => x.mac !== m.mac);
          if (name.get() || ip.get() || blocked.get()) c.machines.push({ mac: m.mac, name: name.get(), ip: ip.get(), blocked: blocked.get() });
        }) }, 'Save')));
    });
    const f = { mac: text('Hardware address', '', { placeholder: '00:1b:1b:12:34:56' }), name: text('Name', ''), ip: text('Fixed address', '') };
    return [section('Machines', rows.length ? 'A fixed address counts from the machine\'s next DHCP request on. Blocked machines get nothing through the Zero.' : 'Nobody was seen yet.', rows.length > 0 && table(['Machine', 'Name', 'Fixed address', 'Block', ''], rows)),
      section('Add a machine by hand', '', grid(f), el('button', { className: 'quiet', onclick: () => save((c) => { const m = { blocked: false }; take(f, m); c.machines.push(m); }, 'Machine added') }, 'Add'))];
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

  Settings() {
    const f = { boot: check('Start with the Zero', config.boot), tailnet: check('My Tailscale network may reach the machines', config.tailnet) };
    const w = { port: number('Port of this page', config.web.port), outside: check('Open this page to the internet side', config.web.outside), tailscale: check('Open this page to my Tailscale network', config.web.tailscale) };
    const p = text('New password, 8 characters or more', '', { type: 'password', autocomplete: 'new-password' }), q = text('Again', '', { type: 'password', autocomplete: 'new-password' });
    const rules = el('pre', { className: 'scroll dim' });
    return [
      section('Router', '', grid(f), el('button', { onclick: () => save((c) => take(f, c)) }, 'Save')),
      section('This page', 'It is not encrypted, so open it only to networks you trust.', grid(w), el('button', { onclick: () => save((c) => take(w, c.web)) }, 'Save')),
      section('Password', 'Signs out everybody else.', grid({ p, q }), el('button', { onclick: async () => {
        if (p.input.value !== q.input.value) return toast('The two passwords differ', true);
        const a = await ask({ do: 'password', password: p.input.value });
        toast(a.ok ? 'Password changed' : a.error, !a.ok);
        if (a.ok) p.input.value = q.input.value = '';
      } }, 'Change')),
      section('Firewall rules', 'As the Zero uses them (nftables).', el('button', { className: 'quiet', onclick: async () => { const a = await ask({ do: 'rules' }); rules.textContent = a.ok ? a.text : a.error; } }, 'Show'), rules),
    ];
  },
};

// ---------- frame ----------

function frame() {
  $('state').replaceChildren(dot({ on: 'good', off: '', waiting: 'warn', problem: 'bad' }[status.state] || ''), status.text);
  $('power').textContent = status.on ? 'Switch off' : 'Switch on';
  $('power').className = status.on ? 'stop' : '';
  $('tabs').replaceChildren(...Object.keys(pages).map((name) => el('button', Object.assign({ onclick: () => { tab = name; frame(); draw(); } }, name === tab ? { 'aria-current': 'page' } : {}), name)));
}
let drawing = 0;
async function draw() {
  const mine = ++drawing;
  const nodes = await pages[tab]();
  if (mine === drawing && status) $('main').replaceChildren(...nodes.filter(Boolean));
}
async function refresh() {
  const a = await ask({ do: 'status' });
  if (a.ok) status = a, frame();
  else if (a.lost && status) $('state').replaceChildren(dot('bad'), a.error);
  return a.ok;
}
async function start() {
  const a = await ask({ do: 'config' });
  if (!a.ok) return a.lost && toast(a.error, true);
  config = a.config;
  if (!await refresh()) return;
  $('top').hidden = $('tabs').hidden = false;
  clearInterval(timer);
  timer = setInterval(async () => { if (!document.hidden && await refresh() && tab === 'Overview') draw(); }, 3000);
  draw();
}
function showLogin() {
  clearInterval(timer);
  status = config = null;
  $('top').hidden = $('tabs').hidden = true;
  const p = text('Password', '', { type: 'password', autocomplete: 'current-password' });
  $('main').replaceChildren(el('form', { className: 'login', onsubmit: async (e) => {
    e.preventDefault();
    const a = await ask({ do: 'login', password: p.input.value });
    if (a.ok) return start();
    toast(a.error, true);
    p.input.select();
  } }, section('ZeroRouter', 'Sign in with the password set on the Zero.', p.node, el('div', { className: 'row' }, el('button', { type: 'submit' }, 'Sign in')))));
  p.input.focus();
}
$('power').addEventListener('click', async () => {
  const on = !status.on;
  if (!on && !confirm('Switch the router off? The machines lose their network, and this page closes until you switch it on again on the Zero.')) return;
  const a = await ask({ do: 'switch', on });
  if (!a.ok) toast(a.error, true);
  refresh();
});
$('logout').addEventListener('click', async () => { await ask({ do: 'logout' }); showLogin(); });
start();
