// OBC Control's web operator panel (specs/control/README.md CT§6, §8, notes C4): the
// project loaded in the window, served to browsers by obc-control itself on the REST
// API's HTTP server (one port, default 9200). The panel is always the window's On Air
// mode: execution only (a click on a group member runs its whole top-level group,
// notes C1.4), tile field values editable (notes C2.1: Enter sends Update only while
// the template is on air), Continue / Out / Update / Preview for the selected block
// and Clean Up All Channels. Nothing else of the project can be changed: there is no
// endpoint that would.
//
//   GET  /panel/                         the page (login first when password protected)
//   GET  /panel/login                    the login page
//   GET  /panel/assets/<file>            panel.css, panel.js, login.js
//   GET  /panel/icons/<name>.svg         the program's own icons
//   POST /panel/api/login                {password} → session cookie (rate limited)
//   POST /panel/api/logout               ends the session
//   GET  /panel/api/project              tabs, blocks, tile fields, states, revision
//   GET  /panel/api/events               Server-Sent Events: project, state, ping
//   POST /panel/api/actions/{id}/{verb}  execute | continue | update | out | preview
//   PUT  /panel/api/actions/{id}/fields  {fieldId: value} of tile fields; ?commit=1 = Enter
//   POST /panel/api/cleanup              Clean Up All Channels (the page asks first)
//   GET  /panel/api/playlists[/{pl}]     CT§13.5 through the REST API's own handler (no own
//   POST /panel/api/playlists/{pl}/{op}  model): the list, a playlist with its pages, an op on
//   POST …/{pl}/pages/{page}/{op}        the cursor page or on a page, the cursor (PUT); the
//   PUT  /panel/api/playlists/{pl}/cursor pages' fields are not offered (notes TL-3 web)
//
// POST / PUT need the header `X-OBC-Panel: 1` (a cross-site form cannot send it). With
// the server on 127.0.0.1 only, the Host header must name the loopback address
// (DNS rebinding). Every execution, field store, cleanup and login is logged with the
// source "Web". Core only (no widgets).
#pragma once

#include "ControlExecutor.h"
#include "RestServer.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QTimer;

namespace obc::http {
class HttpServer;
struct HttpRequest;
struct HttpResponse;
} // namespace obc::http

namespace obc::control {

// The web panel's password: PBKDF2-HMAC-SHA256, a random 16-byte salt, stored as
// `pbkdf2-sha256$<iterations>$<salt base64>$<key base64>`. The password itself is
// never stored nor logged.
namespace webauth {
constexpr int kIterations = 120000;
QString hashPassword(const QString &password, int iterations = kIterations);
bool verifyPassword(const QString &password, const QString &stored);
// A session id or salt: `bytes` from the system's random source, base64url.
QByteArray randomToken(int bytes);
} // namespace webauth

class WebPanel : public QObject
{
    Q_OBJECT
public:
    static constexpr const char *kCookie = "obc_panel";

    WebPanel(RestHost *host, ControlExecutor *exec, EnginePool *pool, QObject *parent = nullptr);
    ~WebPanel() override;

    // The server the panel answers on (nullptr while it is stopped): events go there.
    void setServer(obc::http::HttpServer *server);
    // A change of the password or of the protection ends every session (and its stream).
    void setSettings(const RestSettings &s);
    // True when the request is the panel's (`/`, `/panel…`); it is answered through `respond`.
    static bool isPanelPath(const QString &path);
    void handle(const obc::http::HttpRequest &r, std::function<void(obc::http::HttpResponse)> respond);

    // The project changed: a `project` event (debounced) makes every browser reload it.
    void projectChanged();
    quint64 revision() const { return m_revision; }
    int sessionCount() const { return int(m_sessions.size()); }
    // Ends every session (and its event streams).
    void logoutAll();

    // Limits (tests shorten them): failed logins per address and in total within the
    // window, the session lifetime (sliding: every request renews it), a verb's wait.
    void setLoginLimit(int perAddress, int total, int windowMs);
    void setSessionLifetime(qint64 ms) { m_sessionMs = ms; }
    void setReplyTimeout(int ms) { m_replyTimeoutMs = ms; }
    void setPingInterval(int ms);

    // The panel's model of the project (also the body of GET /panel/api/project).
    QJsonObject projectJson() const;

    // CT§13.5: the REST API's playlist handler (RestServer::playlists), given the segments
    // `api`, `playlists`, …; the panel answers its playlist calls through it, after its own
    // session and header checks. Unset = no playlists on the panel (404).
    using PlaylistRoute = std::function<void(const obc::http::HttpRequest &, const QStringList &, const QByteArray &method,
                                             std::function<void(obc::http::HttpResponse)>)>;
    void setPlaylistRoute(PlaylistRoute route) { m_playlistRoute = std::move(route); }

signals:
    void logged(const obc::control::LogEntry &entry);

private:
    using Respond = std::function<void(obc::http::HttpResponse)>;
    struct Session
    {
        qint64 expires = 0; // ms since epoch
    };
    QString sessionOf(const obc::http::HttpRequest &r) const; // "" = none / expired
    bool authorised(const obc::http::HttpRequest &r, QString *session);
    bool hostAllowed(const obc::http::HttpRequest &r) const;
    void serveFile(const QString &resource, const QByteArray &type, bool cache, const Respond &done);
    void login(const obc::http::HttpRequest &r, const Respond &done);
    void logout(const obc::http::HttpRequest &r, const Respond &done);
    void events(const QString &session, const Respond &done);
    void verb(const QString &id, const QString &word, const Respond &done);
    void putFields(const QString &id, const obc::http::HttpRequest &r, const Respond &done);
    void cleanup(const Respond &done);
    void playlists(const obc::http::HttpRequest &r, const QStringList &seg, const QByteArray &method, const Respond &done);
    void waitFor(const std::function<void(ControlExecutor::DoneFn)> &start, const std::function<void(bool, const QString &)> &after);
    QJsonObject stateJson(const QString &id) const;
    void pushState(const QString &id);
    void ping();
    void endSessions();
    void log(const QString &action, const QString &call, const QString &outcome, bool error);
    int retryAfter(const QString &peer) const; // seconds a login must wait (0 = may try)
    void prune();

    RestHost *m_host;
    QPointer<ControlExecutor> m_exec;
    QPointer<EnginePool> m_pool;
    QPointer<obc::http::HttpServer> m_server;
    RestSettings m_settings;
    QHash<QString, Session> m_sessions;
    QHash<QString, QList<qint64>> m_failures; // peer → failed login times (ms since epoch)
    QList<qint64> m_allFailures;
    int m_perAddress = 5;
    int m_total = 20;
    int m_windowMs = 60000;
    qint64 m_sessionMs = qint64(12) * 3600 * 1000;
    int m_replyTimeoutMs = 120000;
    quint64 m_revision = 1;
    QTimer *m_changed = nullptr; // debounce of projectChanged()
    QTimer *m_ping = nullptr;
    PlaylistRoute m_playlistRoute;
};

} // namespace obc::control
