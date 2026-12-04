#include "DbConfig.h"

#include "DbPlatform.h"
#include "platform/XdgDirs.h"

#include <QDir>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

namespace obc::db {

namespace {

bool toBool(const QVariant &v, bool def)
{
    if (!v.isValid())
        return def;
    const QString s = v.toString().trimmed().toLower();
    if (s == QLatin1String("true") || s == QLatin1String("1") || s == QLatin1String("yes") || s == QLatin1String("on"))
        return true;
    if (s == QLatin1String("false") || s == QLatin1String("0") || s == QLatin1String("no") || s == QLatin1String("off"))
        return false;
    return def;
}

QStringList toList(const QVariant &v)
{
    // QSettings splits "a, b" into a QStringList already.
    QStringList out;
    const QStringList parts = v.typeId() == QMetaType::QStringList ? v.toStringList() : v.toString().split(u',');
    for (const QString &p : parts)
        if (!p.trimmed().isEmpty())
            out << p.trimmed();
    return out;
}

} // namespace

QString DbConfig::defaultDataDir()
{
    const QString env = qEnvironmentVariable("OBC_DB_DATA");
    if (!env.isEmpty())
        return env;
#ifdef Q_OS_WIN
    // ST§1: machine-wide, the same place for the service and the tray's child process.
    const QString programData = qEnvironmentVariable("ProgramData", QStringLiteral("C:/ProgramData"));
    return QDir::fromNativeSeparators(programData) + QStringLiteral("/OBC/db");
#else
    if (const QString xdg = obc::platform::xdgOverride("XDG_DATA_HOME"); !xdg.isEmpty())
        return xdg + QStringLiteral("/obc-db"); // macOS: as on Linux when set
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/obc-db");
#endif
}

DbConfig DbConfig::load(const QString &dataDir)
{
    DbConfig c;
    c.dataDir = QDir(dataDir).absolutePath();
    const QString path = c.dataDir + QStringLiteral("/obc-db.conf");
    if (!QFile::exists(path))
        return c;
    QSettings s(path, QSettings::IniFormat);
    static const QStringList known = {
        "server/name", "server/listen", "server/naming_port", "server/server_port", "server/advertise",
        "server/workers", "server/max_sessions", "server/orphan_timeout", "server/ping_interval",
        "server/shutdown_grace", "server/allow_empty_passwords", "server/hide_user_list",
        "server/allow_remote_shutdown", "server/unlock_policy", "server/apply_group_defaults",
        "http/listen", "http/port", "http/tls_cert", "http/tls_key", "http/session_hours", "http/cors_origins",
        "storage/blob_dir", "storage/min_free_mb", "storage/keep_deleted_days", "revisions/keep",
        "revisions/keep_days", "backup/dir", "backup/schedule", "backup/keep", "backup/on_shutdown",
        "backup/command", "journal/level", "journal/keep_days", "journal/runtime_interval", "log/level",
        "log/file", "log/max_size_mb", "log/keep_files", "control/socket", "http/local_user"};
    for (const QString &k : s.allKeys())
        if (!known.contains(k))
            c.warnings << QStringLiteral("unknown configuration key %1 (kept, ignored)").arg(k);
    c.serverName = s.value("server/name", c.serverName).toString();
    if (s.contains("server/listen"))
        c.listen = toList(s.value("server/listen"));
    c.namingPort = quint16(s.value("server/naming_port", c.namingPort).toUInt());
    c.serverPort = quint16(s.value("server/server_port", c.serverPort).toUInt());
    c.advertise = toList(s.value("server/advertise"));
    c.workers = s.value("server/workers", c.workers).toInt();
    c.maxSessions = s.value("server/max_sessions", c.maxSessions).toInt();
    c.orphanTimeout = s.value("server/orphan_timeout", c.orphanTimeout).toInt();
    c.pingInterval = s.value("server/ping_interval", c.pingInterval).toInt();
    c.shutdownGrace = s.value("server/shutdown_grace", c.shutdownGrace).toInt();
    c.allowEmptyPasswords = toBool(s.value("server/allow_empty_passwords"), c.allowEmptyPasswords);
    c.hideUserList = toBool(s.value("server/hide_user_list"), c.hideUserList);
    c.allowRemoteShutdown = toBool(s.value("server/allow_remote_shutdown"), c.allowRemoteShutdown);
    c.unlockPolicy = s.value("server/unlock_policy", c.unlockPolicy).toString();
    c.applyGroupDefaults = toBool(s.value("server/apply_group_defaults"), c.applyGroupDefaults);
    c.blobDir = s.value("storage/blob_dir", c.blobDir).toString();
    c.minFreeMb = s.value("storage/min_free_mb", c.minFreeMb).toInt();
    c.keepDeletedDays = s.value("storage/keep_deleted_days", c.keepDeletedDays).toInt();
    c.revisionsKeep = std::max(0, s.value("revisions/keep", c.revisionsKeep).toInt());
    c.revisionsKeepDays = std::max(0, s.value("revisions/keep_days", c.revisionsKeepDays).toInt());
    c.backupDir = s.value("backup/dir", c.backupDir).toString().trimmed();
    if (c.backupDir.isEmpty())
        c.backupDir = QStringLiteral("backups");
    c.backupSchedule = s.value("backup/schedule", c.backupSchedule).toString().trimmed();
    c.backupKeep = std::max(1, s.value("backup/keep", c.backupKeep).toInt());
    c.backupOnShutdown = toBool(s.value("backup/on_shutdown"), c.backupOnShutdown);
    c.backupCommand = s.value("backup/command").toString().trimmed();
    c.journalLevel = s.value("journal/level", c.journalLevel).toString();
    c.journalKeepDays = s.value("journal/keep_days", c.journalKeepDays).toInt();
    c.logLevel = s.value("log/level", c.logLevel).toString();
    c.logFile = s.value("log/file", c.logFile).toString();
    c.logMaxSizeMb = std::max(1, s.value("log/max_size_mb", c.logMaxSizeMb).toInt());
    c.logKeepFiles = std::max(0, s.value("log/keep_files", c.logKeepFiles).toInt());
    if (s.contains("http/listen"))
        c.httpListen = toList(s.value("http/listen"));
    if (c.httpListen.isEmpty())
        c.httpListen = {QStringLiteral("127.0.0.1")};
    c.httpPort = quint16(s.value("http/port", c.httpPort).toUInt());
    c.tlsCert = s.value("http/tls_cert").toString().trimmed();
    c.tlsKey = s.value("http/tls_key").toString().trimmed();
    c.sessionHours = std::max(1, s.value("http/session_hours", c.sessionHours).toInt());
    c.corsOrigins = toList(s.value("http/cors_origins"));
    c.localUser = s.value("http/local_user", c.localUser).toString();
    c.controlSocket = s.value("control/socket", c.controlSocket).toString();
    if (c.listen.isEmpty())
        c.listen = {QStringLiteral("0.0.0.0")};
    return c;
}

QString DbConfig::absoluteBlobDir() const
{
    return QDir(dataDir).absoluteFilePath(blobDir);
}

QString DbConfig::absolutePath(const QString &p) const
{
    return p.isEmpty() ? QString() : QDir(dataDir).absoluteFilePath(p);
}

QString DbConfig::absoluteBackupDir() const
{
    return absolutePath(backupDir.isEmpty() ? QStringLiteral("backups") : backupDir);
}

QString DbConfig::absoluteControlSocket() const
{
    return absolutePath(controlSocket.isEmpty() ? QStringLiteral("run/control.sock") : controlSocket);
}

const QList<DbConfig::Key> &DbConfig::keys()
{
    static const QList<Key> k = {
        {"server/name", "VizDbServer", true, "string", "CosNaming id the clients resolve"},
        {"server/listen", "0.0.0.0", true, "list", "addresses for the naming and VizDb ports"},
        {"server/naming_port", "19396", true, "int", "naming service port"},
        {"server/server_port", "19397", true, "int", "VizDb server port"},
        {"server/advertise", "", true, "list", "addresses put into IORs (empty = automatic)"},
        {"server/workers", "0", true, "int", "request worker threads (0 = cores)"},
        {"server/max_sessions", "0", true, "int", "session limit (0 = unlimited)"},
        {"server/orphan_timeout", "180", true, "int", "seconds an orphaned session keeps its locks"},
        {"server/ping_interval", "61", true, "int", "seconds between Ping callbacks"},
        {"server/shutdown_grace", "10", false, "int", "seconds a stop waits for open writes"},
        {"server/allow_empty_passwords", "false", true, "bool", "accept empty passwords"},
        {"server/hide_user_list", "false", true, "bool", "hide the user list before login"},
        {"server/allow_remote_shutdown", "false", true, "bool", "accept ServerShutdown over CORBA"},
        {"server/unlock_policy", "same-user", true, "enum:same-user|holder-only|gh", "who may unlock a foreign lock"},
        {"server/apply_group_defaults", "true", true, "bool", "new files get the group default mask"},
        {"http/listen", "127.0.0.1", true, "list", "web UI addresses (0.0.0.0 = every interface)"},
        {"http/port", "19399", true, "int", "web UI port"},
        {"http/tls_cert", "", true, "string", "PEM certificate (with tls_key: HTTPS only)"},
        {"http/tls_key", "", true, "string", "PEM private key"},
        {"http/session_hours", "12", true, "int", "web session length"},
        {"http/cors_origins", "", true, "list", "extra origins allowed to call the API"},
        {"http/local_user", "Admin", true, "string", "user of the one-time local login link"},
        {"storage/blob_dir", "blobs", true, "string", "content directory"},
        {"storage/min_free_mb", "1000", false, "int", "below this free space the server is read-only"},
        {"storage/keep_deleted_days", "7", true, "int", "days deleted files stay in the trash (0 = no trash)"},
        {"revisions/keep", "3", true, "int", "previous revisions kept per file"},
        {"revisions/keep_days", "30", true, "int", "and for this many days"},
        {"backup/dir", "backups", false, "string", "directory of the restore points (relative to the data directory or absolute)"},
        {"backup/schedule", "off", false, "string", "off | hourly | daily HH:MM | weekly <day> HH:MM"},
        {"backup/keep", "7", false, "int", "restore points kept"},
        {"backup/on_shutdown", "false", false, "bool", "back up when the server stops"},
        {"backup/command", "", false, "string", "program run after a backup with the restore point as argument"},
        {"journal/level", "changes", true, "enum:off|errors|warnings|changes|all", "journal detail"},
        {"journal/keep_days", "90", true, "int", "journal retention"},
        {"journal/runtime_interval", "0", true, "int", "minutes between runtime rows (0 = off)"},
        {"log/level", "info", true, "enum:error|warning|info|debug|trace", "log detail"},
        {"log/file", "logs/obc-db.log", true, "string", "log file (- = stderr, journal = systemd journal)"},
        {"log/max_size_mb", "20", true, "int", "rotate the log at this size"},
        {"log/keep_files", "5", true, "int", "rotated log files kept"},
        {"control/socket", "run/control.sock", true, "string", "control socket of the CLI and tray"},
    };
    return k;
}

const DbConfig::Key *DbConfig::findKey(const QString &key)
{
    for (const Key &k : keys())
        if (key == QLatin1String(k.key))
            return &k;
    return nullptr;
}

bool DbConfig::validValue(const Key &k, const QString &v)
{
    const QString kind = QString::fromLatin1(k.kind);
    if (v.contains(u'\n') || v.contains(u'\r') || v.contains(u';'))
        return false;
    if (kind == QLatin1String("int")) {
        bool ok = false;
        const int n = v.trimmed().toInt(&ok);
        return ok && n >= 0;
    }
    if (kind == QLatin1String("bool"))
        return QStringList{"true", "false", "1", "0", "yes", "no", "on", "off"}.contains(v.trimmed().toLower());
    if (kind.startsWith(QLatin1String("enum:")))
        return kind.mid(5).split(u'|').contains(v.trimmed());
    return true;
}

QMap<QString, QString> DbConfig::rawValues(const QString &dataDir)
{
    QMap<QString, QString> out;
    for (const Key &k : keys())
        out.insert(QString::fromLatin1(k.key), QString::fromLatin1(k.def));
    const QString path = QDir(dataDir).absolutePath() + QStringLiteral("/obc-db.conf");
    if (!QFile::exists(path))
        return out;
    QSettings s(path, QSettings::IniFormat);
    for (const QString &key : s.allKeys()) {
        const QVariant v = s.value(key);
        out.insert(key, v.typeId() == QMetaType::QStringList ? v.toStringList().join(QStringLiteral(", ")) : v.toString());
    }
    return out;
}

bool DbConfig::writeValues(const QString &dataDir, const QMap<QString, QString> &values, QString *error)
{
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        const Key *k = findKey(it.key());
        if (!k) {
            *error = QStringLiteral("unknown key %1").arg(it.key());
            return false;
        }
        if (!validValue(*k, it.value())) {
            *error = QStringLiteral("invalid value for %1").arg(it.key());
            return false;
        }
    }
    const QString path = QDir(dataDir).absolutePath() + QStringLiteral("/obc-db.conf");
    QFile f(path);
    QList<QByteArray> lines;
    if (f.exists()) {
        if (!f.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot read obc-db.conf");
            return false;
        }
        lines = f.readAll().split('\n');
        f.close();
        if (!lines.isEmpty() && lines.last().isEmpty())
            lines.removeLast();
    }
    QMap<QString, QString> pending = values;
    QString section;
    // Inserts the keys of `section` that were not found, before line `at`.
    auto flush = [&](const QString &sec, int at) {
        int added = 0;
        for (auto it = pending.begin(); it != pending.end();) {
            if (it.key().section(u'/', 0, 0) == sec) {
                lines.insert(at + added++, (it.key().section(u'/', 1) + QStringLiteral(" = ") + it.value()).toUtf8());
                it = pending.erase(it);
            } else {
                ++it;
            }
        }
        return added;
    };
    for (int i = 0; i < lines.size(); ++i) {
        const QString t = QString::fromUtf8(lines[i]).trimmed();
        if (t.startsWith(u'[') && t.endsWith(u']')) {
            // keys of the previous section that were missing go at its end
            int at = i;
            while (at > 0 && QString::fromUtf8(lines[at - 1]).trimmed().isEmpty())
                --at;
            i += flush(section, at);
            section = t.mid(1, t.size() - 2).trimmed();
            continue;
        }
        if (t.isEmpty() || t.startsWith(u';') || t.startsWith(u'#'))
            continue;
        const int eq = int(t.indexOf(u'='));
        if (eq <= 0)
            continue;
        const QString key = section + u'/' + t.left(eq).trimmed();
        if (!pending.contains(key))
            continue;
        // keep the trailing comment and the column it starts at
        const QString raw = QString::fromUtf8(lines[i]);
        const int rawEq = int(raw.indexOf(u'='));
        const int sc = int(raw.indexOf(u';', rawEq));
        QString out = raw.left(rawEq + 1) + u' ' + pending.value(key);
        if (sc > 0) {
            const QString comment = raw.mid(sc);
            out = out.leftJustified(std::max<int>(int(out.size()) + 1, sc), u' ') + comment;
        }
        lines[i] = out.toUtf8();
        pending.remove(key);
    }
    flush(section, int(lines.size()));
    // sections that do not exist yet
    while (!pending.isEmpty()) {
        const QString sec = pending.firstKey().section(u'/', 0, 0);
        lines.append(QByteArray());
        lines.append(('[' + sec + ']').toUtf8());
        flush(sec, int(lines.size()));
    }
    const QString tmp = path + QStringLiteral(".tmp");
    QFile out(tmp);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("cannot write obc-db.conf");
        return false;
    }
    out.write(lines.join('\n') + '\n');
    out.close();
    platform::remove(path + QStringLiteral(".bak"));
    platform::rename(path, path + QStringLiteral(".bak"));
    if (!platform::rename(tmp, path)) {
        platform::rename(path + QStringLiteral(".bak"), path);
        *error = QStringLiteral("cannot replace obc-db.conf");
        return false;
    }
    platform::remove(path + QStringLiteral(".bak"));
    return true;
}

QString DbConfig::absoluteLogFile() const
{
    if (logFile == QLatin1String("-") || logFile == QLatin1String("journal"))
        return logFile;
    return QDir(dataDir).absoluteFilePath(logFile);
}

QByteArray DbConfig::templateText(const QString &serverName)
{
    QByteArray t = R"(; OBC Database configuration (specs/db/daemon.md §3). Every key has a default;
; an empty file is valid. Ports, addresses, the server name and storage.blob_dir
; need a restart. This file never contains passwords.

[server]
name = %NAME%                 ; CosNaming id clients resolve
listen = 0.0.0.0                   ; addresses to bind, comma list
naming_port = 19396
server_port = 19397
advertise =                        ; addresses put into IORs; empty = automatic
workers = 0                        ; 0 = number of cores
max_sessions = 0                   ; 0 = unlimited
orphan_timeout = 180               ; seconds
ping_interval = 61                 ; seconds
shutdown_grace = 10
allow_empty_passwords = false
hide_user_list = false
allow_remote_shutdown = false
unlock_policy = same-user          ; same-user | holder-only | gh
apply_group_defaults = true

[http]
listen = 127.0.0.1                 ; web UI + API; 0.0.0.0 to reach it from other machines
port = 19399
tls_cert =                         ; PEM files; both set = HTTPS only
tls_key =
session_hours = 12

[storage]
blob_dir = blobs
min_free_mb = 1000                 ; below this the server is read-only (storage.md §12)

[revisions]
keep = 3                           ; previous revisions kept per file (storage.md §6.1)
keep_days = 30                     ; ... and for this many days, whichever keeps more

[journal]
level = changes                    ; off | errors | warnings | changes | all

[log]
level = info                       ; error | warning | info | debug | trace
file = logs/obc-db.log             ; "-" = stderr only
max_size_mb = 20
keep_files = 5

[control]
socket = run/control.sock
)";
    t.replace("%NAME%", serverName.toUtf8());
    return t;
}

} // namespace obc::db
