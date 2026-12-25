// OBC Control - web operator panel (specs/control/README.md notes C4).
// Copyright (C) INTEGRA Mateusz Ryczko
// SPDX-License-Identifier: GPL-3.0-only
//
// The project loaded in OBC Control's window, as its On Air mode: tap a block's play
// area = Execute (Ctrl/Cmd+click = Preview), a group member runs its whole top-level
// group; the name strip, a long press or a right-click selects; the bar above the
// canvas runs Execute / Continue / Update / Out / Preview on the selected block. Tile
// fields keep their values in the project; Enter (Ctrl+Enter in a multi-line field)
// sends Update while the template is on air. Live through Server-Sent Events.
//
// Playlists (specs/control/README.md notes TL-3 web): a second view with the project's playlists through the
// REST API's playlist calls (under api/playlists): choose a playlist, its pages with their
// states, a row = the cursor, Read / Take / Continue / Update / Take Out / Take Out All /
// Initialize on the cursor page, the window's keys (F9 … Shift+F12, Up / Down).
'use strict';
(function () {
  // The desktop canvas' geometry (src/controlapp/ActionCanvas).
  const CELL_W = 172, CELL_H = 96, PAD = 4, STRIPE_GAP = 9, STATE_LINE = 20, ROW_H = 24;
  const margin = (depth) => 3 + 5 * depth;
  const headerHeight = (b) => b.titleSize === 'xlarge' ? 42 : b.titleSize === 'large' ? 34 : 28;

  const $ = (id) => document.getElementById(id);
  const grid = $('grid');
  const tabsBar = $('tabs');
  const conn = $('conn');
  let model = null;          // GET api/project
  let states = {};           // id -> {state, error, pvw, pvwError}
  let byId = new Map();      // id -> {block, parent, top}
  let tab = 0;
  let selected = '';
  let filter = '';
  const pending = new Map(); // "actionId\u0001fieldId" -> {timer, value}

  let view = 'actions';       // 'actions' | 'playlists'
  let lists = null;          // GET api/playlists (null = the playlists are not offered)
  let plId = '';             // the playlist shown
  let pl = null;             // GET api/playlists/{plId}

  try { tab = parseInt(localStorage.getItem('obcPanelTab') || '0', 10) || 0; } catch (e) { /* storage blocked */ }
  try { view = localStorage.getItem('obcPanelView') === 'playlists' ? 'playlists' : 'actions'; } catch (e) { /* storage blocked */ }
  try { plId = localStorage.getItem('obcPanelPlaylist') || ''; } catch (e) { /* storage blocked */ }

  // --- server -------------------------------------------------------------------------------

  async function api(method, path, body) {
    const opts = { method, credentials: 'same-origin', headers: { 'X-OBC-Panel': '1' } };
    if (body !== undefined) {
      opts.headers['Content-Type'] = 'application/json';
      opts.body = JSON.stringify(body);
    }
    const r = await fetch('api/' + path, opts);
    if (r.status === 401) {
      location.replace('login');
      throw new Error('login required');
    }
    let data = {};
    try { data = await r.json(); } catch (e) { /* empty */ }
    return { status: r.status, ok: r.ok && data.ok !== false, data };
  }

  async function loadProject() {
    try {
      const r = await api('GET', 'project');
      if (r.status !== 200) return;
      model = r.data;
      states = model.states || {};
      index();
      render();
    } catch (e) { /* the event stream reports the connection */ }
    loadPlaylists();
  }

  let source = null;
  function connect() {
    if (source) source.close();
    source = new EventSource('api/events');
    source.addEventListener('hello', () => { setConn(true); loadProject(); });
    source.addEventListener('project', (ev) => {
      let rev = 0;
      try { rev = JSON.parse(ev.data).revision; } catch (e) { /* none */ }
      if (!model || rev !== model.revision) loadProject();
    });
    source.addEventListener('state', (ev) => {
      try {
        const s = JSON.parse(ev.data);
        states[s.id] = s;
        paintState(s.id);
        updateVerbs();
        // A page's state (its id is the page's): the playlist shown is read again.
        if (pl && (pl.pages || []).some((p) => p.id === s.id)) reloadPlaylistSoon();
      } catch (e) { /* malformed */ }
    });
    source.onerror = () => {
      setConn(false);
      // A refused stream (the panel switched off, a login needed) is not retried by the browser.
      if (source.readyState === EventSource.CLOSED) setTimeout(connect, 3000);
      // A stream that ended because the session did: the page asks for a login.
      api('GET', 'project').catch(() => {});
    };
  }
  function setConn(on) {
    conn.textContent = on ? 'live' : 'reconnecting…';
    conn.classList.toggle('on', on);
    conn.classList.toggle('off', !on);
  }
  // A heartbeat keeps the session alive and the model fresh.
  setInterval(loadProject, 5 * 60 * 1000);

  // --- model ------------------------------------------------------------------------------------

  function index() {
    byId = new Map();
    const walk = (list, parent, top) => {
      for (const b of list) {
        byId.set(b.id, { block: b, parent, top: top || b });
        if (b.children) walk(b.children, b, top || b);
      }
    };
    (model.tabs || []).forEach((t) => walk(t.blocks || [], null, null));
    if (selected && !byId.has(selected)) selected = '';
  }
  const stateOf = (id) => states[id] || { state: 'idle' };
  function matches(b) {
    if (!filter) return true;
    if (b.name.toLowerCase().includes(filter)) return true;
    return (b.children || []).some(matches);
  }

  // --- drawing -------------------------------------------------------------------------------

  function el(tag, cls, parent) {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (parent) parent.appendChild(e);
    return e;
  }
  function icon(name, cls, parent) {
    const i = el('img', cls, parent);
    i.src = 'icons/' + name + '.svg';
    i.alt = '';
    i.draggable = false;
    return i;
  }
  function lightColour(hex) {
    const m = /^#([0-9a-f]{6})$/i.exec(hex || '');
    if (!m) return false;
    const v = parseInt(m[1], 16);
    const r = (v >> 16) / 255, g = ((v >> 8) & 255) / 255, b = (v & 255) / 255;
    return (Math.max(r, g, b) + Math.min(r, g, b)) / 2 > 0.6; // HSL lightness, as the desktop
  }

  function render() {
    // Keep the field being typed in (and its cursor) across a redraw.
    const focus = document.activeElement && document.activeElement.dataset && document.activeElement.dataset.key
      ? { key: document.activeElement.dataset.key, value: document.activeElement.value,
          start: document.activeElement.selectionStart, end: document.activeElement.selectionEnd }
      : null;
    document.title = (model.title ? model.title + ' — ' : '') + 'OBC Control';
    $('title').textContent = model.title || 'OBC Control';
    $('logout').hidden = !model.password;
    const tabs = model.tabs || [];
    if (tab >= tabs.length) tab = Math.max(0, tabs.length - 1);
    tabsBar.textContent = '';
    tabs.forEach((t, i) => {
      const b = el('button', i === tab ? 'current' : '', tabsBar);
      b.type = 'button';
      b.textContent = t.name;
      b.addEventListener('click', () => {
        tab = i;
        try { localStorage.setItem('obcPanelTab', String(i)); } catch (e) { /* storage blocked */ }
        render();
      });
    });
    tabsBar.hidden = tabs.length < 2;
    grid.textContent = '';
    let cols = 0, rows = 0;
    const blocks = tabs[tab] ? tabs[tab].blocks || [] : [];
    for (const b of blocks) {
      if (!matches(b)) continue;
      const L = b.layout;
      cols = Math.max(cols, L.col + L.cols);
      rows = Math.max(rows, L.row + L.rows);
      drawBlock(b, grid, { col: L.col, row: L.row, cols: L.cols, rows: L.rows }, 0, { x: 0, y: 0 });
    }
    grid.style.width = (2 * PAD + cols * CELL_W) + 'px';
    grid.style.height = (2 * PAD + rows * CELL_H) + 'px';
    if (!blocks.length) el('div', 'empty', grid).textContent = 'This tab has no actions.';
    if (focus) {
      const again = grid.querySelector('[data-key="' + CSS.escape(focus.key) + '"]');
      if (again) {
        again.value = focus.value;
        again.focus({ preventScroll: true });
        try { again.setSelectionRange(focus.start, focus.end); } catch (e) { /* number inputs */ }
      }
    }
    updateVerbs();
  }

  // `abs`: the block's absolute cells; `origin`: the parent tile's pixel origin.
  function drawBlock(b, parentEl, abs, depth, origin) {
    const m = margin(depth);
    const x = PAD + abs.col * CELL_W + m, y = PAD + abs.row * CELL_H + m;
    const w = abs.cols * CELL_W - 2 * m, h = abs.rows * CELL_H - 2 * m;
    const isGroup = b.type === 'group';
    const e = el('div', 'block' + (isGroup ? ' group' : ''), parentEl);
    e.dataset.id = b.id;
    if (b.titleSize) e.classList.add('size-' + b.titleSize);
    e.style.left = (x - origin.x) + 'px';
    e.style.top = (y - origin.y) + 'px';
    e.style.width = w + 'px';
    e.style.height = h + 'px';
    if (b.tooltip) e.title = b.tooltip;
    const head = isGroup ? Math.min(h, CELL_H - 2 * m) : h;
    const hh = headerHeight(b);

    if (isGroup && h > head + 1) {
      const inner = el('div', 'inner', e);
      inner.style.top = head + 'px';
    }
    // The colour strip with the type icon and the name.
    const strip = el('div', 'strip', e);
    strip.style.height = hh + 'px';
    const colour = /^#[0-9a-f]{6}$/i.test(b.colour || '') ? b.colour : '#42454a';
    strip.style.background = colour;
    const light = lightColour(colour);
    strip.style.color = light ? '#101418' : '#ffffff';
    if (light) strip.classList.add('light');
    icon(b.icon, 'ticon', strip);
    const name = el('span', 'name', strip);
    name.textContent = b.name;
    if (b.linked) icon('chain', 'chain', strip);
    if (isGroup && b.hidden > 0) el('span', 'more', strip).textContent = '+' + b.hidden;
    if (b.order) el('span', 'order', strip).textContent = String(b.order);

    // State line, PVW, shortcut, the Director's operation, the tile fields.
    const st = el('div', 'state', e);
    st.style.top = (hh + STRIPE_GAP) + 'px';
    el('span', 'text', st);
    el('span', 'pvw', st);
    const fields = (b.fields || []);
    if (b.shortcut) {
      if (fields.length) {
        el('span', 'key dim', st).textContent = b.shortcut;
      } else {
        const hint = el('div', 'hint', e);
        hint.textContent = b.shortcut;
        hint.style.top = (head - 20) + 'px';
      }
    }
    if (b.type === 'director' && b.op) {
      const op = el('div', 'op', e);
      op.style.left = (w - 35) + 'px';
      op.style.top = (head - 35) + 'px';
      icon(b.op, '', op);
    }
    if (fields.length) drawFields(b, e, hh, h);
    e.appendChild(el('div', 'frame'));
    paintState(b.id, e);

    if (isGroup) {
      // Children on the group's inner grid (clipped by the group, like the desktop).
      const inOrigin = { col: abs.col, row: abs.row + 1 };
      for (const c of b.children || []) {
        const L = c.layout;
        drawBlock(c, e, { col: inOrigin.col + L.col, row: inOrigin.row + L.row, cols: L.cols, rows: L.rows }, depth + 1, { x, y });
      }
    }
  }

  function drawFields(b, e, hh, h) {
    const top = hh + STRIPE_GAP + STATE_LINE;
    const height = h - top - 4;
    const fit = Math.floor((height + 2) / ROW_H);
    if (fit <= 0) return;
    const box = el('div', 'fields', e);
    box.style.top = top + 'px';
    box.style.height = Math.max(0, height) + 'px';
    for (const f of b.fields.slice(0, fit)) {
      const row = el('div', 'frow', box);
      const label = el('label', '', row);
      label.textContent = f.label;
      label.title = f.label;
      const key = b.id + '\u0001' + f.id;
      const p = pending.get(key);
      const value = p ? p.value : (f.value || '');
      const parts = f.type === 'duplet' ? 2 : f.type === 'triplet' ? 3 : 1;
      const inputs = [];
      const values = parts > 1 ? value.split(/\s+/) : [value];
      for (let i = 0; i < parts; ++i) {
        let input;
        const multi = f.type === 'richtext' && !f.singleLine;
        if (multi) {
          input = el('textarea', '', row);
          input.rows = 1;
        } else {
          input = el('input', '', row);
          if (f.type === 'integer' || f.type === 'float' || parts > 1) {
            input.type = 'number';
            input.inputMode = f.type === 'integer' ? 'numeric' : 'decimal';
            input.step = f.type === 'integer' ? '1' : 'any';
            const lo = (f.min || '').split(/\s+/)[parts > 1 ? i : 0];
            const hi = (f.max || '').split(/\s+/)[parts > 1 ? i : 0];
            if (lo !== undefined && lo !== '') input.min = lo;
            if (hi !== undefined && hi !== '') input.max = hi;
          } else {
            input.type = 'text';
          }
        }
        if (f.maxchar > 0) input.maxLength = f.maxchar;
        input.spellcheck = false;
        input.autocomplete = 'off';
        input.value = values[i] !== undefined ? values[i] : '';
        input.dataset.key = key + '\u0001' + i;
        input.title = f.label;
        inputs.push(input);
        input.addEventListener('input', () => {
          if (f.upper && input.type === 'text') {
            const s = input.selectionStart, t = input.selectionEnd;
            input.value = input.value.replace(/[a-z]/g, (c) => c.toUpperCase());
            try { input.setSelectionRange(s, t); } catch (err) { /* none */ }
          }
          edited(b, f, inputs, false);
        });
        input.addEventListener('keydown', (ev) => {
          ev.stopPropagation(); // the field's keys, never the panel's shortcuts
          const enter = ev.key === 'Enter';
          if (enter && (!multi || ev.ctrlKey || ev.metaKey)) {
            ev.preventDefault();
            edited(b, f, inputs, true);
          }
        });
      }
    }
  }

  // A tile field changed: stored after a pause; Enter stores at once and (only while
  // the template is on air) sends Update.
  function edited(b, f, inputs, commit) {
    const key = b.id + '\u0001' + f.id;
    const value = inputs.map((i) => i.value).join(' ');
    const p = pending.get(key);
    if (p) clearTimeout(p.timer);
    const send = async () => {
      try {
        const r = await api('PUT', 'actions/' + encodeURIComponent(b.id) + '/fields' + (commit ? '?commit=1' : ''), { [f.id]: value });
        const now = pending.get(key);
        if (now && now.value === value) pending.delete(key);
        if (!r.ok) toast(r.data.error || ('Not stored (' + r.status + ')'), true);
        else if (commit && r.data.sent) toast('Update sent: ' + b.name);
      } catch (e) { /* reported by the stream */ }
    };
    if (commit) {
      pending.set(key, { timer: 0, value });
      send();
    } else {
      pending.set(key, { timer: setTimeout(send, 400), value });
    }
  }

  function stateText(b, s) {
    switch (s.state) {
    case 'sending': return 'sending…';
    case 'error': return 'ERROR';
    case 'onair': {
      let t = 'ON AIR';
      const i = (b.summary || '').indexOf(' · ');
      if (b.type === 'template' && i >= 0) t += b.summary.slice(i);
      return t;
    }
    default: return b.summary || '';
    }
  }

  function paintState(id, elem) {
    const e = elem || grid.querySelector('.block[data-id="' + CSS.escape(id) + '"]');
    const info = byId.get(id);
    if (!e || !info) return;
    const b = info.block;
    const s = stateOf(id);
    e.classList.remove('st-onair', 'st-error', 'st-sending');
    if (s.state && s.state !== 'idle') e.classList.add('st-' + s.state);
    e.classList.toggle('selected', id === selected);
    const st = e.querySelector(':scope > .state');
    if (!st) return;
    const text = st.querySelector('.text');
    text.textContent = stateText(b, s);
    text.title = s.state === 'error' ? (s.error || '') : '';
    const pvw = st.querySelector('.pvw');
    const p = model && model.preview ? (s.pvw || 'idle') : 'idle';
    pvw.textContent = p === 'idle' ? '' : 'PVW';
    pvw.className = 'pvw' + (p === 'idle' ? '' : ' pvw-' + p);
    pvw.title = p === 'error' ? (s.pvwError || '') : '';
  }

  // --- selection and verbs -------------------------------------------------------------------

  function select(id) {
    const old = selected;
    selected = id || '';
    if (old) paintState(old);
    if (selected) paintState(selected);
    updateVerbs();
  }

  function updateVerbs() {
    const info = selected ? byId.get(selected) : null;
    const sel = $('sel');
    sel.textContent = '';
    if (!info) {
      sel.className = 'dim';
      sel.textContent = 'Tap a block to run it; long-press or right-click (or tap its name) to select it.';
    } else {
      sel.className = '';
      const b = el('b', '', sel);
      b.textContent = info.block.name;
      if (info.top !== info.block) {
        const t = el('span', 'dim', sel);
        t.textContent = ' — runs its group ' + info.top.name;
      }
    }
    for (const btn of document.querySelectorAll('#verbs button[data-verb]')) {
      const v = btn.dataset.verb;
      let ok = !!info && (info.top.verbs || []).includes(v);
      if (v === 'preview') ok = ok && !!(model && model.preview);
      btn.disabled = !ok;
    }
  }

  async function run(id, verb) {
    const info = byId.get(id);
    if (!info) return;
    const e = grid.querySelector('.block[data-id="' + CSS.escape(info.top.id) + '"]');
    if (e) {
      e.classList.add('pressed');
      setTimeout(() => e.classList.remove('pressed'), 160);
    }
    try {
      const r = await api('POST', 'actions/' + encodeURIComponent(id) + '/' + verb);
      if (!r.ok) toast(info.top.name + ': ' + (r.data.error || ('failed (' + r.status + ')')), true);
    } catch (e2) { /* reported by the stream */ }
  }

  for (const btn of document.querySelectorAll('#verbs button[data-verb]'))
    btn.addEventListener('click', () => { if (selected) run(selected, btn.dataset.verb); });

  // --- pointer: tap = Execute (play area), name strip / long press / right-click = select --------

  let press = null;
  function regionOf(target) {
    const blockEl = target.closest('.block');
    if (!blockEl) return null;
    const id = blockEl.dataset.id;
    if (target.closest('.fields')) return { id, region: 'fields', el: blockEl };
    if (target.closest('.strip')) return { id, region: 'strip', el: blockEl };
    if (blockEl.classList.contains('group')) {
      const head = blockEl.querySelector(':scope > .inner');
      const r = blockEl.getBoundingClientRect();
      const innerTop = head ? head.getBoundingClientRect().top : r.bottom;
      return { id, region: lastPoint.y < innerTop ? 'play' : 'inner', el: blockEl };
    }
    return { id, region: 'play', el: blockEl };
  }
  let lastPoint = { x: 0, y: 0 };
  grid.addEventListener('pointerdown', (ev) => {
    if (ev.button !== 0) return;
    if (ev.target.closest('input, textarea')) return;
    lastPoint = { x: ev.clientX, y: ev.clientY };
    const hit = regionOf(ev.target);
    if (!hit) { select(''); return; }
    press = { ...hit, x: ev.clientX, y: ev.clientY, long: false, preview: ev.ctrlKey || ev.metaKey };
    press.timer = setTimeout(() => {
      if (!press) return;
      press.long = true;
      select(press.id);
      if (navigator.vibrate) { try { navigator.vibrate(15); } catch (e) { /* none */ } }
    }, 550);
  });
  grid.addEventListener('pointermove', (ev) => {
    if (press && Math.hypot(ev.clientX - press.x, ev.clientY - press.y) > 10) {
      clearTimeout(press.timer);
      press = null;
    }
  });
  const cancel = () => { if (press) { clearTimeout(press.timer); press = null; } };
  grid.addEventListener('pointercancel', cancel);
  grid.addEventListener('pointerleave', cancel);
  grid.addEventListener('pointerup', (ev) => {
    if (!press) return;
    const p = press;
    press = null;
    clearTimeout(p.timer);
    if (p.long) return;
    if (ev.target.closest('.block') !== p.el && !p.el.contains(ev.target)) return;
    if (p.region === 'play') {
      run(p.id, p.preview && model && model.preview ? 'preview' : 'execute');
    } else {
      select(p.id);
    }
  });
  grid.addEventListener('contextmenu', (ev) => {
    if (ev.target.closest('input, textarea')) return;
    ev.preventDefault();
    lastPoint = { x: ev.clientX, y: ev.clientY };
    const hit = regionOf(ev.target);
    select(hit ? hit.id : '');
  });

  // --- keys (as the desktop, for the selected block; an action's own shortcut runs it) -----

  function keyText(ev) {
    let k = ev.key;
    if (/^F\d{1,2}$/.test(k)) { /* F1..F35 */ } else if (k.length === 1) k = k.toUpperCase();
    else if (k === ' ') k = 'Space';
    else if (k === 'Escape') k = 'Esc';
    else if (k === 'ArrowUp') k = 'Up';
    else if (k === 'ArrowDown') k = 'Down';
    else if (k === 'ArrowLeft') k = 'Left';
    else if (k === 'ArrowRight') k = 'Right';
    const mods = [];
    if (ev.ctrlKey) mods.push('Ctrl');
    if (ev.altKey) mods.push('Alt');
    if (ev.shiftKey && k.length > 1) mods.push('Shift');
    if (ev.metaKey) mods.push('Meta');
    return mods.concat([k]).join('+');
  }
  document.addEventListener('keydown', (ev) => {
    if (!model || ev.target.closest && ev.target.closest('input, textarea, select, dialog')) return;
    if (view === 'playlists') { playlistKey(ev); return; }
    if (ev.key === 'Enter' && selected) { ev.preventDefault(); run(selected, 'execute'); return; }
    if (ev.key === 'F9' && selected && model.preview) { ev.preventDefault(); run(selected, 'preview'); return; }
    if ((ev.ctrlKey || ev.metaKey) && (ev.key === 'u' || ev.key === 'U') && selected) { ev.preventDefault(); run(selected, 'update'); return; }
    if (ev.key === 'Escape') { select(''); return; }
    const k = keyText(ev);
    for (const [id, info] of byId) {
      if (info.block.shortcut && info.block.shortcut === k && !info.parent) {
        ev.preventDefault();
        run(id, 'execute');
        return;
      }
    }
  });

  // --- playlists ------------------------------------------------------------------------------

  const plRows = $('plRows');
  let plSeq = 0;          // the latest playlist request (older answers are dropped)
  let plTimer = 0;
  let plHold = 0;         // cursor moves on their way (the 2 s refresh waits)

  // The view switch: Actions (tabs, verb bar, canvas) or Playlists.
  function showView(v) {
    view = v === 'playlists' && lists ? 'playlists' : 'actions';
    try { localStorage.setItem('obcPanelView', view); } catch (e) { /* storage blocked */ }
    const p = view === 'playlists';
    $('playlists').hidden = !p;
    $('canvas').hidden = p;
    $('verbs').hidden = p;
    tabsBar.classList.toggle('off', p);
    for (const b of document.querySelectorAll('#views button'))
      b.classList.toggle('current', b.dataset.view === view);
    $('filter').placeholder = p ? 'Filter pages' : 'Filter by name';
    if (p) loadPlaylist();
  }
  for (const b of document.querySelectorAll('#views button'))
    b.addEventListener('click', () => showView(b.dataset.view));

  async function loadPlaylists() {
    try {
      const r = await api('GET', 'playlists');
      lists = r.status === 200 && Array.isArray(r.data) ? r.data : null;
    } catch (e) { return; }
    $('views').hidden = !lists;
    const sel = $('plSelect');
    sel.textContent = '';
    for (const l of lists || []) {
      const o = el('option', '', sel);
      o.value = l.id;
      o.textContent = l.name;
    }
    if (lists && !lists.some((l) => l.id === plId)) plId = lists.length ? lists[0].id : '';
    sel.value = plId;
    sel.hidden = !lists || !lists.length;
    if (!lists && view === 'playlists') showView('actions');
    else showView(view);
  }
  $('plSelect').addEventListener('change', (ev) => {
    plId = ev.target.value;
    try { localStorage.setItem('obcPanelPlaylist', plId); } catch (e) { /* storage blocked */ }
    pl = null;
    loadPlaylist();
  });

  async function loadPlaylist() {
    clearTimeout(plTimer);
    plTimer = 0;
    if (view !== 'playlists') return;
    const seq = ++plSeq;
    if (!plId) { pl = null; renderPlaylist(); return; }
    try {
      const r = await api('GET', 'playlists/' + encodeURIComponent(plId));
      if (seq !== plSeq) return;
      if (r.status === 404) { pl = null; loadPlaylists(); return; }
      if (r.status !== 200) return;
      pl = r.data;
      renderPlaylist();
    } catch (e) { /* reported by the stream */ }
  }
  function reloadPlaylistSoon() {
    if (view !== 'playlists' || plTimer) return;
    plTimer = setTimeout(loadPlaylist, 120);
  }
  // The cursor also moves in the window (a row chosen there): the playlist shown is read
  // again every 2 s while the page is visible.
  setInterval(() => { if (view === 'playlists' && !document.hidden && !plHold) loadPlaylist(); }, 2000);

  const cursorPage = () => (pl && (pl.pages || []).find((p) => p.id === pl.cursor)) || null;
  function layerText(p) {
    if (p.tl) return (p.tl.layer || '?') + ' \u00b7 ' + (p.tl.state || '?');
    const w = (p.layer || 'MAIN_LAYER').split('_')[0].toLowerCase();
    return w ? w[0].toUpperCase() + w.slice(1) : 'Main';
  }
  function pageStateText(s, preview) {
    switch (s) {
    case 'sending': return 'sending\u2026';
    case 'onair': return preview ? 'PVW' : 'ON AIR';
    case 'error': return 'ERROR';
    default: return '';
    }
  }
  function pageMatches(p) {
    if (!filter) return true;
    return [p.number, p.description, p.template].some((t) => (t || '').toLowerCase().includes(filter));
  }

  function renderPlaylist() {
    plRows.textContent = '';
    const empty = $('plEmpty');
    const adv = $('plAdvance');
    adv.hidden = !pl;
    if (pl) {
      adv.textContent = 'Advance after Take: ' + (pl.advance ? 'on' : 'off');
      adv.classList.toggle('on', !!pl.advance);
    }
    const pages = pl ? pl.pages || [] : [];
    let shown = 0;
    for (const p of pages) {
      if (!pageMatches(p)) continue;
      ++shown;
      const tr = el('tr', '', plRows);
      tr.dataset.id = p.id;
      if (p.id === pl.cursor) tr.classList.add('cursor');
      if (p.state && p.state !== 'idle') tr.classList.add('st-' + p.state);
      const cur = el('td', 'c-cursor', tr);
      if (p.id === pl.cursor) icon('cursor', '', cur);
      el('td', 'c-number', tr).textContent = p.number;
      el('td', 'c-desc', tr).textContent = p.description;
      const t = el('td', 'c-template', tr);
      t.textContent = (p.template || '').split('/').pop();
      t.title = p.template || '';
      const l = el('td', 'c-layer', tr);
      if (p.tl) icon('transition-logic', 'tl', l);
      el('span', '', l).textContent = layerText(p);
      const pg = el('td', 'c-pgm st st-' + (p.state || 'idle'), tr);
      pg.textContent = pageStateText(p.state, false);
      pg.title = p.state === 'error' ? (p.stateError || '') : '';
      const pv = el('td', 'c-pvw st pvw-' + (p.previewState || 'idle'), tr);
      pv.textContent = pageStateText(p.previewState, true);
    }
    empty.hidden = shown > 0;
    empty.textContent = !lists || !lists.length ? 'The project has no playlists.'
      : !pl ? '' : pages.length ? 'No page matches the filter.' : 'This playlist has no pages.';
    updateOps();
  }

  function updateOps() {
    const c = cursorPage();
    const pages = pl ? pl.pages || [] : [];
    for (const b of document.querySelectorAll('#plBar button[data-op]')) {
      const op = b.dataset.op;
      let ok;
      if (op === 'outall') ok = pages.length > 0;
      else if (op === 'initialize') ok = pages.some((p) => !!p.tl);
      else ok = !!c && (c.verbs || []).includes(op);
      b.disabled = !ok;
    }
  }

  // An op on the cursor page (or on the whole playlist).
  async function playlistOp(op) {
    if (!pl) return;
    const name = pl.name;
    try {
      const r = await api('POST', 'playlists/' + encodeURIComponent(pl.id) + '/' + op);
      if (!r.ok) toast(name + ': ' + (r.data.error || ('failed (' + r.status + ')')), true);
      if (pl && r.data.cursor !== undefined) pl.cursor = r.data.cursor;
    } catch (e) { /* reported by the stream */ }
    loadPlaylist();
  }
  for (const b of document.querySelectorAll('#plBar button[data-op]'))
    b.addEventListener('click', () => playlistOp(b.dataset.op));

  async function setCursor(pageId) {
    if (!pl || pl.cursor === pageId) return;
    pl.cursor = pageId; // at once on the page; the answer confirms it
    ++plSeq;            // an answer on its way from before is not shown
    ++plHold;
    renderPlaylist();
    try {
      const r = await api('PUT', 'playlists/' + encodeURIComponent(pl.id) + '/cursor', { page: pageId });
      if (!r.ok) toast(r.data.error || ('Cursor not moved (' + r.status + ')'), true);
    } catch (e) { /* reported by the stream */ }
    --plHold;
    if (!plHold) loadPlaylist();
  }
  plRows.addEventListener('click', (ev) => {
    const tr = ev.target.closest('tr');
    if (tr) setCursor(tr.dataset.id);
  });
  // Double-click = Read, as in the window.
  plRows.addEventListener('dblclick', (ev) => {
    const tr = ev.target.closest('tr');
    if (!tr || !pl) return;
    const p = (pl.pages || []).find((x) => x.id === tr.dataset.id);
    if (p && (p.verbs || []).includes('read')) playlistOp('read');
  });

  // The window's default playlist keys.
  function playlistKey(ev) {
    const plain = !ev.ctrlKey && !ev.metaKey && !ev.altKey;
    let op = '';
    if (plain && !ev.shiftKey && ev.key === 'F9') op = 'read';
    else if (plain && !ev.shiftKey && ev.key === 'F10') op = 'take';
    else if (plain && !ev.shiftKey && ev.key === 'F11') op = 'continue';
    else if (plain && !ev.shiftKey && ev.key === 'F12') op = 'out';
    else if (plain && ev.shiftKey && ev.key === 'F12') op = 'outall';
    else if ((ev.ctrlKey || ev.metaKey) && !ev.altKey && (ev.key === 'u' || ev.key === 'U')) op = 'update';
    else if (plain && !ev.shiftKey && (ev.key === 'ArrowDown' || ev.key === 'ArrowUp')) {
      ev.preventDefault();
      const pages = pl ? (pl.pages || []).filter(pageMatches) : [];
      const i = pages.findIndex((p) => p.id === pl.cursor);
      const j = ev.key === 'ArrowDown' ? (i < 0 ? 0 : i + 1) : i - 1;
      if (j >= 0 && j < pages.length) setCursor(pages[j].id);
      return;
    }
    if (!op) return;
    ev.preventDefault();
    const btn = document.querySelector('#plBar button[data-op="' + op + '"]');
    if (btn && !btn.disabled) playlistOp(op);
  }

  // --- the bar ------------------------------------------------------------------------------

  let toastTimer = 0;
  function toast(text, error) {
    const t = $('toast');
    t.textContent = text;
    t.classList.toggle('error', !!error);
    t.classList.add('show');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => t.classList.remove('show'), error ? 6000 : 2500);
  }

  $('filter').addEventListener('input', (ev) => {
    filter = ev.target.value.trim().toLowerCase();
    if (model) render();
    if (pl) renderPlaylist();
  });

  $('cleanup').addEventListener('click', () => {
    const ask = $('ask');
    $('askText').textContent = 'Empty every layer of every renderer of every channel and remove the unused scenes, images and '
      + 'other data from their memory? Every change made to the scenes is lost; what is on air goes off air now.';
    const go = async () => {
      try {
        const r = await api('POST', 'cleanup');
        toast(r.ok ? 'All channels cleaned up' : ('Clean up: ' + (r.data.error || r.status)), !r.ok);
      } catch (e) { /* reported by the stream */ }
    };
    if (typeof ask.showModal === 'function') {
      ask.returnValue = '';
      ask.onclose = () => { if (ask.returnValue === 'yes') go(); };
      ask.showModal();
    } else if (window.confirm($('askText').textContent)) {
      go();
    }
  });

  $('logout').addEventListener('click', async () => {
    try { await api('POST', 'logout'); } catch (e) { /* going anyway */ }
    location.replace('login');
  });

  loadProject();
  connect();
})();
