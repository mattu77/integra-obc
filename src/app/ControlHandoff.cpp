#include "ControlHandoff.h"

#include "assets/AssetItemsModel.h"
#include "platform/XdgDirs.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace obc::controlhandoff {

namespace {
constexpr int kProtocolVersion = 1;
constexpr qint64 kMaxLine = 64 * 1024;

QString joinPath(const QString &folder, const QString &name)
{
    if (folder.isEmpty() || folder == QLatin1String("/"))
        return u'/' + name;
    return folder.endsWith(u'/') ? folder + name : folder + u'/' + name;
}

void allowForeground()
{
#ifdef Q_OS_WIN
    // The running OBC Control may bring its window to the front (Windows refuses a
    // background process otherwise).
    AllowSetForegroundWindow(ASFW_ANY);
#endif
}
} // namespace

bool isControlProject(int type)
{
    return isControlProjectType(type);
}

QString typeDisplayName()
{
    return QStringLiteral("OBC Control Project");
}

QString instanceName()
{
    // The settings file both programs share (Integra / OBC Editor) and the user.
    const QSettings s(platform::userSettingsFormat(), QSettings::UserScope, QStringLiteral("Integra"), QStringLiteral("OBC Editor"));
    QString user = qEnvironmentVariable("USER");
    if (user.isEmpty())
        user = qEnvironmentVariable("USERNAME");
    const QByteArray key = (user + u'\n' + s.fileName()).toUtf8();
    return QStringLiteral("obc-control-") + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16));
}

QByteArray encodeOpen(const OpenRequest &r)
{
    const QJsonObject o{{QStringLiteral("cmd"), QStringLiteral("open")},
                        {QStringLiteral("version"), kProtocolVersion},
                        {QStringLiteral("path"), r.path},
                        {QStringLiteral("host"), r.server.namingHost},
                        {QStringLiteral("port"), int(r.server.namingPort)},
                        {QStringLiteral("serverName"), r.server.serverName},
                        {QStringLiteral("user"), r.user}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

bool decodeLine(const QByteArray &line, QJsonObject *msg)
{
    QJsonParseError err;
    const QJsonDocument d = QJsonDocument::fromJson(line.trimmed(), &err);
    if (err.error != QJsonParseError::NoError || !d.isObject())
        return false;
    *msg = d.object();
    return msg->value(QStringLiteral("cmd")).isString();
}

OpenRequest requestFrom(const QJsonObject &msg)
{
    OpenRequest r;
    r.path = msg.value(QStringLiteral("path")).toString();
    if (const QString h = msg.value(QStringLiteral("host")).toString(); !h.isEmpty())
        r.server.namingHost = h;
    if (const int p = msg.value(QStringLiteral("port")).toInt(); p > 0 && p < 65536)
        r.server.namingPort = quint16(p);
    if (const QString n = msg.value(QStringLiteral("serverName")).toString(); !n.isEmpty())
        r.server.serverName = n;
    r.user = msg.value(QStringLiteral("user")).toString();
    return r;
}

QStringList commandLine(const OpenRequest &r)
{
    QStringList a{QStringLiteral("--open-db"), r.path,
                  QStringLiteral("--db-host"), r.server.namingHost,
                  QStringLiteral("--db-port"), QString::number(r.server.namingPort),
                  QStringLiteral("--db-name"), r.server.serverName};
    if (!r.user.isEmpty())
        a << QStringLiteral("--db-user") << r.user;
    return a;
}

QString findProgram()
{
    const QString env = qEnvironmentVariable("OBC_CONTROL");
    if (!env.isEmpty() && QFileInfo(env).isExecutable())
        return env;
    const QString dir = QCoreApplication::applicationDirPath();
    QStringList candidates;
#if defined(Q_OS_WIN)
    candidates << dir + QStringLiteral("/obc-control.exe");
#elif defined(Q_OS_MACOS)
    // OBC Editor.app/Contents/MacOS → the OBC Control.app beside it.
    candidates << dir + QStringLiteral("/../../../OBC Control.app/Contents/MacOS/obc-control")
               << dir + QStringLiteral("/../../../obc-control.app/Contents/MacOS/obc-control")
               << QStringLiteral("/Applications/OBC Control.app/Contents/MacOS/obc-control")
               << dir + QStringLiteral("/obc-control");
#else
    candidates << dir + QStringLiteral("/obc-control");
#endif
    for (const QString &c : std::as_const(candidates))
        if (QFileInfo(c).isExecutable())
            return QFileInfo(c).canonicalFilePath();
    return QStandardPaths::findExecutable(QStringLiteral("obc-control"));
}

void send(const QByteArray &line, QObject *ctx, std::function<void(bool, QJsonObject)> done, int timeoutMs)
{
    auto *sock = new QLocalSocket(ctx);
    auto *timer = new QTimer(sock);
    auto buffer = std::make_shared<QByteArray>();
    auto finished = std::make_shared<bool>(false);
    auto finish = [sock, done, finished](bool ok, const QJsonObject &reply) {
        if (*finished)
            return;
        *finished = true;
        sock->abort();
        sock->deleteLater();
        if (done)
            done(ok, reply);
    };
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, sock, [finish] { finish(false, {}); });
    QObject::connect(sock, &QLocalSocket::connected, sock, [sock, line] {
        allowForeground();
        sock->write(line);
    });
    // The answer is one line; it may come with the server's disconnect.
    auto take = [sock, buffer, finish, finished]() -> bool {
        if (*finished)
            return true;
        if (sock->isOpen())
            buffer->append(sock->readAll());
        const qsizetype nl = buffer->indexOf('\n');
        if (nl < 0) {
            if (buffer->size() > kMaxLine)
                finish(false, {});
            return false;
        }
        const QJsonDocument d = QJsonDocument::fromJson(buffer->left(nl));
        finish(d.isObject(), d.object());
        return true;
    };
    QObject::connect(sock, &QLocalSocket::readyRead, sock, [take] { take(); });
    QObject::connect(sock, &QLocalSocket::errorOccurred, sock, [take, finish](QLocalSocket::LocalSocketError) {
        if (!take())
            finish(false, {});
    });
    timer->start(timeoutMs);
    sock->connectToServer(instanceName());
}

// --- OBC Control's side ------------------------------------------------------------------------

InstanceServer::InstanceServer(QObject *parent)
    : QObject(parent)
{
}

InstanceServer::~InstanceServer() = default;

bool InstanceServer::listen(QString *error)
{
    if (m_server && m_server->isListening())
        return true;
    const QString name = instanceName();
    if (!m_server) {
        m_server = new QLocalServer(this);
        m_server->setSocketOptions(QLocalServer::UserAccessOption);
        connect(m_server, &QLocalServer::newConnection, this, &InstanceServer::accept);
    }
    {
        // Another OBC Control answering keeps the name (listening with an access option
        // would silently replace its socket); a stale socket is removed.
        QLocalSocket probe;
        probe.connectToServer(name);
        if (probe.waitForConnected(300)) {
            probe.abort();
            if (error)
                *error = QStringLiteral("another OBC Control is running");
            return false;
        }
    }
    if (m_server->listen(name))
        return true;
    if (m_server->serverError() == QAbstractSocket::AddressInUseError) {
        QLocalServer::removeServer(name);
        if (m_server->listen(name))
            return true;
    }
    if (error)
        *error = m_server->errorString();
    return false;
}

void InstanceServer::close()
{
    if (m_server)
        m_server->close();
}

bool InstanceServer::isListening() const
{
    return m_server && m_server->isListening();
}

void InstanceServer::accept()
{
    while (QLocalSocket *s = m_server->nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        QTimer::singleShot(10000, s, [s] { s->abort(); }); // a client that never says anything
        connect(s, &QLocalSocket::readyRead, this, [this, s, buffer] {
            buffer->append(s->readAll());
            const qsizetype nl = buffer->indexOf('\n');
            if (nl < 0) {
                if (buffer->size() > kMaxLine)
                    s->abort();
                return;
            }
            QJsonObject msg;
            QJsonObject reply{{QStringLiteral("ok"), false}};
            const bool valid = decodeLine(buffer->left(nl), &msg);
            buffer->clear();
            const QString cmd = msg.value(QStringLiteral("cmd")).toString();
            bool open = false;
            if (!valid) {
                reply.insert(QStringLiteral("error"), QStringLiteral("not a request"));
            } else if (cmd == QLatin1String("open")) {
                open = !msg.value(QStringLiteral("path")).toString().isEmpty();
                reply.insert(QStringLiteral("ok"), open);
                if (!open)
                    reply.insert(QStringLiteral("error"), QStringLiteral("no path"));
            } else if (cmd == QLatin1String("state")) {
                reply = stateProvider ? stateProvider() : QJsonObject{};
                reply.insert(QStringLiteral("ok"), true);
            } else {
                reply.insert(QStringLiteral("error"), QStringLiteral("unknown command"));
            }
            s->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
            s->flush();
            s->disconnectFromServer();
            if (open) {
                const OpenRequest r = requestFrom(msg);
                QTimer::singleShot(0, this, [this, r] { emit openRequested(r); });
            }
        });
    }
}

// --- the editor's side -------------------------------------------------------------------------

Opener::Opener(gh::AssetServerClient *client, QWidget *parentWidget)
    : QObject(parentWidget)
    , m_client(client)
    , m_parent(parentWidget)
{
}

void Opener::open(const DraggedAsset &asset)
{
    const QString question = tr("Open “%1” in OBC Control?").arg(asset.name);
    const bool yes = confirm ? confirm(question)
                             : QMessageBox::question(m_parent, typeDisplayName(), question, QMessageBox::Yes | QMessageBox::No,
                                                     QMessageBox::Yes)
                                   == QMessageBox::Yes;
    if (!yes) {
        emit finished(Result::Declined, {});
        return;
    }
    const QString name = asset.name;
    resolvePath(asset, [this, name](const QString &path, const QString &error) {
        if (path.isEmpty()) {
            showWarning(tr("Where “%1” is in the database could not be found: %2").arg(name, error));
            emit finished(Result::Failed, error);
            return;
        }
        OpenRequest r;
        r.path = path;
        r.server = m_client->config();
        r.user = m_client->userName();
        dispatch(r, name);
    });
}

void Opener::resolvePath(const DraggedAsset &asset, std::function<void(const QString &, const QString &)> done)
{
    if (!m_client || !m_client->isLoggedIn()) {
        QTimer::singleShot(0, this, [done] { done({}, tr("not logged in to the database")); });
        return;
    }
    const QString name = asset.name;
    auto fromFolder = [this, name, done](const gh::GhUuid &folder) {
        m_client->pathName(folder, this, [name, done](const gh::GhError &e, const QString &path) {
            if (e || path.isEmpty())
                done({}, e ? e.message() : tr("the folder has no path"));
            else
                done(joinPath(path, name), {});
        });
    };
    if (!asset.folder.isNull()) {
        fromFolder(asset.folder);
        return;
    }
    // A search result: the file's first folder.
    m_client->fileLinks(asset.id, this, [fromFolder, done](const gh::GhError &e, const gh::GhFileLinks &links) {
        if (e || links.folders.isEmpty()) {
            done({}, e ? e.message() : tr("the file is in no folder"));
            return;
        }
        fromFolder(links.folders.first().folder);
    });
}

void Opener::dispatch(const OpenRequest &r, const QString &name)
{
    QPointer<Opener> self(this);
    send(encodeOpen(r), this, [self, r, name](bool answered, const QJsonObject &reply) {
        if (!self)
            return;
        if (answered && reply.value(QStringLiteral("ok")).toBool()) {
            emit self->statusMessage(tr("“%1” handed to OBC Control.").arg(name), 5000);
            emit self->finished(Result::HandedOver, r.path);
            return;
        }
        const QString exe = self->program.isEmpty() ? findProgram() : self->program;
        if (exe.isEmpty()) {
            self->showWarning(tr("OBC Control was not found. Install OBC Control next to OBC Editor (or in PATH), "
                                 "or name its program in the OBC_CONTROL environment variable."));
            emit self->finished(Result::NotFound, {});
            return;
        }
        const QStringList args = commandLine(r);
        const bool started = self->starter ? self->starter(exe, args) : QProcess::startDetached(exe, args);
        if (!started) {
            self->showWarning(tr("OBC Control (%1) could not be started.").arg(exe));
            emit self->finished(Result::Failed, exe);
            return;
        }
        emit self->statusMessage(tr("Starting OBC Control with “%1”…").arg(name), 5000);
        emit self->finished(Result::Launched, exe);
    });
}

void Opener::showWarning(const QString &text)
{
    if (warn) {
        warn(text);
        return;
    }
    QMessageBox::warning(m_parent, typeDisplayName(), text);
}

} // namespace obc::controlhandoff
