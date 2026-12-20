// OBC Database web interface (specs/db/web.md WEB§3): a single-page
// application on the JSON API of WEB§5. Plain ES module, no framework, no
// external resources. All page text is built with DOM nodes (textContent),
// never from HTML strings, so names stored in the database cannot inject markup.

const API = '/api/v1';
const S = { session: null, csrf: '', health: null, es: null, page: '', live: {}, types: [], users: [], groups: [] };

// ---------------------------------------------------------------- utilities

function el(tag, attrs, ...kids) {
  const e = document.createElement(tag);
  if (attrs) {
    for (const [k, v] of Object.entries(attrs)) {
      if (v === undefined || v === null || v === false) continue;
      if (k === 'class') e.className = v;
      else if (k === 'text') e.textContent = v;
      else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
      else if (k === 'value') e.value = v;
      else if (k === 'checked') e.checked = !!v;
      else if (k === 'disabled') e.disabled = !!v;
      else e.setAttribute(k, v === true ? '' : String(v));
    }
  }
  for (const k of kids.flat()) {
    if (k === null || k === undefined || k === false) continue;
    e.append(k instanceof Node ? k : document.createTextNode(String(k)));
  }
  return e;
}

const SVGNS = 'http://www.w3.org/2000/svg';
function icon(name, cls) {
  const s = document.createElementNS(SVGNS, 'svg');
  s.setAttribute('class', 'ico ' + (cls || name));
  const u = document.createElementNS(SVGNS, 'use');
  u.setAttribute('href', '/assets/icons.svg#' + name);
  s.append(u);
  return s;
}

function typeIcon(n) {
  if (n.kind === 'folder') return icon('folder');
  if (n.kind === 'project') return icon('project');
  const t = (n.type_name || '').toUpperCase();
  if (t === 'SCENE') return icon('scene');
  if (t === 'IMAGE') return icon('image');
  if (t.startsWith('MATERIAL')) return icon('material');
  if (t === 'GEOM') return icon('geom');
  if (t.includes('FONT')) return icon('font');
  return icon('file');
}

// A key/value grid; plain strings become spans so that each is its own grid cell.
function kvBox(...items) {
  return el('div', { class: 'kv' }, items.flat(2).map(x => x instanceof Node ? x : el('span', { text: x === undefined || x === null ? '—' : String(x) })));
}

function clear(e) { while (e.firstChild) e.firstChild.remove(); return e; }
function fmtDate(s) { if (!s) return '—'; const d = new Date(s); return isNaN(d) ? s : d.toLocaleString(); }
function fmtSize(b) {
  if (b === undefined || b === null) return '';
  if (b < 1024) return b + ' B';
  if (b < 1048576) return (b / 1024).toFixed(1) + ' KB';
  if (b < 1073741824) return (b / 1048576).toFixed(1) + ' MB';
  return (b / 1073741824).toFixed(2) + ' GB';
}
function nick(u) { return u ? u.nick : '—'; }
function maskNum(m) { return typeof m === 'number' ? m : parseInt(String(m).replace(/^0x/i, ''), 16) || 0; }
function maskHex(n) { return '0x' + (n & 0xffff).toString(16).toUpperCase().padStart(4, '0'); }

function toast(msg, isErr) {
  const t = el('div', { class: 'toast' + (isErr ? ' err' : ''), text: msg });
  document.body.append(t);
  setTimeout(() => t.remove(), isErr ? 7000 : 3500);
}

class ApiError extends Error {
  constructor(status, body) {
    super((body && body.error && body.error.message) || ('HTTP ' + status));
    this.status = status;
    this.body = body;
    this.code = body && body.error && body.error.code;
  }
}

async function api(method, path, body, opts = {}) {
  const headers = {};
  if (body !== undefined) headers['Content-Type'] = 'application/json';
  if (method !== 'GET' && S.csrf) headers['X-OBCDB-CSRF'] = S.csrf;
  const r = await fetch(API + path, { method, headers, credentials: 'same-origin',
    body: body === undefined ? undefined : JSON.stringify(body) });
  let data = null;
  const ct = r.headers.get('Content-Type') || '';
  if (ct.includes('json')) data = await r.json().catch(() => null);
  if (r.status === 401 && !opts.noLogin && path !== '/session') { showLogin(); throw new ApiError(401, data); }
  if (!r.ok && !(opts.okStatuses || []).includes(r.status)) throw new ApiError(r.status, data);
  return data;
}

async function attempt(fn, okMsg) {
  try {
    const r = await fn();
    if (okMsg) toast(okMsg);
    return r;
  } catch (e) {
    if (e.status !== 401) toast(e.message, true);
    return undefined;
  }
}

function isAdmin() { return S.session && S.session.user && S.session.user.admin; }

// A modal dialog with fields; resolves with the values or null.
function dialog(title, fields, okText = 'OK', extra) {
  return new Promise(resolve => {
    const d = el('dialog');
    const form = el('div', { class: 'form' });
    const inputs = {};
    for (const f of fields) {
      let input;
      if (f.type === 'select') {
        input = el('select', null, f.options.map(o => el('option', { value: o.value, text: o.label })));
        input.value = f.value === undefined ? '' : String(f.value);
      } else if (f.type === 'checkbox') {
        input = el('input', { type: 'checkbox', checked: f.value });
      } else if (f.type === 'textarea') {
        input = el('textarea', { value: f.value || '' });
      } else if (f.type === 'mask') {
        input = maskEditor(f.value || 0, f.bits);
      } else if (f.type === 'note') {
        form.append(el('div', { class: 'full dim', text: f.text }));
        continue;
      } else {
        input = el('input', { type: f.type || 'text', value: f.value === undefined ? '' : f.value,
          placeholder: f.placeholder, autocomplete: f.type === 'password' ? 'new-password' : 'off' });
      }
      inputs[f.name] = input;
      form.append(el('label', { text: f.label }), input);
    }
    const done = v => { d.close(); d.remove(); resolve(v); };
    const ok = el('button', { class: 'primary', text: okText, onclick: () => {
      const v = {};
      for (const [k, i] of Object.entries(inputs))
        v[k] = i.type === 'checkbox' ? i.checked : i.getMask ? i.getMask() : i.value;
      done(v);
    } });
    d.append(el('h2', { text: title }), form, extra || '',
      el('div', { class: 'buttons' }, el('button', { text: 'Cancel', onclick: () => done(null) }), ok));
    d.addEventListener('cancel', () => done(null));
    document.body.append(d);
    d.showModal();
    const first = d.querySelector('input,select,textarea');
    if (first) first.focus();
  });
}

function confirmBox(title, text, okText = 'OK', danger = true, extra) {
  return new Promise(resolve => {
    const d = el('dialog');
    const done = v => { d.close(); d.remove(); resolve(v); };
    d.append(el('h2', { text: title }), el('p', { text }), extra || '',
      el('div', { class: 'buttons' }, el('button', { text: 'Cancel', onclick: () => done(false) }),
        el('button', { class: danger ? 'danger primary' : 'primary', text: okText, onclick: () => done(true) })));
    d.addEventListener('cancel', () => done(false));
    document.body.append(d);
    d.showModal();
  });
}

// U/G/W x read/write check boxes plus the raw mask (P§7.2; bits 2-3, 6-7,
// 10-11 are kept unchanged).
function maskEditor(value, label) {
  let m = maskNum(value);
  const wrap = el('div');
  const grid = el('div', { class: 'mask' }, el('span'), el('span', { class: 'h', text: 'User' }),
    el('span', { class: 'h', text: 'Group' }), el('span', { class: 'h', text: 'World' }));
  const raw = el('input', { class: 'mono', size: 8, value: maskHex(m) });
  const boxes = [];
  for (const [row, bit] of [['read', 1], ['write', 2]]) {
    grid.append(el('span', { class: 'dim', text: row }));
    for (let cls = 0; cls < 3; ++cls) {
      const b = el('input', { type: 'checkbox', checked: (m >> (4 * cls)) & bit, title: (label || '') + ' ' + ['User', 'Group', 'World'][cls] + ' ' + row });
      b.addEventListener('change', () => {
        const v = bit << (4 * cls);
        m = b.checked ? (m | v) : (m & ~v);
        raw.value = maskHex(m);
      });
      boxes.push([b, cls, bit]);
      grid.append(el('span', { class: 'c' }, b));
    }
  }
  raw.addEventListener('change', () => {
    m = maskNum(raw.value) & 0x0fff;
    raw.value = maskHex(m);
    for (const [b, cls, bit] of boxes) b.checked = !!((m >> (4 * cls)) & bit);
  });
  wrap.append(grid, el('div', null, el('label', { text: 'raw ' }), raw));
  wrap.getMask = () => maskHex(m);
  return wrap;
}

function maskTicks(mask) {
  const m = maskNum(mask);
  const t = (cls) => ((m >> (4 * cls)) & 1 ? 'r' : '-') + ((m >> (4 * cls)) & 2 ? 'w' : '-');
  return el('span', { class: 'mono', title: maskHex(m) + ' (User/Group/World read-write)', text: `${t(0)} ${t(1)} ${t(2)}` });
}

function table(cols, rows, opts = {}) {
  const t = el('table');
  const thead = el('thead');
  const tr = el('tr');
  for (const c of cols) tr.append(el('th', { class: (c.num ? 'num ' : '') + (c.sort ? 'sortable' : ''), text: c.label,
    onclick: c.sort ? () => c.sort() : null }));
  thead.append(tr);
  const tb = el('tbody');
  for (const r of rows) {
    const row = el('tr', { class: opts.rowClass ? opts.rowClass(r) : null });
    if (opts.onclick) row.addEventListener('click', () => opts.onclick(r, row));
    for (const c of cols) {
      const v = c.render ? c.render(r) : r[c.key];
      row.append(el('td', { class: c.num ? 'num' : null }, v instanceof Node ? v : (v === undefined || v === null ? '' : String(v))));
    }
    tb.append(row);
  }
  t.append(thead, tb);
  if (!rows.length) tb.append(el('tr', null, el('td', { colspan: cols.length, class: 'empty', text: opts.empty || 'Nothing here.' })));
  return t;
}

// ---------------------------------------------------------------- shell

const PAGES = [
  ['dashboard', 'Dashboard'], ['browse', 'Browse'], ['search', 'Search'], ['sessions', 'Sessions'],
  ['users', 'Users & Groups'], ['keywords', 'Keywords'], ['journal', 'Journal'], ['log', 'Log'],
  null,
  ['backup', 'Backup'], ['import', 'Import / Export'], ['maintenance', 'Maintenance'],
  null,
  ['settings', 'Settings'], ['about', 'About'],
];

// The user manual's anchor of each page (docs/manual/database.md; tests/tst_manual checks
// that every one exists). /manual/go/<id> opens the manual page that holds it.
const HELP = {
  dashboard: 'database-web-dashboard', browse: 'database-web-browse', search: 'database-web-search',
  sessions: 'database-web-sessions', users: 'database-web-users', keywords: 'database-web-keywords',
  journal: 'database-web-journal', log: 'database-web-log', backup: 'database-web-backup',
  import: 'database-web-import', maintenance: 'database-web-maintenance', settings: 'database-web-settings',
  about: 'database-web-about',
};

function openHelp() {
  const page = (location.hash.match(/^#\/([a-z]+)/) || [])[1];
  window.open('/manual/go/' + (HELP[page] || 'database-web'), '_blank', 'noopener');
}

function shell() {
  const app = document.getElementById('app');
  app.className = '';
  clear(app);
  const nav = el('nav', { class: 'sidebar' });
  for (const p of PAGES) {
    if (!p) { nav.append(el('div', { class: 'sep' })); continue; }
    nav.append(el('a', { href: '#/' + p[0], 'data-page': p[0], class: p[2] ? 'later' : null,
      title: p[2] ? 'Available with a later OBC Database release' : null, text: p[1] }));
  }
  const user = S.session.user;
  const top = el('header', { class: 'topbar' },
    el('div', { class: 'brand' }, el('img', { src: '/assets/icon.svg', alt: '' }), 'OBC Database'),
    el('span', { class: 'server', id: 'server-name', text: S.session.server_name }),
    el('span', { class: 'dot', id: 'status-dot', title: 'status' }),
    el('span', { class: 'banner hidden', id: 'ro-banner', text: 'Read-only: low disk space' }),
    el('span', { class: 'banner hidden', id: 'tls-banner', text: 'Not encrypted' }),
    el('span', { class: 'spacer' }),
    el('span', { class: 'dim', text: `${user.nick}${user.admin ? ' (administrator)' : ''}` }),
    el('button', { class: 'small hidden', id: 'help-button', text: 'Help', title: 'The user manual at this page', onclick: openHelp }),
    el('button', { class: 'small', text: 'Change password', onclick: changeOwnPassword }),
    el('button', { class: 'small', text: 'Log out', onclick: logout }));
  app.append(top, nav, el('main', { class: 'main', id: 'main' }));
  if (S.session.insecure) {
    const b = document.getElementById('tls-banner');
    b.classList.remove('hidden');
    b.title = 'The web interface is reachable from other machines without HTTPS (http.tls_cert / http.tls_key).';
  }
  // The Help button only when the manual is installed next to the server.
  fetch('/manual/index.html', { method: 'HEAD' }).then((r) => {
    if (r.ok) document.getElementById('help-button').classList.remove('hidden');
  }).catch(() => {});
  startEvents();
}

async function changeOwnPassword() {
  const v = await dialog('Change password', [
    { name: 'old', label: 'Current password', type: 'password' },
    { name: 'pw', label: 'New password', type: 'password' },
    { name: 'pw2', label: 'Repeat', type: 'password' }]);
  if (!v) return;
  if (v.pw !== v.pw2) return toast('The passwords differ.', true);
  await attempt(() => api('PUT', `/users/${S.session.user.id}/password`, { old_password: v.old, password: v.pw }), 'Password changed.');
}

async function logout() {
  await api('DELETE', '/session').catch(() => {});
  S.session = null;
  S.csrf = '';
  if (S.es) { S.es.close(); S.es = null; }
  showLogin();
}

function showLogin(msg) {
  if (S.es) { S.es.close(); S.es = null; }
  S.session = null;
  const app = document.getElementById('app');
  app.className = 'login';
  clear(app);
  const user = el('input', { id: 'login-user', autocomplete: 'username', placeholder: 'Admin' });
  const pw = el('input', { id: 'login-password', type: 'password', autocomplete: 'current-password' });
  const err = el('div', { class: 'err', text: msg || '' });
  const go = async () => {
    err.textContent = '';
    try {
      const s = await api('POST', '/session', { user: user.value, password: pw.value }, { noLogin: true });
      S.session = s;
      S.csrf = s.csrf;
      shell();
      route();
    } catch (e) {
      err.textContent = e.status === 429 ? 'Too many failed logins. Wait a moment and try again.' : 'Login failed.';
      pw.value = '';
      pw.focus();
    }
  };
  pw.addEventListener('keydown', e => { if (e.key === 'Enter') go(); });
  user.addEventListener('keydown', e => { if (e.key === 'Enter') pw.focus(); });
  app.append(el('div', { class: 'login-box' },
    el('div', { class: 'brand' }, el('img', { src: '/assets/icon.svg', alt: '' }), 'OBC Database'),
    el('label', { for: 'login-user', text: 'User' }), user,
    el('label', { for: 'login-password', text: 'Password' }), pw,
    err, el('button', { class: 'primary', text: 'Log in', onclick: go }),
    el('p', { class: 'dim', text: 'Use the same account as in OBC Editor.' })));
  user.focus();
}

function startEvents() {
  if (S.es) S.es.close();
  const es = new EventSource(API + '/events');
  S.es = es;
  const apply = h => {
    S.health = h;
    const dot = document.getElementById('status-dot');
    if (dot) {
      dot.className = 'dot ' + (h.status === 'ok' ? 'ok' : h.status === 'degraded' ? 'degraded' : 'down');
      dot.title = `${h.status} — ${h.sessions} session(s)`;
    }
    const ro = document.getElementById('ro-banner');
    if (ro) ro.classList.toggle('hidden', !h.read_only);
  };
  es.addEventListener('hello', e => apply(JSON.parse(e.data)));
  es.addEventListener('status', e => {
    const h = JSON.parse(e.data);
    apply(h);
    if (S.live.status) S.live.status(h);
  });
  for (const kind of ['node', 'session', 'journal', 'users', 'job'])
    es.addEventListener(kind, e => { const d = JSON.parse(e.data); if (kind === 'job') onJobEvent(d); else if (S.live[kind]) S.live[kind](d); });
  es.onerror = () => { const dot = document.getElementById('status-dot'); if (dot) dot.className = 'dot down'; };
}

function route() {
  if (!S.session) return;
  const h = location.hash.replace(/^#\/?/, '') || 'dashboard';
  const [page, ...rest] = h.split('/');
  const main = document.getElementById('main');
  if (!main) return;
  S.live = {};
  S.page = page;
  for (const a of document.querySelectorAll('.sidebar a')) a.classList.toggle('active', a.dataset.page === page);
  clear(main);
  const fn = ROUTES[page] || notFound;
  main.dataset.page = page;
  Promise.resolve(fn(main, rest.join('/'))).catch(e => {
    if (e && e.status === 401) return;
    main.append(el('p', { class: 'err', text: 'Cannot show this page: ' + (e && e.message) }));
  });
}

function notFound(main) { main.append(el('h1', { text: 'Not found' }), el('p', { text: 'There is no such page.' })); }


// ---------------------------------------------------------------- dashboard (WEB§3.1)

async function pageDashboard(main) {
  main.append(el('h1', { text: 'Dashboard' }));
  const box = el('div', { class: 'cards' });
  main.append(box);
  const render = s => {
    clear(box);
    const L = s.listeners || {};
    const bothUp = s.corba.naming && s.corba.server;
    box.append(el('div', { class: 'card' + (bothUp ? '' : ' alert') }, el('h3', { text: 'Services' }),
      kvBox(
        'State', el('span', { class: s.status === 'ok' ? 'ok' : 'warn', text: s.status }),
        'Naming service', `${s.corba.naming ? 'running' : 'down'} — port ${L.naming.port} on ${L.naming.addresses.join(', ')}`,
        'Database server', `${s.corba.server ? 'running' : 'down'} — “${L.server.name}” port ${L.server.port}`,
        'Web interface', `port ${L.http.port}${L.http.tls ? ' (HTTPS)' : ''} on ${L.http.addresses.join(', ')}`,
        'Connection', el('span', { class: 'mono', text: s.connection }))));
    box.append(el('div', { class: 'card' }, el('h3', { text: 'Instance' }),
      kvBox( 'Version', s.version, 'Instance', el('span', { class: 'mono', text: s.instance }),
        'Data directory', el('span', { class: 'mono', text: s.data_dir }), 'Started', fmtDate(s.started_at),
        'Uptime', `${Math.floor(s.uptime_s / 3600)} h ${Math.floor(s.uptime_s / 60) % 60} min`,
        'Storage format', s.storage_format)));
    const m = s.session_counts.by_module;
    box.append(el('div', { class: 'card' }, el('h3', { text: 'Activity' }),
      el('div', { class: 'big', text: `${s.session_counts.total} session(s)` }),
      kvBox(
        'Renderers / editors', `${m.engine} / ${m.gui}`, 'OBC / other', `${m.obc} / ${m.other + m.terminal}`,
        'Orphaned', s.session_counts.orphaned, 'Open files', `${s.open_files} (${s.open_writes} writing)`,
        'Locks / check-outs', `${s.locks} / ${s.checked_out}`,
        'Requests', `${s.requests.rate.toFixed(1)}/s now, peak ${s.requests.peak.toFixed(1)}/s, average ${s.requests.average.toFixed(2)}/s`)));
    const free = s.disk.free_mb, min = s.disk.min_free_mb;
    const meter = el('div', { class: 'meter' + (s.disk.read_only ? ' warn' : '') }, el('div'));
    meter.firstChild.style.width = Math.min(100, Math.round(100 * min / Math.max(free, 1))) + '%';
    box.append(el('div', { class: 'card' + (s.disk.read_only ? ' alert' : '') }, el('h3', { text: 'Storage' }),
      kvBox( 'Free', `${(free / 1024).toFixed(1)} GB`, 'Read-only below', `${min} MB`,
        'State', s.disk.read_only ? el('span', { class: 'warn', text: 'read-only' }) : 'writable',
        'Process memory', `${(s.memory_kb / 1024).toFixed(0)} MB`, 'Journal level', s.journal_level),
      el('div', { class: 'dim', text: 'reserve against free space' }), meter));
    const c = s.content;
    const types = kvBox(Object.entries(c.types).map(([name, t]) => [name, `${t.files} — ${fmtSize(t.bytes)}`]));
    box.append(el('div', { class: 'card' }, el('h3', { text: 'Content' }),
      kvBox( 'Projects / folders', `${c.projects} / ${c.folders}`, 'Files', `${c.files} — ${fmtSize(c.bytes)}`,
        'Revisions kept', `${c.revisions} — ${fmtSize(c.revision_bytes)}`), el('h3', { text: 'By type' }), types));
    const bk = s.backup || {};
    box.append(el('div', { class: 'card' }, el('h3', { text: 'Backup' }),
      kvBox('Last restore point', bk.last ? `${fmtDate(bk.last.time)} — ${bk.last.result}, ${bk.last.files} files, ${fmtSize(bk.last.bytes)}` : 'none',
        'Restore points', bk.points || 0, 'Schedule', bk.schedule || 'off', 'Next', bk.next ? fmtDate(bk.next) : '—',
        'Trash', `${c.trash || 0} file(s)`),
      isAdmin() ? el('div', { class: 'actions' }, el('button', { text: 'Back up now', onclick: backupNow }),
        el('button', { text: 'Restore points', onclick: () => { location.hash = '#/backup'; } })) : null));
    const acts = el('div', { class: 'actions' },
      el('button', { text: 'Copy connection settings', onclick: () => navigator.clipboard && navigator.clipboard.writeText(s.connection).then(() => toast('Copied.')) }),
      el('button', { text: 'Open log', onclick: () => { location.hash = '#/log'; } }));
    if (isAdmin()) {
      acts.append(el('button', { text: 'Restart', onclick: () => serverControl(true) }),
        el('button', { class: 'danger', text: 'Stop server', onclick: () => serverControl(false) }));
    }
    box.append(el('div', { class: 'card' }, el('h3', { text: 'Actions' }), acts));
    for (const w of s.warnings || []) box.prepend(el('div', { class: 'card alert' }, el('h3', { text: 'Warning' }), w));
  };
  const load = async () => render(await api('GET', '/status'));
  await load();
  let busy = false;
  S.live.status = async () => { if (busy) return; busy = true; try { await load(); } finally { busy = false; } };
}

async function serverControl(restart) {
  const s = await api('GET', '/sessions');
  const list = el('ul', null, s.sessions.map(x => el('li', { text: `${x.user ? x.user.nick : '?'} — ${x.module} on ${x.host}` })));
  const ok = await confirmBox(restart ? 'Restart the server?' : 'Stop the server?',
    `${s.sessions.length} session(s) are connected. Client sessions lose their connection; open saves are given a few seconds to finish.`,
    restart ? 'Restart' : 'Stop', true, s.sessions.length ? list : null);
  if (!ok) return;
  await attempt(() => api('POST', restart ? '/server/restart' : '/server/stop', {}), restart ? 'Restarting…' : 'Stopping…');
}

// ---------------------------------------------------------------- browse (WEB§3.2, 3.3)

const B = { folder: null, sel: null, view: 'list', types: new Set(), filter: '', expanded: new Set(), sort: 'name', items: [], tree: null };

async function pageBrowse(main, arg) {
  if (!S.types.length) S.types = (await api('GET', '/types')).types;
  const [idArg] = (arg || '').split('?');
  const selArg = new URLSearchParams((arg || '').split('?')[1] || '').get('sel');
  const root = await api('GET', '/tree?path=');
  B.root = root;
  B.folder = idArg || B.folder || root.id;
  if (selArg) B.sel = selArg;
  await expandTo(B.folder);
  const treePane = el('div', { class: 'pane tree' });
  const listPane = el('div', { class: 'pane' });
  const propPane = el('div', { class: 'pane props' });
  const grid = el('div', { class: 'browse' }, treePane, listPane, propPane);
  main.append(grid);
  B.panes = { treePane, listPane, propPane, grid };
  await renderTree();
  await renderList();
  await renderProps();
  S.live.node = d => onNodeEvent(d);
}

function onNodeEvent(d) {
  // refresh what the event touches (P§6.2 ids), debounced
  clearTimeout(B.refresh);
  B.refresh = setTimeout(async () => {
    if (S.page !== 'browse') return;
    const ids = [d.id1, d.id2, d.id3];
    if (ids.includes(B.folder) || d.event === 100 || d.event === 101 || d.event === 102 || d.event === 103) await renderTree();
    if (ids.includes(B.folder) || ids.some(i => B.items.some(n => n.id === i))) await renderList();
    if (B.sel && ids.includes(B.sel)) await renderProps();
  }, 250);
}

async function renderTree() {
  const pane = B.panes.treePane;
  const ul = el('ul');
  const build = async (node, depth) => {
    const li = el('li');
    const open = B.expanded.has(node.id) || depth === 0;
    const hasKids = node.folders > 0;
    const row = el('div', { class: 'row' + (node.id === B.folder ? ' sel' : ''), title: node.name },
      el('span', { class: 'tw', text: hasKids ? (open ? '▾' : '▸') : '' }), typeIcon(node), el('span', { text: node.name || '/' }),
      el('span', { class: 'count', text: node.files ? `(${node.files})` : '' }));
    row.querySelector('.tw').addEventListener('click', ev => {
      ev.stopPropagation();
      if (B.expanded.has(node.id)) B.expanded.delete(node.id); else B.expanded.add(node.id);
      renderTree();
    });
    row.addEventListener('click', () => openFolder(node.id));
    li.append(row);
    if (open && hasKids) {
      const kids = await api('GET', `/nodes/${node.id}/children?type=0&limit=10000`);
      const sub = el('ul');
      for (const k of kids.items.filter(k => k.kind !== 'file')) sub.append(await build(k, depth + 1));
      li.append(sub);
    }
    return li;
  };
  const root = await api('GET', `/nodes/${B.root.id}`);
  ul.append(await build(root, 0));
  clear(pane).append(ul);
}

// Expands the tree down to the folder `id`.
async function expandTo(id) {
  let n = await api('GET', `/nodes/${id}`).catch(() => null);
  B.expanded.add(id);
  while (n && n.parent) { B.expanded.add(n.parent); n = n.parent === B.root.id ? null : await api('GET', `/nodes/${n.parent}`).catch(() => null); }
}

async function openFolder(id) {
  B.folder = id;
  B.sel = null;
  history.replaceState(null, '', '#/browse/' + id);
  await expandTo(id);
  await renderTree();
  await renderList();
  await renderProps();
}

async function renderList() {
  const pane = B.panes.listPane;
  const data = await api('GET', `/nodes/${B.folder}/children?limit=10000&sort=${B.sort}`);
  B.items = data.items;
  B.node = data.node;
  const tb = el('div', { class: 'toolbar' });
  tb.append(el('strong', { text: data.node.root ? '/' : data.node.name }));
  tb.append(el('span', { class: 'grow' }));
  const f = el('input', { placeholder: 'Filter by name', value: B.filter, size: 14 });
  f.addEventListener('input', () => { B.filter = f.value; drawItems(); });
  tb.append(f);
  tb.append(el('button', { text: B.view === 'list' ? 'Grid' : 'List', onclick: () => { B.view = B.view === 'list' ? 'grid' : 'list'; drawItems(); } }));
  const canCreate = data.node.my && data.node.my.create;
  tb.append(el('button', { text: 'New folder', disabled: !canCreate, title: canCreate ? null : 'No write access to this folder', onclick: () => newFolder('folder') }));
  if (data.node.root) tb.append(el('button', { text: 'New project', disabled: !canCreate, onclick: () => newFolder('project') }));
  if (isAdmin()) {
    tb.append(el('button', { text: 'Export…', title: 'Export the selected file, or this folder, to an archive', onclick: () => exportDialog([B.sel || B.folder]) }));
    tb.append(el('button', { text: 'Import here…', onclick: () => { location.hash = '#/import/' + encodeURIComponent(data.node.path || '/'); } }));
  }
  const chips = el('div', { class: 'chips' });
  const present = new Map();
  for (const n of data.items) if (n.kind === 'file') present.set(n.type, n.type_name);
  for (const [t, name] of present) {
    const c = el('span', { class: 'chip' + (B.types.has(t) ? ' on' : ''), text: name });
    c.addEventListener('click', () => { if (B.types.has(t)) B.types.delete(t); else B.types.add(t); c.classList.toggle('on'); drawItems(); });
    chips.append(c);
  }
  const body = el('div');
  clear(pane).append(tb, chips, body);
  const drawItems = () => {
    clear(body);
    tb.querySelector('button').textContent = B.view === 'list' ? 'Grid' : 'List';
    const q = B.filter.toLowerCase();
    const items = B.items.filter(n => (!q || (n.link_name || n.name).toLowerCase().includes(q))
      && (n.kind !== 'file' || !B.types.size || B.types.has(n.type)));
    if (B.view === 'grid') {
      const g = el('div', { class: 'grid' });
      for (const n of items) {
        const thumb = el('div', { class: 'thumb' });
        if (n.kind === 'file' && n.my.read) {
          const img = el('img', { alt: '', loading: 'lazy', src: `${API}/nodes/${n.id}/thumbnail` });
          img.addEventListener('error', () => { img.replaceWith(typeIcon(n)); });
          thumb.append(img);
        } else thumb.append(typeIcon(n));
        const t = el('div', { class: 'tile' + (n.id === B.sel ? ' sel' : ''), title: n.link_name || n.name }, thumb,
          el('div', { class: 'name', text: n.link_name || n.name }), badges(n));
        t.addEventListener('click', () => select(n));
        t.addEventListener('dblclick', () => { if (n.kind !== 'file') openFolder(n.id); });
        g.append(t);
      }
      body.append(g);
      if (!items.length) body.append(el('div', { class: 'empty', text: 'This folder is empty.' }));
      return;
    }
    const sortBy = k => () => { B.sort = B.sort === k ? '-' + k : k; renderList(); };
    body.append(table([
      { label: '', render: n => typeIcon(n) },
      { label: 'Name', sort: sortBy('name'), render: n => el('span', null, n.link_name || n.name, badges(n)) },
      { label: 'Type', sort: sortBy('type'), render: n => n.type_name },
      { label: 'Size', num: true, sort: sortBy('size'), render: n => n.kind === 'file' ? fmtSize(n.size) : `${n.folders + n.files} item(s)` },
      { label: 'Modified', sort: sortBy('modified'), render: n => fmtDate(n.modified) },
      { label: 'By', render: n => nick(n.modified_by) },
      { label: 'Owner', render: n => nick(n.owner) },
      { label: 'Access', render: n => maskTicks(n.access) },
    ], items, {
      rowClass: n => n.id === B.sel ? 'sel' : null,
      onclick: (n) => select(n),
      empty: 'This folder is empty.',
    }));
    for (const tr of body.querySelectorAll('tbody tr')) {
      const idx = Array.from(tr.parentNode.children).indexOf(tr);
      const n = items[idx];
      if (n && n.kind !== 'file') tr.addEventListener('dblclick', () => openFolder(n.id));
    }
  };
  drawItems();
}

function badges(n) {
  const s = el('span');
  if (n.locked_by) s.append(el('span', { class: 'badge lock', title: 'locked', text: `locked by ${nick(n.locked_by.user)} (${n.locked_by.module})` }));
  if (n.checked_out_by) s.append(el('span', { class: 'badge co', text: `checked out by ${nick(n.checked_out_by)}` }));
  if (n.links > 1) s.append(el('span', { class: 'badge links', text: `${n.links} links` }));
  return s;
}

async function select(n) {
  B.sel = n.id;
  history.replaceState(null, '', `#/browse/${B.folder}?sel=${n.id}`);
  for (const r of B.panes.listPane.querySelectorAll('tr.sel, .tile.sel')) r.classList.remove('sel');
  await renderProps();
  const idx = B.items.indexOf(n);
  const rows = B.panes.listPane.querySelectorAll('tbody tr, .tile');
  if (rows[idx]) rows[idx].classList.add('sel');
}

async function newFolder(kind) {
  const v = await dialog(kind === 'project' ? 'New project' : 'New folder', [{ name: 'name', label: 'Name' }], 'Create');
  if (!v || !v.name) return;
  if (!checkName(v.name)) return;
  await attempt(() => api('POST', `/nodes/${B.folder}/folders`, { name: v.name, kind }), 'Created.');
  await renderTree();
  await renderList();
}

function checkName(name) {
  if (new TextEncoder().encode(name).length > 255) { toast('Names are limited to 255 bytes.', true); return false; }
  if (/[:;.,?*"<>{}\t\n ]/.test(name)) toast('Note: the name contains characters some Graphic Hub tools reject (: ; . , ? * " < > { } or spaces).');
  return true;
}

async function renderProps() {
  const pane = B.panes.propPane;
  clear(pane);
  const id = B.sel || B.folder;
  let n;
  try { n = await api('GET', `/nodes/${id}`); } catch (e) { B.sel = null; return; }
  const tabsEl = el('div', { class: 'tabs' });
  const body = el('div');
  pane.append(el('div', { class: 'toolbar' }, typeIcon(n), el('strong', { text: n.link_name || n.name || '/' })), actionsFor(n), tabsEl, body);
  const tabs = n.kind === 'file'
    ? [['General', propGeneral], ['Keywords', propKeywords], ['References', propRefs], ['Units', propUnits], ['History', propHistory], ['Add-ons', propAddons]]
    : [['General', propGeneral], ['Add-ons', propAddons]];
  let current = B.tab && tabs.some(t => t[0] === B.tab) ? B.tab : 'General';
  const show = async name => {
    current = name;
    B.tab = name;
    for (const b of tabsEl.children) b.classList.toggle('on', b.textContent === name);
    clear(body);
    await tabs.find(t => t[0] === name)[1](body, n);
  };
  for (const [name] of tabs) tabsEl.append(el('button', { text: name, onclick: () => show(name) }));
  await show(current);
}

function actionsFor(n) {
  const a = el('div', { class: 'actions' });
  const w = n.my.write, own = n.my.owner_or_admin;
  const why = 'Insufficient access rights';
  const btn = (text, fn, ok = true, cls) => el('button', { class: 'small ' + (cls || ''), text, disabled: !ok, title: ok ? null : why, onclick: fn });
  if (n.kind === 'file') {
    a.append(btn('Rename', () => renameNode(n), w), btn('Duplicate', () => duplicateFile(n), n.my.read),
      btn('Link to…', () => linkFile(n), true), btn('Move to…', () => moveNode(n), w),
      btn(n.checked_out_by ? 'Check in' : 'Check out', () => checkOut(n), w || (n.checked_out_by && n.checked_out_by.id === S.session.user.id)),
      btn('Unlock', () => unlockFile(n), !!n.locked_by),
      btn('Owner…', () => setOwner(n), own), btn('Access…', () => setAccess(n), own),
      el('a', { class: 'btn small', href: `${API}/nodes/${n.id}/blob`, text: 'Download', download: '' }),
      btn('Delete…', () => deleteFile(n), w, 'danger'));
  } else if (!n.root) {
    a.append(btn('Rename', () => renameNode(n), w && !n.system), btn('Move to…', () => moveNode(n), w && !n.system),
      btn('Owner…', () => setOwner(n), own), btn('Access…', () => setAccess(n), own),
      btn('Delete…', () => deleteFolder(n), w && !n.system, 'danger')); // with its subtree; the plan is shown first
  } else {
    a.append(btn('Owner…', () => setOwner(n), own), btn('Access…', () => setAccess(n), own));
  }
  return a;
}

async function refreshAll() { await renderTree(); await renderList(); await renderProps(); }

async function renameNode(n) {
  const v = await dialog('Rename', [{ name: 'name', label: 'New name', value: n.link_name || n.name }], 'Rename');
  if (!v || !v.name || !checkName(v.name)) return;
  const body = { name: v.name };
  if (n.kind === 'file') body.folder = B.folder;
  await attempt(() => api('PATCH', `/nodes/${n.id}`, body), 'Renamed.');
  await refreshAll();
}

async function pickFolder(title) {
  const v = await dialog(title, [{ name: 'path', label: 'Folder path', placeholder: '/folder/sub', value: '' }], 'Choose');
  if (!v) return null;
  try { const t = await api('GET', '/tree?path=' + encodeURIComponent(v.path)); if (t.kind === 'file') throw new Error('not a folder'); return t; }
  catch (e) { toast('No such folder: ' + v.path, true); return null; }
}

async function moveNode(n) {
  const dst = await pickFolder('Move to folder');
  if (!dst) return;
  await attempt(() => api('POST', `/nodes/${n.id}/move`, n.kind === 'file' ? { from_folder: B.folder, to_folder: dst.id } : { to_folder: dst.id }), 'Moved.');
  await refreshAll();
}

async function linkFile(n) {
  const dst = await pickFolder('Link to folder');
  if (!dst) return;
  await attempt(() => api('POST', `/nodes/${n.id}/links`, { folder: dst.id }), 'Linked.');
  await refreshAll();
}

async function duplicateFile(n) {
  const v = await dialog('Duplicate here', [{ name: 'name', label: 'Name of the copy', value: (n.link_name || n.name) + '_copy' }], 'Duplicate');
  if (!v) return;
  await attempt(() => api('POST', `/nodes/${n.id}/duplicate`, { folder: B.folder, from_folder: B.folder, name: v.name }), 'Duplicated.');
  await refreshAll();
}

async function checkOut(n) {
  await attempt(() => api('POST', `/nodes/${n.id}/${n.checked_out_by ? 'checkin' : 'checkout'}`, {}));
  await refreshAll();
}

async function unlockFile(n) {
  const l = n.locked_by;
  const ok = await confirmBox('Remove the lock?', `The file is locked by ${nick(l.user)} (${l.module} on ${l.host}). `
    + 'A renderer or editor that holds the lock may lose its edit lock and overwrite later changes. Only administrators can remove other users\' locks.', 'Unlock');
  if (!ok) return;
  await attempt(() => api('POST', `/nodes/${n.id}/unlock`, {}), 'Unlocked.');
  await refreshAll();
}

async function ensureUsers() {
  if (!S.users.length) S.users = (await api('GET', '/users')).users;
  return S.users;
}

async function setOwner(n) {
  const users = await ensureUsers();
  const fields = [{ name: 'owner', label: 'Owner', type: 'select', value: n.owner && n.owner.id, options: users.map(u => ({ value: u.id, label: `${u.nick} (${u.id})` })) }];
  if (n.kind !== 'file') fields.push({ name: 'recursive', label: 'Apply to everything below', type: 'checkbox' });
  const v = await dialog('Set owner', fields, 'Apply');
  if (!v) return;
  const r = await attempt(() => api('PUT', `/nodes/${n.id}/owner`, { owner: Number(v.owner), recursive: !!v.recursive }), 'Owner changed.');
  if (r && r.skipped && r.skipped.length) toast(`${r.skipped.length} node(s) skipped (not yours).`);
  await refreshAll();
}

async function setAccess(n) {
  const fields = [{ name: 'access', label: 'Access', type: 'mask', value: n.access, bits: 'access' }];
  if (n.kind !== 'file') fields.push({ name: 'recursive', label: 'Apply to everything below', type: 'checkbox' });
  const v = await dialog('Set access', fields, 'Apply', el('div', { class: 'help' },
    el('p', { text: 'User = the owner, Group = users in the owner\'s group, World = everybody else. Read lets a client load the file; write lets it save over the file or create files in a folder (if the user\'s own rights allow writing too).' })));
  if (!v) return;
  const r = await attempt(() => api('PUT', `/nodes/${n.id}/access`, { access: v.access, recursive: !!v.recursive }), 'Access changed.');
  if (r && r.skipped && r.skipped.length) toast(`${r.skipped.length} node(s) skipped (not yours).`);
  await refreshAll();
}

async function deleteFolder(n) {
  // The folder with everything below it (recursive delete, planned first).
  let plan;
  try { plan = await api('DELETE', `/nodes/${n.id}?recursive=1&dry_run=1`); } catch (e) { return toast(e.message, true); }
  const s = plan.summary || {};
  const what = el('div', null,
    el('p', { text: `${s.folders} folder(s), ${s.files_deleted} file(s) deleted` + (s.links_removed > s.files_deleted ? `, ${s.links_removed - s.files_deleted} link(s) to files kept elsewhere removed` : '') + '.' }),
    el('ul', { class: 'plan' }, plan.plan.slice(0, 200).map(x => el('li', {
      text: x.action === 'delete_folder' ? `delete folder: ${x.path}` : x.action === 'delete_file' ? `delete file: ${x.path}` : `remove link: ${x.path}` }))),
    plan.plan.length > 200 ? el('p', { text: `… and ${plan.plan.length - 200} more steps` }) : null);
  const probs = (plan.problems || []).map(p => el('p', { class: 'err', text: p }));
  if (probs.length) {
    await confirmBox('Cannot delete', 'The folder cannot be deleted:', 'Close', false, el('div', null, what, probs));
    return;
  }
  const empty = !s.files_deleted && !s.links_removed && s.folders === 1;
  if (!await confirmBox('Delete folder?', empty ? `Delete the empty folder “${n.name}”?` : `Delete “${n.name}” and everything in it? This cannot be undone.`, 'Delete', true, empty ? null : what)) return;
  await attempt(() => api('DELETE', `/nodes/${n.id}?recursive=1`), 'Deleted.');
  if (B.folder === n.id) B.folder = n.parent;
  B.sel = null;
  await refreshAll();
}

async function deleteFile(n) {
  const v = await dialog('Delete', [{ name: 'mode', label: 'What', type: 'select', value: n.links > 1 ? 'link' : 'all-links', options: [
    { value: 'link', label: 'Only the link in this folder' },
    { value: 'all-links', label: 'The file (all its links)' },
    { value: 'with-references', label: 'The file and references only it uses' },
  ].concat(isAdmin() ? [{ value: 'kill', label: 'Force delete (administrator)' }] : []) }], 'Show plan');
  if (!v) return;
  const q = `/nodes/${n.id}?mode=${v.mode}&folder=${B.folder}`;
  let plan;
  try { plan = await api('DELETE', q + '&dry_run=1'); } catch (e) { return toast(e.message, true); }
  const list = el('ul', { class: 'plan' }, plan.plan.map(s => el('li', { class: s.allowed === false ? 'bad' : null,
    text: s.action === 'remove_link' ? `remove link: ${s.path}` : `${s.action}: ${s.id}` })));
  const probs = (plan.problems || []).map(p => el('p', { class: 'err', text: p }));
  if (probs.length) {
    await confirmBox('Cannot delete', 'The plan has problems:', 'Close', false, el('div', null, list, probs));
    return;
  }
  if (!await confirmBox('Delete?', 'These steps will run:', 'Delete', true, list)) return;
  await attempt(() => api('DELETE', q), 'Deleted.');
  B.sel = null;
  await refreshAll();
}

async function propGeneral(body, n) {
  const kv = el('div', { class: 'kv' });
  const add = (k, v) => kv.append(el('span', { text: k }), v instanceof Node ? v : el('span', { text: v === undefined || v === null ? '—' : String(v) }));
  add('Name', n.name);
  if (n.kind === 'file') add('Link name', n.link_name);
  add('Type', n.type_name);
  add('Id', el('span', null, el('span', { class: 'mono', text: n.id }), ' ',
    el('button', { class: 'small', text: 'Copy', onclick: () => navigator.clipboard && navigator.clipboard.writeText(n.id) })));
  add('Path', n.path || '/');
  add('Owner', nick(n.owner));
  add('Access', el('span', null, maskTicks(n.access), ' ', el('span', { class: 'dim mono', text: n.access })));
  add('Created', fmtDate(n.created));
  add('Modified', `${fmtDate(n.modified)} by ${nick(n.modified_by)}`);
  if (n.kind === 'file') {
    add('Size', fmtSize(n.size));
    add('Checksum', el('span', { class: 'mono', text: n.checksum }));
    add('Original checksum', el('span', { class: 'mono', text: n.original_checksum || '—' }));
    add('Checked out by', nick(n.checked_out_by));
    add('Locked by', n.locked_by ? `${nick(n.locked_by.user)} (${n.locked_by.module})` : '—');
    add('Revision', n.rev);
    add('Folder links', el('div', null, (n.link_list || []).map(l => el('div', null, el('a', { href: '#/browse/' + l.folder, text: (l.path || '') + '/' + l.name })))));
  } else {
    add('Sub-folders', n.folders);
    add('Files', n.files);
    if (n.system) add('System folder', 'yes');
  }
  add('Expires', n.expires ? fmtDate(n.expires) : '—');
  const my = n.my;
  add('Your rights', `read ${my.read ? 'yes' : 'no'}, write ${my.write ? 'yes' : 'no'}${my.create !== undefined ? ', create ' + (my.create ? 'yes' : 'no') : ''}`);
  body.append(kv);
  if (n.kind === 'file' && n.my.read) {
    const img = el('img', { alt: '', src: `${API}/nodes/${n.id}/thumbnail` });
    img.addEventListener('error', () => img.remove());
    body.append(el('div', { class: 'tile' }, el('div', { class: 'thumb' }, img)));
  }
}

async function propKeywords(body, n) {
  const all = (await api('GET', '/keywords')).keywords;
  const have = new Set(n.keywords);
  const list = el('div', { class: 'chips' });
  for (const k of all) {
    const c = el('span', { class: 'chip' + (have.has(k.id) ? ' on' : ''), text: k.text });
    if (n.my.write) c.addEventListener('click', () => { if (have.has(k.id)) have.delete(k.id); else if (have.size < 20) have.add(k.id); c.classList.toggle('on', have.has(k.id)); });
    list.append(c);
  }
  const fresh = el('input', { placeholder: 'new keyword' });
  body.append(el('p', { class: 'dim', text: 'Click to assign (at most 20).' }), list,
    el('div', { class: 'toolbar' }, fresh, el('button', { class: 'small', text: 'Add', disabled: !n.my.write, onclick: async () => {
      if (!fresh.value) return;
      const k = await attempt(() => api('POST', '/keywords', { text: fresh.value }));
      if (k) { have.add(k.id); await attempt(() => api('PUT', `/nodes/${n.id}/keywords`, [...have]), 'Saved.'); renderProps(); }
    } }), el('span', { class: 'grow' }),
    el('button', { class: 'primary small', text: 'Save', disabled: !n.my.write, onclick: async () => {
      await attempt(() => api('PUT', `/nodes/${n.id}/keywords`, [...have]), 'Keywords saved.');
    } })));
}

async function propRefs(body, n) {
  const link = r => el('a', { href: '#', text: r.path || r.name || r.id, onclick: async ev => {
    ev.preventDefault();
    const x = await api('GET', `/nodes/${r.id}`);
    if (x.link_list && x.link_list.length) { B.sel = x.id; await openFolder(x.link_list[0].folder); B.sel = x.id; await renderProps(); }
  } });
  body.append(el('h3', { text: 'Uses' }), el('ul', null, (n.ref_list || []).map(r => el('li', null,
    r.exists ? link(r) : el('span', { class: 'err', text: `missing ${r.id}` }), r.type_name ? el('span', { class: 'dim', text: ' ' + r.type_name }) : null))));
  if (!(n.ref_list || []).length) body.append(el('p', { class: 'dim', text: 'No references.' }));
  body.append(el('h3', { text: 'Used by' }), el('ul', null, (n.referenced_by_list || []).map(r => el('li', null, link(r)))));
  if (!(n.referenced_by_list || []).length) body.append(el('p', { class: 'dim', text: 'Not referenced.' }));
}

async function propUnits(body, n) {
  if (!n.my.read) return body.append(el('p', { class: 'dim', text: 'No read access.' }));
  const u = await api('GET', `/nodes/${n.id}/units`);
  body.append(table([
    { label: '#', key: 'index', num: true }, { label: 'Name', key: 'name' }, { label: 'Framed', render: x => x.framed ? 'yes' : 'no' },
    { label: 'Size', num: true, render: x => fmtSize(x.size) }, { label: 'Fragments', key: 'fragments', num: true },
  ], u.units));
  if (u.version_text) body.append(el('h3', { text: 'VERSION' }), el('pre', { class: 'logline', text: u.version_text }));
}

async function propHistory(body, n) {
  if (!n.my.read) return body.append(el('p', { class: 'dim', text: 'No read access.' }));
  const h = await api('GET', `/nodes/${n.id}/revisions`);
  body.append(table([
    { label: 'Rev', key: 'rev', num: true }, { label: 'Written', render: r => fmtDate(r.written) }, { label: 'By', render: r => nick(r.written_by) },
    { label: 'Module', key: 'module' }, { label: 'Size', num: true, render: r => fmtSize(r.size) },
    { label: '', render: r => r.current ? el('span', { class: 'dim', text: 'current' }) : el('button', { class: 'small', text: 'Restore', disabled: !n.my.write, onclick: async () => {
      if (!await confirmBox('Restore revision?', `Revision ${r.rev} becomes the current content (as a new revision; this can be undone).`, 'Restore', false)) return;
      await attempt(() => api('POST', `/nodes/${n.id}/revisions/${r.rev}/restore`, {}), 'Restored.');
      renderProps();
    } }) },
  ], h.revisions));
}

async function propAddons(body, n) {
  const a = await api('GET', `/nodes/${n.id}/addons`);
  const ta = el('textarea', { value: a.addons.map(x => x.xml).join('\n'), readonly: !isAdmin() });
  body.append(el('p', { class: 'dim', text: 'Add-on data (sys_AddOn) of this node. Administrators may edit the raw XML.' }), ta);
  if (isAdmin()) body.append(el('div', { class: 'actions' }, el('button', { class: 'small primary', text: 'Save', onclick: async () => {
    await attempt(() => api('PUT', `/nodes/${n.id}/addons`, { xml: ta.value }), 'Saved.');
  } })));
}

// ---------------------------------------------------------------- search (WEB§3.4)

async function pageSearch(main, arg) {
  if (!S.types.length) S.types = (await api('GET', '/types')).types;
  const params = new URLSearchParams(arg.startsWith('?') ? arg.slice(1) : arg);
  const q = el('input', { size: 40, placeholder: 'words, -exclude, wild*cards, <id>', value: params.get('q') || '' });
  const type = el('select', null, el('option', { value: '', text: 'All types' }), S.types.filter(t => t.id > 2).map(t => el('option', { value: t.id, text: t.name })));
  const scope = el('input', { size: 18, placeholder: 'folder path (optional)' });
  const from = el('input', { type: 'date' }), to = el('input', { type: 'date' });
  const res = el('div');
  const run = async () => {
    const p = new URLSearchParams();
    if (q.value) p.set('q', /^[0-9A-Fa-f]{8}-?[0-9A-Fa-f]{4}/.test(q.value) && !q.value.startsWith('<') ? '<' + q.value + '>' : q.value);
    if (type.value) p.set('type', type.value);
    if (from.value) p.set('modified_from', from.value);
    if (to.value) p.set('modified_to', to.value);
    if (scope.value) {
      try { p.set('scope', (await api('GET', '/tree?path=' + encodeURIComponent(scope.value))).id); }
      catch (e) { return toast('No such folder.', true); }
    }
    const r = await api('GET', '/search?' + p.toString() + '&limit=500');
    clear(res).append(el('p', { class: 'dim', text: `${r.total} file(s)` }), table([
      { label: '', render: n => typeIcon(n) }, { label: 'Name', render: n => el('span', null, n.link_name || n.name, badges(n)) },
      { label: 'Folder', key: 'folder' }, { label: 'Type', key: 'type_name' }, { label: 'Size', num: true, render: n => fmtSize(n.size) },
      { label: 'Modified', render: n => fmtDate(n.modified) }, { label: 'Owner', render: n => nick(n.owner) },
    ], r.items, { onclick: async n => {
      const x = await api('GET', `/nodes/${n.id}`);
      if (x.link_list && x.link_list.length) location.hash = `#/browse/${x.link_list[0].folder}?sel=${n.id}`;
    }, empty: 'No matches.' }));
  };
  q.addEventListener('keydown', e => { if (e.key === 'Enter') run(); });
  main.append(el('h1', { text: 'Search' }),
    el('div', { class: 'toolbar' }, q, type, scope, el('label', { text: 'modified' }), from, el('label', { text: 'to' }), to,
      el('button', { class: 'primary', text: 'Search', onclick: run })),
    el('div', { class: 'help' }, el('p', { text: 'Spaces separate words that must all match (names, folders, owner, id, type, keywords, dates). -word excludes; * ? [a-z] are wildcards; <id> or {id} finds by id prefix.' })),
    res);
  if (q.value) run();
}

// ---------------------------------------------------------------- sessions (WEB§3.5)

async function pageSessions(main) {
  main.append(el('h1', { text: 'Sessions' }));
  const tools = el('div', { class: 'toolbar' });
  const body = el('div');
  main.append(tools, body);
  const load = async () => {
    const s = await api('GET', '/sessions');
    clear(tools);
    if (isAdmin()) {
      tools.append(el('button', { text: 'Send message…', onclick: sendMessage }),
        el('span', { class: 'dim', text: `Limit: ${s.limit.mode}${s.limit.mode === 'max' ? ' ' + s.limit.max : ''}` }),
        el('button', { class: 'small', text: 'Session limit…', onclick: () => sessionLimit(s.limit).then(load) }));
    }
    clear(body).append(table([
      { label: 'Session', render: x => el('span', { class: 'mono', text: x.id }) },
      { label: 'User', render: x => nick(x.user) }, { label: 'Host', render: x => `${x.host} (${x.peer})` },
      { label: 'Module', render: x => `${x.module} — ${x.kind}`, }, { label: 'Flags', key: 'flags' },
      { label: 'Login', render: x => fmtDate(x.login_time) }, { label: 'Last activity', render: x => fmtDate(x.last_activity) },
      { label: 'Open', key: 'open_files', num: true },
      { label: 'Locks', render: x => x.locks.length ? el('details', null, el('summary', { text: String(x.locks.length) }), x.locks.map(l => el('div', { class: 'mono', text: l.path || l.id }))) : '0' },
      { label: 'State', render: x => x.state === 'orphaned' ? el('span', { class: 'warn', text: `orphaned (${x.expires_in_s} s left)` }) : 'connected' },
      { label: 'Filter', render: x => el('span', { class: 'mono', text: x.mask }) },
      { label: '', render: x => isAdmin() ? el('span', null,
        el('button', { class: 'small', text: 'Disconnect', disabled: x.state === 'orphaned', onclick: async () => {
          if (!await confirmBox('Disconnect?', 'The connection of this session is closed; its sessions become orphaned and keep their locks until the orphan timeout.', 'Disconnect')) return;
          await attempt(() => api('POST', `/sessions/${x.id}/disconnect`, {}), 'Disconnected.');
          setTimeout(load, 300);
        } }), ' ',
        el('button', { class: 'small danger', text: 'End', onclick: async () => {
          const locks = x.locks.length ? el('ul', null, x.locks.map(l => el('li', { text: l.path || l.id }))) : null;
          if (!await confirmBox('End session?', `The session ends now and releases ${x.locks.length} lock(s). A renderer or editor may lose its edit lock.`, 'End session', true, locks)) return;
          await attempt(() => api('DELETE', `/sessions/${x.id}`), 'Session ended.');
          load();
        } })) : '' },
    ], s.sessions, { empty: 'No sessions.' }));
  };
  await load();
  S.live.session = () => load();
}

async function sendMessage() {
  const [users, groups] = await Promise.all([ensureUsers(), api('GET', '/groups')]);
  const v = await dialog('Send message', [
    { name: 'to', label: 'To', type: 'select', value: 'all', options: [{ value: 'all', label: 'Everybody' }]
      .concat(users.map(u => ({ value: 'user:' + u.id, label: 'User ' + u.nick })))
      .concat(groups.groups.map(g => ({ value: 'group:' + g.id, label: 'Group ' + g.name }))) },
    { name: 'text', label: 'Message' }], 'Send');
  if (!v || !v.text) return;
  const r = await attempt(() => api('POST', '/messages', v));
  if (r) toast(`Sent to ${r.sent} session(s).`);
}

async function sessionLimit(cur) {
  const v = await dialog('Session limit', [
    { name: 'mode', label: 'Mode', type: 'select', value: cur.mode, options: [
      { value: 'none', label: 'No limit' }, { value: 'max', label: 'At most N sessions' },
      { value: 'no_new', label: 'No new logins' }, { value: 'admins_only', label: 'No new logins except administrators' }] },
    { name: 'max', label: 'N', type: 'number', value: cur.max || 10 },
    { type: 'note', text: 'The limit applies until the server restarts.' }], 'Apply');
  if (!v) return;
  await attempt(() => api('PUT', '/sessions/limit', { mode: v.mode, max: Number(v.max) }), 'Limit set.');
}

// ---------------------------------------------------------------- users and groups (WEB§3.7)

async function pageUsers(main) {
  main.append(el('h1', { text: 'Users & Groups' }));
  const uBox = el('div'), gBox = el('div'), calc = el('div', { class: 'card' });
  main.append(uBox, el('div', { class: 'cards wide' }, gBox, calc), rightsHelp());
  const load = async () => {
    const [u, g] = await Promise.all([api('GET', '/users'), api('GET', '/groups')]);
    S.users = u.users;
    S.groups = g.groups;
    clear(uBox).append(el('div', { class: 'toolbar' }, el('h2', { text: 'Users' }), el('span', { class: 'grow' }),
      isAdmin() ? el('button', { class: 'primary', text: 'New user…', onclick: () => editUser(null).then(load) }) : null),
    table([
      { label: 'Id', key: 'id', num: true }, { label: 'Nick name', key: 'nick' }, { label: 'Full name', key: 'full_name' },
      { label: 'Group', render: x => x.group_name || x.group },
      { label: 'Status', render: x => el('span', { class: x.active ? '' : 'dim', text: (x.active ? 'active' : 'disabled') + (x.password === 'must_set' ? ', must set password' : '') }) },
      { label: 'Write rights U/G/W', render: x => el('span', null, maskTicks(x.rights), ' ', el('span', { class: 'dim mono', text: x.rights })) },
      { label: 'Last login', render: x => x.last_login ? `${fmtDate(x.last_login)} from ${x.last_host || '?'}` : '—' },
      { label: 'Sessions', key: 'sessions', num: true },
      { label: '', render: x => el('span', null,
        (isAdmin() || x.id === S.session.user.id) ? el('button', { class: 'small', text: 'Edit', onclick: () => editUser(x).then(load) }) : null, ' ',
        isAdmin() && x.id !== 1 ? el('button', { class: 'small danger', text: 'Delete', onclick: () => deleteUser(x).then(load) }) : null) },
    ], S.users));
    gBox.className = 'card';
    clear(gBox).append(el('div', null, el('div', { class: 'toolbar' }, el('h2', { text: 'Groups' }), el('span', { class: 'grow' }),
      isAdmin() ? el('button', { class: 'small primary', text: 'New group…', onclick: () => editGroup(null).then(load) }) : null),
    table([
      { label: 'Id', key: 'id', num: true }, { label: 'Name', key: 'name' },
      { label: 'Status', render: x => x.active ? 'active' : 'disabled' },
      { label: 'Default rights', render: x => el('span', null, maskTicks(x.rights), ' ', el('span', { class: 'dim mono', text: x.rights })) },
      { label: 'Members', key: 'members', num: true },
      { label: '', render: x => isAdmin() ? el('span', null, el('button', { class: 'small', text: 'Edit', onclick: () => editGroup(x).then(load) }), ' ',
        !x.builtin ? el('button', { class: 'small danger', text: 'Delete', disabled: x.members > 0, title: x.members ? 'Only empty groups can be deleted' : null,
          onclick: async () => { if (await confirmBox('Delete group?', `Delete the group “${x.name}”?`, 'Delete')) { await attempt(() => api('DELETE', `/groups/${x.id}`), 'Deleted.'); load(); } } }) : null) : '' },
    ], S.groups)));
    renderCalculator(calc);
  };
  await load();
  S.live.users = () => load();
}

async function editUser(u) {
  const groups = S.groups.length ? S.groups : (await api('GET', '/groups')).groups;
  const self = u && u.id === S.session.user.id && !isAdmin();
  const fields = self ? [{ name: 'full_name', label: 'Full name', value: u.full_name }] : [
    ...(u ? [] : [{ name: 'id', label: 'Id (empty = next free)', type: 'number', value: '' }]),
    { name: 'nick', label: 'Nick name', value: u ? u.nick : '' },
    { name: 'full_name', label: 'Full name', value: u ? u.full_name : '' },
    { name: 'group', label: 'Group', type: 'select', value: u ? u.group : (groups.find(g => g.id !== 1) || groups[0]).id,
      options: groups.map(g => ({ value: g.id, label: `${g.name} (${g.id})` })) },
    { name: 'active', label: 'Active', type: 'checkbox', value: u ? u.active : true },
    { name: 'rights', label: 'Rights', type: 'mask', value: u ? u.rights : null, bits: 'rights' },
    { name: 'inherit', label: 'Use the group defaults', type: 'checkbox', value: !u },
    { name: 'password', label: u ? 'New password (empty = keep)' : 'Password', type: 'password' },
    ...(u ? [{ name: 'must', label: 'Must set a new password', type: 'checkbox', value: u.password === 'must_set' }] : []),
  ];
  const extra = u && isAdmin() ? el('div', { class: 'actions' }, el('button', { class: 'small', text: 'Delete stored user settings', onclick: async () => {
    const r = await attempt(() => api('DELETE', `/users/${u.id}/settings`));
    if (r) toast(`${r.deleted} setting row(s) deleted.`);
  } })) : null;
  const v = await dialog(u ? `User ${u.nick}` : 'New user', fields, 'Save', extra);
  if (!v) return;
  if (self) return void await attempt(() => api('PATCH', `/users/${u.id}`, { full_name: v.full_name }), 'Saved.');
  const body = { nick: v.nick, full_name: v.full_name, group: Number(v.group), active: v.active };
  if (v.inherit) body.inherit_group = true; else body.rights = v.rights;
  if (!u) {
    if (v.id) body.id = Number(v.id);
    if (v.password) body.password = v.password;
    await attempt(() => api('POST', '/users', body), 'User added.');
    return;
  }
  if (v.must) body.must_set_password = true;
  const r = await attempt(() => api('PATCH', `/users/${u.id}`, body), 'Saved.');
  if (r && v.password) await attempt(() => api('PUT', `/users/${u.id}/password`, { password: v.password }), 'Password set.');
  else if (r && v.must && u.password !== 'must_set') await attempt(() => api('PUT', `/users/${u.id}/password`, { clear: 'must_set' }));
}

async function deleteUser(u) {
  if (!await confirmBox('Delete user?', `Delete the user “${u.nick}”? Client sessions of this user keep running until they log off.`, 'Delete')) return;
  let r = await api('DELETE', `/users/${u.id}`, undefined, { okStatuses: [409] }).catch(e => { toast(e.message, true); return null; });
  if (r && r.owned) {
    // the user owns nodes: ask for the new owner (WEB§3.7) and run the set-owner pass
    const v = await dialog(`Delete ${u.nick}`, [{ type: 'note', text: `${u.nick} owns ${r.owned} folder(s) or file(s). Who owns them afterwards?` },
      { name: 'owner', label: 'New owner', type: 'select', value: 1, options: S.users.filter(x => x.id !== u.id).map(x => ({ value: x.id, label: x.nick })) }], 'Delete user');
    if (!v) return;
    r = await attempt(() => api('DELETE', `/users/${u.id}?new_owner=${v.owner}`));
  } else if (r && r.error) {
    return toast(r.error.message, true);
  }
  if (r && r.deleted) toast('User deleted.');
}

async function editGroup(g) {
  const v = await dialog(g ? `Group ${g.name}` : 'New group', [
    ...(g ? [] : [{ name: 'id', label: 'Id (empty = next free)', type: 'number' }]),
    { name: 'name', label: 'Name', value: g ? g.name : '' },
    { name: 'active', label: 'Active', type: 'checkbox', value: g ? g.active : true },
    { name: 'rights', label: 'Default rights', type: 'mask', value: g ? g.rights : '0x0133', bits: 'rights' },
    ...(g ? [{ name: 'add', label: 'Add member (user id)', type: 'number' }] : []),
  ], 'Save');
  if (!v) return;
  const body = { name: v.name, active: v.active, rights: v.rights };
  if (!g) {
    if (v.id) body.id = Number(v.id);
    await attempt(() => api('POST', '/groups', body), 'Group added.');
  } else {
    if (v.add) body.add_members = [Number(v.add)];
    await attempt(() => api('PATCH', `/groups/${g.id}`, body), 'Saved.');
  }
}

function renderCalculator(card) {
  const user = el('select', null, S.users.map(u => el('option', { value: u.id, text: u.nick })));
  user.value = String(S.session.user.id);
  if (!isAdmin()) user.disabled = true;
  const path = el('input', { placeholder: '/folder/file', size: 22 });
  const out = el('div');
  const go = async () => {
    try {
      const n = await api('GET', '/tree?path=' + encodeURIComponent(path.value));
      const r = await api('GET', `/rights/effective?user=${user.value}&node=${n.id}`);
      clear(out).append(kvBox( 'Class', r.class, 'Read', r.read ? 'yes' : 'no', 'Write', r.write ? 'yes' : 'no',
        ...(r.create !== undefined ? ['Create inside', r.create ? 'yes' : 'no'] : []), 'Owner or admin', r.owner_or_admin ? 'yes' : 'no'),
        el('ul', null, r.explanation.map(t => el('li', { text: t }))));
    } catch (e) { clear(out).append(el('p', { class: 'err', text: e.message })); }
  };
  path.addEventListener('keydown', e => { if (e.key === 'Enter') go(); });
  clear(card).append(el('h2', { text: 'Effective rights' }), el('div', { class: 'toolbar' }, user, path, el('button', { text: 'Check', onclick: go })),
    el('p', { class: 'dim', text: 'Why can or can\'t a user save here? Pick the user and a folder or file path.' }), out);
}

function rightsHelp() {
  return el('div', { class: 'help' }, el('h3', { text: 'How rights work' }),
    el('p', { text: 'Every folder and file has an owner and an access mask with read and write for three classes: User (the owner), Group (users in the owner\'s group) and World (everybody else).' }),
    el('p', { text: 'Every user has a rights mask with the same layout. A user may write a node only when the node\'s access allows writing for the user\'s class and the user\'s own rights allow writing for that class too. Reading needs only the node\'s read bit.' }),
    el('p', { text: 'Creating a file or folder inside a folder needs the user\'s own User-write right and write access to the folder. New folders get the creator\'s group mask, new files the requested mask limited by the group mask.' }),
    el('p', { text: 'Administrators (group 1) can do everything. OBC Editor, OBC Renderer and the other compatible clients see and enforce exactly these rights: a refused save shows the access-rights message.' }));
}

// ---------------------------------------------------------------- keywords and types (WEB§3.8)

async function pageKeywords(main) {
  main.append(el('h1', { text: 'Keywords' }));
  const kBox = el('div'), tBox = el('div');
  main.append(el('div', { class: 'cards' }, el('div', { class: 'card' }, kBox), el('div', { class: 'card' }, tBox)));
  const load = async () => {
    const [k, t] = await Promise.all([api('GET', '/keywords'), api('GET', '/types')]);
    S.types = t.types;
    const fresh = el('input', { placeholder: 'new keyword' });
    clear(kBox).append(el('h2', { text: 'Keywords' }), el('div', { class: 'toolbar' }, fresh,
      el('button', { text: 'Add', onclick: async () => { if (fresh.value) { await attempt(() => api('POST', '/keywords', { text: fresh.value }), 'Added.'); load(); } } })),
    table([
      { label: 'Id', key: 'id', num: true }, { label: 'Keyword', key: 'text' }, { label: 'Files', key: 'files', num: true },
      { label: '', render: x => el('span', null,
        el('button', { class: 'small', text: 'Files', onclick: () => keywordFiles(x) }), ' ',
        isAdmin() ? el('button', { class: 'small', text: 'Rename', onclick: async () => {
          const v = await dialog('Rename keyword', [{ name: 'text', label: 'Keyword', value: x.text }], 'Rename');
          if (v && v.text) { await attempt(() => api('PATCH', `/keywords/${x.id}`, { text: v.text }), 'Renamed.'); load(); }
        } }) : null, ' ',
        isAdmin() ? el('button', { class: 'small danger', text: 'Delete', onclick: async () => {
          const used = x.files > 0;
          if (!await confirmBox('Delete keyword?', used ? `“${x.text}” is used by ${x.files} file(s): it is removed from all of them.` : `Delete “${x.text}”?`, 'Delete')) return;
          await attempt(() => api('DELETE', `/keywords/${x.id}${used ? '?force=1' : ''}`), 'Deleted.');
          load();
        } }) : null) },
    ], k.keywords));
    clear(tBox).append(el('h2', { text: 'Object types' }), isAdmin() ? el('div', { class: 'toolbar' },
      el('button', { text: 'Add type…', onclick: async () => {
        const v = await dialog('Add object type', [{ name: 'id', label: 'Id', type: 'number' }, { name: 'name', label: 'Name (upper case)' }], 'Add');
        if (v) { await attempt(() => api('POST', '/types', { id: Number(v.id), name: v.name }), 'Added.'); load(); }
      } })) : '',
    table([{ label: 'Id', key: 'id', num: true }, { label: 'Name', key: 'name' }, { label: 'Files', key: 'files', num: true },
      { label: 'Size', num: true, render: x => fmtSize(x.bytes) }], t.types));
  };
  await load();
}

async function keywordFiles(k) {
  const r = await api('GET', `/keywords/${k.id}/files`);
  await confirmBox(`Files with “${k.text}”`, `${r.items.length} file(s)`, 'Close', false,
    el('ul', null, r.items.map(n => el('li', { text: n.link_name || n.name }))));
}

// ---------------------------------------------------------------- journal and log (WEB§3.6)

async function pageJournal(main) {
  main.append(el('h1', { text: 'Journal' }));
  const level = el('select', null, ['', 'info', 'warning', 'error'].map(v => el('option', { value: v, text: v || 'All levels' })));
  const q = el('input', { placeholder: 'contains' }), not = el('input', { placeholder: 'does not contain' });
  const from = el('input', { type: 'date' }), to = el('input', { type: 'date' });
  const live = el('input', { type: 'checkbox', checked: true });
  const body = el('div');
  let next = null;
  const params = () => {
    const p = new URLSearchParams();
    if (level.value) p.set('level', level.value);
    if (q.value) p.set('q', q.value);
    if (not.value) p.set('not', not.value);
    if (from.value) p.set('from', from.value);
    if (to.value) p.set('to', to.value + 'T23:59:59Z');
    return p;
  };
  const cols = [
    { label: 'Date', render: r => fmtDate(r.date) }, { label: 'Level', key: 'level_name' }, { label: 'Application', key: 'application_name' },
    { label: 'Object', render: r => r.object_path ? el('span', { class: 'mono', text: r.object_path }) : (r.object ? el('span', { class: 'mono dim', text: r.object }) : '') },
    { label: 'Text', key: 'text' },
  ];
  let rows = [];
  const draw = () => clear(body).append(table(cols, rows, { rowClass: r => 'lv-' + r.level_name, empty: 'No journal rows.' }),
    next ? el('button', { text: 'More…', onclick: more }) : '');
  const load = async () => {
    const r = await api('GET', '/journal?' + params().toString() + '&limit=200');
    rows = r.rows;
    next = r.next;
    draw();
  };
  const more = async () => {
    const r = await api('GET', '/journal?' + params().toString() + '&limit=200&cursor=' + next);
    rows = rows.concat(r.rows);
    next = r.next;
    draw();
  };
  const exp = fmt => { const a = el('a', { href: `${API}/journal/export?format=${fmt}&` + params().toString(), download: '' }); a.click(); };
  main.append(el('div', { class: 'toolbar' }, level, q, not, el('label', { text: 'from' }), from, el('label', { text: 'to' }), to,
    el('button', { class: 'primary', text: 'Filter', onclick: load }), el('label', null, live, ' live'),
    el('span', { class: 'grow' }), el('button', { text: 'Export JSONL', onclick: () => exp('jsonl') }), el('button', { text: 'Export CSV', onclick: () => exp('csv') }),
    isAdmin() ? el('button', { class: 'danger', text: 'Delete filtered…', onclick: async () => {
      const p = params();
      if (![...p.keys()].length) { if (!await confirmBox('Delete the whole journal?', 'No filter is set: every journal row is deleted.', 'Delete all')) return; p.set('all', '1'); }
      else if (!await confirmBox('Delete filtered rows?', 'All journal rows matching the filter are deleted.', 'Delete')) return;
      const r = await attempt(() => api('DELETE', '/journal?' + p.toString()));
      if (r) toast(`${r.deleted} row(s) deleted.`);
      load();
    } }) : null), body);
  await load();
  S.live.journal = () => { if (live.checked) { clearTimeout(S.jt); S.jt = setTimeout(load, 400); } };
}

async function pageLog(main) {
  main.append(el('h1', { text: 'Log' }));
  if (!isAdmin()) return main.append(el('p', { class: 'dim', text: 'The server log is shown to administrators only.' }));
  const level = el('select', null, ['DEBUG', 'INFO', 'WARN', 'ERROR'].map(v => el('option', { value: v, text: v })));
  level.value = 'INFO';
  const lines = el('select', null, [200, 500, 2000, 10000].map(v => el('option', { value: v, text: `${v} lines` })));
  lines.value = '500';
  const follow = el('input', { type: 'checkbox', checked: true });
  const body = el('div'), files = el('div', { class: 'actions' });
  const load = async () => {
    const r = await api('GET', `/log?lines=${lines.value}&level=${level.value}`);
    const atEnd = main.scrollTop + main.clientHeight >= main.scrollHeight - 30;
    clear(body).append(...r.lines.map(l => el('div', { class: 'logline ' + (l.split(' ')[1] || '').trim(), text: l })));
    if (follow.checked && atEnd) main.scrollTop = main.scrollHeight;
  };
  const f = await api('GET', '/log/files');
  for (const x of f.files) files.append(el('a', { class: 'btn small', href: `${API}/log/files/${encodeURIComponent(x.name)}`, download: '', text: `${x.name} (${fmtSize(x.size)})` }));
  level.addEventListener('change', load);
  lines.addEventListener('change', load);
  main.append(el('div', { class: 'toolbar' }, level, lines, el('label', null, follow, ' follow'), el('button', { text: 'Refresh', onclick: load })),
    el('div', { class: 'toolbar' }, el('span', { class: 'dim', text: 'Download:' }), files), body);
  await load();
  const timer = setInterval(() => { if (S.page !== 'log') return clearInterval(timer); if (follow.checked) load(); }, 3000);
}

// ---------------------------------------------------------------- settings and about (WEB§3.10, 3.11)

const SECTIONS = { server: 'Server', http: 'Web', storage: 'Storage', revisions: 'Revisions', backup: 'Backup',
  journal: 'Journal', log: 'Log', control: 'Control' };

async function pageSettings(main) {
  main.append(el('h1', { text: 'Settings' }));
  if (!isAdmin()) return main.append(el('p', { class: 'dim', text: 'Settings are shown to administrators only.' }));
  const c = await api('GET', '/config');
  const inputs = {};
  const box = el('div', { class: 'settings' });
  const bySec = {};
  for (const k of c.keys) (bySec[k.key.split('/')[0]] = bySec[k.key.split('/')[0]] || []).push(k);
  for (const [sec, keys] of Object.entries(bySec)) {
    const s = el('div', { class: 'section card' }, el('h2', { text: SECTIONS[sec] || sec }));
    for (const k of keys) {
      let input;
      if (k.kind === 'bool') input = el('select', null, el('option', { value: 'true', text: 'yes' }), el('option', { value: 'false', text: 'no' }));
      else if (k.kind.startsWith('enum:')) input = el('select', null, k.kind.slice(5).split('|').map(v => el('option', { value: v, text: v })));
      else input = el('input', { value: k.value, type: k.kind === 'int' ? 'number' : 'text', min: k.kind === 'int' ? 0 : null });
      const val = k.kind === 'bool' ? (['true', '1', 'yes', 'on'].includes(String(k.value).toLowerCase()) ? 'true' : 'false') : k.value;
      input.value = val;
      inputs[k.key] = [input, val];
      s.append(el('div', { class: 'row' }, el('label', { class: 'mono', text: k.key.split('/')[1] }), input,
        el('span', { class: 'dim' }, k.help, k.restart ? el('span', { class: 'restart', text: ' (restart)' }) : null)));
    }
    box.append(s);
  }
  const save = async () => {
    const changed = {};
    for (const [k, [i, old]] of Object.entries(inputs)) if (i.value !== old) changed[k] = i.value;
    if (!Object.keys(changed).length) return toast('Nothing changed.');
    const r = await attempt(() => api('PATCH', '/config', changed));
    if (!r) return;
    for (const k of Object.keys(changed)) inputs[k][1] = changed[k];
    if (r.restart_required.length) {
      if (await confirmBox('Restart now?', `Saved. These settings take effect after a restart: ${r.restart_required.join(', ')}.`, 'Restart now', false))
        await attempt(() => api('POST', '/server/restart', {}), 'Restarting…');
    } else toast('Saved.');
  };
  main.append(el('p', { class: 'dim', text: 'File: ' + c.file + ' (comments are kept).' }),
    el('div', { class: 'toolbar' }, el('button', { class: 'primary', text: 'Save', onclick: save })), box,
    c.unknown.length ? el('p', { class: 'warn', text: 'Unknown keys in the file (kept): ' + c.unknown.join(', ') }) : '');
}

async function pageAbout(main) {
  const a = await api('GET', '/about');
  const tokens = el('div');
  const loadTokens = async () => {
    const t = await api('GET', '/tokens');
    clear(tokens).append(table([{ label: 'Id', key: 'id' }, { label: 'Label', key: 'label' }, { label: 'Created', render: x => fmtDate(x.created) },
      { label: 'Expires', render: x => x.expires ? fmtDate(x.expires) : 'never' },
      { label: '', render: x => el('button', { class: 'small danger', text: 'Revoke', onclick: async () => { await attempt(() => api('DELETE', `/tokens/${x.id}`), 'Revoked.'); loadTokens(); } }) }],
    t.tokens, { empty: 'No API tokens.' }), el('button', { text: 'New API token…', onclick: async () => {
      const v = await dialog('New API token', [{ name: 'label', label: 'Label' }, { name: 'days', label: 'Expires after days (0 = never)', type: 'number', value: 90 }], 'Create');
      if (!v) return;
      const r = await attempt(() => api('POST', '/tokens', { label: v.label, expires_days: Number(v.days) }));
      if (r) await confirmBox('API token', 'Copy the token now; it is not shown again. Send it as "Authorization: Bearer <token>".', 'Done', false, el('pre', { class: 'mono', text: r.token }));
      loadTokens();
    } }));
  };
  main.append(el('h1', { text: 'About' }), el('div', { class: 'cards' },
    el('div', { class: 'card' }, el('div', { class: 'brand' }, el('img', { src: '/assets/icon.svg', alt: '' }), a.product),
      kvBox( 'Version', a.version, 'Part of', a.suite, 'Protocol', a.protocol, 'Build', a.build, 'Compiler', a.compiler,
        'Qt', a.qt, 'SQLite', a.sqlite, 'System', a.os)),
    el('div', { class: 'card' }, el('h3', { text: 'Third-party components' }), el('ul', null, a.third_party.map(l => el('li', { text: l }))),
      el('p', { class: 'dim', text: 'Documentation: the OBC Manual (the Help button at the top).' })),
    el('div', { class: 'card' }, el('h3', { text: 'Your API tokens' }), tokens)));
  await loadTokens();
}


// ---------------------------------------------------------------- jobs (WEB§5): progress over SSE

const JOBS = {}; // id -> callbacks waiting for the job's end
function onJobEvent(j) {
  for (const f of (JOBS[j.id] || [])) f(j);
  if (S.live.jobs) S.live.jobs(j);
}

// A progress box for a job; resolves with the finished job.
function jobPanel(id, title) {
  const bar = el('div', { class: 'meter' }, el('div'));
  const state = el('div', { class: 'dim', text: 'starting…' });
  const log = el('pre', { class: 'mono joblog' });
  const box = el('div', { class: 'card job' }, el('h3', { text: title }), state, bar, log);
  const show = j => {
    const pct = j.total ? Math.round(100 * j.done / j.total) : (j.state === 'done' ? 100 : 0);
    bar.firstChild.style.width = pct + '%';
    state.textContent = `${j.state}${j.phase ? ' — ' + j.phase : ''}${j.total ? ` ${j.done} / ${j.total}` : (j.done ? ` ${j.done}` : '')}`
      + (j.error ? ': ' + j.error : '');
    state.className = j.state === 'failed' ? 'err' : 'dim';
    log.textContent = (j.messages || []).join('\n');
  };
  const done = new Promise(resolve => {
    const finish = j => { show(j); if (['done', 'failed', 'cancelled'].includes(j.state)) { delete JOBS[id]; resolve(j); } };
    (JOBS[id] = JOBS[id] || []).push(finish);
    // the job may have finished before the stream saw it; poll once a second as well
    const poll = async () => {
      if (!JOBS[id]) return;
      const j = await api('GET', `/jobs/${id}`).catch(() => null);
      if (j) finish(j);
      if (JOBS[id]) setTimeout(poll, 1000);
    };
    setTimeout(poll, 300);
  });
  const cancel = el('button', { class: 'small', text: 'Cancel', onclick: () => attempt(() => api('DELETE', `/jobs/${id}`)) });
  box.append(el('div', { class: 'actions' }, cancel));
  done.then(j => { cancel.remove(); if (j.download) box.append(el('a', { class: 'btn', href: `${API}/jobs/${id}/download`, download: '', text: 'Download' })); });
  return { box, done };
}

async function runJob(container, title, start) {
  const r = await attempt(start);
  if (!r || !r.job) return null;
  const p = jobPanel(r.job, title);
  container.prepend(p.box);
  const j = await p.done;
  if (j.state === 'done') toast(title + ': done.'); else toast(title + ': ' + (j.error || j.state), true);
  return j;
}

async function upload(path, file) {
  const r = await fetch(API + path, { method: 'POST', credentials: 'same-origin',
    headers: { 'Content-Type': 'application/octet-stream', 'X-OBCDB-CSRF': S.csrf }, body: file });
  const data = await r.json().catch(() => null);
  if (!r.ok) throw new ApiError(r.status, data);
  return data;
}

async function backupNow() {
  const holder = document.getElementById('main');
  await runJob(holder, 'Backup', () => api('POST', '/backups', {}));
}

async function exportDialog(nodes) {
  const v = await dialog('Export', [
    { name: 'format', label: 'Format', type: 'select', value: 'via', options: [{ value: 'via', label: '.via archive (Viz Artist / Graphic Hub)' }, { value: 'vdb', label: '.vdb files + tree.json (tar)' }] },
    { name: 'refs', label: 'With the files they use', type: 'checkbox', value: true },
    { name: 'links', label: 'All folder links', type: 'checkbox', value: false }], 'Export');
  if (!v) return;
  const d = el('dialog');
  const close = el('button', { text: 'Close', onclick: () => { d.close(); d.remove(); } });
  const holder = el('div');
  d.append(el('h2', { text: 'Export' }), holder, el('div', { class: 'buttons' }, close));
  document.body.append(d);
  d.showModal();
  await runJob(holder, 'Export', () => api('POST', '/export', { nodes, format: v.format, with_references: v.refs, all_links: v.links }));
}

// ---------------------------------------------------------------- backup (WEB§3.9, ST§6)

async function pageBackup(main) {
  main.append(el('h1', { text: 'Backup' }));
  if (!isAdmin()) return main.append(el('p', { class: 'dim', text: 'Backups are for administrators.' }));
  const jobs = el('div');
  const list = el('div');
  const sched = el('div', { class: 'card' });
  main.append(el('div', { class: 'toolbar' }, el('button', { class: 'primary', text: 'Back up now', onclick: async () => { await runJob(jobs, 'Backup', () => api('POST', '/backups', {})); load(); } })),
    jobs, list, sched,
    el('p', { class: 'dim', text: 'A restore point is a consistent copy of the metadata taken while the server runs plus the content files it lists; '
      + 'content is shared between restore points (only new files are copied). Restoring builds a new data directory; the running one is never replaced.' }));
  const load = async () => {
    const b = await api('GET', '/backups');
    clear(list).append(el('h2', { text: 'Restore points' }), table([
      { label: 'Restore point', render: p => el('span', { class: 'mono', text: p.id }) },
      { label: 'Time', render: p => fmtDate(p.time) }, { label: 'Files', key: 'files', num: true },
      { label: 'Content files', key: 'blobs', num: true }, { label: 'Size', render: p => fmtSize(p.bytes), num: true },
      { label: 'Result', render: p => el('span', { class: p.result === 'ok' ? 'ok' : 'warn', text: p.result }) },
      { label: '', render: p => el('button', { class: 'small', text: 'Restore to new directory…', onclick: () => restorePoint(p) }) }],
    b.points, { empty: 'No restore points yet.' }));
    const s = b.schedule;
    const schedule = el('input', { value: s.schedule, placeholder: 'off | hourly | daily 03:00 | weekly sun 02:00' });
    const keep = el('input', { type: 'number', min: 1, value: s.keep });
    const dir = el('input', { value: s.dir });
    const cmd = el('input', { value: s.command, placeholder: 'program run with the restore point as argument' });
    const onShut = el('input', { type: 'checkbox', checked: s.on_shutdown });
    clear(sched).append(el('h2', { text: 'Schedule and retention' }), el('div', { class: 'form' },
      el('label', { text: 'Schedule' }), schedule, el('label', { text: 'Keep restore points' }), keep,
      el('label', { text: 'Directory' }), dir, el('label', { text: 'After a backup run' }), cmd,
      el('label', { text: 'Back up when the server stops' }), el('span', null, onShut)),
    el('div', { class: 'dim', text: `Directory now: ${s.dir_absolute}. Next scheduled backup: ${s.next ? fmtDate(s.next) : 'none'}.` }),
    el('div', { class: 'actions' }, el('button', { class: 'primary', text: 'Save', onclick: async () => {
      const r = await attempt(() => api('PUT', '/backups/schedule', { schedule: schedule.value, keep: Number(keep.value), dir: dir.value,
        command: cmd.value, on_shutdown: onShut.checked }), 'Saved.');
      if (r) load();
    } })));
  };
  const restorePoint = async p => {
    const v = await dialog(`Restore ${p.id}`, [
      { type: 'note', text: 'Builds a complete new data directory from this restore point (new instance id) and checks it. The running database is not touched.' },
      { name: 'to', label: 'New data directory (absolute path)', placeholder: '/srv/obc-db-restored' }], 'Restore');
    if (!v) return;
    const j = await runJob(jobs, `Restore ${p.id}`, () => api('POST', `/backups/${p.id}/restore`, { to: v.to }));
    if (j && j.state === 'done') {
      const r = j.result;
      jobs.prepend(el('div', { class: 'card' + (r.clean ? '' : ' alert') }, el('h3', { text: 'Restored' }),
        kvBox('Directory', el('span', { class: 'mono', text: r.data_dir }), 'Check', r.clean ? 'clean' : `${r.problems.length} problem(s)`,
          'Files', r.files, 'Start it', el('span', { class: 'mono', text: r.start }))));
    }
  };
  await load();
}

// ---------------------------------------------------------------- import / export (WEB§3.9, ST§8)

async function pageImport(main, arg) {
  main.append(el('h1', { text: 'Import / Export' }));
  if (!isAdmin()) return main.append(el('p', { class: 'dim', text: 'Imports and exports are for administrators.' }));
  const target = decodeURIComponent(arg || '') || '/';
  const jobs = el('div');
  const sel = (opts, v) => { const s = el('select', null, opts.map(([k, t]) => el('option', { value: k, text: t }))); s.value = v; return s; };
  // archive
  const viaFile = el('input', { type: 'file', accept: '.via' });
  const viaTo = el('input', { value: target });
  const viaMode = sel([['rebuild', 'rebuild the original structure'], ['under-target', 'original structure below the target'], ['target-only', 'everything into the target folder']], 'under-target');
  const viaOver = sel([['overwrite', 'overwrite existing files'], ['skip', 'skip existing files'], ['duplicate', 'import as duplicates']], 'overwrite');
  const keepOwner = el('input', { type: 'checkbox', checked: true }), keepDates = el('input', { type: 'checkbox', checked: true }),
    keepAccess = el('input', { type: 'checkbox', checked: true });
  const viaCard = el('div', { class: 'card' }, el('h2', { text: 'Import an archive (.via)' }), el('div', { class: 'form' },
    el('label', { text: 'Archive' }), viaFile, el('label', { text: 'Target folder' }), viaTo, el('label', { text: 'Structure' }), viaMode,
    el('label', { text: 'Existing files' }), viaOver, el('label', { text: 'Keep owner / dates / access' },),
    el('span', null, keepOwner, ' owner ', keepDates, ' dates ', keepAccess, ' access')),
  el('div', { class: 'actions' }, el('button', { class: 'primary', text: 'Import', onclick: () => {
    const f = viaFile.files[0];
    if (!f) return toast('Choose an archive first.', true);
    const q = new URLSearchParams({ to: viaTo.value, mode: viaMode.value, overwrite: viaOver.value, keep_owner: keepOwner.checked ? '1' : '0',
      keep_dates: keepDates.checked ? '1' : '0', keep_access: keepAccess.checked ? '1' : '0' });
    runJob(jobs, `Import ${f.name}`, () => upload('/import/via?' + q, f));
  } })));
  // .vdb files
  const vdbFile = el('input', { type: 'file', accept: '.vdb', multiple: true });
  const vdbTo = el('input', { value: target });
  const vdbCard = el('div', { class: 'card' }, el('h2', { text: 'Import .vdb files' }), el('div', { class: 'form' },
    el('label', { text: 'Files' }), vdbFile, el('label', { text: 'Target folder' }), vdbTo),
  el('div', { class: 'actions' }, el('button', { class: 'primary', text: 'Import', onclick: async () => {
    if (!vdbFile.files.length) return toast('Choose files first.', true);
    for (const f of vdbFile.files) await runJob(jobs, `Import ${f.name}`, () => upload('/import/vdb?' + new URLSearchParams({ to: vdbTo.value }), f));
  } })));
  // another hub
  const h = { host: el('input', { placeholder: 'gh-host' }), port: el('input', { type: 'number', value: 19396 }),
    server: el('input', { value: 'VizDbServer' }), user: el('input', { value: 'Admin' }),
    password: el('input', { type: 'password', autocomplete: 'off' }), from: el('input', { value: '/' }), to: el('input', { value: target }) };
  const flags = {};
  for (const k of ['users', 'keywords', 'settings', 'addons', 'dry_run', 'resume']) flags[k] = el('input', { type: 'checkbox', checked: k === 'dry_run' });
  const hubCard = el('div', { class: 'card' }, el('h2', { text: 'Import from another Graphic Hub' }), el('div', { class: 'form' },
    el('label', { text: 'Naming host' }), h.host, el('label', { text: 'Naming port' }), h.port, el('label', { text: 'Server name' }), h.server,
    el('label', { text: 'User' }), h.user, el('label', { text: 'Password' }), h.password,
    el('label', { text: 'Source folder' }), h.from, el('label', { text: 'Target folder here' }), h.to,
    el('label', { text: 'Also' }), el('span', null, flags.users, ' users and groups ', flags.keywords, ' keywords ', flags.settings, ' user settings ', flags.addons, ' add-ons'),
    el('label', { text: 'Run' }), el('span', null, flags.dry_run, ' dry run (count only) ', flags.resume, ' resume')),
  el('p', { class: 'dim', text: 'Read-only: only read operations are sent to the source hub; nothing there is locked or changed. '
    + 'The password is used for this login only and never stored. Imported users must get a new password here.' }),
  el('div', { class: 'actions' }, el('button', { class: 'primary', text: 'Start', onclick: () => {
    const body = { host: h.host.value, port: Number(h.port.value), server: h.server.value, user: h.user.value, password: h.password.value,
      from: h.from.value, to: h.to.value };
    for (const [k, c] of Object.entries(flags)) body[k] = c.checked;
    h.password.value = '';
    runJob(jobs, `${body.dry_run ? 'Dry run' : 'Import'} from ${body.host}`, () => api('POST', '/import/hub', body));
  } })));
  // export
  const exPaths = el('input', { value: target, placeholder: '/folder, /folder/file' });
  const exCard = el('div', { class: 'card' }, el('h2', { text: 'Export' }), el('div', { class: 'form' },
    el('label', { text: 'Folders or files (comma separated paths)' }), exPaths),
  el('div', { class: 'actions' }, el('button', { class: 'primary', text: 'Export…', onclick: async () => {
    const ids = [];
    for (const p of exPaths.value.split(',').map(x => x.trim()).filter(Boolean)) {
      const n = await attempt(() => api('GET', '/tree?path=' + encodeURIComponent(p)));
      if (!n) return;
      ids.push(n.id);
    }
    if (ids.length) exportDialog(ids);
  } })));
  const recent = el('div');
  main.append(jobs, el('div', { class: 'cards wide' }, viaCard, vdbCard, hubCard, exCard), el('h2', { text: 'Recent jobs' }), recent);
  const loadJobs = async () => {
    const r = await api('GET', '/jobs');
    clear(recent).append(table([{ label: 'Job', key: 'title' }, { label: 'State', key: 'state' }, { label: 'Started', render: j => fmtDate(j.started) },
      { label: 'Finished', render: j => fmtDate(j.finished) },
      { label: '', render: j => j.download && j.state === 'done' ? el('a', { class: 'btn small', href: `${API}/jobs/${j.id}/download`, download: '', text: 'Download' }) : '' }],
    r.jobs, { empty: 'No jobs yet.' }));
  };
  S.live.jobs = j => { if (['done', 'failed', 'cancelled'].includes(j.state)) loadJobs(); };
  await loadJobs();
}

// ---------------------------------------------------------------- maintenance (WEB§3.9, ST§10, §4.3)

async function pageMaintenance(main) {
  main.append(el('h1', { text: 'Maintenance' }));
  const admin = isAdmin();
  const jobs = el('div');
  const checkOut = el('div');
  const check = async fix => {
    const j = await runJob(jobs, fix ? 'Integrity check with fixes' : 'Integrity check', () => api('POST', '/maintenance/check', { fix }));
    if (!j || j.state !== 'done') return;
    const r = j.result;
    const groups = {};
    for (const p of r.problems) (groups[p.kind] = groups[p.kind] || []).push(p.text);
    clear(checkOut).append(el('div', { class: 'card' + (r.clean ? '' : ' alert') }, el('h3', { text: r.clean ? 'Clean' : `${r.problems.length} problem(s)` }),
      kvBox('Files', r.files, 'Revisions', r.revisions, 'Content files', r.blobs, 'Fixed', (r.fixed || []).length),
      Object.entries(groups).map(([k, l]) => [el('h4', { text: k }), el('ul', null, l.map(t => el('li', { class: 'mono', text: t })))]),
      r.warnings.length ? [el('h4', { text: 'Warnings (legal, e.g. dangling references)' }), el('ul', null, r.warnings.map(w => el('li', { class: 'mono dim', text: w.text })))] : null,
      (r.fixed || []).length ? [el('h4', { text: 'Fixed' }), el('ul', null, r.fixed.map(t => el('li', { class: 'mono', text: t })))] : null));
  };
  const checkCard = el('div', { class: 'card' }, el('h2', { text: 'Integrity check' }),
    el('p', { class: 'dim', text: 'Verifies the tree, links, every revision\'s content file and checksum, unit tables, keywords and orphans. '
      + '"Fix" removes orphans and rebuilds derived rows only, never content; saves wait while it runs.' }),
    el('div', { class: 'actions' }, el('button', { class: 'primary', text: 'Check', disabled: !admin, onclick: () => check(false) }),
      el('button', { text: 'Check and fix', disabled: !admin, onclick: () => check(true) }),
      el('button', { text: 'Prune old revisions now', disabled: !admin, onclick: () => attempt(async () => {
        const r = await api('POST', '/maintenance/prune-revisions', {});
        toast(`${r.pruned} revision(s) pruned.`);
      }) })), checkOut);
  const trashBox = el('div');
  const loadTrash = async () => {
    if (!admin) return clear(trashBox).append(el('p', { class: 'dim', text: 'The trash is shown to administrators.' }));
    const t = await api('GET', '/trash');
    clear(trashBox).append(el('div', null, el('p', { class: 'dim', text: t.keep_days > 0 ? `Deleted files stay ${t.keep_days} day(s) in the trash (storage.keep_deleted_days).` : 'The trash is off (storage.keep_deleted_days = 0): deleted files are gone at once.' }),
      table([{ label: 'Name', render: f => el('span', { text: f.name }) }, { label: 'Type', key: 'type_name' },
        { label: 'Was in', render: f => f.links.map(l => (l.path === '/' ? '' : (l.path || '?')) + '/' + l.name + (l.exists ? '' : ' (folder gone)')).join(', ') },
        { label: 'Deleted', render: f => fmtDate(f.deleted) }, { label: 'By', render: f => nick(f.deleted_by) },
        { label: 'Purged after', render: f => fmtDate(f.purge_after) }, { label: 'Size', render: f => fmtSize(f.size), num: true },
        { label: '', render: f => admin ? el('span', null,
          el('button', { class: 'small', text: 'Restore', onclick: async () => {
            let body = {};
            if (!f.links.some(l => l.exists)) {
              const v = await dialog('Restore into', [{ name: 'path', label: 'Folder path', value: '/' }], 'Restore');
              if (!v) return;
              const n = await attempt(() => api('GET', '/tree?path=' + encodeURIComponent(v.path)));
              if (!n) return;
              body = { folder: n.id };
            }
            if (await attempt(() => api('POST', `/trash/${f.id}/restore`, body), 'Restored.')) loadTrash();
          } }),
          el('button', { class: 'small danger', text: 'Purge', onclick: async () => {
            if (await confirmBox('Purge?', `${f.name} is deleted for good.`, 'Purge') && await attempt(() => api('DELETE', `/trash?id=${f.id}`), 'Purged.')) loadTrash();
          } })) : '' }], t.files, { empty: 'The trash is empty.' }),
      admin && t.files.length ? el('div', { class: 'actions' }, el('button', { class: 'danger', text: 'Empty the trash', onclick: async () => {
        if (await confirmBox('Empty the trash?', `${t.files.length} file(s) are deleted for good.`, 'Empty') && await attempt(() => api('DELETE', '/trash'), 'Emptied.')) loadTrash();
      } })) : null));
  };
  const dupBox = el('div');
  const loadDup = async () => {
    const d = await api('GET', '/maintenance/duplicates');
    clear(dupBox).append(d.groups.length ? d.groups.map(g => el('div', { class: 'dupgroup' },
      el('div', { class: 'dim mono', text: `${g.checksum} — ${fmtSize(g.size)} × ${g.files.length}` }),
      el('ul', null, g.files.map(f => el('li', null, el('a', { href: `#/browse/${f.folder || ''}?sel=${f.id}`, text: (f.path || f.name) })))))) : el('p', { class: 'dim', text: 'No duplicates.' }));
  };
  const expBox = el('div');
  const loadExp = async () => {
    const e = await api('GET', '/maintenance/expired');
    clear(expBox).append(table([{ label: 'File', render: f => el('a', { href: `#/browse/${f.folder || ''}?sel=${f.id}`, text: f.path || f.name }) },
      { label: 'Expired', render: f => fmtDate(f.expires) }], e.files, { empty: 'No expired files.' }));
  };
  const rOld = el('input', { placeholder: 'path or id of the file now used' }), rNew = el('input', { placeholder: 'path or id of its replacement' });
  const rOut = el('div');
  const resolve = async v => /^[0-9A-Fa-f]{8}-/.test(v.trim()) ? v.trim() : (await api('GET', '/tree?path=' + encodeURIComponent(v.trim()))).id;
  const replace = async dry => {
    const r = await attempt(async () => api('POST', '/maintenance/replace-references', { old: await resolve(rOld.value), new: await resolve(rNew.value), dry_run: dry }));
    if (!r) return;
    clear(rOut).append(el('div', null, table([{ label: 'File', render: x => x.path || x.name }, { label: 'Result', key: 'result' }], r.items, { empty: 'No file uses it.' }),
      dry && r.items.length ? el('button', { class: 'primary', text: `Replace in ${r.items.length} file(s)`, onclick: () => replace(false) }) : null));
    if (!dry) toast(`${r.replaced} file(s) changed (each gets a new revision).`);
  };
  const repCard = el('div', { class: 'card' }, el('h2', { text: 'Replace references' }),
    el('div', { class: 'form' }, el('label', { text: 'Used file' }), rOld, el('label', { text: 'Replacement (same type)' }), rNew),
    el('div', { class: 'actions' }, el('button', { text: 'Preview', disabled: !admin, onclick: () => replace(true) })), rOut);
  main.append(jobs, checkCard, el('div', { class: 'card' }, el('h2', { text: 'Trash' }), trashBox), repCard,
    el('div', { class: 'card' }, el('h2', { text: 'Duplicates (same content)' }), dupBox),
    el('div', { class: 'card' }, el('h2', { text: 'Expired files' }), expBox));
  S.live.node = () => { clearTimeout(S.trashTimer); S.trashTimer = setTimeout(() => { if (S.page === 'maintenance') loadTrash(); }, 500); };
  await Promise.all([loadTrash(), loadDup(), loadExp()]);
}

const ROUTES = {
  dashboard: pageDashboard, browse: pageBrowse, search: pageSearch, sessions: pageSessions, users: pageUsers,
  keywords: pageKeywords, journal: pageJournal, log: pageLog, settings: pageSettings, about: pageAbout,
  backup: pageBackup, import: pageImport, maintenance: pageMaintenance,
};

// ---------------------------------------------------------------- start

window.addEventListener('hashchange', route);
(async () => {
  try {
    const s = await api('GET', '/session', undefined, { noLogin: true });
    S.session = s;
    S.csrf = s.csrf || '';
    shell();
    route();
  } catch (e) {
    showLogin();
  }
})();
