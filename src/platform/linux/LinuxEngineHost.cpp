#include "LinuxEngineHost.h"

#include <csignal>
#include <unistd.h>

#include "engine/EngineLink.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QPalette>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QFile>
#include <QVBoxLayout>
#include <QWidget>
#include <QWindow>

#include <xcb/xcb.h>

#include <cstdlib>

namespace obc {

Q_LOGGING_CATEGORY(lcHost, "obc.host")

namespace {

xcb_connection_t *xcbConnection()
{
    auto *x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    return x11 ? x11->connection() : nullptr;
}

} // namespace

LinuxEngineHost::LinuxEngineHost(QObject *parent)
    : EngineHost(parent)
{
    const QString mode = qEnvironmentVariable("OBC_RENDERHOST").toLower();
    m_mode = mode == QLatin1String("overlay") ? Mode::Overlay : Mode::Embed;

    m_resizeTimer.setSingleShot(true);
    m_resizeTimer.setInterval(40);
    connect(&m_resizeTimer, &QTimer::timeout, this, &LinuxEngineHost::flushResize);

    m_overlayTimer.setInterval(100);
    connect(&m_overlayTimer, &QTimer::timeout, this, &LinuxEngineHost::syncOverlay);

    // Map watchdog for the embedded view: frequent right after embedding,
    // then slower for the rest of the session.
    m_mapTimer.setInterval(250);
    connect(&m_mapTimer, &QTimer::timeout, this, [this] {
        checkMapped();
        if (++m_mapChecks == 40)
            m_mapTimer.setInterval(2000);
    });
}

LinuxEngineHost::~LinuxEngineHost()
{
    shutdown();
}

QString LinuxEngineHost::description() const
{
    return m_mode == Mode::Embed ? QStringLiteral("embedded Wine window (obchost)")
                                 : QStringLiteral("overlay Wine window (obchost)");
}

QString LinuxEngineHost::defaultWinePrefix()
{
    const QString env = qEnvironmentVariable("OBC_WINEPREFIX");
    if (!env.isEmpty())
        return env;
    QSettings s;
    const QString fromSettings = s.value(QStringLiteral("engine/wineprefix")).toString();
    if (!fromSettings.isEmpty())
        return fromSettings;
    return QDir::homePath() + QStringLiteral("/.local/share/wineprefixes/vizartist");
}

QString LinuxEngineHost::wineProgram(QProcessEnvironment &env)
{
    // obchost must run on the same Wine as Viz.exe, else wineserver refuses it
    // ("version mismatch") and there is no view. OBC_WINE wins; otherwise the
    // viz-wine launcher's rule: VIZ_WINE_HOME (default ~/.local/wine-11.0, "system"
    // = the system Wine) when it holds a wine64.
    const QString forced = qEnvironmentVariable("OBC_WINE");
    if (!forced.isEmpty())
        return forced;
    QString home = qEnvironmentVariable("VIZ_WINE_HOME");
    if (home.isEmpty())
        home = QDir::homePath() + QStringLiteral("/.local/wine-11.0");
    const QString bin = home + QStringLiteral("/usr/bin");
    if (home != QLatin1String("system") && QFileInfo(bin + QStringLiteral("/wine64")).isExecutable()) {
        env.insert(QStringLiteral("PATH"), bin + u':' + env.value(QStringLiteral("PATH")));
        env.insert(QStringLiteral("WINELOADER"), bin + QStringLiteral("/wine64"));
        env.insert(QStringLiteral("WINESERVER"), bin + QStringLiteral("/wineserver64"));
        return bin + QStringLiteral("/wine64");
    }
    return QStringLiteral("wine");
}

QString LinuxEngineHost::findBchost()
{
    const QString env = qEnvironmentVariable("OBC_OBCHOST");
    if (!env.isEmpty())
        return env;
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/obchost.exe"),
        appDir + QStringLiteral("/../obchost.exe"),
        appDir + QStringLiteral("/../lib/obc-editor/obchost.exe"),
        appDir + QStringLiteral("/../libexec/obc-editor/obchost.exe"),
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c))
            return QFileInfo(c).canonicalFilePath();
    }
    return {};
}

QWidget *LinuxEngineHost::createViewContainer(QWidget *parent)
{
    auto *w = new QWidget(parent);
    w->setObjectName(QStringLiteral("engineViewContainer"));
    w->setAutoFillBackground(true);
    QPalette pal = w->palette();
    pal.setColor(QPalette::Window, Qt::black);
    w->setPalette(pal);
    w->setMinimumSize(64, 36);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    w->installEventFilter(this);
    m_container = w;
    return w;
}

QSize LinuxEngineHost::viewPixelSize() const
{
    if (!m_container)
        return {640, 360};
    const qreal dpr = m_container->devicePixelRatioF();
    QSize s = m_container->size() * dpr;
    return s.expandedTo(QSize(16, 16));
}

void LinuxEngineHost::start()
{
    if (m_proc)
        return;
    const QString exe = findBchost();
    if (exe.isEmpty()) {
        emit failed(QStringLiteral("obchost.exe not found (build it with mingw-w64 or set OBC_OBCHOST)"));
        return;
    }
    if (!xcbConnection()) {
        emit failed(QStringLiteral("not running on the xcb platform; cannot embed Wine windows"));
        return;
    }
    m_shuttingDown = false;
    m_proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("WINEPREFIX"), defaultWinePrefix());
    if (!env.contains(QStringLiteral("WINEDEBUG")))
        env.insert(QStringLiteral("WINEDEBUG"), QStringLiteral("-all"));
    const QString wine = wineProgram(env);
    m_proc->setProcessEnvironment(env);
    m_proc->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_proc, &QProcess::readyReadStandardOutput, this, &LinuxEngineHost::onStdout);
    connect(m_proc, &QProcess::readyReadStandardError, this, [this] {
        const QByteArray err = m_proc->readAllStandardError();
        for (const QByteArray &l : err.split('\n')) {
            if (!l.trimmed().isEmpty())
                qCInfo(lcHost).noquote() << "obchost:" << QString::fromLocal8Bit(l.trimmed());
        }
    });
    connect(m_proc, &QProcess::finished, this, &LinuxEngineHost::onFinished);
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            emit failed(QStringLiteral("cannot start wine: %1").arg(m_proc->errorString()));
    });

    qCInfo(lcHost) << "starting" << wine << exe << "WINEPREFIX=" << defaultWinePrefix() << "mode"
                   << (m_mode == Mode::Embed ? "embed" : "overlay");
    emit statusMessage(QStringLiteral("Starting render host…"));
    // Own session: a terminal Ctrl+C or a signal to our process group must not
    // kill the window the engine renders into before we have sent WINDOW_CLOSE
    // (an engine whose parent window vanishes can stop answering). obchost is
    // stopped by our QUIT command on shutdown.
    m_proc->setChildProcessModifier([] { ::setsid(); });
    m_proc->start(wine, {exe});

    const QSize px = viewPixelSize();
    m_lastSent = px;
    writeCommand(QStringLiteral("NEW %1 %2 %3").arg(m_viewId).arg(px.width()).arg(px.height()));
}

void LinuxEngineHost::writeCommand(const QString &line)
{
    if (!m_proc || m_proc->state() == QProcess::NotRunning) {
        qCWarning(lcHost) << "obchost not running, dropped:" << line;
        return;
    }
    qCDebug(lcHost).noquote() << "obchost <<" << line;
    m_proc->write(line.toLatin1() + '\n');
}

void LinuxEngineHost::onStdout()
{
    m_stdout.append(m_proc->readAllStandardOutput());
    qsizetype nl;
    while ((nl = m_stdout.indexOf('\n')) >= 0) {
        const QString line = QString::fromLatin1(m_stdout.left(nl)).trimmed();
        m_stdout.remove(0, nl + 1);
        if (line.startsWith(QLatin1String("VIEW ")))
            handleViewLine(line);
        else if (!line.isEmpty())
            qCInfo(lcHost).noquote() << "obchost stdout:" << line;
    }
}

void LinuxEngineHost::handleViewLine(const QString &line)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^VIEW\s+(\S+)\s+HWND=(0x[0-9a-fA-F]+)\s+X11=(0x[0-9a-fA-F]+))"));
    const auto m = re.match(line);
    if (!m.hasMatch()) {
        qCWarning(lcHost) << "bad VIEW line" << line;
        return;
    }
    if (m.captured(1) != m_viewId) {
        // A hidden auxiliary window (only the HWND matters).
        const QString id = m.captured(1);
        const QString hwnd = m.captured(2).toLower();
        const bool valid = hwnd != QLatin1String("0x0");
        if (valid)
            m_auxHwnd.insert(id, hwnd);
        qCInfo(lcHost) << "hidden window" << id << "HWND" << hwnd;
        const QList<AuxRequest> reqs = m_auxPending.take(id);
        for (const AuxRequest &r : reqs)
            if (r.context && r.done)
                r.done(valid ? hwnd : QString());
        return;
    }
    bool ok = false;
    const quint32 x11 = m.captured(3).toUInt(&ok, 16);
    const QString hwnd = m.captured(2).toLower();
    qCInfo(lcHost) << "view ready: HWND" << hwnd << "X11" << Qt::hex << x11;
    if (!ok || x11 == 0) {
        emit failed(QStringLiteral("obchost created no X11 window (is the Wine x11 driver in use?)"));
        return;
    }
    m_x11 = x11;
    m_hwnd = hwnd;
    if (m_mode == Mode::Embed) {
        embed();
    } else {
        m_overlayTimer.start();
        syncOverlay();
    }
    // The window was created with the size the dock had at start-up; bring
    // it to the current size.
    m_lastSent = QSize();
    m_resizeTimer.start();
    emit ready(m_hwnd);
}

void LinuxEngineHost::embed()
{
    if (!m_container)
        return;
    xcb_connection_t *c = xcbConnection();
    if (!c)
        return;

    if (qEnvironmentVariable("OBC_EMBED") == QLatin1String("qt")) {
        // Plain Qt foreign-window container. Wine keeps treating the window
        // as top-level and moves it to its own idea of the position, so this
        // is only kept for experiments.
        m_foreign = QWindow::fromWinId(WId(m_x11));
        QWidget *w = QWidget::createWindowContainer(m_foreign, m_container);
        w->setObjectName(QStringLiteral("engineView"));
        m_container->layout()->addWidget(w);
        m_embedded = w;
        return;
    }

    // A native child widget acts as XEmbed embedder: we reparent the Wine X
    // window into it and send XEMBED_EMBEDDED_NOTIFY. Wine then turns the
    // Win32 window into a WS_CHILD of a "foreign" window wrapping our X
    // window and keeps its geometry relative to it (position 0,0).
    auto *host = new QWidget(m_container);
    host->setObjectName(QStringLiteral("engineView"));
    host->setAttribute(Qt::WA_NativeWindow);
    host->setAttribute(Qt::WA_DontCreateNativeAncestors);
    host->setAttribute(Qt::WA_OpaquePaintEvent);
    host->setAttribute(Qt::WA_NoSystemBackground);
    host->setFocusPolicy(Qt::StrongFocus);
    m_container->layout()->addWidget(host);
    const xcb_window_t embedder = xcb_window_t(host->winId());
    m_embedded = host;

    xcb_reparent_window(c, m_x11, embedder, 0, 0);

    static xcb_atom_t xembed = 0;
    if (!xembed) {
        const char name[] = "_XEMBED";
        auto cookie = xcb_intern_atom(c, 0, sizeof(name) - 1, name);
        if (auto *reply = xcb_intern_atom_reply(c, cookie, nullptr)) {
            xembed = reply->atom;
            free(reply);
        }
    }
    xcb_client_message_event_t ev{};
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = m_x11;
    ev.type = xembed;
    ev.data.data32[0] = XCB_CURRENT_TIME;
    ev.data.data32[1] = 0; // XEMBED_EMBEDDED_NOTIFY
    ev.data.data32[2] = 0;
    ev.data.data32[3] = embedder;
    ev.data.data32[4] = 0; // protocol version
    xcb_send_event(c, 0, m_x11, XCB_EVENT_MASK_NO_EVENT, reinterpret_cast<const char *>(&ev));
    xcb_map_window(c, m_x11);
    xcb_flush(c);
    m_embedder = embedder;
    qCInfo(lcHost) << "embedded X11 window" << Qt::hex << m_x11 << "into" << embedder;
    // Wine sometimes leaves (or makes) the embedded window unmapped; watch it.
    host->installEventFilter(this);
    m_mapChecks = 0;
    m_mapTimer.setInterval(250);
    m_mapTimer.start();
    scheduleMapCheck();

    // Size the Win32 window to the dock right away.
    m_lastSent = QSize();
    m_resizeTimer.start();
}

void LinuxEngineHost::resize(QSize)
{
    // Coalesce rapid resizes (splitter drags).
    if (m_proc)
        m_resizeTimer.start();
}

void LinuxEngineHost::flushResize()
{
    const QSize px = viewPixelSize();
    if (px == m_lastSent || !isReady())
        return;
    m_lastSent = px;
    writeCommand(QStringLiteral("RESIZE %1 %2 %3").arg(m_viewId).arg(px.width()).arg(px.height()));
    if (m_link && !m_editor.isEmpty())
        m_link->post(QStringLiteral("%1 WINDOW_RESIZE %2 %3").arg(m_editor).arg(px.width()).arg(px.height()));
    if (m_mode == Mode::Overlay)
        syncOverlay();
}

void LinuxEngineHost::syncOverlay()
{
    xcb_connection_t *c = xcbConnection();
    if (!c || !m_x11 || !m_container)
        return;
    QRect r;
    const bool visible = m_container->isVisible() && m_container->window()->isVisible()
                         && !(m_container->window()->windowState() & Qt::WindowMinimized);
    if (visible) {
        const qreal dpr = m_container->devicePixelRatioF();
        const QPoint g = m_container->mapToGlobal(QPoint(0, 0));
        r = QRect(QPoint(int(g.x() * dpr), int(g.y() * dpr)), m_container->size() * dpr);
    } else {
        r = QRect(-20000, -20000, 16, 16);
    }
    if (r == m_overlayRect)
        return;
    m_overlayRect = r;

    // Keep the Wine window above our main window.
    const xcb_window_t parent = xcb_window_t(m_container->window()->winId());
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, m_x11, XCB_ATOM_WM_TRANSIENT_FOR, XCB_ATOM_WINDOW, 32, 1,
                        &parent);
    const uint32_t values[] = {uint32_t(r.x()), uint32_t(r.y()), uint32_t(r.width()), uint32_t(r.height()),
                               XCB_STACK_MODE_ABOVE};
    xcb_configure_window(c, m_x11,
                         XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH
                             | XCB_CONFIG_WINDOW_HEIGHT | XCB_CONFIG_WINDOW_STACK_MODE,
                         values);
    xcb_flush(c);
}

bool LinuxEngineHost::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_container) {
        switch (event->type()) {
        case QEvent::Resize:
            resize(m_container->size());
            break;
        case QEvent::Show:
        case QEvent::Hide:
            if (m_mode == Mode::Overlay)
                syncOverlay();
            else if (event->type() == QEvent::Show)
                scheduleMapCheck();
            break;
        case QEvent::ParentChange:
            scheduleMapCheck();
            break;
        default:
            break;
        }
    } else if (watched == m_embedded) {
        switch (event->type()) {
        case QEvent::WinIdChange:
        case QEvent::ParentChange:
        case QEvent::Show:
            // Float / unfloat / workspace restore can re-create or reparent
            // the native embedder.
            scheduleMapCheck();
            break;
        default:
            break;
        }
    }
    return EngineHost::eventFilter(watched, event);
}

void LinuxEngineHost::scheduleMapCheck()
{
    if (m_mode != Mode::Embed || !m_x11)
        return;
    // Now, and again once the window manager / Wine had time to react.
    QTimer::singleShot(0, this, &LinuxEngineHost::checkMapped);
    QTimer::singleShot(300, this, &LinuxEngineHost::checkMapped);
    QTimer::singleShot(1500, this, &LinuxEngineHost::checkMapped);
}

int LinuxEngineHost::viewMapState() const
{
    xcb_connection_t *c = xcbConnection();
    if (!c || !m_x11)
        return -1;
    auto cookie = xcb_get_window_attributes(c, m_x11);
    xcb_get_window_attributes_reply_t *a = xcb_get_window_attributes_reply(c, cookie, nullptr);
    if (!a)
        return -1;
    const int state = a->map_state; // XCB_MAP_STATE_UNMAPPED 0, UNVIEWABLE 1, VIEWABLE 2
    free(a);
    return state;
}

void LinuxEngineHost::ensureViewMapped()
{
    scheduleMapCheck();
}

void LinuxEngineHost::checkMapped()
{
    if (m_mode != Mode::Embed || !m_x11 || !m_embedded || m_shuttingDown || m_foreign)
        return;
    xcb_connection_t *c = xcbConnection();
    if (!c)
        return;
    // 1) The embedder may have a new native window (float/unfloat): put the
    //    Wine window back into it.
    const xcb_window_t embedder = xcb_window_t(m_embedded->winId());
    auto treeCookie = xcb_query_tree(c, m_x11);
    if (xcb_query_tree_reply_t *t = xcb_query_tree_reply(c, treeCookie, nullptr)) {
        const xcb_window_t parent = t->parent;
        free(t);
        if (parent != embedder) {
            qCWarning(lcHost) << "engine view window" << Qt::hex << m_x11 << "has parent" << parent << "instead of"
                              << embedder << "- re-embedding";
            xcb_reparent_window(c, m_x11, embedder, 0, 0);
            m_embedder = embedder;
            m_lastSent = QSize();
            m_resizeTimer.start();
        }
    }
    // 2) Mapped? Only meaningful while our side is visible.
    if (!m_embedded->isVisible())
        return;
    const int state = viewMapState();
    if (state == XCB_MAP_STATE_UNMAPPED) {
        ++m_remaps;
        if (m_remaps <= 20 || m_remaps % 50 == 0)
            qCWarning(lcHost) << "engine view window" << Qt::hex << m_x11 << "is unmapped - mapping it (remap #"
                              << Qt::dec << m_remaps << ")";
        xcb_map_window(c, m_x11);
        xcb_flush(c);
        // Verify shortly after.
        QTimer::singleShot(100, this, [this] {
            const int s2 = viewMapState();
            if (s2 == XCB_MAP_STATE_UNMAPPED)
                qCWarning(lcHost) << "engine view window still unmapped after XMapWindow";
            else
                qCInfo(lcHost) << "engine view window mapped (state" << s2 << ")";
        });
    } else {
        xcb_flush(c);
    }
}

namespace {

QString hostStateDir()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    return dir;
}

bool processAlive(qint64 pid)
{
    if (pid <= 0 || ::kill(pid_t(pid), 0) != 0)
        return false;
    QFile f(QStringLiteral("/proc/%1/cmdline").arg(pid));
    return f.open(QIODevice::ReadOnly) && f.readAll().contains("obchost");
}

} // namespace

void LinuxEngineHost::createHiddenWindow(const QString &id, QSize size, QObject *context,
                                         std::function<void(const QString &)> done)
{
    // The hidden window parents the engine's on-air RENDERER editor, which
    // must outlive our session: an engine whose parent window vanishes can
    // stop answering (QUESTIONS.md Q21). So it lives in a separate,
    // persistent obchost (--persist), shared by later OBC Editor sessions on
    // the same Wine prefix. State: <cache>/hidden-<id>.txt = "pid hwnd prefix".
    if (m_auxHwnd.contains(id)) {
        if (done)
            done(m_auxHwnd.value(id));
        return;
    }
    const QString stateFile = hostStateDir() + QStringLiteral("/hidden-%1.txt").arg(id);
    const QString prefix = defaultWinePrefix();
    {
        QFile f(stateFile);
        if (f.open(QIODevice::ReadOnly)) {
            const QStringList w = QString::fromUtf8(f.readAll()).split(u' ', Qt::SkipEmptyParts);
            if (w.size() >= 3 && processAlive(w[0].toLongLong()) && w.mid(2).join(u' ').trimmed() == prefix) {
                qCInfo(lcHost) << "reusing persistent hidden window" << id << w[1] << "(pid" << w[0] << ")";
                m_auxHwnd.insert(id, w[1]);
                if (done)
                    done(w[1]);
                return;
            }
        }
    }
    const QString exe = findBchost();
    if (exe.isEmpty()) {
        if (done)
            done(QString());
        return;
    }
    const bool first = !m_auxPending.contains(id);
    m_auxPending[id].append({context, std::move(done)});
    if (!first)
        return;
    const QString outFile = stateFile + QStringLiteral(".out");
    QFile::remove(outFile);
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("WINEPREFIX"), prefix);
    if (!env.contains(QStringLiteral("WINEDEBUG")))
        env.insert(QStringLiteral("WINEDEBUG"), QStringLiteral("-all"));
    p.setProgram(wineProgram(env));
    p.setProcessEnvironment(env);
    p.setArguments({exe, QStringLiteral("--persist"), QStringLiteral("--hidden"), id, QString::number(size.width()),
                    QString::number(size.height())});
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(outFile);
    p.setStandardErrorFile(QProcess::nullDevice());
    p.setChildProcessModifier([] { ::setsid(); });
    qint64 pid = 0;
    if (!p.startDetached(&pid)) {
        qCWarning(lcHost) << "cannot start persistent obchost";
        const QList<AuxRequest> reqs = m_auxPending.take(id);
        for (const AuxRequest &r : reqs)
            if (r.context && r.done)
                r.done(QString());
        return;
    }
    qCInfo(lcHost) << "started persistent obchost for hidden window" << id << "pid" << pid;
    // Poll its stdout file for "VIEW <id> HWND=…".
    auto tries = std::make_shared<int>(0);
    auto timer = new QTimer(this);
    timer->setInterval(100);
    connect(timer, &QTimer::timeout, this, [this, timer, tries, id, outFile, stateFile, pid, prefix] {
        QFile f(outFile);
        QString hwnd;
        if (f.open(QIODevice::ReadOnly)) {
            static const QRegularExpression re(QStringLiteral(R"(VIEW\s+(\S+)\s+HWND=(0x[0-9a-fA-F]+))"));
            const auto m = re.match(QString::fromLatin1(f.readAll()));
            if (m.hasMatch() && m.captured(1) == id && m.captured(2) != QLatin1String("0x0"))
                hwnd = m.captured(2).toLower();
        }
        if (hwnd.isEmpty() && ++*tries < 150)
            return;
        timer->deleteLater();
        if (!hwnd.isEmpty()) {
            m_auxHwnd.insert(id, hwnd);
            QFile st(stateFile);
            if (st.open(QIODevice::WriteOnly | QIODevice::Truncate))
                st.write(QStringLiteral("%1 %2 %3").arg(pid).arg(hwnd, prefix).toUtf8());
            qCInfo(lcHost) << "hidden window" << id << "HWND" << hwnd;
        } else {
            qCWarning(lcHost) << "persistent obchost did not report a window";
        }
        const QList<AuxRequest> reqs = m_auxPending.take(id);
        for (const AuxRequest &r : reqs)
            if (r.context && r.done)
                r.done(hwnd);
    });
    timer->start();
}

void LinuxEngineHost::destroyHiddenWindow(const QString &id)
{
    // Persistent on purpose (see createHiddenWindow); only forget it.
    m_auxHwnd.remove(id);
}

void LinuxEngineHost::onFinished(int code, QProcess::ExitStatus status)
{
    qCInfo(lcHost) << "obchost exited" << code << status;
    m_overlayTimer.stop();
    m_mapTimer.stop();
    m_hwnd.clear();
    m_x11 = 0;
    if (!m_shuttingDown)
        emit failed(QStringLiteral("render host exited (code %1)").arg(code));
}

void LinuxEngineHost::shutdown(bool keepWindows)
{
    m_shuttingDown = true;
    m_mapTimer.stop();
    m_overlayTimer.stop();
    m_resizeTimer.stop();
    if (m_embedded) {
        // Give the X window back to the root before our embedder goes away,
        // otherwise X destroys it under Wine's feet.
        if (xcb_connection_t *c = xcbConnection(); c && m_x11 && !m_foreign) {
            const xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
            xcb_unmap_window(c, m_x11);
            xcb_reparent_window(c, m_x11, screen->root, -20000, -20000);
            xcb_flush(c);
        }
        if (m_foreign)
            m_foreign->setParent(nullptr);
        delete m_embedded;
        m_embedded = nullptr;
        m_foreign = nullptr;
    }
    if (m_proc && keepWindows && m_proc->state() != QProcess::NotRunning) {
        // Leave obchost (own session) running with its windows.
        qCWarning(lcHost) << "leaving obchost running: the engine did not confirm WINDOW_CLOSE";
        writeCommand(QStringLiteral("PERSIST"));
        m_proc->waitForBytesWritten(1000);
        m_proc->closeWriteChannel();
        m_proc->disconnect(this);
        m_proc->setParent(nullptr); // not killed by ~QProcess with us
        m_proc = nullptr;
    }
    if (m_proc) {
        if (m_proc->state() != QProcess::NotRunning) {
            writeCommand(QStringLiteral("QUIT"));
            m_proc->closeWriteChannel();
            if (!m_proc->waitForFinished(3000)) {
                m_proc->terminate();
                if (!m_proc->waitForFinished(1000))
                    m_proc->kill();
            }
        }
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    m_hwnd.clear();
    m_x11 = 0;
    m_auxHwnd.clear(); // the persistent hidden windows keep running
    m_auxPending.clear();
}

} // namespace obc
