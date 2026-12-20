#!/usr/bin/env python3
# tools/manual/control-web-shots.py: the picture of OBC Control's web panel for the user manual
# (docs/manual/images/control-web-panel.png). Run by tools/manual/shots.sh while
# `obc-control --doc-shots` keeps its web panel running on a private port with the neutral
# sample project (src/controlapp/ControlDocShots.cpp); never on a panel somebody uses.
#
#   control-web-shots.py --url http://127.0.0.1:<port>/panel/ --out <dir> --done <file>
#
# Qt WebEngine (PyQt6) renders the page offscreen; the picture is a Qt grab of the view
# (never a screen capture). The panel's tile "Lower third" is selected (a right-click) so
# that the verb buttons show. `--done` is created at the end, whatever happened: obc-control
# quits when it appears.
import argparse
import os
import sys

os.environ['QTWEBENGINE_CHROMIUM_FLAGS'] = '--lang=en-GB'
os.environ['LANGUAGE'] = 'en_GB'

from PyQt6.QtCore import QEventLoop, QTimer, QUrl
from PyQt6.QtWidgets import QApplication
from PyQt6.QtWebEngineCore import QWebEnginePage, QWebEngineProfile
from PyQt6.QtWebEngineWidgets import QWebEngineView

WIDTH = 1280
HEIGHT = 720


def wait(ms):
    loop = QEventLoop()
    QTimer.singleShot(ms, loop.quit)
    loop.exec()


def run(args):
    profile = QWebEngineProfile()  # off the record
    profile.setHttpAcceptLanguage('en-GB')
    page = QWebEnginePage(profile)
    view = QWebEngineView()
    view.setPage(page)
    view.resize(WIDTH, HEIGHT)
    view.show()
    loaded = {}
    loop = QEventLoop()

    def done(ok):
        loaded['ok'] = ok
        loop.quit()
    page.loadFinished.connect(done)
    page.load(QUrl(args.url))
    QTimer.singleShot(20000, loop.quit)
    loop.exec()
    if not loaded.get('ok'):
        print('control-web-shots: %s did not load' % args.url, file=sys.stderr)
        return 1
    wait(2500)  # the project and the event stream
    page.runJavaScript(
        "(() => { for (const b of document.querySelectorAll('.block')) {"
        " const n = b.querySelector(':scope > .strip .name');"
        " if (n && n.textContent === 'Lower third') {"
        "   b.dispatchEvent(new MouseEvent('contextmenu', {bubbles: true, cancelable: true})); return 1; } }"
        " return 0; })()")
    wait(800)
    out = os.path.join(args.out, 'control-web-panel.png')
    ok = view.grab().save(out)
    print('control-web-shots: %s %s' % (out, 'saved' if ok else 'FAILED'), file=sys.stderr)
    return 0 if ok else 1


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--url', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--done', required=True)
    args = p.parse_args()
    app = QApplication(sys.argv[:1])
    try:
        code = run(args)
    finally:
        with open(args.done, 'w') as f:
            f.write('done\n')
    del app
    return code


if __name__ == '__main__':
    sys.exit(main())
