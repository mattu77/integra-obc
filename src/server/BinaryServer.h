// The binary GUI channel 6998 (specs/native/split/gui-channel.md SG§8,
// protocol/engine-command-link.md L§ "Binary channel"): requests use the text
// framing (`<id> GET_ICON_PNG <key> <w> <h>\0`), replies are binary:
// `u32le id`, `u32le length`, the 7-byte constant prefix, `u16be n`, n bytes
// of PNG. A CommandServer does the sockets and the round robin; this class
// turns a BinaryExecutor's PNG (or an empty one, n = 0) into that layout.
#pragma once

#include "CommandServer.h"

#include <QByteArray>
#include <QString>

#include <functional>
#include <memory>

namespace obc::server {

// What the control thread runs for a 6998 request.
class BinaryExecutor
{
public:
    virtual ~BinaryExecutor() = default;
    virtual void clientConnected(const ClientInfo &) {}
    virtual void clientDisconnected(quint64 /*client*/) {}
    // `GET_ICON_PNG <key> <w> <h>` → the PNG bytes, or empty for an unknown
    // key / an unknown request word (the reply then carries n = 0, SG§8).
    virtual QByteArray iconPng(quint64 client, const QString &key, int w, int h) = 0;
    // The same answered later (an asset fetch, a preview rendered off the
    // control thread): a non-null function is called with the continuation,
    // which must run on the control thread. Default: answer now (iconPng).
    using IconDone = std::function<void(QByteArray png)>;
    virtual std::function<void(IconDone)> iconPngLater(quint64 /*client*/, const QString & /*key*/, int /*w*/, int /*h*/) { return {}; }
    // OBC requests other than GET_ICON_PNG (S6: `OBC_FILE …`, the file transfer of SP-Q8):
    // the reply bytes (≤ 65 535, framed like an icon); `handled` false = an unknown request.
    virtual QByteArray request(quint64 /*client*/, const QString & /*command*/, bool *handled)
    {
        *handled = false;
        return {};
    }
};

class BinaryServer
{
public:
    BinaryServer();
    ~BinaryServer();

    // The 7-byte constant in front of every icon payload (L§).
    static const QByteArray &iconPrefix();
    // The payload after id + length: prefix, u16be n, PNG. A PNG over 65 535
    // bytes gives n = 0 (the caller re-encodes first, SG§8).
    static QByteArray framePayload(const QByteArray &png);
    // The whole reply for request id `id` (a non-numeric id frames as 0).
    static QByteArray frameReply(const QByteArray &id, const QByteArray &png);

    bool start(const ServerConfig &config, BinaryExecutor *executor, QString *error = nullptr);
    void stop();
    bool isRunning() const;
    quint16 port() const;
    int clientCount() const;
    CommandServer &server() { return *m_server; }

private:
    class Adapter;
    std::unique_ptr<Adapter> m_adapter;
    std::unique_ptr<CommandServer> m_server;
};

} // namespace obc::server
