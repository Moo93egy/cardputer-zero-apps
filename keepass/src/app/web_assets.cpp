// SPDX-License-Identifier: MIT
// The web console page: one HTML file, one script, one style sheet (the Content-Security-Policy
// allows no inline code). The page builds everything with DOM calls and textContent, so nothing
// from the database is ever parsed as HTML.
namespace app {

extern const char* const kWebIndexHtml;
extern const char* const kWebAppJs;
extern const char* const kWebAppCss;

const char* const kWebIndexHtml = R"KZ(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="referrer" content="no-referrer">
<title>KeeZero</title>
<link rel="stylesheet" href="/app.css">
<script src="/app.js" defer></script>
</head>
<body>
<div id="app"><p class="center muted">Loading…</p></div>
<div id="toast" class="toast hidden" role="status" aria-live="polite"></div>
</body>
</html>
)KZ";

const char* const kWebAppCss = R"KZ(
:root{--bg:#0f1115;--panel:#171a21;--panel2:#1e222b;--line:#2a2f3a;--text:#e6e8ec;--muted:#8b93a3;--accent:#4ea1ff;--danger:#ff5c5c;--ok:#3ecf8e;--warn:#ffb84e}
*{box-sizing:border-box}
html,body,#app{margin:0;height:100%;background:var(--bg);color:var(--text);font:15px/1.4 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
button,input,select,textarea{font:inherit;color:inherit}
a{color:inherit;text-decoration:none}
button{background:var(--panel2);border:1px solid var(--line);border-radius:8px;padding:7px 12px;cursor:pointer}
button:hover{border-color:var(--accent)}
button.primary{background:var(--accent);border-color:var(--accent);color:#04101f;font-weight:600}
button.danger{color:var(--danger)}
button.small{padding:3px 8px;font-size:13px}
button:disabled{opacity:.5;cursor:default}
input,select,textarea{background:var(--bg);border:1px solid var(--line);border-radius:8px;padding:8px 10px;width:100%}
input:focus,select:focus,textarea:focus{outline:2px solid var(--accent);outline-offset:-1px}
textarea{min-height:90px;resize:vertical}
input[type=checkbox]{width:auto}
input[type=range]{padding:0}
.hidden{display:none!important}
.muted{color:var(--muted)}
.center{text-align:center}
.mono{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace}
.login{max-width:380px;margin:12vh auto;padding:28px;background:var(--panel);border:1px solid var(--line);border-radius:14px}
.login h1{margin:0 0 6px;font-size:24px}
.login form{display:flex;flex-direction:column;gap:12px;margin-top:18px}
.login input{font-size:22px;letter-spacing:3px;text-align:center;text-transform:uppercase}
.err{color:var(--danger);min-height:1.4em}
header{display:flex;align-items:center;gap:10px;padding:10px 14px;background:var(--panel);border-bottom:1px solid var(--line);flex-wrap:wrap}
header .title{font-weight:700;font-size:17px;margin-right:6px}
header .file{color:var(--muted);font-size:13px}
header .search{flex:1;min-width:160px;max-width:420px}
header .spacer{flex:1}
.layout{display:grid;grid-template-columns:240px 1fr 1.2fr;height:calc(100% - 58px)}
.col{overflow:auto;border-right:1px solid var(--line)}
.groups{padding:8px 0;background:var(--panel)}
.group{display:flex;align-items:center;gap:6px;padding:6px 12px;cursor:pointer;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.group:hover{background:var(--panel2)}
.group.sel{background:#22304a}
.group .count{margin-left:auto;color:var(--muted);font-size:12px}
.group-actions{display:flex;gap:6px;padding:8px 12px;flex-wrap:wrap;border-top:1px solid var(--line);margin-top:6px}
.entries .bar{display:flex;align-items:center;gap:8px;padding:10px 12px;border-bottom:1px solid var(--line);position:sticky;top:0;background:var(--bg)}
.entries .bar .name{font-weight:600;flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.entry{padding:9px 12px;border-bottom:1px solid var(--line);cursor:pointer}
.entry:hover{background:var(--panel)}
.entry.sel{background:#22304a}
.entry .t{font-weight:600}
.entry .u{color:var(--muted);font-size:13px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.badge{display:inline-block;font-size:11px;border:1px solid var(--line);border-radius:6px;padding:0 5px;margin-left:6px;color:var(--muted);vertical-align:middle}
.badge.warn{color:var(--warn);border-color:var(--warn)}
.detail{padding:16px 18px}
.detail h2{margin:0 0 4px;font-size:20px;word-break:break-word}
.detail .path{color:var(--muted);font-size:13px;margin-bottom:14px}
.field{margin-bottom:12px}
.field .k{color:var(--muted);font-size:12px;text-transform:uppercase;letter-spacing:.04em;margin-bottom:3px}
.field .v{display:flex;gap:6px;align-items:center}
.field .val{flex:1;background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:7px 10px;word-break:break-all;white-space:pre-wrap;min-height:36px}
.totp{font-size:26px;letter-spacing:4px}
.ring{height:4px;background:var(--line);border-radius:2px;margin-top:4px;overflow:hidden}
.ring div{height:100%;background:var(--ok);transition:width 1s linear}
.actions{display:flex;gap:8px;flex-wrap:wrap;margin-top:16px}
.empty{padding:30px;color:var(--muted);text-align:center}
.modal-back{position:fixed;inset:0;background:rgba(0,0,0,.6);display:flex;align-items:flex-start;justify-content:center;overflow:auto;padding:4vh 10px;z-index:10}
.modal{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:18px;width:100%;max-width:620px}
.modal h3{margin:0 0 14px}
.form{display:grid;grid-template-columns:110px 1fr;gap:10px 12px;align-items:center}
.form label{color:var(--muted);font-size:13px}
.row{display:flex;gap:6px;align-items:center}
.gen{background:var(--bg);border:1px solid var(--line);border-radius:10px;padding:10px;display:flex;flex-direction:column;gap:8px}
.gen .opts{display:flex;flex-wrap:wrap;gap:4px 14px;font-size:13px}
.gen .opts label{display:flex;gap:5px;align-items:center;color:var(--text)}
.custom-row{display:grid;grid-template-columns:1fr 1.4fr auto auto;gap:6px;align-items:center;margin-bottom:6px}
.toast{position:fixed;left:50%;bottom:22px;transform:translateX(-50%);background:var(--panel2);border:1px solid var(--line);border-radius:10px;padding:10px 16px;z-index:20;max-width:90vw}
.toast.bad{border-color:var(--danger);color:var(--danger)}
.back{display:none}
@media (max-width:900px){
 #app{height:auto}
 header{gap:6px}
 header button{padding:5px 9px;font-size:14px}
 .layout{grid-template-columns:1fr;height:auto}
 .col{border-right:none}
 .layout .groups,.layout .detail-col{display:none}
 .layout.show-groups .groups{display:block}
 .layout.show-groups .entries{display:none}
 .layout.show-detail .detail-col{display:block}
 .layout.show-detail .entries{display:none}
 .back{display:inline-block}
 .form{grid-template-columns:1fr}
 .custom-row{grid-template-columns:1fr 1fr}
}
)KZ";

const char* const kWebAppJs = R"KZ(
'use strict';
(function () {
  const S = { tree: null, group: null, entry: null, detail: null, query: '', totpTimer: null, view: 'entries' };
  const app = document.getElementById('app');

  // ---------- helpers ----------
  function h(tag, attrs) {
    const el = document.createElement(tag);
    if (attrs) for (const k in attrs) {
      const v = attrs[k];
      if (v === undefined || v === null || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k === 'text') el.textContent = v;
      else if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
      else if (k === 'value') el.value = v;
      else if (k === 'checked') el.checked = !!v;
      else el.setAttribute(k, v === true ? '' : v);
    }
    for (let i = 2; i < arguments.length; i++) {
      const c = arguments[i];
      if (c === null || c === undefined || c === false) continue;
      if (Array.isArray(c)) c.forEach(x => x && el.appendChild(typeof x === 'string' ? document.createTextNode(x) : x));
      else el.appendChild(typeof c === 'string' ? document.createTextNode(c) : c);
    }
    return el;
  }
  let toastTimer = null;
  function toast(msg, bad) {
    const t = document.getElementById('toast');
    t.textContent = msg;
    t.className = 'toast' + (bad ? ' bad' : '');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { t.className = 'toast hidden'; }, bad ? 5000 : 2500);
  }
  class ApiError extends Error { constructor(status, msg) { super(msg); this.status = status; } }
  async function api(path, data) {
    const opt = { headers: { 'X-KeeZero': '1' }, credentials: 'same-origin', cache: 'no-store' };
    if (data) {
      opt.method = 'POST';
      opt.headers['Content-Type'] = 'application/x-www-form-urlencoded';
      opt.body = new URLSearchParams(data).toString();
    }
    let r;
    try { r = await fetch(path, opt); } catch (e) { throw new ApiError(0, 'The Cardputer cannot be reached. Is the web console still on?'); }
    let j = {};
    try { j = await r.json(); } catch (e) { /* not JSON */ }
    if (r.status === 401 && path !== '/api/login') { showLogin(S.tree ? 'Please sign in again.' : ''); throw new ApiError(401, 'signin'); }
    if (r.status === 423) { showLocked(); throw new ApiError(423, j.error || 'locked'); }
    if (!r.ok) throw new ApiError(r.status, j.error || ('Error ' + r.status));
    return j;
  }
  function fail(e) { if (e && e.status !== 401 && e.status !== 423) toast(e.message || String(e), true); }
  async function copy(text, what) {
    try {
      if (navigator.clipboard && window.isSecureContext) await navigator.clipboard.writeText(text);
      else {
        const ta = h('textarea', { value: text });
        ta.setAttribute('readonly', '');
        document.body.appendChild(ta); ta.select(); document.execCommand('copy'); ta.remove();
      }
      toast((what || 'Value') + ' copied');
    } catch (e) { toast('Copy failed: select the text and copy it by hand.', true); }
  }
  function stopTotp() { if (S.totpTimer) { clearInterval(S.totpTimer); S.totpTimer = null; } }
  function groupById(id) { return S.tree && S.tree.groups.find(g => g.id === id); }
  function groupPath(id) {
    const parts = [];
    let g = groupById(id);
    while (g) { parts.unshift(g.name); g = groupById(g.parent); }
    return parts.join(' / ');
  }
  function fmtDate(t) { return t ? new Date(t * 1000).toLocaleString() : ''; }

  // ---------- sign-in ----------
  function showLogin(msg) {
    stopTotp();
    S.tree = null;
    const input = h('input', { id: 'code', autocomplete: 'off', autocapitalize: 'characters', spellcheck: 'false', placeholder: 'XXXX-XXXX', maxlength: '12' });
    const err = h('div', { class: 'err', text: msg || '' });
    const btn = h('button', { class: 'primary', type: 'submit', text: 'Sign in' });
    const form = h('form', { onsubmit: async ev => {
      ev.preventDefault();
      btn.disabled = true; err.textContent = '';
      try { await api('/api/login', { code: input.value }); await load(); }
      catch (e) { err.textContent = e.message; btn.disabled = false; input.select(); }
    } }, input, err, btn);
    app.replaceChildren(h('div', { class: 'login' },
      h('h1', { text: 'KeeZero' }),
      h('div', { class: 'muted', text: 'Type the access code shown on the Cardputer screen.' }),
      form,
      h('p', { class: 'muted', text: 'Check that the certificate fingerprint your browser shows matches the one on the device.' })));
    input.focus();
  }
  function showLocked() {
    stopTotp();
    app.replaceChildren(h('div', { class: 'login' },
      h('h1', { text: 'Vault locked' }),
      h('p', { class: 'muted', text: 'The database was locked on the Cardputer. Unlock it there and turn the web console on again.' }),
      h('button', { onclick: () => load(), text: 'Try again' })));
  }

  // ---------- data ----------
  async function load() {
    try {
      S.tree = await api('/api/tree');
      if (!S.group || !groupById(S.group)) S.group = S.tree.root;
      if (S.entry && !S.tree.entries.some(e => e.id === S.entry)) { S.entry = null; S.detail = null; }
      render();
      if (S.entry) await openEntry(S.entry, true);
    } catch (e) { fail(e); }
  }

  // ---------- main view ----------
  function render() {
    const t = S.tree;
    const search = h('input', { class: 'search', type: 'search', placeholder: 'Search all entries', value: S.query,
      oninput: ev => { S.query = ev.target.value; renderEntries(); setView('entries'); } });
    const header = h('header', null,
      h('span', { class: 'title', text: t.name || 'KeeZero' }),
      h('span', { class: 'file', text: t.file + (t.dirty ? ' (unsaved)' : '') }),
      search,
      h('span', { class: 'spacer' }),
      h('button', { class: 'primary', onclick: () => editEntry(null), text: '+ Entry' }),
      h('button', { onclick: () => load().then(() => toast('Refreshed')), text: 'Refresh', title: 'Load changes made on the device' }),
      h('button', { onclick: download, text: 'Download .kdbx' }),
      h('button', { onclick: signOut, text: 'Sign out' }));
    const layout = h('div', { class: 'layout', id: 'layout' },
      h('div', { class: 'col groups', id: 'groups' }),
      h('div', { class: 'col entries', id: 'entries' }),
      h('div', { class: 'col detail-col', id: 'detail' }));
    app.replaceChildren(header, layout);
    renderGroups(); renderEntries(); renderDetail(); setView(S.view);
  }
  function setView(v) {
    S.view = v;
    const l = document.getElementById('layout');
    if (!l) return;
    l.classList.toggle('show-groups', v === 'groups');
    l.classList.toggle('show-detail', v === 'detail');
  }

  function renderGroups() {
    const box = document.getElementById('groups');
    const counts = {};
    S.tree.entries.forEach(e => { counts[e.group] = (counts[e.group] || 0) + 1; });
    const items = S.tree.groups.map(g => {
      const el = h('div', { class: 'group' + (g.id === S.group ? ' sel' : ''), title: g.name,
        onclick: () => {
          S.group = g.id; S.query = '';
          const s = document.querySelector('.search'); if (s) s.value = '';
          renderGroups(); renderEntries(); setView('entries');
        } },
        (g.isBin ? '🗑 ' : g.depth === 0 ? '🔐 ' : '📁 ') + g.name,
        counts[g.id] ? h('span', { class: 'count', text: String(counts[g.id]) }) : null);
      el.style.paddingLeft = (12 + g.depth * 14) + 'px';
      return el;
    });
    const sel = groupById(S.group);
    const acts = h('div', { class: 'group-actions' },
      sel && !sel.bin ? h('button', { class: 'small', onclick: () => editGroup(null, sel.id), text: '+ Group' }) : null,
      sel && !sel.isBin ? h('button', { class: 'small', onclick: () => editGroup(sel.id), text: 'Rename' }) : null,
      sel && sel.depth > 0 && !sel.isBin ? h('button', { class: 'small danger', onclick: () => deleteGroup(sel), text: 'Delete' }) : null,
      sel && sel.isBin ? h('button', { class: 'small danger', onclick: emptyBin, text: 'Empty bin' }) : null);
    box.replaceChildren(...items, acts);
  }

  function visibleEntries() {
    const q = S.query.trim().toLowerCase();
    let list;
    if (q) {
      const words = q.split(/\s+/);
      list = S.tree.entries.filter(e => {
        const g = groupById(e.group);
        if (g && g.bin) return false;
        const hay = (e.title + ' ' + e.user + ' ' + e.url + ' ' + e.tags).toLowerCase();
        return words.every(w => hay.includes(w));
      });
    } else list = S.tree.entries.filter(e => e.group === S.group);
    return list.sort((a, b) => a.title.localeCompare(b.title));
  }
  function renderEntries() {
    const box = document.getElementById('entries');
    if (!box) return;
    const list = visibleEntries();
    const g = groupById(S.group);
    const bar = h('div', { class: 'bar' },
      h('button', { class: 'small back', onclick: () => setView('groups'), text: '☰ Groups' }),
      h('span', { class: 'name', text: S.query ? 'Search: ' + list.length + ' found' : (g ? g.name : '') }));
    const rows = list.map(e => h('div', { class: 'entry' + (e.id === S.entry ? ' sel' : ''), onclick: () => openEntry(e.id) },
      h('div', { class: 't' }, e.title || '(no title)',
        e.totp ? h('span', { class: 'badge', text: '2FA' }) : null,
        e.expired ? h('span', { class: 'badge warn', text: 'expired' }) : null),
      h('div', { class: 'u', text: [e.user, e.url].filter(Boolean).join(' · ') || ' ' })));
    box.replaceChildren(bar, ...(rows.length ? rows : [h('div', { class: 'empty', text: S.query ? 'Nothing matches.' : 'No entries in this group.' })]));
  }

  async function openEntry(id, quiet) {
    try {
      S.entry = id;
      S.detail = await api('/api/entry?id=' + encodeURIComponent(id));
      renderEntries(); renderDetail();
      if (!quiet) setView('detail');
    } catch (e) {
      if (e.status === 404) { S.entry = null; S.detail = null; renderDetail(); }
      fail(e);
    }
  }

  function valueRow(label, value, opts) {
    opts = opts || {};
    const shown = h('div', { class: 'val' + (opts.mono ? ' mono' : '') });
    let hidden = !!opts.secret;
    const paint = () => { shown.textContent = hidden ? '••••••••••' : value; };
    paint();
    return h('div', { class: 'field' }, h('div', { class: 'k', text: label }),
      h('div', { class: 'v' }, shown,
        opts.secret ? h('button', { class: 'small', onclick: ev => { hidden = !hidden; paint(); ev.target.textContent = hidden ? 'Show' : 'Hide'; }, text: 'Show' }) : null,
        opts.link ? h('a', { href: value, target: '_blank', rel: 'noopener noreferrer' }, h('button', { class: 'small', text: 'Open' })) : null,
        h('button', { class: 'small', onclick: () => copy(value, label), text: 'Copy' })));
  }

  function renderDetail() {
    stopTotp();
    const box = document.getElementById('detail');
    if (!box) return;
    const d = S.detail;
    if (!d) { box.replaceChildren(h('div', { class: 'empty', text: 'Choose an entry.' })); return; }
    const parts = [
      h('button', { class: 'small back', onclick: () => setView('entries'), text: '← Back' }),
      h('h2', { text: d.title || '(no title)' }),
      h('div', { class: 'path', text: groupPath(d.group) + (d.modified ? ' · changed ' + fmtDate(d.modified) : '') }),
    ];
    if (d.user) parts.push(valueRow('User name', d.userShown));
    if (d.password) parts.push(valueRow('Password', d.passwordShown, { secret: true, mono: true }));
    if (d.totp) {
      const code = h('div', { class: 'val mono totp', text: '……' });
      const bar = h('div');
      parts.push(h('div', { class: 'field' }, h('div', { class: 'k', text: '2FA code' }),
        h('div', { class: 'v' }, code, h('button', { class: 'small', onclick: () => copy(code.dataset.code || '', '2FA code'), text: 'Copy' })),
        h('div', { class: 'ring' }, bar)));
      let left = 0, period = 30, busy = false;
      const tick = async () => {
        if (left <= 0 && !busy) {
          busy = true;
          try {
            const t = await api('/api/totp?id=' + encodeURIComponent(d.id));
            code.textContent = t.code; code.dataset.code = t.code; left = t.remaining; period = t.period;
          } catch (e) { stopTotp(); code.textContent = '—'; }
          busy = false;
        } else left--;
        bar.style.width = Math.max(0, Math.min(100, left / period * 100)) + '%';
      };
      tick();
      S.totpTimer = setInterval(tick, 1000);
    }
    if (d.url) parts.push(valueRow('URL', d.url, { link: /^https?:\/\//i.test(d.url) }));
    if (d.tags) parts.push(valueRow('Tags', d.tags));
    d.custom.forEach(f => parts.push(valueRow(f.key, f.value, { secret: f.protected })));
    if (d.notes) parts.push(h('div', { class: 'field' }, h('div', { class: 'k', text: 'Notes' }), h('div', { class: 'val', text: d.notes })));
    if (d.attachments.length) parts.push(h('div', { class: 'field' }, h('div', { class: 'k', text: 'Attachments' }),
      h('div', { class: 'val muted', text: d.attachments.join(', ') + ' (kept in the file; open them in KeePassXC)' })));
    if (d.expires && d.expiry) parts.push(h('div', { class: 'field' }, h('div', { class: 'k', text: 'Expires' }), h('div', { class: 'val', text: fmtDate(d.expiry) })));
    const g = groupById(d.group);
    parts.push(h('div', { class: 'actions' },
      h('button', { class: 'primary', onclick: () => editEntry(d), text: 'Edit' }),
      h('button', { onclick: () => moveEntry(d), text: 'Move' }),
      h('button', { class: 'danger', onclick: () => deleteEntry(d), text: g && g.bin ? 'Delete for good' : 'Delete' })));
    box.replaceChildren(h('div', { class: 'detail' }, ...parts));
  }

  // ---------- dialogs ----------
  function modal(title, body, buttons) {
    const back = h('div', { class: 'modal-back' });
    const close = () => { back.remove(); document.removeEventListener('keydown', onKey); };
    const onKey = ev => { if (ev.key === 'Escape') close(); };
    document.addEventListener('keydown', onKey);
    back.appendChild(h('div', { class: 'modal', role: 'dialog', 'aria-modal': 'true' },
      h('h3', { text: title }), body, h('div', { class: 'actions' }, ...buttons(close))));
    document.body.appendChild(back);
    const f = back.querySelector('input,textarea,select');
    if (f) f.focus();
    return close;
  }
  function confirmBox(title, text, okText, fn) {
    modal(title, h('p', { text }), close => [
      h('button', { class: 'danger', onclick: async () => { close(); await fn(); }, text: okText }),
      h('button', { onclick: close, text: 'Cancel' })]);
  }
  function groupSelect(value) {
    const sel = h('select');
    S.tree.groups.filter(g => !g.bin).forEach(g => {
      sel.appendChild(h('option', { value: g.id, text: ' '.repeat(g.depth * 3) + g.name }));
    });
    const g = groupById(value);
    sel.value = g && !g.bin ? value : S.tree.root;
    return sel;
  }

  // Password generator: crypto.getRandomValues, no modulo bias, one of each chosen class.
  const SETS = { lower: 'abcdefghijklmnopqrstuvwxyz', upper: 'ABCDEFGHIJKLMNOPQRSTUVWXYZ', digits: '0123456789', symbols: '!#$%&*+-=?@^_~.,:;()[]{}' };
  const LOOKALIKE = /[Il1O0|`'"]/g;
  function randInt(n) {
    const lim = Math.floor(0x100000000 / n) * n;
    const b = new Uint32Array(1);
    do { crypto.getRandomValues(b); } while (b[0] >= lim);
    return b[0] % n;
  }
  function generate(o) {
    const sets = Object.keys(SETS).filter(k => o[k]).map(k => o.avoid ? SETS[k].replace(LOOKALIKE, '') : SETS[k]);
    if (!sets.length) return '';
    const all = sets.join('');
    const out = sets.map(s => s[randInt(s.length)]);
    while (out.length < o.length) out.push(all[randInt(all.length)]);
    for (let i = out.length - 1; i > 0; i--) { const j = randInt(i + 1); const t = out[i]; out[i] = out[j]; out[j] = t; }
    return out.slice(0, o.length).join('');
  }
  function loadGenOpts() {
    try { const o = JSON.parse(localStorage.getItem('kz-gen')); if (o && o.length) return o; } catch (e) { /* ignore */ }
    return { length: 20, lower: true, upper: true, digits: true, symbols: true, avoid: false };
  }

  function editEntry(d) {
    const isNew = !d;
    d = d || { title: '', user: '', password: '', url: '', notes: '', tags: '', otp: '', custom: [], group: S.group };
    const opts = loadGenOpts();
    const f = {
      title: h('input', { value: d.title, maxlength: '500' }),
      user: h('input', { value: d.user, autocomplete: 'off' }),
      password: h('input', { value: isNew ? generate(opts) : d.password, type: 'password', autocomplete: 'new-password', class: 'mono' }),
      url: h('input', { value: d.url, type: 'text', placeholder: 'https://' }),
      tags: h('input', { value: d.tags, placeholder: 'work; email' }),
      otp: h('input', { value: d.otp, placeholder: 'Base32 secret or otpauth:// link', autocomplete: 'off' }),
      notes: h('textarea', { value: d.notes }),
      group: groupSelect(d.group),
    };
    const showBtn = h('button', { class: 'small', type: 'button', text: 'Show', onclick: () => {
      const hide = f.password.type === 'text'; f.password.type = hide ? 'password' : 'text'; showBtn.textContent = hide ? 'Show' : 'Hide'; } });
    const lenLabel = h('span', { text: String(opts.length) });
    const len = h('input', { type: 'range', min: '4', max: '64', value: String(opts.length) });
    const box = k => h('input', { type: 'checkbox', checked: opts[k] });
    const cb = { lower: box('lower'), upper: box('upper'), digits: box('digits'), symbols: box('symbols'), avoid: box('avoid') };
    const regen = () => {
      opts.length = +len.value; lenLabel.textContent = len.value;
      Object.keys(cb).forEach(k => { opts[k] = cb[k].checked; });
      try { localStorage.setItem('kz-gen', JSON.stringify(opts)); } catch (e) { /* ignore */ }
      const p = generate(opts);
      if (p) { f.password.value = p; f.password.type = 'text'; showBtn.textContent = 'Hide'; }
    };
    len.addEventListener('input', regen);
    Object.values(cb).forEach(c => c.addEventListener('change', regen));
    const gen = h('div', { class: 'gen hidden' },
      h('div', { class: 'row' }, h('span', { class: 'muted', text: 'Length' }), len, lenLabel),
      h('div', { class: 'opts' },
        h('label', null, cb.lower, 'a-z'), h('label', null, cb.upper, 'A-Z'), h('label', null, cb.digits, '0-9'),
        h('label', null, cb.symbols, '!#$'), h('label', null, cb.avoid, 'avoid look-alikes')),
      h('div', null, h('button', { class: 'small', type: 'button', onclick: regen, text: 'New password' })));
    const genBtn = h('button', { class: 'small', type: 'button', text: 'Generate', onclick: () => {
      gen.classList.toggle('hidden'); if (!gen.classList.contains('hidden')) regen(); } });
    const customBox = h('div');
    const addCustom = c => {
      const k = h('input', { value: c.key, placeholder: 'Name' });
      const v = h('input', { value: c.value, placeholder: 'Value' });
      const p = h('input', { type: 'checkbox', checked: c.protected });
      const row = h('div', { class: 'custom-row' }, k, v, h('label', { class: 'row muted', title: 'Hide this value' }, p, 'hide'),
        h('button', { class: 'small danger', type: 'button', text: '✕', onclick: () => row.remove() }));
      row._get = () => ({ key: k.value.trim(), value: v.value, protected: p.checked });
      customBox.appendChild(row);
    };
    d.custom.forEach(addCustom);
    const form = h('div', { class: 'form' },
      h('label', { text: 'Title' }), f.title,
      h('label', { text: 'User name' }), f.user,
      h('label', { text: 'Password' }), h('div', { class: 'row' }, f.password, showBtn, genBtn),
      h('span'), gen,
      h('label', { text: 'URL' }), f.url,
      h('label', { text: 'Group' }), f.group,
      h('label', { text: 'Tags' }), f.tags,
      h('label', { text: '2FA key' }), f.otp,
      h('label', { text: 'Notes' }), f.notes,
      h('label', { text: 'More fields' }), h('div', null, customBox,
        h('button', { class: 'small', type: 'button', text: '+ Field', onclick: () => addCustom({ key: '', value: '', protected: false }) })));
    if (isNew) gen.classList.remove('hidden');
    modal(isNew ? 'New entry' : 'Edit entry', form, close => {
      const save = h('button', { class: 'primary', text: 'Save', onclick: async () => {
        const data = { title: f.title.value.trim(), user: f.user.value, password: f.password.value, url: f.url.value.trim(),
          notes: f.notes.value, tags: f.tags.value, otp: f.otp.value.trim(), group: f.group.value, custom: '1' };
        if (!isNew) data.id = d.id;
        if (!data.title) { toast('The title is empty.', true); f.title.focus(); return; }
        let i = 0;
        for (const row of customBox.children) {
          const c = row._get();
          if (!c.key) continue;
          data['ck' + i] = c.key; data['cv' + i] = c.value; data['cp' + i] = c.protected ? '1' : '0'; i++;
        }
        save.disabled = true;
        try {
          const r = await api('/api/entry', data);
          close();
          toast((isNew ? 'Entry added' : 'Saved') + (r.note ? ': ' + r.note : ''));
          S.entry = r.id || S.entry; S.group = data.group;
          await load();
          setView('detail');
        } catch (e) { save.disabled = false; fail(e); }
      } });
      return [save, h('button', { onclick: close, text: 'Cancel' })];
    });
  }

  function moveEntry(d) {
    const sel = groupSelect(d.group);
    modal('Move "' + d.title + '"', sel, close => [
      h('button', { class: 'primary', text: 'Move', onclick: async () => {
        try { await api('/api/entry/move', { id: d.id, group: sel.value }); close(); S.group = sel.value; toast('Moved'); await load(); }
        catch (e) { fail(e); } } }),
      h('button', { onclick: close, text: 'Cancel' })]);
  }
  function deleteEntry(d) {
    const g = groupById(d.group);
    const forGood = g && g.bin;
    confirmBox('Delete entry', forGood ? 'Delete "' + d.title + '" for good? This cannot be undone.' : 'Move "' + d.title + '" to the recycle bin?',
      'Delete', async () => {
        try {
          const r = await api('/api/entry/delete', { id: d.id });
          S.entry = null; S.detail = null; setView('entries');
          toast(r.permanent ? 'Deleted for good' : 'Moved to the recycle bin');
          await load();
        } catch (e) { fail(e); }
      });
  }
  function editGroup(id, parent) {
    const g = id ? groupById(id) : null;
    const name = h('input', { value: g ? g.name : '' });
    let closeFn = null;
    const submit = async () => {
      const data = { name: name.value.trim() };
      if (id) data.id = id; else data.parent = parent;
      if (!data.name) { toast('The name is empty.', true); return; }
      try {
        const r = await api('/api/group', data);
        closeFn();
        if (!id && r.id) S.group = r.id;
        toast(id ? 'Renamed' : 'Group added');
        await load();
      } catch (e) { fail(e); }
    };
    name.addEventListener('keydown', ev => { if (ev.key === 'Enter') submit(); });
    closeFn = modal(id ? 'Rename group' : 'New group in "' + (groupById(parent) || {}).name + '"', name, close => [
      h('button', { class: 'primary', text: 'Save', onclick: submit }),
      h('button', { onclick: close, text: 'Cancel' })]);
  }
  function deleteGroup(g) {
    confirmBox('Delete group', 'Move the group "' + g.name + '" and everything in it to the recycle bin?', 'Delete', async () => {
      try {
        const r = await api('/api/group/delete', { id: g.id });
        S.group = g.parent;
        toast(r.permanent ? 'Deleted for good' : 'Moved to the recycle bin');
        await load();
      } catch (e) { fail(e); }
    });
  }
  function emptyBin() {
    confirmBox('Empty recycle bin', 'Delete everything in the recycle bin for good? This cannot be undone.', 'Empty', async () => {
      try { await api('/api/bin/empty', {}); toast('Recycle bin emptied'); await load(); } catch (e) { fail(e); }
    });
  }

  async function download() {
    try {
      const r = await fetch('/api/download', { headers: { 'X-KeeZero': '1' }, credentials: 'same-origin', cache: 'no-store' });
      if (r.status === 401) { showLogin('Please sign in again.'); return; }
      if (!r.ok) { let j = {}; try { j = await r.json(); } catch (e) { /* ignore */ } throw new Error(j.error || ('Error ' + r.status)); }
      const blob = await r.blob();
      const m = /filename="([^"]+)"/.exec(r.headers.get('Content-Disposition') || '');
      const a = h('a', { href: URL.createObjectURL(blob), download: m ? m[1] : 'keezero.kdbx' });
      document.body.appendChild(a); a.click(); a.remove();
      setTimeout(() => URL.revokeObjectURL(a.href), 10000);
      toast('Downloaded. Open it with KeePassXC, KeePassDX or Strongbox.');
    } catch (e) { toast(e.message, true); }
  }
  async function signOut() {
    try { await api('/api/logout', {}); } catch (e) { /* ignore */ }
    showLogin('Signed out.');
  }

  load();
})();
)KZ";

}  // namespace app
