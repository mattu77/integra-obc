// OBC Control projects seen from OBC Editor (specs/control/README.md notes C5,
// specs/ui/editor-m6.md §2.9): OBC Control keeps its projects in the OBC Database as
// files of the hub type CONTROL_PROJECT. The editor's Asset View lists them with the
// OBC Control icon; opening one asks "Open “<name>” in OBC Control?" and hands the
// project to OBC Control:
//  - a running obc-control of this user (and these settings) takes it over a local
//    socket (QLocalServer, user-only access) and brings its window up;
//  - otherwise obc-control is started with `--open-db <path>` and the database's
//    host, port, server name and user (never a password: OBC Control logs in with
//    the remembered password of the shared settings, OBC_GH_PASSWORD, or asks).
// Shared by both programs (obcassetui): the editor's opener and OBC Control's
// instance server speak the same one-line JSON protocol.
#pragma once

#include "assets/ServerTreeModel.h"
#include "gh/AssetServerClient.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>

class QLocalServer;
class QWidget;

namespace obc::controlhandoff {

inline constexpr char kTypeName[] = "CONTROL_PROJECT";

// A file of OBC Control's type (by hub type name, whatever id the database gave it).
bool isControlProject(int type);
// "OBC Control Project": the type's name in the editor's UI.
QString typeDisplayName();

struct OpenRequest {
    QString path;              // "/folder/…/name" in the database
    gh::GhServerConfig server; // the database the editor is logged in to
    QString user;              // its user (no password, ever)
};

// The local server's name: one per user and settings folder (tests with their own
// XDG_CONFIG_HOME get their own), so the editor finds the OBC Control that shares
// its database settings.
QString instanceName();
// One JSON line ("\n" terminated).
QByteArray encodeOpen(const OpenRequest &r);
// {"cmd": …} of a line; false when it is not one of ours.
bool decodeLine(const QByteArray &line, QJsonObject *msg);
OpenRequest requestFrom(const QJsonObject &msg);
// The obc-control arguments that open `r`: --open-db, --db-host, --db-port, --db-name, --db-user.
QStringList commandLine(const OpenRequest &r);
// obc-control: $OBC_CONTROL, next to this program (the macOS bundles side by side), PATH.
QString findProgram();

// Sends `line` to the running OBC Control; `done(true, reply)` when one answered
// within `timeoutMs`, `done(false, {})` when none runs (or it did not answer).
void send(const QByteArray &line, QObject *ctx, std::function<void(bool, QJsonObject)> done, int timeoutMs = 3000);

// OBC Control's side: listens on instanceName(); "open" → openRequested (answered
// {"ok": true} at once), "state" → stateProvider() (tests, scripts).
class InstanceServer : public QObject
{
    Q_OBJECT
public:
    explicit InstanceServer(QObject *parent = nullptr);
    ~InstanceServer() override;
    // False when another live instance holds the name (a stale socket is replaced).
    bool listen(QString *error = nullptr);
    void close();
    bool isListening() const;
    std::function<QJsonObject()> stateProvider;

signals:
    void openRequested(const obc::controlhandoff::OpenRequest &request);

private:
    void accept();
    QLocalServer *m_server = nullptr;
};

// The editor's side: the question, the project's path in the database, the handoff
// or the start of obc-control. Tests replace the question, the start and the warning.
class Opener : public QObject
{
    Q_OBJECT
public:
    enum class Result { Declined, HandedOver, Launched, NotFound, Failed };
    Opener(gh::AssetServerClient *client, QWidget *parentWidget);

    // "Open “<name>” in OBC Control?" — Yes: hand over / start; No: nothing.
    void open(const DraggedAsset &asset);

    std::function<bool(const QString &question)> confirm;
    std::function<bool(const QString &program, const QStringList &args)> starter;
    std::function<void(const QString &text)> warn;
    QString program; // empty = findProgram()

signals:
    void statusMessage(const QString &text, int timeoutMs);
    void finished(obc::controlhandoff::Opener::Result result, const QString &detail);

private:
    void resolvePath(const DraggedAsset &asset, std::function<void(const QString &path, const QString &error)> done);
    void dispatch(const OpenRequest &r, const QString &name);
    void showWarning(const QString &text);

    QPointer<gh::AssetServerClient> m_client;
    QPointer<QWidget> m_parent;
};

} // namespace obc::controlhandoff
