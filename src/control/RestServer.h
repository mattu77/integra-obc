// OBC Control's REST API (specs/control/README.md CT§8, notes C3a): an HTTP/1.1
// JSON API on the shared obchttp server, for a web operator panel, a CLI,
// Bitfocus Companion and the like. Off by default; bound to 127.0.0.1 unless all
// interfaces are chosen; optional bearer token. The same server serves the web
// operator panel (WebPanel, notes C4) under /panel/ when that is enabled; /api/…
// answers 404 while the REST API itself is off.
//
//   GET  /api/status                          version, mode, renderers, channels
//   GET  /api/actions                         every action (any depth, tab order)
//   GET  /api/actions/{id|name}               one action with its data
//   POST /api/actions/{id|name}/{verb}        execute | continue | update | out | preview
//   GET  /api/actions/{id|name}/fields        the value fields with their values
//   PUT  /api/actions/{id|name}/fields        {fieldId: value}; ?send=update also sends Update
//   POST /api/cleanup                         Clean Up All Channels (no confirmation)
//   GET  /api/playlists                       CT§13.5: the playlists
//   GET  /api/playlists/{pl}                  one playlist with its pages and their states
//   POST /api/playlists/{pl}/{op}             read | take | continue | update | out | outall |
//                                             initialize | next | previous (the cursor page)
//   POST /api/playlists/{pl}/pages/{page}/{op} read | take | continue | update | out (that page)
//   PUT  /api/playlists/{pl}/cursor           {page: id|number}
//   GET  /api/playlists/{pl}/pages/{page}/fields, PUT … (?send=update) as the action fields
//   GET  /api/playlists/{pl}/carousel          the carousel's settings and state
//   POST /api/playlists/{pl}/carousel/start    {group?, page?}; …/carousel/stop
//
// A verb answers after the renderers' replies. Over REST an action runs alone,
// also a group member On Air (the whole-group rule of notes C1.4 is for the
// window's clicks and keys). Every call is logged with the source "REST".
// Core only (no widgets): the window, a test or a future headless runner is the
// RestHost that owns the project.
#pragma once

#include "ControlExecutor.h"
#include "ControlProject.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QString>

#include <memory>

namespace obc::http {
class HttpServer;
struct HttpRequest;
struct HttpResponse;
} // namespace obc::http

namespace obc::control {

class WebPanel;
class PlaylistRunner;

// Settings → Remote Access… (group `control`): the REST API (keys `rest/…`, notes C3a)
// and the web panel (keys `web/…`, notes C4) share one HTTP server on one port and
// bind address; it runs while either is enabled.
struct RestSettings
{
    static constexpr quint16 kDefaultPort = 9200;

    bool enabled = false;       // the REST API (/api/…)
    quint16 port = kDefaultPort;
    bool allInterfaces = false; // false = 127.0.0.1 only
    QString token;              // "" = no token required
    // Notes C4: the web operator panel (/panel/…).
    bool webEnabled = false;
    bool webPasswordProtected = false;
    // Only the salted hash is stored (webauth::hashPassword), never the password.
    QString webPasswordHash;

    bool serverWanted() const { return enabled || webEnabled; }
    static RestSettings load(QSettings &s);
    void save(QSettings &s) const;
    bool operator==(const RestSettings &) const = default;
};

// What the REST API needs from the program that owns the project.
class RestHost
{
public:
    virtual ~RestHost() = default;
    virtual const Project &restProject() const = 0;
    // The project's name for the web panel's title ("" = untitled).
    virtual QString restProjectTitle() const { return {}; }
    virtual bool restOnAir() const = 0;
    // Stores value field values like a tile edit (allowed On Air too). The ids are
    // checked by the caller. False (and `error`) when refused.
    virtual bool restSetFields(const QString &actionId, const QHash<QString, QString> &values, QString *error) = 0;
    // The web panel's field edits: stored like restSetFields and, like a tile edit,
    // shown on the renderer (notes C4).
    virtual bool panelSetFields(const QString &actionId, const QHash<QString, QString> &values, QString *error)
    {
        return restSetFields(actionId, values, error);
    }
    // CT§13.5: the playlists' runner (it changes the cursor of the host's project); nullptr = no
    // playlist endpoints.
    virtual PlaylistRunner *restPlaylists() { return nullptr; }
    // Stores a page's field values (On Air too). False (and `error`) when refused.
    virtual bool restSetPageFields(const QString &pageId, const QHash<QString, QString> &values, QString *error)
    {
        Q_UNUSED(pageId);
        Q_UNUSED(values);
        if (error)
            *error = QStringLiteral("not supported");
        return false;
    }
    // A playlist's cursor moved by REST (the window shows it).
    virtual void restCursorSet(const QString &playlistId, const QString &pageId)
    {
        Q_UNUSED(playlistId);
        Q_UNUSED(pageId);
    }
};

class RestServer : public QObject
{
    Q_OBJECT
public:
    RestServer(RestHost *host, ControlExecutor *exec, EnginePool *pool, QObject *parent = nullptr);
    ~RestServer() override;

    // Starts, restarts or stops the server for `s`. False (and error()) when the port
    // cannot be bound; the server is then stopped.
    bool apply(const RestSettings &s);
    void stop();
    bool isRunning() const;              // the HTTP server listens (REST or the web panel on)
    bool restRunning() const { return isRunning() && m_settings.enabled; }
    bool webRunning() const { return isRunning() && m_settings.webEnabled; }
    quint16 port() const;                // the bound port (0 = not running)
    QString error() const { return m_error; }
    const RestSettings &settings() const { return m_settings; }

    // How long a verb may wait for the renderers' replies before the call answers 504
    // (the action itself goes on). Tests shorten it.
    void setReplyTimeout(int ms) { m_replyTimeoutMs = ms; }

    // The action an URL names: an exact id, else the first exact name in tab order
    // (each tab's blocks in reading order, a group before its children).
    // Notes C4: the web operator panel on the same server.
    WebPanel *webPanel() const { return m_web; }
    // The panel's address as a browser on this computer (127.0.0.1) or, with all
    // interfaces, on the network (the first non-loopback IPv4 address) reaches it.
    QString webUrl() const;
    // The owner changed the project (structure, values, mode, a reload): the panel's
    // browsers reload it (debounced).
    void projectChanged();

    static const Action *lookup(const Project &p, const QString &idOrName, int *tab = nullptr, QString *group = nullptr);

signals:
    void logged(const obc::control::LogEntry &entry);
    void runningChanged();

private:
    using Respond = std::function<void(obc::http::HttpResponse)>;
    void handle(const obc::http::HttpRequest &r, Respond respond);
    void route(const obc::http::HttpRequest &r, const QStringList &segments, const Respond &done);
    void status(const Respond &done);
    void actions(const Respond &done);
    void action(const QString &key, const Respond &done);
    void verb(const QString &key, const QString &word, const Respond &done);
    void fields(const QString &key, const Respond &done);
    void putFields(const QString &key, const obc::http::HttpRequest &r, const Respond &done);
    void cleanup(const Respond &done);
    void playlists(const obc::http::HttpRequest &r, const QStringList &seg, const QByteArray &method, const Respond &done);
    QJsonObject pageJson(const Page &p) const;
    static QJsonObject carouselJson(PlaylistRunner *runner, const Playlist &pl);
    QString stateWord(const QString &actionId, const QString &channel) const;
    void waitFor(const std::function<void(ControlExecutor::DoneFn)> &start, const QString &actionName, const QString &call,
                 const Respond &done);
    void log(const QString &action, const QString &call, const QString &outcome, bool error);

    RestHost *m_host;
    QPointer<ControlExecutor> m_exec;
    QPointer<EnginePool> m_pool;
    std::unique_ptr<obc::http::HttpServer> m_http;
    WebPanel *m_web = nullptr;
    RestSettings m_settings;
    QString m_error;
    int m_replyTimeoutMs = 120000;
};

} // namespace obc::control
