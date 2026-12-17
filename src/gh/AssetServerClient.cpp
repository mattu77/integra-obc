#include "AssetServerClient.h"

#include <utility>

#include "GhAsync.h"
#include "GhOperations.h"
#include "GiopConnection.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

namespace obc::gh {

namespace {

const QByteArray kNameServiceKey = QByteArrayLiteral("NameService");
const QString kNamingContextRepo = QStringLiteral("IDL:omg.org/CosNaming/NamingContext:1.0");
const QString kReceiverRepo = QStringLiteral("IDL:Receiver:1.0");
constexpr int kMaxThumbsInFlight = 6;
constexpr qint32 kSearchMask = 0x04011676; // §6.5, sent unchanged

using async::guard;

} // namespace

AssetServerClient::AssetServerClient(QObject *parent)
    : QObject(parent)
{
    m_module = qEnvironmentVariable("OBC_GH_MODULE", QStringLiteral("obc_editor"));
    bool ok = false;
    const uint flags = qEnvironmentVariable("OBC_GH_CLIENT_FLAGS").toUInt(&ok, 0);
    if (ok)
        m_clientFlags = flags;
    m_thumbCache.setMaxCost(48 * 1024 * 1024);
    qRegisterMetaType<GhUuid>();
    qRegisterMetaType<GhError>();
}

AssetServerClient::~AssetServerClient()
{
    // Connections are children; make sure no callback runs into a half-destroyed object.
    if (m_db)
        m_db->disconnect(this);
    if (m_naming)
        m_naming->disconnect(this);
}

QString AssetServerClient::userNick(int id) const
{
    if (id == 0)
        return {};
    const auto it = m_nickCache.constFind(id);
    if (it != m_nickCache.cend())
        return *it;
    for (const GhUser &u : m_users)
        if (u.id == id)
            return u.nickName;
    return QStringLiteral("#%1").arg(id);
}

quint16 AssetServerClient::receiverPort() const
{
    return m_listener ? m_listener->serverPort() : 0;
}

void AssetServerClient::setState(State s)
{
    if (m_state == s)
        return;
    m_state = s;
    emit stateChanged(s);
}

bool AssetServerClient::isValidName(const QString &name, QString *why)
{
    static const QRegularExpression bad(QStringLiteral("[\\s*{}\\[\\]%\"/\\\\<>|?:#$]"));
    if (name.trimmed().isEmpty()) {
        if (why)
            *why = tr("The name is empty.");
        return false;
    }
    if (bad.match(name).hasMatch()) {
        if (why)
            *why = tr("Spaces and the characters * { } [ ] %% \" / \\ < > | ? : # $ are not allowed.");
        return false;
    }
    // Names are opaque bytes on the hub; OBC writes UTF-8 (W§10).
    if (hubBytes(name).size() > kMaxNameBytes) {
        if (why)
            *why = tr("The name is longer than %1 bytes.").arg(kMaxNameBytes);
        return false;
    }
    return true;
}

// --- low level --------------------------------------------------------------

QVariantList AssetServerClient::decodeReply(const GiopMessage &m, const char *sig, GhError *err, bool rawStrings)
{
    *err = {};
    CdrReader r = m.body();
    switch (m.replyStatus) {
    case NoException: {
        bool ok = false;
        QVariantList v = decodeValues(r, sig, &ok, rawStrings);
        if (!ok)
            *err = GhError::protocol(QStringLiteral("malformed reply to %1").arg(m.operation));
        return v;
    }
    case UserException: {
        err->kind = GhError::UserException;
        err->repoId = r.readString();
        if (err->repoId.startsWith(QLatin1String("IDL:VizDb/")) && r.remaining() >= 12) {
            err->exceptionId = r.readI16();
            err->classId = r.readI16();
            err->functionId = r.readI16();
            err->errorCode = r.readI16();
            err->reason = r.readString();
            if (!r.ok())
                err->reason.clear();
        }
        return {};
    }
    case SystemException:
        err->kind = GhError::SystemException;
        err->repoId = r.readString();
        err->minor = r.readU32();
        err->completed = r.readU32();
        err->reason = err->repoId;
        return {};
    case LocationForward:
    case LocationForwardPerm: {
        // Not expected on the VizDb object; the naming code handles it itself.
        *err = GhError::protocol(QStringLiteral("unexpected LOCATION_FORWARD"));
        return {};
    }
    default:
        *err = GhError::protocol(QStringLiteral("reply status %1").arg(m.replyStatus));
        return {};
    }
}

void AssetServerClient::callOn(GiopConnection *conn, const QByteArray &key, const QString &op,
                               const QVariantList &args, RawCallback cb, int timeoutMs, bool rawStrings)
{
    const OpSignature *sig = findOperation(op);
    if (!sig) {
        QTimer::singleShot(0, this, [cb, op] { cb(GhError::protocol(QStringLiteral("unknown operation %1").arg(op)), {}); });
        return;
    }
    if (!conn || !conn->isConnected()) {
        QTimer::singleShot(0, this, [cb] { cb(GhError::notConnected(), {}); });
        return;
    }
    // Never put a malformed body on the wire (the hub answers MARSHAL).
    if (qstrlen(sig->request) != size_t(args.size())) {
        qCWarning(lcGh) << "not sending" << op << ": expected" << qstrlen(sig->request) << "values, got" << args.size();
        QTimer::singleShot(0, this, [cb, op] { cb(GhError::protocol(QStringLiteral("bad arguments for %1").arg(op)), {}); });
        return;
    }
    const QVariantList a = args;
    conn->sendRequest(
        key, op,
        [sig, a, op](CdrWriter &w) {
            QString e;
            if (!encodeValues(w, sig->request, a, &e))
                qCWarning(lcGh) << "cannot encode" << op << e;
        },
        [cb, sig, op, rawStrings](const GiopMessage &m, const GhError &te) {
            if (te) {
                cb(te, {});
                return;
            }
            GhError e;
            GiopMessage mm = m;
            mm.operation = op;
            const QVariantList out = decodeReply(mm, sig->reply, &e, rawStrings);
            cb(e, out);
        },
        timeoutMs);
}

void AssetServerClient::invoke(const QString &operation, const QVariantList &args, QObject *context, RawCallback cb)
{
    callOn(m_db, m_dbKey, operation, args, guard<const GhError &, const QVariantList &>(context, std::move(cb)));
}

void AssetServerClient::invokeRaw(const QString &operation, const QVariantList &args, QObject *context, RawCallback cb)
{
    callOn(m_db, m_dbKey, operation, args, guard<const GhError &, const QVariantList &>(context, std::move(cb)), 30000, true);
}

GiopConnection *AssetServerClient::newConnection()
{
    auto *c = new GiopConnection(this);
    if (m_guard || m_trace)
        c->setRequestFilter([this](const QString &op) {
            if (m_guard && !m_guard(op))
                return false;
            if (m_trace)
                m_trace(op);
            return true;
        });
    connect(c, &GiopConnection::requestReceived, this, [this, c](const GiopMessage &m) { serveRequest(c, m); });
    connect(c, &GiopConnection::protocolError, this,
            [](const QString &e) { qCWarning(lcGh) << "protocol error:" << e; });
    return c;
}

QList<AssetServerClient::Endpoint> AssetServerClient::endpointsFor(const Ior &ior, const QString &preferredHost) const
{
    QList<Endpoint> first, rest;
    for (const IiopProfile &p : ior.iiopProfiles()) {
        Endpoint e{p.host, p.port, p.objectKey};
        if (p.host == preferredHost)
            first.append(e);
        else
            rest.append(e);
    }
    QList<Endpoint> all = first + rest;
    // Last resort: the host the user configured, with the profile's port.
    if (first.isEmpty() && !all.isEmpty())
        all.append(Endpoint{preferredHost, all.first().port, all.first().key});
    return all;
}

void AssetServerClient::connectFirst(QList<Endpoint> endpoints,
                                     std::function<void(GiopConnection *, const Endpoint &)> ok,
                                     std::function<void(const QString &)> failed, QString lastError)
{
    if (endpoints.isEmpty()) {
        failed(lastError.isEmpty() ? QStringLiteral("no usable address in the object reference") : lastError);
        return;
    }
    const Endpoint ep = endpoints.takeFirst();
    GiopConnection *c = newConnection();
    const int gen = m_bootstrapGeneration;
    connect(c, &GiopConnection::connected, this, [this, c, ep, ok, gen] {
        if (gen != m_bootstrapGeneration) {
            c->deleteLater();
            return;
        }
        ok(c, ep);
    });
    connect(c, &GiopConnection::connectFailed, this, [this, c, endpoints, ok, failed, gen](const QString &why) {
        c->deleteLater();
        if (gen != m_bootstrapGeneration)
            return;
        qCInfo(lcGh) << "connect failed:" << why;
        connectFirst(endpoints, ok, failed, why);
    });
    c->connectToHost(ep.host, ep.port, 4000);
}

QList<ListenPoint> AssetServerClient::listenPoints(const QHostAddress &local) const
{
    // Our own address on this connection first, then every other IPv4
    // interface (the original lists all interfaces, §3.3).
    QStringList hosts;
    if (local.protocol() == QAbstractSocket::IPv4Protocol)
        hosts << local.toString();
    else {
        bool ok = false;
        const quint32 v4 = local.toIPv4Address(&ok);
        if (ok)
            hosts << QHostAddress(v4).toString();
    }
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) || !(iface.flags() & QNetworkInterface::IsRunning)
            || (iface.flags() & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &e : iface.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !hosts.contains(e.ip().toString()))
                hosts << e.ip().toString();
    }
    if (hosts.isEmpty())
        hosts << QStringLiteral("127.0.0.1");
    QList<ListenPoint> lps;
    for (const QString &h : hosts)
        lps.append({h, receiverPort()});
    return lps;
}

void AssetServerClient::startListener()
{
    // The port advertised in our Receiver IOR stays open for the whole session
    // (spec §4: the hub may try to reach a Receiver directly after a reconnect).
    if (m_listener && m_listener->isListening())
        return;
    if (!m_listener) {
        m_listener = new QTcpServer(this);
        connect(m_listener, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_listener->nextPendingConnection()) {
                qCInfo(lcGh) << "Receiver: incoming connection from" << s->peerAddress().toString();
                auto *c = new GiopConnection(s, this);
                m_accepted.append(c);
                connect(c, &GiopConnection::requestReceived, this, [this, c](const GiopMessage &m) { serveRequest(c, m); });
                connect(c, &GiopConnection::disconnected, this, [this, c] {
                    m_accepted.removeAll(c);
                    c->deleteLater();
                });
            }
        });
    }
    const quint16 wanted = quint16(qEnvironmentVariableIntValue("OBC_GH_RECEIVER_PORT"));
    if (!m_listener->listen(QHostAddress::AnyIPv4, wanted))
        qCWarning(lcGh) << "cannot listen for Receiver callbacks:" << m_listener->errorString();
}

// --- bootstrap -------------------------------------------------------------------

void AssetServerClient::fail(const QString &reason)
{
    qCWarning(lcGh) << "asset server:" << reason;
    if (m_state == State::LoggingIn) {
        // The connection stays usable for another attempt.
        setState(State::Connected);
        emit loginFailed(reason);
        if (m_reconnecting)
            scheduleReconnect();
        return;
    }
    ++m_bootstrapGeneration;
    // The members are cleared before close(): closing fails the pending requests,
    // whose callbacks may call back into this function (fail()), which must then
    // find nothing left to close.
    if (GiopConnection *naming = std::exchange(m_naming, nullptr)) {
        naming->disconnect(this);
        naming->close();
        naming->deleteLater();
    }
    if (GiopConnection *db = std::exchange(m_db, nullptr)) {
        db->disconnect(this);
        db->close();
        db->deleteLater();
    }
    setState(State::Disconnected);
    if (m_loginQueued) {
        m_loginQueued = false;
        m_pendingPassword.clear();
        emit loginFailed(reason);
    }
    emit connectionFailed(reason);
    if (m_reconnecting)
        scheduleReconnect();
}

void AssetServerClient::connectToServer(const GhServerConfig &config)
{
    disconnectFromServer();
    m_config = config;
    ++m_bootstrapGeneration;
    setState(State::Connecting);
    startListener();
    qCInfo(lcGh) << "resolving" << config.serverName << "via naming service" << config.namingHost << config.namingPort;
    connectFirst({Endpoint{config.namingHost, config.namingPort, kNameServiceKey}},
                 [this](GiopConnection *c, const Endpoint &ep) {
                     m_naming = c;
                     c->setInitialContexts({makeBiDirContext(listenPoints(c->localAddress())), makeCodeSetsContext()});
                     namingIsA(c, ep.key, true);
                 },
                 [this](const QString &why) { fail(tr("Naming service unreachable: %1").arg(why)); });
}

void AssetServerClient::namingIsA(GiopConnection *conn, const QByteArray &key, bool allowForward)
{
    conn->sendRequest(
        key, QStringLiteral("_is_a"), [](CdrWriter &w) { w.writeString(kNamingContextRepo); },
        [this, conn, key, allowForward](const GiopMessage &m, const GhError &te) {
            if (te) {
                fail(tr("Naming service: %1").arg(te.message()));
                return;
            }
            if ((m.replyStatus == LocationForward || m.replyStatus == LocationForwardPerm) && allowForward) {
                CdrReader r = m.body();
                const Ior fwd = Ior::decode(r);
                QList<Endpoint> eps = endpointsFor(fwd, m_config.namingHost);
                // Reuse the current connection when the forward points to it.
                for (const Endpoint &e : eps) {
                    if (e.host == conn->host() && e.port == conn->port()) {
                        namingIsA(conn, e.key, false);
                        return;
                    }
                }
                connectFirst(eps,
                             [this, conn](GiopConnection *c, const Endpoint &ep) {
                                 if (m_naming == conn) {
                                     conn->close();
                                     conn->deleteLater();
                                 }
                                 m_naming = c;
                                 c->setInitialContexts(
                                     {makeBiDirContext(listenPoints(c->localAddress())), makeCodeSetsContext()});
                                 namingIsA(c, ep.key, false);
                             },
                             [this](const QString &why) { fail(tr("Naming service (forwarded): %1").arg(why)); });
                return;
            }
            GhError e;
            const QVariantList v = decodeReply(m, "b", &e);
            if (e) {
                fail(tr("Naming service: %1").arg(e.message()));
                return;
            }
            Q_UNUSED(v);
            namingResolve(conn, key);
        });
}

void AssetServerClient::namingResolve(GiopConnection *conn, const QByteArray &key)
{
    const QString name = m_config.serverName;
    // CosNaming::Name with one component {id, kind ""}. (Built explicitly: a
    // nested braced QVariantList would collapse into the outer list.)
    QVariantList components;
    components.append(QVariant(QStringList{name, QString()}));
    QVariantList args;
    args.append(QVariant(components));
    callOn(conn, key, QStringLiteral("resolve"), args,
           [this, name](const GhError &e, const QVariantList &v) {
               if (e) {
                   qCInfo(lcGh) << "resolve failed:" << e.repoId << e.reason;
                   fail(e.is("NotFound") ? tr("Server \"%1\" is not registered in the naming service").arg(name)
                                         : tr("Cannot resolve \"%1\": %2").arg(name, e.message()));
                   return;
               }
               const Ior ior = v.value(0).value<Ior>();
               if (m_naming) {
                   m_naming->close();
                   m_naming->deleteLater();
                   m_naming = nullptr;
               }
               if (ior.typeId != QLatin1String("IDL:VizDb:1.0"))
                   qCWarning(lcGh) << "resolved object has type" << ior.typeId;
               connectFirst(endpointsFor(ior, m_config.namingHost),
                            [this](GiopConnection *c, const Endpoint &ep) { onHubConnected(c, ep); },
                            [this](const QString &why) { fail(tr("Asset server unreachable: %1").arg(why)); });
           });
}

void AssetServerClient::onHubConnected(GiopConnection *conn, const Endpoint &ep)
{
    m_db = conn;
    m_dbKey = ep.key;
    m_listenPoints = listenPoints(conn->localAddress());
    m_clientHost = m_listenPoints.value(0).host;
    conn->setInitialContexts({makeBiDirContext(m_listenPoints), makeCodeSetsContext()});
    connect(conn, &GiopConnection::disconnected, this, &AssetServerClient::onHubDisconnected);
    qCInfo(lcGh) << "connected to asset server at" << ep.host << ep.port;
    preLogin();
}

void AssetServerClient::preLogin()
{
    // §5.1: GetServerName (first request carries the contexts), version, users.
    invoke(QStringLiteral("GetServerName"), {-2}, this, [this](const GhError &e, const QVariantList &) {
        if (e && e.kind != GhError::UserException) {
            fail(tr("Asset server: %1").arg(e.message()));
            return;
        }
        // W§1: five longs and an empty string (wire-identical to G§6's 0,0,0,0,0,1,false).
        invoke(QStringLiteral("GetServerVersion_v2"), {0, 0, 0, 0, 0, QString()}, this,
               [this](const GhError &e2, const QVariantList &v) {
                   if (!e2)
                       m_version = QStringLiteral("%1.%2.%3.%4")
                                       .arg(v.value(1).toInt())
                                       .arg(v.value(2).toInt())
                                       .arg(v.value(3).toInt())
                                       .arg(v.value(4).toInt());
                   m_users.clear();
                   fetchUsers(0);
               });
    });
}

void AssetServerClient::fetchUsers(qint16 prev)
{
    invoke(QStringLiteral("GetNextUserID"), {0, int(prev)}, this, [this, prev](const GhError &e, const QVariantList &v) {
        const int id = e ? 0 : v.value(0).toInt();
        if (id == 0 || id == prev || m_users.size() > 1000) {
            setState(State::Connected);
            emit connected();
            if (m_loginQueued) {
                m_loginQueued = false;
                doLogin(m_pendingUser, m_pendingPassword);
            }
            return;
        }
        GhUser u;
        u.id = id;
        m_users.append(u);
        const int idx = int(m_users.size()) - 1;
        invoke(QStringLiteral("GetNickName"), {0, id}, this, [this, idx, id](const GhError &e2, const QVariantList &n) {
            if (!e2 && idx < m_users.size()) {
                m_users[idx].nickName = n.value(0).toString();
                m_nickCache.insert(id, m_users[idx].nickName);
            }
        });
        invoke(QStringLiteral("GetUserFullName"), {0, id}, this, [this, idx](const GhError &e2, const QVariantList &n) {
            if (!e2 && idx < m_users.size())
                m_users[idx].fullName = n.value(0).toString();
        });
        fetchUsers(qint16(id));
    });
}

void AssetServerClient::login(const QString &user, const QString &password)
{
    if (m_state == State::LoggedIn) {
        emit loggedIn();
        return;
    }
    if (m_state == State::Connected) {
        doLogin(user, password);
        return;
    }
    m_pendingUser = user;
    m_pendingPassword = password;
    m_loginQueued = true;
    if (m_state == State::Disconnected)
        connectToServer(m_config);
}

void AssetServerClient::doLogin(const QString &userIn, const QString &passwordIn)
{
    // Copies: the arguments may refer to m_pendingUser/m_pendingPassword.
    const QString user = userIn;
    const QString password = passwordIn;
    setState(State::LoggingIn);
    m_pendingPassword.clear();
    invoke(QStringLiteral("GetUserID"), {0, user}, this, [this, user, password](const GhError &e, const QVariantList &v) {
        if (e) {
            fail(e.kind == GhError::UserException ? tr("Unknown user \"%1\"").arg(user)
                                                   : tr("Login failed: %1").arg(e.message()));
            return;
        }
        const int uid = v.value(0).toInt();
        const Ior receiver = Ior::make(kReceiverRepo, [&] {
            QStringList h;
            for (const ListenPoint &lp : m_listenPoints)
                h << lp.host;
            return h;
        }(), receiverPort(), m_receiverKey);
        qCInfo(lcGh) << "login" << user << "(id" << uid << ") module" << m_module << "receiver port" << receiverPort();
        invoke(QStringLiteral("Login"),
               {uid, password, QVariant::fromValue(receiver), m_module, m_clientHost, 2, 1, qint32(m_clientFlags), 0},
               this, [this, uid, user, password](const GhError &e2, const QVariantList &r) {
                   if (e2) {
                       fail(e2.kind == GhError::UserException ? tr("Login refused: %1").arg(e2.message())
                                                               : tr("Login failed: %1").arg(e2.message()));
                       return;
                   }
                   m_session = r.value(0).toInt();
                   m_userId = uid;
                   m_userName = user;
                   m_sessionUser = user;
                   if (m_autoReconnect)
                       m_sessionPassword = password;
                   postLogin();
               });
    });
}

void AssetServerClient::postLogin()
{
    // §5.3, in the original order.
    const qint32 s = m_session;
    const int uid = m_userId;
    invoke(QStringLiteral("GetUserFullName"), {s, uid}, this, [this](const GhError &e, const QVariantList &v) {
        if (!e)
            m_userFullName = v.value(0).toString();
    });
    invoke(QStringLiteral("GetUserGroupID"), {s, uid}, this, [this, s](const GhError &e, const QVariantList &v) {
        if (e)
            return;
        invoke(QStringLiteral("GetGroupName"), {s, v.value(0).toInt()}, this, [this](const GhError &e2, const QVariantList &g) {
            if (!e2)
                m_groupName = g.value(0).toString();
        });
    });
    if (!m_guard) { // read-only clients announce nothing and change no session setting
        invoke(QStringLiteral("SendUpdateInUserCollection"), {s, uid, 0, true}, this, [](const GhError &, const QVariantList &) {});
        invoke(QStringLiteral("SetSessionCheckFrequency"), {s, 51200}, this, [](const GhError &, const QVariantList &) {});
    }
    invoke(QStringLiteral("GetRootFolderID"), {s, QStringLiteral("data")}, this, [this](const GhError &e, const QVariantList &v) {
        if (e) {
            fail(tr("Cannot read the root folder: %1").arg(e.message()));
            return;
        }
        m_root = v.value(0).value<GhUuid>();
        setState(State::LoggedIn);
        qCInfo(lcGh) << "logged in, session" << Qt::hex << m_session << "root" << m_root.toEngineString();
        m_lastPing = QDateTime::currentMSecsSinceEpoch();
        if (!m_liveTimer) {
            m_liveTimer = new QTimer(this);
            m_liveTimer->setInterval(30000);
            connect(m_liveTimer, &QTimer::timeout, this, &AssetServerClient::checkAlive);
        }
        m_liveTimer->start();
        emit loggedIn();
        if (m_reconnecting) {
            // W§9: the old session's locks are gone with it; take them again.
            m_reconnecting = false;
            m_reconnectAttempt = 0;
            const QList<GhUuid> locks = std::exchange(m_locksToRetake, {});
            qCInfo(lcGh) << "reconnected; re-taking" << locks.size() << "locks";
            retakeLocks(locks, 0);
            emit reconnected();
        }
    });
}

void AssetServerClient::logoff(Done done)
{
    if (m_state != State::LoggedIn) {
        if (done)
            done({});
        return;
    }
    invoke(QStringLiteral("Logoff"), {m_session}, this, [this, done](const GhError &e, const QVariantList &v) {
        if (e)
            qCInfo(lcGh) << "Logoff:" << e.message() << "(tolerated)";
        else
            qCDebug(lcGh) << "Logoff returned" << v.value(0).toInt();
        // Logoff releases every lock of the session (W§9).
        m_ownLocks.clear();
        m_sessionPassword.clear();
        if (m_liveTimer)
            m_liveTimer->stop();
        m_session = 0;
        setState(State::Connected);
        if (done)
            done({});
    });
}

void AssetServerClient::logoffAndWait(int msecs)
{
    if (m_state != State::LoggedIn || !m_db) {
        disconnectFromServer();
        return;
    }
    QEventLoop loop;
    bool finished = false;
    logoff([&](const GhError &) {
        finished = true;
        loop.quit();
    });
    QTimer::singleShot(msecs, &loop, &QEventLoop::quit);
    if (!finished)
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    disconnectFromServer();
}

void AssetServerClient::disconnectFromServer()
{
    ++m_bootstrapGeneration;
    // As in fail(): cleared before close(), whose failed-request callbacks re-enter.
    if (GiopConnection *naming = std::exchange(m_naming, nullptr)) {
        naming->disconnect(this);
        naming->close();
        naming->deleteLater();
    }
    if (GiopConnection *db = std::exchange(m_db, nullptr)) {
        db->disconnect(this);
        db->close();
        db->deleteLater();
    }
    m_session = 0;
    m_root = {};
    m_thumbQueue.clear();
    m_thumbWaiters.clear();
    m_thumbInFlight = 0;
    m_hqlQueue.clear();
    m_hqlBusy = false;
    // A deliberate disconnect cancels a pending reconnect.
    m_reconnecting = false;
    m_reconnectAttempt = 0;
    m_locksToRetake.clear();
    m_ownLocks.clear();
    if (m_liveTimer)
        m_liveTimer->stop();
    ++m_fileJobGeneration;
    m_fileJobBusy = false;
    if (!m_fileJobs.empty())
        QTimer::singleShot(0, this, &AssetServerClient::runNextFileJob);
    setState(State::Disconnected);
}

void AssetServerClient::onHubDisconnected()
{
    const bool was = m_state == State::LoggedIn;
    if (m_db) {
        m_db->deleteLater();
        m_db = nullptr;
    }
    m_session = 0;
    m_thumbQueue.clear();
    m_thumbWaiters.clear();
    m_thumbInFlight = 0;
    m_hqlQueue.clear();
    m_hqlBusy = false;
    if (m_liveTimer)
        m_liveTimer->stop();
    // Running file sequences failed with the connection; queued ones fail fast.
    ++m_fileJobGeneration;
    m_fileJobBusy = false;
    if (!m_fileJobs.empty())
        QTimer::singleShot(0, this, &AssetServerClient::runNextFileJob);
    const bool retry = (was || m_reconnecting) && m_autoReconnect && !m_sessionUser.isEmpty();
    if (was) {
        m_locksToRetake = m_ownLocks.values();
        m_ownLocks.clear();
    }
    setState(State::Disconnected);
    emit disconnected(was ? tr("Connection to the asset server was lost") : tr("Disconnected"));
    if (retry)
        scheduleReconnect();
}

// --- Receiver servant (§4) -----------------------------------------------------

void AssetServerClient::serveRequest(GiopConnection *conn, const GiopMessage &m)
{
    const QString &op = m.operation;
    if (op == QLatin1String("_non_existent")) {
        conn->sendReply(m.requestId, NoException, [](CdrWriter &w) { w.writeBool(false); });
        return;
    }
    if (op == QLatin1String("_is_a")) {
        CdrReader r = m.body();
        const QString repo = r.readString();
        conn->sendReply(m.requestId, NoException,
                        [repo](CdrWriter &w) { w.writeBool(repo == kReceiverRepo || repo.isEmpty()); });
        return;
    }
    const OpSignature *sig = findOperation(op);
    QVariantList v;
    bool ok = false;
    if (sig) {
        CdrReader r = m.body();
        v = decodeValues(r, sig->request, &ok);
    }
    if (m.responseExpected()) // unknown two-way: empty reply (spec §4, "more safely")
        conn->sendReply(m.requestId, NoException, {});
    if (!sig || !ok) {
        qCDebug(lcGh) << "ignoring callback" << op;
        return;
    }
    auto id = [](const QVariant &x) {
        return GhUuid::parse(x.toString());
    };
    if (op == QLatin1String("Ping")) {
        m_lastPing = QDateTime::currentMSecsSinceEpoch();
        emit pinged();
    } else if (op == QLatin1String("UpdateInFolder")) {
        qCDebug(lcGh) << "UpdateInFolder" << v[0].toString() << v[1].toInt();
        emit folderChanged(id(v[0]), v[1].toInt());
    } else if (op == QLatin1String("UpdateInFile")) {
        qCDebug(lcGh) << "UpdateInFile" << v[0].toString() << v[1].toInt();
        emit fileChanged(id(v[0]), v[1].toInt());
    } else if (op == QLatin1String("UpdateInDBEngine")) {
        qCDebug(lcGh) << "UpdateInDBEngine" << v[0].toString() << v[1].toString() << v[2].toString() << v[3].toInt();
        emit dbEvent(id(v[0]), id(v[1]), id(v[2]), v[3].toInt());
    } else if (op == QLatin1String("UpdateInUserCollection")) {
        emit userCollectionChanged(v[0].toInt(), v[1].toInt());
    } else if (op == QLatin1String("UpdateInKeywordCollection")) {
        qCDebug(lcGh) << "UpdateInKeywordCollection" << v[0].toInt() << v[1].toInt() << "body" << m.body().remaining();
        emit keywordCollectionChanged(v[0].toInt(), v[1].toInt());
    }
}

// --- tree -----------------------------------------------------------------------

void AssetServerClient::iteratePool(const QString &op, const GhUuid &parent, const QVariantList &filter,
                                    std::function<GhUuid(const QByteArray &, int)> page,
                                    std::function<void(const GhError &)> done, GhUuid cursor, int guardCount)
{
    QVariantList args{m_session, uuidValue(parent), uuidValue(cursor)};
    args += filter;
    args.append(QByteArray());
    invoke(op, args, nullptr,
           [=, this](const GhError &e, const QVariantList &v) {
               if (e) {
                   done(e);
                   return;
               }
               const int count = v.value(0).toInt();
               if (count <= 0) {
                   done({});
                   return;
               }
               const GhUuid last = page(v.value(4).toByteArray(), count);
               if (last.isNull() || last == cursor || guardCount > 10000) {
                   done(last.isNull() ? GhError::protocol(QStringLiteral("cannot parse %1 records").arg(op)) : GhError{});
                   return;
               }
               iteratePool(op, parent, filter, page, done, last, guardCount + 1);
           });
}

void AssetServerClient::listChildren(const GhUuid &parent, QObject *ctx, Callback<QList<FolderRecord>> cbIn)
{
    auto cb = guard<const GhError &, QList<FolderRecord>>(ctx, std::move(cbIn));
    auto out = std::make_shared<QList<FolderRecord>>();
    auto parse = [out](const QByteArray &blob, int count) -> GhUuid {
        bool ok = false;
        const auto recs = parseFolderPool(blob, count, kFolderMaskFull, &ok);
        if (recs.isEmpty())
            return {};
        if (!ok)
            qCWarning(lcGh) << "folder pool parsed with leftovers";
        out->append(recs);
        return recs.last().id;
    };
    // W§1: folder and project pools take (mask, size = 0).
    const QVariantList filter{kFolderMaskFull, 0};
    iteratePool(QStringLiteral("GetNextProjectPool"), parent, filter, parse,
                [this, parent, filter, parse, out, cb](const GhError &e) {
                    if (e) {
                        cb(e, {});
                        return;
                    }
                    iteratePool(QStringLiteral("GetNextFolderPool"), parent, filter, parse,
                                [out, cb](const GhError &e2) { cb(e2, e2 ? QList<FolderRecord>{} : *out); });
                });
}

void AssetServerClient::listFiles(const GhUuid &folder, QObject *ctx, Callback<QList<FileRecord>> cbIn, int typeFilter)
{
    auto cb = guard<const GhError &, QList<FileRecord>>(ctx, std::move(cbIn));
    auto out = std::make_shared<QList<FileRecord>>();
    iteratePool(
        QStringLiteral("GetNextFilePool"), folder, {0, typeFilter, true},
        [out](const QByteArray &blob, int count) -> GhUuid {
            bool ok = false;
            const auto recs = parseFilePool(blob, count, &ok);
            if (recs.isEmpty())
                return {};
            if (!ok)
                qCWarning(lcGh) << "file pool parsed with leftovers";
            out->append(recs);
            return recs.last().id;
        },
        [out, cb](const GhError &e) { cb(e, e ? QList<FileRecord>{} : *out); });
}

void AssetServerClient::unitLists(const QList<GhUuid> &files, QObject *ctx, Callback<QList<UnitListRecord>> cbIn)
{
    auto cb = guard<const GhError &, QList<UnitListRecord>>(ctx, std::move(cbIn));
    QByteArray ids;
    for (const GhUuid &u : files)
        ids += u.wire();
    const int n = int(files.size());
    // W§1: mask, "", 4, "", -1: the GUI's values (vector 044); QUESTIONS.md G-I2.
    invoke(QStringLiteral("GetSelectedFilePool_v2"),
           {m_session, n, 16 * n, 0x04000000, QString(), 4, QString(), -1, ids}, nullptr,
           [cb](const GhError &e, const QVariantList &v) {
               if (e) {
                   cb(e, {});
                   return;
               }
               cb({}, parseUnitLists(v.value(2).toByteArray(), v.value(0).toInt()));
           });
}

QString AssetServerClient::diskCachePath(const QString &key) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/thumbnails");
    return dir + u'/' + key + QStringLiteral(".img");
}

void AssetServerClient::thumbnail(const GhUuid &file, quint32 modified, QObject *ctx, Callback<QByteArray> cb,
                                  const QString &unit)
{
    const QString key = QStringLiteral("%1-%2-%3").arg(file.toHex()).arg(modified).arg(unit);
    if (const QByteArray *hit = m_thumbCache.object(key)) {
        const QByteArray data = *hit;
        QPointer<QObject> p(ctx);
        const bool hasCtx = ctx;
        QTimer::singleShot(0, this, [p, hasCtx, cb, data] {
            if (!hasCtx || p)
                cb({}, data);
        });
        return;
    }
    ThumbWaiter w;
    w.ctx = ctx;
    w.hasCtx = ctx != nullptr;
    w.cb = std::move(cb);
    auto it = m_thumbWaiters.find(key);
    if (it != m_thumbWaiters.end()) {
        it->append(w);
        return;
    }
    m_thumbWaiters.insert(key, {w});
    if (m_diskCache && modified != 0) {
        QFile f(diskCachePath(key));
        // An empty file is a stale "no icon" from an older build: refetch.
        if (f.open(QIODevice::ReadOnly) && f.size() > 0) {
            const QByteArray data = f.readAll();
            QTimer::singleShot(0, this, [this, key, file, unit, modified, data] {
                finishThumbnail({key, file, unit, modified}, data);
            });
            return;
        }
    }
    m_thumbQueue.push_back({key, file, unit, modified});
    pumpThumbnails();
}

void AssetServerClient::pumpThumbnails()
{
    while (m_thumbInFlight < kMaxThumbsInFlight && !m_thumbQueue.empty()) {
        // Newest requests first: those are the tiles the user is looking at.
        const ThumbRequest req = m_thumbQueue.back();
        m_thumbQueue.pop_back();
        if (!m_thumbWaiters.contains(req.cacheKey))
            continue;
        ++m_thumbInFlight;
        invoke(QStringLiteral("GetSelectedFilePool"), {m_session, 1, 16, 0x2000, req.unit, 0, req.id.wire()}, nullptr,
               [this, req](const GhError &e, const QVariantList &v) {
                   --m_thumbInFlight;
                   QByteArray image;
                   if (!e) {
                       const auto recs = parseUnitContents(v.value(2).toByteArray(), v.value(0).toInt());
                       if (!recs.isEmpty())
                           image = decodeIconPayload(recs.first().payload).data;
                   } else {
                       qCDebug(lcGh) << "thumbnail" << req.id.toEngineString() << e.message();
                   }
                   // "No icon yet" is not cached: a new file's icons may be written
                   // after the file shows up in its folder (a snapshot, an import).
                   if (!e && !image.isEmpty() && m_diskCache && req.modified != 0) {
                       const QString path = diskCachePath(req.cacheKey);
                       QDir().mkpath(QFileInfo(path).absolutePath());
                       QFile f(path);
                       if (f.open(QIODevice::WriteOnly))
                           f.write(image);
                   }
                   finishThumbnail(req, e ? QByteArray() : image);
                   pumpThumbnails();
               });
    }
}

void AssetServerClient::finishThumbnail(const ThumbRequest &req, const QByteArray &image)
{
    if (!image.isEmpty())
        m_thumbCache.insert(req.cacheKey, new QByteArray(image), image.size());
    const QList<ThumbWaiter> waiters = m_thumbWaiters.take(req.cacheKey);
    for (const ThumbWaiter &w : waiters)
        if (!w.hasCtx || w.ctx)
            w.cb({}, image);
}

void AssetServerClient::objectInfo(const GhUuid &id, QObject *ctx, Callback<GhObjectInfo> cbIn)
{
    auto cbOut = guard<const GhError &, GhObjectInfo>(ctx, std::move(cbIn));
    // GetPathName answers for folders only (W§4.1). The path of a file is the
    // path of its first folder link plus the link name.
    auto cb = [this, id, cbOut](const GhError &e, GhObjectInfo info) {
        if (e || !info.path.isEmpty() || info.type == 1 || info.type == 2)
            return cbOut(e, info);
        fileLinks(id, this, [this, info, cbOut](const GhError &e2, const GhFileLinks &links) mutable {
            if (e2 || links.folders.isEmpty())
                return cbOut({}, info);
            const GhFolderLink link = links.folders.first();
            pathName(link.folder, this, [info, link, cbOut](const GhError &e3, QString path) mutable {
                if (!e3)
                    info.path = (path == QLatin1String("/") ? QString() : path) + u'/' + link.linkName;
                cbOut({}, info);
            });
        });
    };
    struct Acc {
        GhObjectInfo info;
        int left = 9;
        GhError err;
    };
    auto acc = std::make_shared<Acc>();
    acc->info.id = id;
    auto step = [acc, cb](const GhError &e, std::function<void()> apply) {
        if (e && !acc->err)
            acc->err = e;
        else if (!e)
            apply();
        if (--acc->left == 0)
            cb(acc->err, acc->info);
    };
    const qint32 s = m_session;
    const QVariant u = uuidValue(id);
    invoke(QStringLiteral("GetType"), {s, u}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.type = v.value(0).toInt(); });
    });
    invoke(QStringLiteral("GetName"), {s, u}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.name = v.value(0).toString(); });
    });
    invoke(QStringLiteral("GetPathName"), {s, uuidValue(m_root), u}, nullptr,
           [acc, step](const GhError &e, const QVariantList &v) {
               step({}, [&] { acc->info.path = e ? QString() : v.value(0).toString(); });
           });
    invoke(QStringLiteral("GetOwner"), {s, u}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.owner = v.value(0).toInt(); });
    });
    invoke(QStringLiteral("GetLockingUserID"), {s, u}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.lockedBy = v.value(0).toInt(); });
    });
    invoke(QStringLiteral("GetCheckedOutBy"), {s, u}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.checkedOutBy = v.value(0).toInt(); });
    });
    invoke(QStringLiteral("GetAccess"), {s, u}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.access = v.value(0).toInt(); });
    });
    invoke(QStringLiteral("GetDate"), {s, u, 0}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.created = quint32(v.value(0).toInt()); });
    });
    invoke(QStringLiteral("GetDate"), {s, u, 1}, nullptr, [acc, step](const GhError &e, const QVariantList &v) {
        step(e, [&] { acc->info.modified = quint32(v.value(0).toInt()); });
    });
}

void AssetServerClient::pathName(const GhUuid &id, QObject *ctx, Callback<QString> cbIn)
{
    auto cb = guard<const GhError &, QString>(ctx, std::move(cbIn));
    if (id == m_root) {
        QTimer::singleShot(0, this, [cb] { cb({}, QStringLiteral("/")); });
        return;
    }
    invoke(QStringLiteral("GetPathName"), {m_session, uuidValue(m_root), uuidValue(id)}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, v.value(0).toString()); });
}

void AssetServerClient::lockState(const GhUuid &file, QObject *ctx, Callback<QPair<int, int>> cbIn)
{
    auto cb = guard<const GhError &, QPair<int, int>>(ctx, std::move(cbIn));
    auto result = std::make_shared<QPair<int, int>>(0, 0);
    invoke(QStringLiteral("GetLockingUserID"), {m_session, uuidValue(file)}, nullptr,
           [result](const GhError &e, const QVariantList &v) {
               if (!e)
                   result->first = v.value(0).toInt();
           });
    invoke(QStringLiteral("GetCheckedOutBy"), {m_session, uuidValue(file)}, nullptr,
           [result, cb](const GhError &e, const QVariantList &v) {
               if (!e)
                   result->second = v.value(0).toInt();
               cb(e, *result);
           });
}

void AssetServerClient::subFolderId(const GhUuid &parent, const QString &name, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetSubFolderID"), {m_session, uuidValue(parent), name}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, v.value(0).value<GhUuid>()); });
}

void AssetServerClient::fileId(const GhUuid &folder, const QString &name, int type, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetFileID"), {m_session, uuidValue(folder), name, type}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, v.value(0).value<GhUuid>()); });
}

void AssetServerClient::resolveFolderPath(const QString &path, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
    auto walk = std::make_shared<std::function<void(GhUuid, int)>>();
    *walk = [this, parts, cb, walk](GhUuid cur, int i) {
        if (i >= parts.size()) {
            cb({}, cur);
            return;
        }
        subFolderId(cur, parts[i], nullptr, [cb, walk, i](const GhError &e, GhUuid next) {
            if (e) {
                cb(e, {});
                return;
            }
            (*walk)(next, i + 1);
        });
    };
    (*walk)(m_root, 0);
}

void AssetServerClient::parentFolder(const GhUuid &id, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("GetMainFolderID"), {m_session, uuidValue(id), 0}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, v.value(0).value<GhUuid>()); });
}

void AssetServerClient::typeExists(int type, QObject *ctx, Callback<bool> cbIn)
{
    auto cb = guard<const GhError &, bool>(ctx, std::move(cbIn));
    invoke(QStringLiteral("ExistObjectTypeID"), {m_session, type}, nullptr,
           [cb](const GhError &e, const QVariantList &v) { cb(e, !e && v.value(0).toBool()); });
}

// --- search -----------------------------------------------------------------------

void AssetServerClient::search(const QString &text, QObject *ctx, Callback<QList<SearchHit>> cb)
{
    const int gen = ++m_searchGeneration;
    m_searchCtx = ctx;
    m_searchHasCtx = ctx != nullptr;
    m_searchCb = std::move(cb);
    // Vector 059 with only the query string changed (§6.5).
    QVariantList args{m_session, uuidValue({}), 1, -1, 0, 0, 0, 0, 0, 1, false, 0, 0, 0, 0, 0, 0, 0, false,
                      QStringLiteral("$freetext$") + text, 0, 0, 0};
    invoke(QStringLiteral("StartSearch_v4"), args, nullptr, [this, gen](const GhError &e, const QVariantList &) {
        if (gen != m_searchGeneration)
            return;
        if (e) {
            if (!m_searchHasCtx || m_searchCtx)
                m_searchCb(e, {});
            return;
        }
        pollSearch(gen, 0);
    });
}

void AssetServerClient::pollSearch(int gen, int attempts)
{
    invoke(QStringLiteral("GetSearchStatus"), {m_session, 0}, nullptr, [this, gen, attempts](const GhError &e, const QVariantList &v) {
        if (gen != m_searchGeneration)
            return;
        auto deliver = [this](const GhError &err, const QList<SearchHit> &hits) {
            if (!m_searchHasCtx || m_searchCtx)
                m_searchCb(err, hits);
        };
        if (e) {
            deliver(e, {});
            return;
        }
        const int hits = v.value(0).toInt();
        const int state = v.value(1).toInt();
        if (state != -1) {
            if (attempts > 240) {
                deliver(GhError::transport(tr("search timed out")), {});
                return;
            }
            QTimer::singleShot(attempts < 4 ? 100 : 250, this, [this, gen, attempts] { pollSearch(gen, attempts + 1); });
            return;
        }
        if (hits <= 0) {
            deliver({}, {});
            return;
        }
        // Fetch the result pages. Whether the hub pages large results is
        // unknown (QUESTIONS.md); stop when no new ids arrive.
        auto all = std::make_shared<QList<SearchHit>>();
        auto seen = std::make_shared<QSet<GhUuid>>();
        auto fetch = std::make_shared<std::function<void(GhUuid, int)>>();
        *fetch = [this, gen, hits, all, seen, fetch, deliver](GhUuid cursor, int page) {
            invoke(QStringLiteral("GetNextSearchResult"), {m_session, uuidValue(cursor), 0, 1, 0, kSearchMask, QByteArray()},
                   nullptr, [this, gen, hits, all, seen, fetch, deliver, page](const GhError &e2, const QVariantList &r) {
                       if (gen != m_searchGeneration)
                           return;
                       if (e2) {
                           deliver(all->isEmpty() ? e2 : GhError{}, *all);
                           return;
                       }
                       const auto recs = parseSearchHits(r.value(3).toByteArray(), r.value(0).toInt());
                       int added = 0;
                       for (const SearchHit &h : recs) {
                           if (seen->contains(h.id))
                               continue;
                           seen->insert(h.id);
                           all->append(h);
                           ++added;
                       }
                       if (added == 0 || all->size() >= hits || page > 200) {
                           deliver({}, *all);
                           return;
                       }
                       (*fetch)(all->last().id, page + 1);
                   });
        };
        (*fetch)({}, 0);
    });
}

// --- HQL ----------------------------------------------------------------------------

void AssetServerClient::hql(const QString &statement, QObject *ctx, Callback<HqlResult> cb)
{
    HqlJob job;
    job.statement = statement;
    job.ctx = ctx;
    job.hasCtx = ctx != nullptr;
    job.cb = std::move(cb);
    m_hqlQueue.push_back(std::move(job));
    runNextHql();
}

void AssetServerClient::runNextHql()
{
    if (m_hqlBusy || m_hqlQueue.empty())
        return;
    m_hqlBusy = true;
    auto job = std::make_shared<HqlJob>(std::move(m_hqlQueue.front()));
    m_hqlQueue.pop_front();
    auto finish = [this, job](const GhError &e, const HqlResult &r) {
        m_hqlBusy = false;
        if (!job->hasCtx || job->ctx)
            job->cb(e, r);
        runNextHql();
    };
    const qint32 s = m_session;
    invoke(QStringLiteral("ExecuteHQLStatement"), {s, job->statement}, nullptr,
           [this, s, finish](const GhError &e, const QVariantList &) {
               if (e) {
                   finish(e, {});
                   return;
               }
               auto poll = std::make_shared<std::function<void(int)>>();
               *poll = [this, s, finish, poll](int attempt) {
                   invoke(QStringLiteral("IsDBResultAvailable"), {s}, nullptr,
                          [this, s, finish, poll, attempt](const GhError &e2, const QVariantList &v) {
                              auto result = std::make_shared<HqlResult>();
                              if (e2 && !e2.is("HQLEngineError")) {
                                  finish(e2, {});
                                  return;
                              }
                              if (e2) {
                                  // 100 = empty result, 909 = DEL succeeded (§6.9)
                                  if (e2.errorCode == 100 || e2.errorCode == 909) {
                                      result->empty = true;
                                      finish({}, *result);
                                  } else {
                                      finish(e2, {});
                                  }
                                  return;
                              }
                              if (v.value(0).toInt() == 0) {
                                  if (attempt > 600) {
                                      finish(GhError::transport(QStringLiteral("HQL timed out")), {});
                                      return;
                                  }
                                  QTimer::singleShot(attempt < 5 ? 5 : 50, this, [poll, attempt] { (*poll)(attempt + 1); });
                                  return;
                              }
                              invoke(QStringLiteral("GetNextDBResult"), {s, -1, 0, QByteArray()}, nullptr,
                                     [this, s, finish, result](const GhError &e3, const QVariantList &h) {
                                         if (e3) {
                                             finish(e3, {});
                                             return;
                                         }
                                         result->header = parseHqlHeader(h.value(2).toByteArray());
                                         auto rows = std::make_shared<std::function<void(int)>>();
                                         *rows = [this, s, finish, result, rows](int page) {
                                             invoke(QStringLiteral("GetNextDBResult"), {s, 0, 0, QByteArray()}, nullptr,
                                                    [finish, result, rows, page](const GhError &e4, const QVariantList &r) {
                                                        if (e4) {
                                                            finish(result->rows.isEmpty() ? e4 : GhError{}, *result);
                                                            return;
                                                        }
                                                        const int n = r.value(0).toInt();
                                                        if (n <= 0 || page > 1000) {
                                                            finish({}, *result);
                                                            return;
                                                        }
                                                        result->rows += parseHqlRows(r.value(2).toByteArray(), n,
                                                                                     int(result->header.columns.size()));
                                                        (*rows)(page + 1);
                                                    });
                                         };
                                         (*rows)(0);
                                     });
                          });
               };
               (*poll)(0);
           });
}

// --- writes -------------------------------------------------------------------------

void AssetServerClient::sendUpdateInFolder(const GhUuid &folder, int what)
{
    invoke(QStringLiteral("SendUpdateInFolder"), {m_session, uuidValue(folder), what, true}, nullptr,
           [](const GhError &e, const QVariantList &) {
               if (e)
                   qCWarning(lcGh) << "SendUpdateInFolder:" << e.message();
           });
}

void AssetServerClient::sendUpdateInFile(const GhUuid &id, int what)
{
    invoke(QStringLiteral("SendUpdateInFile"), {m_session, uuidValue(id), what, true}, nullptr,
           [](const GhError &e, const QVariantList &) {
               if (e)
                   qCWarning(lcGh) << "SendUpdateInFile:" << e.message();
           });
}

void AssetServerClient::createFolder(const GhUuid &parent, const QString &name, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("CreateSubFolder"),
           {m_session, uuidValue({}), uuidValue(parent), name, 0, 0, QVariant(zeroKeywords()), false}, nullptr,
           [this, parent, cb](const GhError &e, const QVariantList &v) {
               if (e) {
                   cb(e, {});
                   return;
               }
               sendUpdateInFolder(parent, Update::FolderAdded);
               cb({}, v.value(0).value<GhUuid>());
           });
}

void AssetServerClient::createProject(const GhUuid &parent, const QString &name, QObject *ctx, Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("CreateSubProject"),
           {m_session, uuidValue({}), uuidValue(parent), name, 0, 0, QVariant(zeroKeywords()), false}, nullptr,
           [this, parent, cb](const GhError &e, const QVariantList &v) {
               if (e) {
                   cb(e, {});
                   return;
               }
               sendUpdateInFolder(parent, Update::FolderAdded);
               cb({}, v.value(0).value<GhUuid>());
           });
}

void AssetServerClient::setDate(const GhUuid &node, int which, quint32 seconds, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("SetDate"), {m_session, uuidValue(node), which, qint32(seconds)}, nullptr,
           [cb](const GhError &e, const QVariantList &) { cb(e); });
}

void AssetServerClient::setAccess(const GhUuid &node, int access, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("SetAccess"), {m_session, uuidValue(node), access}, nullptr,
           [cb](const GhError &e, const QVariantList &) { cb(e); });
}

void AssetServerClient::setOwner(const GhUuid &node, int user, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("SetOwner"), {m_session, uuidValue(node), user}, nullptr,
           [cb](const GhError &e, const QVariantList &) { cb(e); });
}

void AssetServerClient::renameFolder(const GhUuid &folder, const QString &name, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("SetName"), {m_session, uuidValue(folder), name}, nullptr,
           [this, folder, cb](const GhError &e, const QVariantList &) {
               if (!e)
                   sendUpdateInFile(folder, Update::FolderRenamed);
               cb(e);
           });
}

void AssetServerClient::deleteFolder(const GhUuid &parent, const GhUuid &folder, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    // The original checks emptiness first (§10.7). We also refuse folders with
    // sub-folders.
    invoke(QStringLiteral("GetNextSubFileID"), {m_session, uuidValue(folder), uuidValue({})}, nullptr,
           [this, parent, folder, cb](const GhError &e, const QVariantList &v) {
               if (e) {
                   cb(e);
                   return;
               }
               if (!v.value(0).value<GhUuid>().isNull()) {
                   GhError ne;
                   ne.kind = GhError::UserException;
                   ne.repoId = QStringLiteral("IDL:VizDb/CantDeleteFolder:1.0");
                   ne.reason = tr("The folder is not empty");
                   cb(ne);
                   return;
               }
               listChildren(folder, nullptr, [this, parent, folder, cb](const GhError &e2, QList<FolderRecord> kids) {
                   if (!e2 && !kids.isEmpty()) {
                       GhError ne;
                       ne.kind = GhError::UserException;
                       ne.repoId = QStringLiteral("IDL:VizDb/CantDeleteFolder:1.0");
                       ne.reason = tr("The folder has sub-folders");
                       cb(ne);
                       return;
                   }
                   invoke(QStringLiteral("DeleteFolder"), {m_session, uuidValue(folder)}, nullptr,
                          [this, parent, cb](const GhError &e3, const QVariantList &r) {
                              if (!e3 && r.value(0).toInt() != 0) {
                                  GhError ne = GhError::protocol(tr("DeleteFolder returned %1").arg(r.value(0).toInt()));
                                  cb(ne);
                                  return;
                              }
                              if (!e3)
                                  sendUpdateInFolder(parent, Update::FolderRemoved);
                              cb(e3);
                          });
               });
           });
}

void AssetServerClient::duplicateFile(const GhUuid &folder, const GhUuid &file, const QString &newName, QObject *ctx,
                                      Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("CopyFile"), {m_session, uuidValue({}), uuidValue(folder), uuidValue(file), uuidValue(folder)},
           nullptr, [this, folder, newName, cb](const GhError &e, const QVariantList &v) {
               if (e) {
                   cb(e, {});
                   return;
               }
               const GhUuid nid = v.value(0).value<GhUuid>();
               invoke(QStringLiteral("SetLinkName"), {m_session, uuidValue(folder), uuidValue(nid), newName}, nullptr,
                      [this, folder, nid, cb](const GhError &e2, const QVariantList &) {
                          sendUpdateInFile(nid, Update::FileRenamed);
                          sendUpdateInFolder(folder, Update::FileAdded);
                          cb(e2, nid);
                      });
           });
}

void AssetServerClient::copyFile(const GhUuid &srcFolder, const GhUuid &file, const GhUuid &dstFolder, QObject *ctx,
                                 Callback<GhUuid> cbIn)
{
    auto cb = guard<const GhError &, GhUuid>(ctx, std::move(cbIn));
    invoke(QStringLiteral("CopyFile"), {m_session, uuidValue({}), uuidValue(dstFolder), uuidValue(file), uuidValue(srcFolder)},
           nullptr, [this, dstFolder, cb](const GhError &e, const QVariantList &v) {
               if (!e)
                   sendUpdateInFolder(dstFolder, Update::FileAdded);
               cb(e, v.value(0).value<GhUuid>());
           });
}

void AssetServerClient::renameFile(const GhUuid &folder, const GhUuid &file, const QString &name, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("SetLinkName"), {m_session, uuidValue(folder), uuidValue(file), name}, nullptr,
           [this, file, cb](const GhError &e, const QVariantList &) {
               if (!e)
                   sendUpdateInFile(file, Update::FileRenamed);
               cb(e);
           });
}

void AssetServerClient::moveFile(const GhUuid &srcFolder, const GhUuid &file, const GhUuid &dstFolder, QObject *ctx,
                                 Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    if (srcFolder == dstFolder) {
        QTimer::singleShot(0, this, [cb] { cb({}); });
        return;
    }
    // The original first checks that the file is not linked in the destination yet.
    invoke(QStringLiteral("GetLinkName"), {m_session, uuidValue(dstFolder), uuidValue(file)}, nullptr,
           [this, srcFolder, file, dstFolder, cb](const GhError &e, const QVariantList &) {
               if (!e) {
                   GhError ne;
                   ne.kind = GhError::UserException;
                   ne.repoId = QStringLiteral("IDL:VizDb/CantAddFile:1.0");
                   ne.reason = tr("The item is already in the destination folder");
                   cb(ne);
                   return;
               }
               invoke(QStringLiteral("MoveFile"), {m_session, uuidValue(srcFolder), uuidValue(file), uuidValue(dstFolder)},
                      nullptr, [this, srcFolder, dstFolder, cb](const GhError &e2, const QVariantList &) {
                          if (!e2) {
                              sendUpdateInFolder(dstFolder, Update::FileAdded);
                              sendUpdateInFolder(srcFolder, Update::FileRemoved);
                          }
                          cb(e2);
                      });
           });
}

void AssetServerClient::deleteFile(const GhUuid &folder, const GhUuid &file, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    deleteFileGuarded(folder, file, {}, nullptr, [cb](const GhError &e, const GhDeleteResult &) { cb(e); });
}

void AssetServerClient::checkOut(const GhUuid &file, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("CheckOut"), {m_session, uuidValue(file)}, nullptr,
           [this, file, cb](const GhError &e, const QVariantList &) {
               if (!e)
                   sendUpdateInFile(file, Update::LockChanged);
               cb(e);
           });
}

void AssetServerClient::checkIn(const GhUuid &file, QObject *ctx, Done cbIn)
{
    auto cb = guard<const GhError &>(ctx, std::move(cbIn));
    invoke(QStringLiteral("CheckIn"), {m_session, uuidValue(file)}, nullptr,
           [this, file, cb](const GhError &e, const QVariantList &) {
               if (!e)
                   sendUpdateInFile(file, Update::LockChanged);
               cb(e);
           });
}

} // namespace obc::gh
