#include "BinaryServer.h"

#include <QtEndian>

namespace obc::server {

// Requests arrive through the text framing; the adapter answers with raw bytes.
class BinaryServer::Adapter : public CommandExecutor
{
public:
    explicit Adapter(BinaryExecutor *e) : m_executor(e) {}

    void clientConnected(const ClientInfo &info) override { m_executor->clientConnected(info); }
    void clientDisconnected(quint64 client) override { m_executor->clientDisconnected(client); }
    Outcome execute(quint64 client, const QString &command) override { return executeRequest(client, "0", command); }
    Outcome executeRequest(quint64 client, const QByteArray &id, const QString &command) override
    {
        const QStringList words = command.simplified().split(u' ', Qt::SkipEmptyParts);
        QByteArray png;
        if (!words.isEmpty() && words[0] == QLatin1String("GET_ICON_PNG") && words.size() >= 2) {
            // `GET_ICON_PNG <key> [<w> <h>]`, size 64 64 by default; extra
            // tokens after the size get no reply at all (L§ "Thumbnails").
            if (words.size() > 4) {
                qCWarning(lcServer).noquote() << "6998: extra tokens, no reply:" << command.left(80);
                Answer none;
                none.isRaw = true;
                none.payload = QStringLiteral("<no reply>");
                return {none, {}};
            }
            const int w = words.size() >= 3 ? words[2].toInt() : 64;
            const int h = words.size() >= 4 ? words[3].toInt() : w;
            if (auto later = m_executor->iconPngLater(client, words[1], w, h)) {
                const QByteArray rid = id;
                Outcome o;
                o.async = [later, rid](std::function<void(Answer)> done) {
                    later([rid, done](QByteArray p) {
                        Answer a;
                        a.isRaw = true;
                        a.raw = frameReply(rid, p);
                        a.payload = QStringLiteral("<binary %1 B>").arg(p.size());
                        done(a);
                    });
                };
                return o;
            }
            png = m_executor->iconPng(client, words[1], w, h);
        } else {
            bool handled = false;
            if (!words.isEmpty() && words[0].startsWith(QLatin1String("OBC_")))
                png = m_executor->request(client, command, &handled);
            if (!handled)
                qCWarning(lcServer).noquote() << "6998: unknown request" << command.left(80) << "(answered with an empty icon)";
        }
        Answer a;
        a.isRaw = true;
        a.raw = frameReply(id, png);
        a.payload = QStringLiteral("<binary %1 B>").arg(png.size()); // the log line only
        return {a, {}};
    }

private:
    BinaryExecutor *m_executor;
};

BinaryServer::BinaryServer() = default;

BinaryServer::~BinaryServer()
{
    stop();
}

const QByteArray &BinaryServer::iconPrefix()
{
    static const QByteArray prefix = QByteArray::fromHex("81da0001394859");
    return prefix;
}

QByteArray BinaryServer::framePayload(const QByteArray &pngIn)
{
    const QByteArray png = pngIn.size() > 65535 ? QByteArray() : pngIn;
    QByteArray out = iconPrefix();
    char n[2];
    qToBigEndian<quint16>(quint16(png.size()), n);
    out.append(n, 2);
    out += png;
    return out;
}

QByteArray BinaryServer::frameReply(const QByteArray &id, const QByteArray &png)
{
    const QByteArray payload = framePayload(png);
    bool ok = false;
    const qlonglong n = id.toLongLong(&ok);
    const quint32 idValue = ok && n >= 0 ? quint32(n) : 0;
    QByteArray out;
    char head[8];
    qToLittleEndian<quint32>(idValue, head);
    qToLittleEndian<quint32>(quint32(payload.size()), head + 4);
    out.append(head, 8);
    out += payload;
    return out;
}

bool BinaryServer::start(const ServerConfig &config, BinaryExecutor *executor, QString *error)
{
    stop();
    m_adapter = std::make_unique<Adapter>(executor);
    m_server = std::make_unique<CommandServer>();
    ServerConfig c = config;
    c.broadcasts = false; // no id-0 text on the binary channel
    if (!m_server->start(c, m_adapter.get(), error)) {
        m_server.reset();
        m_adapter.reset();
        return false;
    }
    return true;
}

void BinaryServer::stop()
{
    if (m_server)
        m_server->stop();
    m_server.reset();
    m_adapter.reset();
}

bool BinaryServer::isRunning() const
{
    return m_server && m_server->isRunning();
}

quint16 BinaryServer::port() const
{
    return m_server ? m_server->port() : 0;
}

int BinaryServer::clientCount() const
{
    return m_server ? m_server->clientCount() : 0;
}

} // namespace obc::server
