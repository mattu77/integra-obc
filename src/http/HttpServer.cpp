#include "HttpServer.h"

#include <QDateTime>
#include <QFile>
#include <QLoggingCategory>
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

#if QT_CONFIG(ssl)
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#endif

#include <atomic>
#include <deque>

namespace obc::http {

namespace {

constexpr int kMaxHeaderBytes = 32 * 1024;

const char *reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 423: return "Locked";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default: return "Status";
    }
}

QByteArray httpDate()
{
    return QLocale::c().toString(QDateTime::currentDateTimeUtc(), QStringLiteral("ddd, dd MMM yyyy hh:mm:ss 'GMT'")).toLatin1();
}

} // namespace

QByteArray HttpRequest::cookie(const QByteArray &name) const
{
    for (QByteArray part : header("cookie").split(';')) {
        part = part.trimmed();
        const int eq = int(part.indexOf('='));
        if (eq > 0 && part.left(eq) == name)
            return part.mid(eq + 1);
    }
    return {};
}

HttpResponse HttpResponse::text(int status, const QByteArray &body, const QByteArray &type)
{
    HttpResponse r;
    r.status = status;
    r.body = body;
    r.contentType = type;
    return r;
}

// --- one connection --------------------------------------------------------------------------

class HttpConnection : public QObject
{
public:
    HttpConnection(HttpServer *server, QTcpSocket *socket, quint64 id, bool tls)
        : QObject(server)
        , m_server(server)
        , m_socket(socket)
        , m_id(id)
        , m_tls(tls)
    {
        socket->setParent(this);
        m_idle = new QTimer(this);
        m_idle->setSingleShot(true);
        m_idle->setInterval(server->idleTimeoutMs);
        connect(m_idle, &QTimer::timeout, this, [this] {
            if (!m_streaming && !m_busy)
                m_socket->disconnectFromHost();
        });
        connect(socket, &QTcpSocket::readyRead, this, &HttpConnection::onData);
        connect(socket, &QTcpSocket::disconnected, this, &HttpConnection::finish);
        server->m_conns.insert(this);
        m_idle->start();
        onData();
    }

    bool streaming() const { return m_streaming; }
    const QByteArray &streamKey() const { return m_streamKey; }

    void pushEvent(const QByteArray &frame)
    {
        if (m_streaming && m_socket->state() == QAbstractSocket::ConnectedState)
            writeChunk(frame);
    }

    void endStream()
    {
        if (!m_streaming)
            return;
        m_socket->write("0\r\n\r\n");
        m_socket->disconnectFromHost();
    }

private:
    void finish()
    {
        if (m_done)
            return;
        m_done = true;
        if (m_streaming)
            --*m_server->m_streams;
        m_streaming = false;
        m_server->m_conns.remove(this);
        deleteLater();
    }

public:
    // Server shutdown: no more signals, gone at once.
    void drop()
    {
        disconnect(m_socket, nullptr, this, nullptr);
        if (m_streaming)
            --*m_server->m_streams;
        m_streaming = false;
        m_done = true;
        m_socket->abort();
    }

private:

    void fail(int status, const char *why)
    {
        HttpResponse r = HttpResponse::text(status, QByteArray("{\"error\":{\"code\":\"bad_request\",\"message\":\"") + why + "\"}}",
                                            "application/json; charset=utf-8");
        m_keepAlive = false;
        write(r, false);
        m_broken = true;
    }

    void onData()
    {
        if (m_broken || m_streaming)
            return;
        m_buf += m_socket->readAll();
        m_idle->start();
        parse();
    }

    void parse()
    {
        while (!m_broken) {
            if (!m_haveHead) {
                const int end = int(m_buf.indexOf("\r\n\r\n"));
                if (end < 0) {
                    if (m_buf.size() > kMaxHeaderBytes)
                        fail(431, "header too large");
                    return;
                }
                if (end > kMaxHeaderBytes)
                    return fail(431, "header too large");
                const QByteArray head = m_buf.left(end);
                m_buf.remove(0, end + 4);
                const QList<QByteArray> lines = head.split('\n');
                const QList<QByteArray> rl = lines.value(0).trimmed().split(' ');
                if (rl.size() != 3 || !rl[2].startsWith("HTTP/1."))
                    return fail(400, "bad request line");
                m_req = HttpRequest{};
                m_req.method = rl[0].toUpper();
                m_req.target = rl[1];
                m_http10 = rl[2] == "HTTP/1.0";
                for (int i = 1; i < lines.size(); ++i) {
                    const QByteArray l = lines[i].trimmed();
                    const int c = int(l.indexOf(':'));
                    if (c <= 0)
                        continue;
                    const QByteArray k = l.left(c).trimmed().toLower();
                    const QByteArray v = l.mid(c + 1).trimmed();
                    if (m_req.headers.contains(k) && k == "cookie")
                        m_req.headers[k] += "; " + v;
                    else
                        m_req.headers.insert(k, v);
                }
                if (m_req.header("transfer-encoding").size())
                    return fail(501, "chunked request bodies are not supported");
                bool ok = true;
                const QByteArray cl = m_req.header("content-length");
                m_need = cl.isEmpty() ? 0 : cl.toLongLong(&ok);
                if (!ok || m_need < 0)
                    return fail(400, "bad content-length");
                const bool upload = !m_server->uploadPrefix.isEmpty() && m_req.target.startsWith(m_server->uploadPrefix);
                if (m_need > (upload ? m_server->maxUploadBody : m_server->maxBody))
                    return fail(413, "request body too large");
                const QByteArray conn = m_req.header("connection").toLower();
                m_keepAlive = m_http10 ? conn.contains("keep-alive") : !conn.contains("close");
                // target -> path + query
                const int q = int(m_req.target.indexOf('?'));
                const QByteArray rawPath = q < 0 ? m_req.target : m_req.target.left(q);
                if (!rawPath.startsWith('/'))
                    return fail(400, "bad target");
                m_req.path = QUrl::fromPercentEncoding(rawPath);
                if (q >= 0)
                    m_req.query.setQuery(QString::fromUtf8(m_req.target.mid(q + 1)).replace(u'+', u' '));
                m_req.peer = m_socket->peerAddress();
                m_req.local = m_socket->localAddress();
                m_req.connId = m_id;
                m_req.tls = m_tls;
                m_haveHead = true;
            }
            if (m_buf.size() < m_need)
                return;
            m_req.body = m_buf.left(m_need);
            m_buf.remove(0, m_need);
            m_haveHead = false;
            m_queue.push_back(std::move(m_req));
            pump();
            if (m_streaming)
                return;
        }
    }

    void pump()
    {
        if (m_busy || m_queue.empty() || m_streaming)
            return;
        m_busy = true;
        HttpRequest req = std::move(m_queue.front());
        m_queue.pop_front();
        QPointer<HttpConnection> self(this);
        HttpServer *server = m_server;
        const bool head = req.method == "HEAD";
        if (server->m_async) {
            auto answered = std::make_shared<std::atomic<bool>>(false);
            server->m_async(req, [server, self, head, answered](HttpResponse r) {
                if (answered->exchange(true))
                    return;
                QMetaObject::invokeMethod(server, [self, r = std::move(r), head] {
                    if (!self)
                        return;
                    self->m_busy = false;
                    self->write(r, head);
                    if (!self->m_streaming && !self->m_broken)
                        self->pump();
                }, Qt::QueuedConnection);
            });
            return;
        }
        m_server->m_pool.start([server, self, req, head] {
            HttpResponse r;
            try {
                r = server->m_handler(req);
            } catch (...) {
                r = HttpResponse::text(500, "{\"error\":{\"code\":\"internal\",\"message\":\"internal error\"}}",
                                       "application/json; charset=utf-8");
            }
            QMetaObject::invokeMethod(server, [self, r, head] {
                if (!self)
                    return;
                self->m_busy = false;
                self->write(r, head);
                if (!self->m_streaming && !self->m_broken)
                    self->pump();
            });
        });
    }

    void write(const HttpResponse &r, bool head)
    {
        if (m_done)
            return;
        QByteArray out;
        out.reserve(int(r.body.size()) + 512);
        out += "HTTP/1.1 " + QByteArray::number(r.status) + ' ' + reason(r.status) + "\r\n";
        out += "Date: " + httpDate() + "\r\nServer: " + m_server->serverName + "\r\n";
        if (!r.contentType.isEmpty())
            out += "Content-Type: " + r.contentType + "\r\n";
        bool hasCache = false;
        for (const auto &[k, v] : r.headers) {
            out += k + ": " + v + "\r\n";
            hasCache |= k.compare("Cache-Control", Qt::CaseInsensitive) == 0;
        }
        out += "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n";
        if (!hasCache)
            out += "Cache-Control: no-store\r\n";
        if (r.stream && r.status == 200) {
            out += "Transfer-Encoding: chunked\r\nConnection: keep-alive\r\n\r\n";
            m_socket->write(out);
            m_streaming = true;
            m_streamKey = r.streamKey;
            ++*m_server->m_streams;
            m_idle->stop();
            if (!r.body.isEmpty())
                writeChunk(r.body);
            return;
        }
        out += "Content-Length: " + QByteArray::number(r.body.size()) + "\r\n";
        out += m_keepAlive ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
        m_socket->write(out);
        if (!head)
            m_socket->write(r.body);
        if (!m_keepAlive)
            m_socket->disconnectFromHost();
        else
            m_idle->start();
    }

    void writeChunk(const QByteArray &data)
    {
        m_socket->write(QByteArray::number(data.size(), 16) + "\r\n" + data + "\r\n");
    }

    HttpServer *m_server;
    QTcpSocket *m_socket;
    quint64 m_id;
    bool m_tls;
    QTimer *m_idle = nullptr;
    QByteArray m_buf;
    HttpRequest m_req;
    bool m_haveHead = false;
    qint64 m_need = 0;
    bool m_http10 = false;
    bool m_keepAlive = true;
    bool m_busy = false;
    bool m_broken = false;
    bool m_streaming = false;
    bool m_done = false;
    QByteArray m_streamKey;
    std::deque<HttpRequest> m_queue;
};

// --- server ----------------------------------------------------------------------------------

HttpServer::HttpServer(Handler handler, int workers, QObject *parent)
    : QObject(parent)
    , m_handler(std::move(handler))
    , m_streams(std::make_shared<std::atomic<int>>(0))
{
    m_pool.setMaxThreadCount(std::max(2, workers));
    m_pool.setExpiryTimeout(-1); // workers keep their state (the OBC Database: SQLite connections)
}

HttpServer::HttpServer(AsyncHandler handler, QObject *parent)
    : QObject(parent)
    , m_async(std::move(handler))
    , m_streams(std::make_shared<std::atomic<int>>(0))
{
    m_pool.setMaxThreadCount(1);
}

HttpServer::~HttpServer()
{
    close();
    m_pool.waitForDone();
}

bool HttpServer::listen(const QList<QHostAddress> &addresses, quint16 port, const QString &tlsCert, const QString &tlsKey,
                        QString *error)
{
    m_tls = !tlsCert.isEmpty() && !tlsKey.isEmpty();
#if QT_CONFIG(ssl)
    QSslConfiguration ssl;
    if (m_tls) {
        QFile c(tlsCert), k(tlsKey);
        if (!c.open(QIODevice::ReadOnly) || !k.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot read the TLS certificate or key");
            return false;
        }
        const QList<QSslCertificate> chain = QSslCertificate::fromData(c.readAll(), QSsl::Pem);
        const QByteArray keyPem = k.readAll();
        QSslKey key(keyPem, QSsl::Rsa, QSsl::Pem);
        if (key.isNull())
            key = QSslKey(keyPem, QSsl::Ec, QSsl::Pem);
        if (chain.isEmpty() || key.isNull()) {
            *error = QStringLiteral("cannot parse the TLS certificate or key (PEM expected)");
            return false;
        }
        ssl = QSslConfiguration::defaultConfiguration();
        ssl.setLocalCertificateChain(chain);
        ssl.setPrivateKey(key);
        ssl.setPeerVerifyMode(QSslSocket::VerifyNone);
    }
#else
    if (m_tls) {
        *error = QStringLiteral("this build has no TLS support");
        return false;
    }
#endif
    for (const QHostAddress &a : addresses) {
        QTcpServer *srv = nullptr;
#if QT_CONFIG(ssl)
        if (m_tls) {
            auto *s = new QSslServer(this);
            s->setSslConfiguration(ssl);
            srv = s;
        }
#endif
        if (!srv)
            srv = new QTcpServer(this);
        if (!srv->listen(a, port)) {
            *error = QStringLiteral("cannot listen on %1:%2: %3").arg(a.toString()).arg(port).arg(srv->errorString());
            delete srv;
            close();
            return false;
        }
#if QT_CONFIG(ssl)
        if (m_tls)
            connect(static_cast<QSslServer *>(srv), &QSslServer::pendingConnectionAvailable, this,
                    [this, srv] { onNewConnection(srv); });
        else
#endif
            connect(srv, &QTcpServer::newConnection, this, [this, srv] { onNewConnection(srv); });
        m_servers.append(srv);
        if (port == 0)
            port = srv->serverPort();
    }
    return true;
}

void HttpServer::close()
{
    for (QTcpServer *s : std::as_const(m_servers))
        s->close();
    qDeleteAll(m_servers);
    m_servers.clear();
    const QSet<HttpConnection *> conns = m_conns;
    m_conns.clear();
    for (HttpConnection *c : conns) {
        c->drop();
        delete c;
    }
}

quint16 HttpServer::port() const
{
    return m_servers.isEmpty() ? 0 : m_servers.first()->serverPort();
}

void HttpServer::onNewConnection(QTcpServer *srv)
{
    while (QTcpSocket *s = srv->nextPendingConnection())
        new HttpConnection(this, s, m_nextId++, m_tls);
}

void HttpServer::push(const QByteArray &event, const QByteArray &data, std::function<bool(const QByteArray &)> filter)
{
    QByteArray frame = "event: " + event + "\n";
    for (const QByteArray &line : data.split('\n'))
        frame += "data: " + line + "\n";
    frame += "\n";
    QMetaObject::invokeMethod(this, [this, frame, filter] {
        for (HttpConnection *c : std::as_const(m_conns))
            if (c->streaming() && (!filter || filter(c->streamKey())))
                c->pushEvent(frame);
    });
}

void HttpServer::closeStreams(std::function<bool(const QByteArray &)> filter)
{
    QMetaObject::invokeMethod(this, [this, filter] {
        for (HttpConnection *c : QSet<HttpConnection *>(m_conns))
            if (c->streaming() && (!filter || filter(c->streamKey())))
                c->endStream();
    });
}

int HttpServer::streamCount() const
{
    return m_streams->load();
}

} // namespace obc::http
