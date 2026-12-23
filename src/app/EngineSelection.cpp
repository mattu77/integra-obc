#include "EngineSelection.h"

#include <QSettings>

#include <cerrno>
#include <cstring>

#ifdef Q_OS_WIN
#include <QElapsedTimer>
#include <QTcpSocket>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include "platform/PosixCompat.h"
#endif

namespace obc {

namespace {

EngineSelection::Launch parseLaunch(const QString &w, EngineSelection::Launch fallback)
{
    const QString l = w.trimmed().toLower();
    if (l == QLatin1String("auto"))
        return EngineSelection::Launch::Auto;
    if (l == QLatin1String("never"))
        return EngineSelection::Launch::Never;
    if (l == QLatin1String("always"))
        return EngineSelection::Launch::Always;
    return fallback;
}

#ifndef Q_OS_WIN
// Reads replies until `count` NUL-terminated messages arrived or the deadline passed.
QList<QByteArray> readMessages(int fd, int count, int timeoutMs)
{
    QList<QByteArray> out;
    QByteArray buffer;
    int left = timeoutMs;
    while (out.size() < count && left > 0) {
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, left);
        if (r <= 0)
            break;
        char buf[4096];
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n <= 0)
            break;
        buffer.append(buf, n);
        qsizetype start = 0;
        for (qsizetype i = 0; i < buffer.size(); ++i)
            if (buffer[i] == '\0') {
                out << buffer.mid(start, i - start);
                start = i + 1;
            }
        buffer = buffer.mid(start);
        left -= 10; // coarse: poll() already waited; the loop ends on the count
    }
    return out;
}
#endif

} // namespace

EngineSelection EngineSelection::load(const QString &engineTarget, const QString &launchWord)
{
    EngineSelection s;
    QSettings settings;
    settings.beginGroup(QStringLiteral("engine"));
    s.host = settings.value(QStringLiteral("host"), s.host).toString();
    s.port = quint16(settings.value(QStringLiteral("port"), s.port).toUInt());
    s.launch = parseLaunch(settings.value(QStringLiteral("launch"), QStringLiteral("auto")).toString(), Launch::Auto);
    const bool launchFromSettings = s.launch == Launch::Auto;
    s.renderer = settings.value(QStringLiteral("renderer")).toString();
    s.instance = settings.value(QStringLiteral("instance"), 1).toInt();
    s.args = settings.value(QStringLiteral("args")).toString().split(u' ', Qt::SkipEmptyParts);
    s.autoRestart = settings.value(QStringLiteral("autoRestart"), QStringLiteral("ask")).toString();
    s.obcOnly = settings.value(QStringLiteral("localRenderer"), false).toBool();
    settings.endGroup();
    // Environment, then the command line (SL§3.1: CLI overrides; env OBC_ENGINE).
    QString target = engineTarget.isEmpty() ? qEnvironmentVariable("OBC_ENGINE") : engineTarget;
    if (target.isEmpty()) {
        const QString envHost = qEnvironmentVariable("OBC_ENGINE_HOST");
        if (!envHost.isEmpty())
            s.host = envHost;
        if (const int envPort = qEnvironmentVariableIntValue("OBC_ENGINE_PORT"); envPort > 0)
            s.port = quint16(envPort);
    } else if (target == QLatin1String("spawn")) {
        s.launch = Launch::Always;
    } else {
        s.host = target.section(u':', 0, 0);
        if (target.contains(u':'))
            s.port = quint16(target.section(u':', 1).toUInt());
        if (s.host.isEmpty())
            s.host = QStringLiteral("127.0.0.1");
    }
    if (const QString env = qEnvironmentVariable("OBC_RENDERER"); !env.isEmpty())
        s.renderer = env;
    if (const QString env = qEnvironmentVariable("OBC_RENDERER_ARGS"); !env.isEmpty())
        s.args = env.split(u' ', Qt::SkipEmptyParts);
    s.launch = parseLaunch(launchWord, s.launch);
    s.askWhenFound = launchFromSettings && s.launch == Launch::Auto && engineTarget.isEmpty() && launchWord.isEmpty()
        && qEnvironmentVariableIsEmpty("OBC_ENGINE") && qEnvironmentVariableIsEmpty("OBC_ENGINE_HOST")
        && qEnvironmentVariableIsEmpty("OBC_ENGINE_PORT");
    return s;
}

void EngineSelection::probe(int timeoutMs)
{
    answered = false;
    version.clear();
    capabilities.clear();
    if (launch == Launch::Always) {
        mode = Mode::Spawn;
        return;
    }
    // Resolve (numeric hosts and names), connect with a timeout, two commands, two replies.
    QList<QByteArray> replies;
#ifdef Q_OS_WIN
    {
        QTcpSocket s;
        s.connectToHost(host, port);
        if (s.waitForConnected(timeoutMs)) {
            s.setSocketOption(QAbstractSocket::LowDelayOption, 1);
            s.write(QByteArrayLiteral("1 MAIN VERSION\0002 MAIN*OBC_CAPABILITIES GET\0"));
            QByteArray buffer;
            QElapsedTimer t;
            t.start();
            while (replies.size() < 2 && t.elapsed() < timeoutMs && s.waitForReadyRead(std::max<int>(1, timeoutMs - int(t.elapsed())))) {
                buffer += s.readAll();
                qsizetype nul;
                while (replies.size() < 2 && (nul = buffer.indexOf('\0')) >= 0) {
                    replies << buffer.left(nul);
                    buffer.remove(0, nul + 1);
                }
            }
        }
    }
#else
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *res = nullptr;
    if (::getaddrinfo(host.toUtf8().constData(), QByteArray::number(port).constData(), &hints, &res) != 0 || !res) {
        decideMode();
        return;
    }
    int fd = -1;
    for (addrinfo *a = res; a && fd < 0; a = a->ai_next) {
        const int s = obc::posix::socket(a->ai_family, a->ai_socktype | SOCK_NONBLOCK, a->ai_protocol);
        if (s < 0)
            continue;
        if (::connect(s, a->ai_addr, a->ai_addrlen) == 0) {
            fd = s;
            break;
        }
        if (errno == EINPROGRESS) {
            pollfd p{s, POLLOUT, 0};
            int err = 0;
            socklen_t len = sizeof err;
            if (::poll(&p, 1, timeoutMs) > 0 && ::getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0) {
                fd = s;
                break;
            }
        }
        ::close(s);
    }
    ::freeaddrinfo(res);
    if (fd >= 0) {
        int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        const QByteArray req = QByteArrayLiteral("1 MAIN VERSION\0002 MAIN*OBC_CAPABILITIES GET\0");
        qsizetype off = 0;
        while (off < req.size()) {
            const ssize_t n = ::write(fd, req.constData() + off, size_t(req.size() - off));
            if (n <= 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    pollfd p{fd, POLLOUT, 0};
                    ::poll(&p, 1, timeoutMs);
                    continue;
                }
                break;
            }
            off += n;
        }
        replies = readMessages(fd, 2, timeoutMs);
        ::close(fd);
    }
#endif
    for (const QByteArray &r : std::as_const(replies)) {
        if (r.startsWith("1 ")) {
            QString v = QString::fromUtf8(r.mid(2)).trimmed();
            if (v.startsWith(QLatin1String("Version:")))
                v = v.mid(8).trimmed();
            version = v;
            answered = !v.isEmpty();
        } else if (r.startsWith("2 ")) {
            const QString c = QString::fromUtf8(r.mid(2)).trimmed();
            if (!c.startsWith(QLatin1String("ERROR")))
                capabilities = c; // the original engine answers an error = no tokens
        }
    }
    decideMode();
}

void EngineSelection::decideMode()
{
    if (obcOnly) {
        // SM§3 (`--backend native`): an OBC renderer that answers is used; anything
        // else (nothing, or another engine on the port) gets a spawned one, on free
        // ports when the port is taken.
        if (answered && !capabilities.isEmpty()) {
            mode = Mode::Connect;
        } else {
            if (answered)
                launch = Launch::Always;
            mode = Mode::Spawn;
        }
        return;
    }
    if (answered)
        mode = Mode::Connect;
    else
        mode = launch == Launch::Never ? Mode::None : Mode::Spawn;
}

QString EngineSelection::describeFound() const
{
    const QStringList tokens = capabilities.split(u' ', Qt::SkipEmptyParts);
    if (tokens.isEmpty())
        return QStringLiteral("Viz Engine %1").arg(version);
    QString product = QStringLiteral("OBC Renderer");
    QString v = version;
    for (const QString &t : tokens) {
        if (t.startsWith(QLatin1String("product=")))
            product = t.mid(8).replace(u'_', u' ');
        else if (t.startsWith(QLatin1String("version=")))
            v = t.mid(8);
    }
    return QStringLiteral("%1 %2").arg(product, v);
}

void EngineSelection::chooseSpawn()
{
    launch = Launch::Always;
    mode = Mode::Spawn;
}

QString EngineSelection::preferredPlatform() const
{
#if defined(Q_OS_LINUX)
    // SL§3.2 step 1: an engine that draws into a window the editor embeds
    // (no `view=surface`) needs the editor to be an X11 client (RH).
    if (mode == Mode::Connect && !hasCapability(QStringLiteral("view=surface")))
        return QStringLiteral("xcb");
#endif
    return {};
}

bool EngineSelection::hasCapability(const QString &token) const
{
    return capabilities.split(u' ', Qt::SkipEmptyParts).contains(token);
}

QString EngineSelection::majorMinor(const QString &version)
{
    const QStringList parts = version.trimmed().split(u'.');
    return parts.size() >= 2 ? parts[0] + u'.' + parts[1] : version.trimmed();
}

QString EngineSelection::describeMode() const
{
    switch (mode) {
    case Mode::Connect:
        return QStringLiteral("connect to %1:%2 (%3)").arg(host).arg(port).arg(version);
    case Mode::Spawn:
        return QStringLiteral("spawn a local obc-renderer (instance %1)").arg(instance);
    case Mode::None:
        return QStringLiteral("no renderer on %1:%2 and engine/launch = never").arg(host).arg(port);
    }
    return {};
}

} // namespace obc
