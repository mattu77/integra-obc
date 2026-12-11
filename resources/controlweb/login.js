// OBC Control - web operator panel, login (specs/control/README.md notes C4).
// Copyright (C) INTEGRA Mateusz Ryczko
// SPDX-License-Identifier: GPL-3.0-only
'use strict';
(function () {
  const form = document.getElementById('login');
  const pw = document.getElementById('password');
  const msg = document.getElementById('msg');
  const go = document.getElementById('go');
  form.addEventListener('submit', async (ev) => {
    ev.preventDefault();
    msg.textContent = '';
    go.disabled = true;
    try {
      const r = await fetch('api/login', {
        method: 'POST',
        credentials: 'same-origin',
        headers: { 'Content-Type': 'application/json', 'X-OBC-Panel': '1' },
        body: JSON.stringify({ password: pw.value })
      });
      if (r.ok) {
        location.replace('./');
        return;
      }
      if (r.status === 429) {
        const wait = r.headers.get('Retry-After');
        msg.textContent = 'Too many wrong passwords. Try again in ' + (wait || 'a few') + ' s.';
      } else if (r.status === 401) {
        msg.textContent = 'Wrong password.';
      } else {
        msg.textContent = 'Login failed (' + r.status + ').';
      }
    } catch (e) {
      msg.textContent = 'OBC Control cannot be reached.';
    }
    pw.select();
    go.disabled = false;
  });
})();
