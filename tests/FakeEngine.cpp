#include "FakeEngine.h"

#include <QFile>
#include <QHostAddress>
#include <QPointer>
#include <QStringDecoder>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTextStream>
#include <QTimer>

FakeEngine::FakeEngine(QObject *parent)
    : QObject(parent)
    , m_server(new QTcpServer(this))
    , m_dripTimer(new QTimer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &FakeEngine::onNewConnection);
    m_dripTimer->setInterval(0);
    connect(m_dripTimer, &QTimer::timeout, this, &FakeEngine::pumpDrip);
}

FakeEngine::~FakeEngine() = default;

namespace {
QString decodeWire(const QByteArray &b)
{
    QStringDecoder dec(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    QString s = dec.decode(b);
    return dec.hasError() ? QString::fromLatin1(b) : s;
}
} // namespace

QStringList FakeEngine::receivedNormalized() const
{
    QStringList out;
    for (const QString &l : m_received) {
        const qsizetype sp = l.indexOf(u' ');
        const QString id = sp < 0 ? l : l.left(sp);
        const QString rest = sp < 0 ? QString() : l.mid(sp + 1);
        out << ((id == QLatin1String("-1") ? id : QStringLiteral("N")) + u' ' + rest);
    }
    return out;
}

QString FakeEngine::unescape(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == u'\\' && i + 1 < s.size() && s[i + 1] == u'n') {
            out.append(u'\n');
            ++i;
        } else {
            out.append(s[i]);
        }
    }
    return out;
}

QString FakeEngine::unescapeVector(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == u'\\' && i + 1 < s.size()) {
            const QChar n = s[i + 1];
            if (n == u'\\' || n == u'n' || n == u'r') {
                out.append(n == u'n' ? QChar(u'\n') : n == u'r' ? QChar(u'\r') : QChar(u'\\'));
                ++i;
                continue;
            }
        }
        out.append(s[i]);
    }
    return out;
}

bool FakeEngine::loadScript(const QString &path, QString *error, bool vectorEscapes)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QHash<QString, QString> lastCommandForId;
    QStringList pendingUnsolicited;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine());
        while (line.endsWith(u'\n') || line.endsWith(u'\r'))
            line.chop(1);
        if (line.size() < 3)
            continue;
        const QString dir = line.left(2);
        const QString rest = line.mid(3);
        const qsizetype sp = rest.indexOf(u' ');
        const QString id = sp < 0 ? rest : rest.left(sp);
        const QString raw = sp < 0 ? QString() : rest.mid(sp + 1);
        const QString body = vectorEscapes ? unescapeVector(raw) : unescape(raw);
        if (dir == QLatin1String(">>")) {
            if (id != QLatin1String("-1"))
                lastCommandForId.insert(id, body);
        } else if (dir == QLatin1String("<<")) {
            if (id == QLatin1String("0")) {
                pendingUnsolicited.append(body);
                continue;
            }
            const QString cmd = lastCommandForId.take(id);
            if (cmd.isEmpty())
                continue;
            m_script[cmd].append({body, pendingUnsolicited});
            pendingUnsolicited.clear();
        }
    }
    return true;
}

void FakeEngine::addReply(const QString &command, const QString &payload, const QStringList &unsolicitedBefore)
{
    m_script[command].append({payload, unsolicitedBefore});
}

bool FakeEngine::listen(quint16 port)
{
    return m_server->listen(QHostAddress::LocalHost, port);
}

quint16 FakeEngine::port() const
{
    return m_server->serverPort();
}

void FakeEngine::onNewConnection()
{
    while (QTcpSocket *s = m_server->nextPendingConnection()) {
        m_clients.append(s);
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onReadyRead(s); });
        connect(s, &QTcpSocket::disconnected, this, [this, s] {
            m_clients.removeAll(s);
            m_buffers.remove(s);
            s->deleteLater();
        });
    }
}

void FakeEngine::onReadyRead(QTcpSocket *s)
{
    QByteArray &buf = m_buffers[s];
    buf.append(s->readAll());
    QByteArray batch;
    qsizetype start = 0;
    for (;;) {
        const qsizetype nul = buf.indexOf('\0', start);
        if (nul < 0)
            break;
        const QByteArray raw = buf.mid(start, nul - start);
        const QString line = decodeWire(raw);
        start = nul + 1;
        m_received.append(line);
        m_receivedRaw.append(raw);
        emit requestReceived(line);

        const qsizetype sp = line.indexOf(u' ');
        const QString id = sp < 0 ? line : line.left(sp);
        const QString cmd = sp < 0 ? QString() : line.mid(sp + 1);
        if (id == QLatin1String("-1") || m_held.contains(cmd))
            continue; // fire-and-forget, or deliberately unanswered

        QByteArray out;
        auto it = m_script.find(cmd);
        if ((it == m_script.end() || it->isEmpty()) && m_emptyForUnknown) {
            out = (id + u' ').toUtf8();
            out.append('\0');
        } else if (it == m_script.end() || it->isEmpty()) {
            out = (id + QStringLiteral(" ERROR <") + cmd + QStringLiteral(" > : fake engine has no scripted reply"))
                      .toUtf8();
            out.append('\0');
        } else {
            const Scripted sc = it->size() > 1 ? it->takeFirst() : it->first();
            for (const QString &u : sc.unsolicitedBefore) {
                out.append(("0 " + u).toUtf8());
                out.append('\0');
            }
            out.append((id + u' ' + sc.payload).toUtf8());
            out.append('\0');
        }
        // A slow command: the engine works on it, so its reply and every
        // later one wait (replies stay in request order).
        if (m_busy.contains(s)) {
            m_busy[s].append(out);
            continue;
        }
        if (const int delay = m_delays.value(cmd, 0); delay > 0) {
            m_busy[s] = {out};
            QPointer<QTcpSocket> sp(s);
            QTimer::singleShot(delay, this, [this, sp, raw = s] {
                const QList<QByteArray> queued = m_busy.take(raw);
                if (!sp || !m_clients.contains(sp.data()))
                    return;
                for (const QByteArray &b : queued)
                    write(sp.data(), b);
            });
            continue;
        }
        if (m_chunking == Chunking::Coalesce)
            batch.append(out);
        else
            write(s, out);
    }
    buf.remove(0, start);
    if (!batch.isEmpty())
        s->write(batch);
}

void FakeEngine::write(QTcpSocket *s, const QByteArray &bytes)
{
    if (m_chunking != Chunking::Drip) {
        s->write(bytes);
        return;
    }
    m_drip.append({s, bytes});
    if (!m_dripTimer->isActive())
        m_dripTimer->start();
}

void FakeEngine::pumpDrip()
{
    if (m_drip.isEmpty()) {
        m_dripTimer->stop();
        return;
    }
    auto &front = m_drip.first();
    if (!m_clients.contains(front.first)) {
        m_drip.removeFirst();
        return;
    }
    const qsizetype n = qMin<qsizetype>(3, front.second.size());
    front.first->write(front.second.left(n));
    front.first->flush();
    front.second.remove(0, n);
    if (front.second.isEmpty())
        m_drip.removeFirst();
}

void FakeEngine::sendUnsolicited(const QString &payload)
{
    QByteArray b = ("0 " + payload).toUtf8();
    b.append('\0');
    sendRaw(b);
}

void FakeEngine::sendRaw(const QByteArray &bytes)
{
    for (QTcpSocket *s : std::as_const(m_clients))
        write(s, bytes);
}

void FakeEngine::dropClients()
{
    const auto clients = m_clients;
    for (QTcpSocket *s : clients)
        s->abort();
}
