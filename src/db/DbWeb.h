// OBC Database web interface and HTTP API (specs/db/web.md, cited WEB§n):
// the single-page application (Qt resources under :/obcdb/web), the JSON API
// under /api/v1 (WEB§5), authentication with database accounts, CSRF tokens
// and login rate limiting (WEB§4), Server-Sent Events (WEB§2) and the health
// endpoints of daemon.md D§6.
//
// Every API operation goes through the same DbStore rights checks
// (protocol.md P§7.3) as the CORBA handlers and produces the same
// UpdateInDBEngine events, plus the relay a GUI would send (README D10).
#pragma once

#include "DbConfig.h"
#include "DbHttp.h"
#include "DbTypes.h"

#include <QHash>
#include <QJsonValue>
#include <QObject>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

class QTimer;

namespace obc::db {

class DbServer;
class DbStore;

class DbWeb : public QObject
{
    Q_OBJECT
public:
    DbWeb(DbServer *server, DbStore *store, const DbConfig &config, QObject *parent = nullptr);
    ~DbWeb() override;

    // Binds http.listen : http.port (0 = ephemeral, tests).
    bool start(QString *error);
    void stop();
    quint16 port() const;
    bool tls() const;
    QString baseUrl() const; // http(s)://127.0.0.1:port

    // D§6 status: starting | ok | degraded | stopping.
    void setState(const QString &state);
    QString state() const;
    void setReady(bool ready) { m_ready = ready; }

    // WEB§4.2: a single-use login token for /login?otp=…, valid 60 s,
    // accepted from loopback addresses only (control socket: web.otp).
    QString issueOtp();

    // The request handler (thread-safe; public for in-process tests).
    HttpResponse handle(const HttpRequest &r);

    // Stop / restart from the web (WEB§3.1, POST /server/stop|restart).
    std::function<void(bool restart)> controlHandler;
    // Password hash iterations for passwords set through the API (tests lower it).
    int pbkdf2Iterations = 310000;
    // Login rate limit (WEB§4.1): failures per user+address per window, back-off.
    int rateFailures = 5;
    int rateWindowSec = 60;
    int rateBackoffSec = 30;

    // Status JSON shared by /api/v1/status and the control socket.
    QJsonObject statusJson();
    QJsonObject healthJson(int *httpStatus);

private:
    struct Ctx;
    struct WebSession {
        QByteArray token;
        int user = 0;
        QByteArray csrf;
        qint64 expires = 0; // ms
    };
    struct Attempts {
        QList<qint64> failures; // ms
        qint64 blockedUntil = 0;
    };

    HttpResponse api(const HttpRequest &r);
    HttpResponse staticFile(const HttpRequest &r);
    HttpResponse otpLogin(const HttpRequest &r);
    bool authenticate(Ctx &c);
    QByteArray newSessionCookie(int user, WebSession *out);
    void pushStatus();
    void onServerEvent(const QByteArray &kind, const QVariantMap &data);

    // route handlers (DbWebApi.cpp)
    friend struct WebApi;

    DbServer *m_server;
    DbStore *m_store;
    DbConfig m_config;
    std::unique_ptr<HttpServer> m_http;
    int m_observer = 0;
    QTimer *m_statusTimer = nullptr;
    qint64 m_startedMs = 0;
    std::atomic<bool> m_ready{false};
    mutable std::mutex m_lock; // sessions, attempts, otps, state, rate samples
    QHash<QByteArray, WebSession> m_sessions;
    QHash<QString, Attempts> m_attempts;
    QHash<QString, qint64> m_otps; // otp -> expiry ms
    QString m_state = QStringLiteral("starting");
    // request rate (calls/s) of the CORBA server, sampled every 2 s
    quint64 m_lastCount = 0;
    qint64 m_lastSampleMs = 0;
    double m_rate = 0, m_peak = 0;
};

} // namespace obc::db
