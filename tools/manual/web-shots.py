#!/usr/bin/env python3
# tools/manual/web-shots.py: the pictures of OBC Database's web interface for the user manual
# (docs/manual/images/database-web-*.png). Run by tools/manual/shots.sh on its own database
# (demo content, private ports, offscreen); never on a database somebody uses.
#
#   web-shots.py --obc-db <obc-db> --data-dir <dir> --url http://127.0.0.1:<port> --out <dir>
#                [--replace OLD=NEW]...
#
# Qt WebEngine (PyQt6) renders the pages offscreen; each picture is a Qt grab of the view
# (never a screen capture). The script logs in with a one-time link of `obc-db web-link`
# (the server's local login, no password), adds a little sample content through the web
# API (keywords, a project, a file in the trash) and opens every page. --replace changes
# text in the page before a picture (the data folder, the host name, the ports) so the
# pictures show neutral values.
import argparse
import json
import os
import subprocess
import sys

# One language and date format on every machine (before Qt WebEngine starts).
os.environ['QTWEBENGINE_CHROMIUM_FLAGS'] = '--lang=en-GB'
os.environ['LANGUAGE'] = 'en_GB'

from PyQt6.QtCore import QEventLoop, QLocale, QRect, QTimer, QUrl
from PyQt6.QtWidgets import QApplication
from PyQt6.QtWebEngineCore import QWebEnginePage, QWebEngineProfile
from PyQt6.QtWebEngineWidgets import QWebEngineView

WIDTH = 1280
HEIGHT = 800
TOP = 44  # the top bar


def wait(ms):
    loop = QEventLoop()
    QTimer.singleShot(ms, loop.quit)
    loop.exec()


class Shots:
    def __init__(self, args):
        self.args = args
        self.profile = QWebEngineProfile()  # off the record: cookies in memory only
        self.profile.setHttpAcceptLanguage('en-GB')
        self.page = QWebEnginePage(self.profile)
        self.view = QWebEngineView()
        self.view.setPage(self.page)
        self.view.resize(WIDTH, HEIGHT)
        self.view.show()
        self.replace = []
        for r in args.replace or []:
            old, _, new = r.partition('=')
            if old:
                self.replace.append([old, new])
        self.saved = 0

    def js(self, code, timeout=15000):
        """Runs `code` (an expression; a Promise is awaited) and returns its JSON value."""
        result = {}
        loop = QEventLoop()
        wrapped = ("(async () => { try { const v = await (async () => (%s))(); window.__shot = JSON.stringify({ok: v === undefined ? null : v}); }"
                   " catch (e) { window.__shot = JSON.stringify({error: String(e)}); } })(); 0") % code
        self.page.runJavaScript("window.__shot = undefined; " + wrapped)
        waited = 0
        while waited < timeout:
            got = {}

            def cb(v, got=got):
                got['v'] = v
                loop.quit()
            self.page.runJavaScript("window.__shot", cb)
            loop.exec()
            if got.get('v'):
                result = json.loads(got['v'])
                break
            wait(50)
            waited += 50
        if 'error' in result:
            raise RuntimeError('%s: %s' % (code[:80], result['error']))
        return result.get('ok')

    def load(self, url):
        loop = QEventLoop()
        self.page.loadFinished.connect(loop.quit)
        self.page.load(QUrl(url))
        QTimer.singleShot(20000, loop.quit)
        loop.exec()
        self.page.loadFinished.disconnect(loop.quit)
        wait(800)

    def api(self, method, path, body=None):
        return self.js("""fetch('/api/v1/session').then(r => r.json()).then(s =>
            fetch('/api/v1%s', {method: '%s', credentials: 'same-origin',
              headers: {'Content-Type': 'application/json', 'X-OBCDB-CSRF': s.csrf},
              body: %s})).then(async r => { const t = await r.text(); return t ? JSON.parse(t) : null; })"""
                       % (path, method, 'undefined' if body is None else json.dumps(json.dumps(body))))

    def go(self, page, settle=1500):
        self.js("(location.hash = '#/%s', 0)" % page)
        wait(settle)

    def neutral(self):
        """The --replace pairs in every text node, input value and title of the page."""
        self.js("""(() => {
            const pairs = %s;
            const fix = s => { for (const [a, b] of pairs) s = s.split(a).join(b); return s; };
            const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
            for (let n = w.nextNode(); n; n = w.nextNode()) n.nodeValue = fix(n.nodeValue);
            for (const i of document.querySelectorAll('input, textarea')) if (i.value) i.value = fix(i.value);
            for (const e of document.querySelectorAll('[title]')) e.title = fix(e.title);
            return 0; })()""" % json.dumps(self.replace))

    def save(self, name, full=False, element=None, max_height=1500):
        self.neutral()
        height = HEIGHT
        if full:
            h = self.js("(() => { const m = document.getElementById('main'); return m ? m.scrollHeight : 0; })()") or 0
            height = max(HEIGHT // 2, min(max_height, TOP + int(h)))
        if self.view.height() != height:
            self.view.resize(WIDTH, height)
            wait(600)
        wait(300)
        pm = self.view.grab()
        if element:
            r = self.js("(() => { const e = document.querySelector(%s); if (!e) return null; const b = e.getBoundingClientRect();"
                        " return [b.left, b.top, b.width, b.height]; })()" % json.dumps(element))
            if r:
                m = 1
                pm = pm.copy(QRect(max(0, int(r[0]) - m), max(0, int(r[1]) - m), int(r[2]) + 2 * m, int(r[3]) + 2 * m))
        f = '%s/%s.png' % (self.args.out, name)
        ok = pm.save(f)
        print('web-shots: %s %s' % (f, 'saved' if ok else 'FAILED'), file=sys.stderr)
        if not ok:
            raise RuntimeError('cannot save ' + f)
        self.saved += 1
        if self.view.height() != HEIGHT:
            self.view.resize(WIDTH, HEIGHT)
            wait(300)

    def close_dialogs(self):
        self.js("(() => { for (const d of document.querySelectorAll('dialog')) { d.close(); d.remove(); } return 0; })()")

    def click(self, selector_text):
        """Clicks the first button whose text is `selector_text`."""
        return self.js("(() => { const b = [...document.querySelectorAll('button')].find(x => x.textContent === %s);"
                       " if (!b) return false; b.click(); return true; })()" % json.dumps(selector_text))

    def sample_content(self):
        tree = self.api('GET', '/tree?path=/Demo')
        root = self.api('GET', '/tree?path=')
        kids = self.api('GET', '/nodes/%s/children?limit=1000' % tree['id'])['items']
        files = [k for k in kids if k['kind'] == 'file']
        scene = next((k for k in files if k['type_name'] == 'SCENE'), files[0])
        kw = []
        for text in ('news', 'weather', 'sport', 'lower third'):
            k = self.api('POST', '/keywords', {'text': text})
            kw.append(k['id'])
        self.api('PUT', '/nodes/%s/keywords' % scene['id'], kw[:2])
        self.api('POST', '/nodes/%s/folders' % root['id'], {'name': 'News', 'kind': 'project'})
        news = self.api('GET', '/tree?path=/News')
        self.api('POST', '/nodes/%s/folders' % news['id'], {'name': 'Lower_Thirds', 'kind': 'folder'})
        # one file in the trash: a copy of a demo file, deleted
        other = next((k for k in files if k['id'] != scene['id']), scene)
        copy = self.api('POST', '/nodes/%s/duplicate' % other['id'],
                        {'folder': tree['id'], 'from_folder': tree['id'], 'name': (other.get('link_name') or other['name']) + '_old'})
        if copy and copy.get('id'):
            self.api('DELETE', '/nodes/%s?mode=all-links&folder=%s' % (copy['id'], tree['id']))
        return tree, scene

    def run(self):
        a = self.args
        # The login page: no session yet.
        self.load(a.url + '/')
        wait(500)
        self.save('database-web-login', element='.login-box')
        # Logged in through the one-time local link.
        link = subprocess.run([a.obc_db, 'web-link', '--data-dir', a.data_dir], capture_output=True, text=True, check=True).stdout.strip()
        self.load(link)
        wait(1000)
        tree, scene = self.sample_content()

        self.go('dashboard', 2000)
        self.save('database-web-dashboard', full=True)
        self.go('browse/%s?sel=%s' % (tree['id'], scene['id']), 2500)
        self.save('database-web-browse')
        self.click('Grid')
        wait(1500)
        self.save('database-web-browse-grid')
        self.click('List')
        wait(500)
        self.click('Access…')
        wait(800)
        self.save('database-web-access', element='dialog')
        self.close_dialogs()
        self.go('search/?q=simple', 2000)
        self.save('database-web-search')
        self.go('sessions')
        self.save('database-web-sessions')
        self.go('users')
        self.save('database-web-users', full=True)
        users = self.api('GET', '/users')['users']
        self.js("(() => { const rows = [...document.querySelectorAll('tbody tr')]; const r = rows.find(x => x.children[1] && x.children[1].textContent === 'operator');"
                " if (!r) return false; [...r.querySelectorAll('button')].find(b => b.textContent === 'Edit').click(); return true; })()")
        wait(800)
        self.save('database-web-user-edit', element='dialog')
        self.close_dialogs()
        self.go('keywords')
        self.save('database-web-keywords')
        self.go('journal')
        self.save('database-web-journal')
        self.go('log', 2000)
        self.save('database-web-log')
        self.go('backup')
        self.save('database-web-backup', full=True)
        self.go('import')
        self.save('database-web-import', full=True)
        self.go('maintenance', 2000)
        self.save('database-web-maintenance', full=True)
        self.go('settings')
        self.save('database-web-settings', full=True, max_height=1100)
        self.go('about')
        self.save('database-web-about')
        del users
        return self.saved


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--obc-db', required=True)
    p.add_argument('--data-dir', required=True)
    p.add_argument('--url', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--replace', action='append')
    args = p.parse_args()
    QLocale.setDefault(QLocale(QLocale.Language.English, QLocale.Country.UnitedKingdom))
    app = QApplication(sys.argv[:1])
    shots = Shots(args)
    n = shots.run()
    print('web-shots: %d pictures' % n, file=sys.stderr)
    del app
    return 0


if __name__ == '__main__':
    sys.exit(main())
