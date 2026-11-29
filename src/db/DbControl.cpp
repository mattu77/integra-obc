#include "DbControl.h"

#include "DbConfig.h"
#include "DbServer.h"
#include "DbStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QPointer>
#include <QStandardPaths>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
#include <QWinEventNotifier>

#include <windows.h>

#include <sddl.h>
#endif

Q_LOGGING_CATEGORY(lcDbControl, "obc.db.control")

namespace obc::db {

QString controlSocketPath(const DbConfig &config)
{
#ifdef Q_OS_WIN
    static const QString prefix = QStringLiteral("\\\\.\\pipe\\");
    if (config.controlSocket.startsWith(prefix))
        return config.controlSocket;
    // The file system ignores case and accepts both separators.
    const QByteArray key = QDir::cleanPath(QDir(config.dataDir).absolutePath()).toLower().toUtf8();
    return prefix + QStringLiteral("obc-db-") + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
#else
    const QString p = config.absoluteControlSocket();
    if (p.toLocal8Bit().size() <= 100)
        return p;
    QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (base.isEmpty() || !QDir(base).exists())
        base = QDir::tempPath();
    const QByteArray h = QCryptographicHash::hash(QDir(config.dataDir).absolutePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    QString f = base + QStringLiteral("/obc-db-") + QString::fromLatin1(h) + QStringLiteral(".sock");
    if (f.toLocal8Bit().size() > 100)
        f = QStringLiteral("/tmp/obc-db-") + QString::fromLatin1(h) + QStringLiteral(".sock");
    return f;
#endif
}

QString controlPresencePath(const DbConfig &config)
{
#ifdef Q_OS_WIN
    return config.absolutePath(QStringLiteral("run/control.live"));
#else
    return controlSocketPath(config);
#endif
}

#ifdef Q_OS_WIN
// QLocalServer cannot take a DACL or FILE_FLAG_FIRST_PIPE_INSTANCE, so the
// server end is created here; the connected handles go into QLocalSocket as
// QLocalServer's own do. The first instance flag refuses a name somebody else
// took (another server, or a process waiting to read the requests).
class DbControlServer::PipeListener : public QObject
{
public:
    PipeListener(const QString &name, std::function<void(qintptr)> accept, QObject *parent)
        : QObject(parent)
        , m_name(name.toStdWString())
        , m_accept(std::move(accept))
    {
    }
    ~PipeListener() override
    {
        delete m_notifier;
        if (m_handle != INVALID_HANDLE_VALUE) {
            CancelIo(m_handle);
            CloseHandle(m_handle);
        }
        if (m_overlapped.hEvent)
            CloseHandle(m_overlapped.hEvent);
        if (m_security)
            LocalFree(m_security);
    }
    bool start(const QString &sddl, QString *error)
    {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.toStdWString().c_str(), SDDL_REVISION_1, &m_security, nullptr)) {
            *error = QStringLiteral("bad security descriptor %1 (error %2)").arg(sddl).arg(GetLastError());
            return false;
        }
        m_overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!arm(true)) {
            *error = qt_error_string(int(GetLastError()));
            return false;
        }
        m_notifier = new QWinEventNotifier(m_overlapped.hEvent, this);
        connect(m_notifier, &QWinEventNotifier::activated, this, [this] { onConnected(); });
        return true;
    }

private:
    bool arm(bool first)
    {
        SECURITY_ATTRIBUTES sa{sizeof sa, m_security, FALSE};
        m_handle = CreateNamedPipeW(m_name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES,
                                    64 * 1024, 64 * 1024, 3000, &sa);
        if (m_handle == INVALID_HANDLE_VALUE)
            return false;
        ResetEvent(m_overlapped.hEvent);
        if (!ConnectNamedPipe(m_handle, &m_overlapped)) {
            const DWORD e = GetLastError();
            if (e == ERROR_PIPE_CONNECTED) {
                SetEvent(m_overlapped.hEvent);
            } else if (e != ERROR_IO_PENDING) {
                CloseHandle(m_handle);
                m_handle = INVALID_HANDLE_VALUE;
                SetLastError(e);
                return false;
            }
        }
        return true;
    }
    void onConnected()
    {
        DWORD n = 0;
        const HANDLE h = m_handle;
        if (GetOverlappedResult(h, &m_overlapped, &n, FALSE))
            m_accept(reinterpret_cast<qintptr>(h));
        else
            CloseHandle(h);
        m_handle = INVALID_HANDLE_VALUE;
        if (!arm(false))
            qCWarning(lcDbControl) << "control pipe: no further connections:" << qt_error_string(int(GetLastError()));
    }

    std::wstring m_name;
    std::function<void(qintptr)> m_accept;
    HANDLE m_handle = INVALID_HANDLE_VALUE;
    OVERLAPPED m_overlapped{};
    PSECURITY_DESCRIPTOR m_security = nullptr;
    QWinEventNotifier *m_notifier = nullptr;
};

namespace {
// The string SID of this process's user.
QString ownSid()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray buf(int(size), '\0');
    QString out;
    if (GetTokenInformation(token, TokenUser, buf.data(), size, &size)) {
        LPWSTR text = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buf.data())->User.Sid, &text)) {
            out = QString::fromWCharArray(text);
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return out;
}
} // namespace
#endif

void DbControlServer::allowOnPipe(const QString &sid, bool administrators)
{
#ifdef Q_OS_WIN
    m_allowSid = sid;
    m_allowAdmins = administrators;
#else
    Q_UNUSED(sid) Q_UNUSED(administrators)
#endif
}

DbControlServer::DbControlServer(Handler handler, QObject *parent)
    : QObject(parent)
    , m_handler(std::move(handler))
{
}

DbControlServer::~DbControlServer()
{
    close();
}

bool DbControlServer::listen(const QString &path, QString *error, const QString &presence)
{
#ifdef Q_OS_WIN
    {
        QString e;
        if (!controlRequest(path, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")}}, 500, &e).isEmpty()) {
            *error = QStringLiteral("another server answers on %1").arg(path);
            return false;
        }
    }
    // D§4.2: the owner only, as the 0600 socket; a service adds its administrators.
    QString sddl = QStringLiteral("D:P(A;;GA;;;%1)").arg(ownSid());
    if (m_allowAdmins)
        sddl += QStringLiteral("(A;;GA;;;SY)(A;;GA;;;BA)");
    if (!m_allowSid.isEmpty())
        sddl += QStringLiteral("(A;;GA;;;%1)").arg(m_allowSid);
    m_pipe = new PipeListener(path, [this](qintptr h) {
        auto *s = new QLocalSocket(this);
        s->setSocketDescriptor(h, QLocalSocket::ConnectedState, QIODevice::ReadWrite);
        serve(s);
    }, this);
    if (!m_pipe->start(sddl, error)) {
        *error = QStringLiteral("cannot listen on %1: %2").arg(path, *error);
        delete m_pipe;
        m_pipe = nullptr;
        return false;
    }
    m_path = path;
    m_presence = presence;
    if (!m_presence.isEmpty()) {
        QDir().mkpath(QFileInfo(m_presence).absolutePath());
        QFile marker(m_presence);
        if (!marker.open(QIODevice::WriteOnly))
            qCWarning(lcDbControl).noquote() << "cannot write" << m_presence << marker.errorString();
    }
    return true;
#else
    Q_UNUSED(presence)
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (QFile::exists(path)) {
        QString e;
        if (!controlRequest(path, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")}}, 500, &e).isEmpty()) {
            *error = QStringLiteral("another server answers on %1").arg(path);
            return false;
        }
        QLocalServer::removeServer(path); // stale socket of a crashed server
    }
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption); // 0600 (D§4.2)
    if (!m_server->listen(path)) {
        *error = QStringLiteral("cannot listen on %1: %2").arg(path, m_server->errorString());
        delete m_server;
        m_server = nullptr;
        return false;
    }
    m_path = path;
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = m_server->nextPendingConnection())
            serve(s);
    });
    return true;
#endif
}

void DbControlServer::serve(QLocalSocket *s)
{
    connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
    connect(s, &QLocalSocket::readyRead, this, [this, s] {
        while (s->canReadLine()) {
            const QByteArray line = s->readLine(1024 * 1024);
            QJsonParseError pe;
            const QJsonDocument d = QJsonDocument::fromJson(line, &pe);
            QJsonObject answer;
            if (pe.error != QJsonParseError::NoError || !d.isObject())
                answer = {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("invalid JSON")}};
            else
                answer = m_handler(d.object());
            s->write(QJsonDocument(answer).toJson(QJsonDocument::Compact) + '\n');
            s->flush();
        }
    });
}

void DbControlServer::close()
{
#ifdef Q_OS_WIN
    if (m_pipe) {
        delete m_pipe;
        m_pipe = nullptr;
        if (!m_presence.isEmpty())
            QFile::remove(m_presence);
    }
#else
    if (m_server) {
        m_server->close();
        delete m_server;
        m_server = nullptr;
        QFile::remove(m_path);
    }
#endif
}

QJsonObject controlRequest(const QString &path, const QJsonObject &request, int timeoutMs, QString *error)
{
    QLocalSocket s;
    s.connectToServer(path);
    if (!s.waitForConnected(timeoutMs)) {
        if (error)
            *error = QStringLiteral("no server on %1 (%2)").arg(path, s.errorString());
        return {};
    }
    s.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    QByteArray buf;
    QElapsedTimer t;
    t.start();
    while (!buf.contains('\n')) {
        if (t.elapsed() > timeoutMs || !s.waitForReadyRead(std::max<int>(1, timeoutMs - int(t.elapsed())))) {
            if (error)
                *error = QStringLiteral("no answer from %1").arg(path);
            return {};
        }
        buf += s.readAll();
    }
    const QJsonDocument d = QJsonDocument::fromJson(buf.left(buf.indexOf('\n')));
    if (!d.isObject() && error)
        *error = QStringLiteral("invalid answer");
    return d.object();
}

// --- admin commands (D§2: user, group, config) -----------------------------------------------

namespace {

QJsonObject fail(const QString &why)
{
    return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), why}};
}

QJsonObject okWith(QJsonObject o = {})
{
    o.insert(QStringLiteral("ok"), true);
    return o;
}

int parseMaskText(const QString &t, int def)
{
    if (t.isEmpty())
        return def;
    bool ok = false;
    const int v = (t.startsWith(QLatin1String("0x"), Qt::CaseInsensitive) ? t.mid(2) : t).toInt(&ok, 16);
    return ok && v >= 0 && v <= 0x0FFF ? v : -1;
}

QString mask(int m)
{
    return QStringLiteral("0x%1").arg(m, 4, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("0X"), QLatin1String("0x"));
}

} // namespace

QJsonObject runAdminCommand(DbStore &st, DbServer *srv, const QJsonObject &r, int iterations)
{
    const QString cmd = r.value(QStringLiteral("cmd")).toString();
    auto userByArg = [&](const QJsonValue &v) {
        bool num = false;
        const int id = v.toString().toInt(&num);
        return num ? st.user(id) : st.userByNick(v.toString().toUtf8());
    };
    auto groupByArg = [&](const QJsonValue &v) -> std::optional<DbGroup> {
        bool num = false;
        const int id = v.toString().toInt(&num);
        if (num || v.isDouble())
            return st.group(v.isDouble() ? v.toInt() : id);
        for (const DbGroup &g : st.groups())
            if (g.name == v.toString().toUtf8())
                return g;
        return std::nullopt;
    };
    auto changed = [&](const char *op, int id, int what) {
        if (srv)
            srv->collectionChanged(op, id, what);
    };
    auto journal = [&](const QByteArray &text) {
        if (srv)
            srv->journal('c', text);
        else
            st.journal(0, text, {}, 0, DbStore::serverApplicationId());
    };
    if (cmd == QLatin1String("user.list")) {
        QJsonArray a;
        for (const DbUser &u : st.users())
            a.append(QJsonObject{{QStringLiteral("id"), u.id},
                                 {QStringLiteral("nick"), QString::fromUtf8(u.nick)},
                                 {QStringLiteral("full_name"), QString::fromUtf8(u.fullName)},
                                 {QStringLiteral("group"), u.group},
                                 {QStringLiteral("rights"), mask(u.rights)},
                                 {QStringLiteral("active"), u.active},
                                 {QStringLiteral("password"), u.pwState == 1 ? QStringLiteral("must_set") : QStringLiteral("set")}});
        return okWith({{QStringLiteral("users"), a}});
    }
    if (cmd == QLatin1String("user.add")) {
        DbUser u;
        u.nick = r.value(QStringLiteral("nick")).toString().toUtf8();
        u.fullName = r.value(QStringLiteral("full_name")).toString().toUtf8();
        u.id = r.value(QStringLiteral("id")).toInt(0);
        const auto g = groupByArg(r.value(QStringLiteral("group")).isUndefined() ? QJsonValue(QStringLiteral("9999"))
                                                                               : r.value(QStringLiteral("group")));
        if (!g)
            return fail(QStringLiteral("no such group"));
        u.group = g->id;
        u.rights = parseMaskText(r.value(QStringLiteral("rights")).toString(), g->rights);
        if (u.rights < 0)
            return fail(QStringLiteral("invalid rights mask"));
        const QByteArray pw = r.value(QStringLiteral("password")).toString().toUtf8();
        QString err;
        const int id = st.addUser(u, pw, &err, iterations);
        if (!id)
            return fail(err);
        changed("UpdateInUserCollection", id, 0);
        journal("User added: " + u.nick);
        return okWith({{QStringLiteral("id"), id}});
    }
    if (cmd == QLatin1String("user.passwd") || cmd == QLatin1String("user.disable") || cmd == QLatin1String("user.enable")
        || cmd == QLatin1String("user.delete")) {
        const auto u = userByArg(r.value(QStringLiteral("user")));
        if (!u)
            return fail(QStringLiteral("no such user"));
        QString err;
        if (cmd == QLatin1String("user.passwd")) {
            const QByteArray pw = r.value(QStringLiteral("password")).toString().toUtf8();
            if (pw.isEmpty())
                return fail(QStringLiteral("empty password"));
            if (!st.setPassword(u->id, pw, iterations))
                return fail(QStringLiteral("cannot store the password"));
            journal("Password changed: user " + u->nick);
            return okWith();
        }
        if (cmd == QLatin1String("user.delete")) {
            if (!st.deleteUser(u->id, r.value(QStringLiteral("new_owner")).toInt(0), &err))
                return fail(err);
            changed("UpdateInUserCollection", u->id, 1);
            journal("User deleted: " + u->nick);
            return okWith();
        }
        DbUser v = *u;
        v.active = cmd == QLatin1String("user.enable");
        if (!st.updateUser(v, &err))
            return fail(err);
        changed("UpdateInUserCollection", u->id, 0);
        journal(QByteArray(v.active ? "User enabled: " : "User disabled: ") + u->nick);
        return okWith();
    }
    if (cmd == QLatin1String("group.list")) {
        QJsonArray a;
        for (const DbGroup &g : st.groups()) {
            int members = 0;
            for (const DbUser &u : st.users())
                members += u.group == g.id;
            a.append(QJsonObject{{QStringLiteral("id"), g.id},
                                 {QStringLiteral("name"), QString::fromUtf8(g.name)},
                                 {QStringLiteral("rights"), mask(g.rights)},
                                 {QStringLiteral("active"), g.active},
                                 {QStringLiteral("members"), members}});
        }
        return okWith({{QStringLiteral("groups"), a}});
    }
    if (cmd == QLatin1String("group.add")) {
        const QByteArray name = r.value(QStringLiteral("name")).toString().toUtf8();
        if (name.isEmpty())
            return fail(QStringLiteral("empty group name"));
        for (const DbGroup &g : st.groups())
            if (g.name == name)
                return fail(QStringLiteral("group name already in use"));
        const int rights = parseMaskText(r.value(QStringLiteral("rights")).toString(), 0x0133);
        if (rights < 0)
            return fail(QStringLiteral("invalid rights mask"));
        const int id = st.addGroup(r.value(QStringLiteral("id")).toInt(0), name, rights, true);
        if (!id)
            return fail(QStringLiteral("cannot add the group"));
        changed("UpdateInGroupCollection", id, 0);
        journal("Group added: " + name);
        return okWith({{QStringLiteral("id"), id}});
    }
    if (cmd == QLatin1String("group.delete")) {
        const auto g = groupByArg(r.value(QStringLiteral("group")));
        if (!g)
            return fail(QStringLiteral("no such group"));
        QString err;
        if (!st.deleteGroup(g->id, 0, &err))
            return fail(err);
        changed("UpdateInGroupCollection", g->id, 1);
        journal("Group deleted: " + g->name);
        return okWith();
    }
    if (cmd == QLatin1String("config.list") || cmd == QLatin1String("config.get")) {
        const auto raw = DbConfig::rawValues(st.config().dataDir);
        const QString key = r.value(QStringLiteral("key")).toString().replace(u'.', u'/');
        QJsonObject values;
        for (auto it = raw.cbegin(); it != raw.cend(); ++it)
            if (key.isEmpty() || it.key() == key)
                values.insert(it.key(), it.value());
        if (!key.isEmpty() && values.isEmpty())
            return fail(QStringLiteral("unknown key %1").arg(key));
        return okWith({{QStringLiteral("values"), values}});
    }
    if (cmd == QLatin1String("config.set")) {
        const QString key = r.value(QStringLiteral("key")).toString().replace(u'.', u'/');
        QString err;
        if (!DbConfig::writeValues(st.config().dataDir, {{key, r.value(QStringLiteral("value")).toString()}}, &err))
            return fail(err);
        const DbConfig::Key *k = DbConfig::findKey(key);
        if (key == QLatin1String("storage/min_free_mb"))
            st.setMinFreeMb(r.value(QStringLiteral("value")).toString().toInt());
        journal("Configuration changed: " + key.toUtf8());
        return okWith({{QStringLiteral("restart_required"), k && k->restart}});
    }
    return fail(QStringLiteral("unknown command %1").arg(cmd));
}

} // namespace obc::db
