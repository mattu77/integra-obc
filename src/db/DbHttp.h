// A small HTTP/1.1 server for the OBC Database web interface and API
// (specs/db/web.md WEB§2, daemon.md D§6). Own implementation on QTcpServer
// (QSslServer for HTTPS): Qt HttpServer is installed on the reference box
// (6.11) but its API changed incompatibly between the project's Qt floor
// (6.5) and 6.8 (headers, missing handler, deferred responders), and the
// server needs per-connection control for Server-Sent Events, body limits and
// handler threads.
//
// Threading: sockets live on the thread that owns the HttpServer; each
// request is handed to a worker of a QThreadPool (one at a time per
// connection, in order), the response is posted back and written by the
// socket's thread. Streams (SSE) stay open and are fed with push().
#pragma once

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPair>
#include <QThreadPool>
#include <QUrlQuery>

#include <atomic>
#include <functional>
#include <memory>
#include <QSet>

class QTcpServer;

namespace obc::db {

class HttpConnection;

struct HttpRequest {
    QByteArray method;  // upper case
    QByteArray target;  // as received (path + query)
    QString path;       // percent-decoded path
    QUrlQuery query;
    QHash<QByteArray, QByteArray> headers; // lower-case names
    QByteArray body;
    QHostAddress peer;
    QHostAddress local;
    quint64 connId = 0;
    bool tls = false;

    QByteArray header(const char *name) const { return headers.value(QByteArray(name)); }
    QByteArray cookie(const QByteArray &name) const;
    QString queryValue(const char *key) const { return query.queryItemValue(QString::fromLatin1(key), QUrl::FullyDecoded); }
};

struct HttpResponse {
    int status = 200;
    QByteArray contentType = "application/json; charset=utf-8";
    QByteArray body;
    QList<QPair<QByteArray, QByteArray>> headers;
    // Server-Sent Events: the connection stays open; `streamKey` names the
    // subscription for push() / closeStreams().
    bool stream = false;
    QByteArray streamKey;

    void addHeader(const QByteArray &k, const QByteArray &v) { headers.append({k, v}); }
    static HttpResponse text(int status, const QByteArray &body, const QByteArray &type = "text/plain; charset=utf-8");
};

class HttpServer : public QObject
{
    Q_OBJECT
public:
    using Handler = std::function<HttpResponse(const HttpRequest &)>; // runs on a worker thread

    HttpServer(Handler handler, int workers, QObject *parent = nullptr);
    ~HttpServer() override;

    // TLS when both files are given (PEM); fails if they cannot be loaded.
    bool listen(const QList<QHostAddress> &addresses, quint16 port, const QString &tlsCert, const QString &tlsKey,
                QString *error);
    void close();
    quint16 port() const;
    bool tls() const { return m_tls; }

    qint64 maxBody = 32 * 1024 * 1024;
    qint64 maxUploadBody = qint64(1) << 30; // /api/v1/import/* (archive uploads, WEB§3.9): 1 GB, held in memory
    int idleTimeoutMs = 60000;

    // Sends one SSE event to every stream whose key passes `filter` (any thread).
    void push(const QByteArray &event, const QByteArray &data, std::function<bool(const QByteArray &key)> filter = {});
    // Ends the streams whose key passes `filter` (any thread).
    void closeStreams(std::function<bool(const QByteArray &key)> filter);
    int streamCount() const;

private:
    friend class HttpConnection;
    void onNewConnection(QTcpServer *srv);

    Handler m_handler;
    QList<QTcpServer *> m_servers;
    QThreadPool m_pool;
    quint64 m_nextId = 1;
    bool m_tls = false;
    QByteArray m_cert, m_key;
    std::shared_ptr<std::atomic<int>> m_streams;
    QSet<HttpConnection *> m_conns; // owner thread only
};

} // namespace obc::db
