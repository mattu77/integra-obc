// The pictures of the user manual (docs/manual/images/database-tray-*.png, database-first-run*.png):
// `obc-db-tray --doc-shots <dir>`, run by tools/manual/shots.sh offscreen with private XDG
// folders. The tray's own widgets are made and grabbed by Qt (QWidget::grab, never a screen
// capture): the menu as it is for a running server, the icon of every state, the dialogs of
// the first start and the stop question. Nothing is started or connected.
#include "TrayApp.h"

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QFontMetrics>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>

#include <cstdio>

namespace obc::db::tray {

namespace {

bool saveGrab(QWidget *w, const QString &dir, const QString &name)
{
    const QString file = QDir(dir).filePath(name + QStringLiteral(".png"));
    const bool ok = w && w->grab().save(file);
    std::fprintf(stderr, "doc-shots: %s %s\n", qPrintable(file), ok ? "saved" : "FAILED");
    return ok;
}

void settle()
{
    for (int i = 0; i < 5; ++i)
        QApplication::processEvents();
}

} // namespace

bool TrayApp::saveDocShots(const QString &dir)
{
    QDir().mkpath(dir);
    bool ok = true;

    // The menu of a running server in the tray's own start mode (so "Start server with the
    // tray" shows), with a sample status answer.
    m_detected = true;
    m_ctl.mode = ServiceMode::Direct;
    buildMenu();
    TrayObservation o;
    o.probe.answered = true;
    o.probe.status = QStringLiteral("ok");
    o.probe.sessions = 2;
    o.probe.serverName = QStringLiteral("VizDbServer");
    o.probe.freeMb = 250 * 1024;
    o.probe.namingPort = 19396;
    o.socketPresent = true;
    m_sm.observe(o, QDateTime::currentMSecsSinceEpoch());
    updateMenu();
    m_menu->blockSignals(true); // no status polling: nothing to poll
    m_menu->popup(QPoint(0, 0));
    settle();
    ok &= saveGrab(m_menu.get(), dir, QStringLiteral("database-tray-menu"));
    m_menu->hide();

    // The icon of every state, with its name below, on the window colour.
    const QList<QPair<TrayState, QString>> states = {
        {TrayState::Running, QStringLiteral("Running")},       {TrayState::ReadOnly, QStringLiteral("Read-only")},
        {TrayState::Degraded, QStringLiteral("Degraded")},     {TrayState::Starting, QStringLiteral("Starting, stopping")},
        {TrayState::Stopped, QStringLiteral("Stopped")},       {TrayState::Crashed, QStringLiteral("Crashed, start failed")},
    };
    const QFontMetrics fm(QApplication::font());
    QList<int> cells;
    int width = 0;
    for (const auto &s : states)
        width += cells.emplace_back(std::max(fm.horizontalAdvance(s.second), 48) + 28);
    const int iconPx = 32, h = iconPx + fm.height() + 28;
    QImage strip(width, h, QImage::Format_ARGB32);
    strip.fill(QApplication::palette().color(QPalette::Window));
    {
        QPainter p(&strip);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QApplication::palette().color(QPalette::WindowText));
        int x = 0;
        for (int i = 0; i < states.size(); ++i) {
            const QPixmap pm = iconFor(states[i].first, 0).pixmap(iconPx, iconPx);
            p.drawPixmap(x + (cells[i] - iconPx) / 2, 10, pm);
            p.drawText(QRect(x, 10 + iconPx + 6, cells[i], fm.height() + 4), Qt::AlignHCenter | Qt::AlignTop, states[i].second);
            x += cells[i];
        }
    }
    const QString iconsFile = QDir(dir).filePath(QStringLiteral("database-tray-icons.png"));
    const bool iconsOk = strip.save(iconsFile);
    std::fprintf(stderr, "doc-shots: %s %s\n", qPrintable(iconsFile), iconsOk ? "saved" : "FAILED");
    ok &= iconsOk;

    // The first start: the question (with the default data folder as the user reads it)
    // and the password.
    {
        const auto ask = newFirstRunQuestion(QStringLiteral("~/.local/share/obc-db"), nullptr);
        ask->show();
        settle();
        ok &= saveGrab(ask.get(), dir, QStringLiteral("database-first-run"));
        ask->hide();
    }
    {
        const auto pw = newPasswordDialog(QStringLiteral("Password for the Admin user:"));
        pw->show();
        settle();
        ok &= saveGrab(pw.get(), dir, QStringLiteral("database-first-run-password"));
        pw->hide();
    }
    // Stop server while clients are connected.
    {
        const auto stop = newStopQuestion(2);
        stop->show();
        settle();
        ok &= saveGrab(stop.get(), dir, QStringLiteral("database-tray-stop"));
        stop->hide();
    }
    std::fprintf(stderr, "doc-shots: done\n");
    return ok;
}

} // namespace obc::db::tray
