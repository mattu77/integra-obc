// OBC Database configuration (`<data>/obc-db.conf`, specs/db/daemon.md D§3).
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

namespace obc::db {

struct DbConfig {
    QString dataDir;

    // [server]
    QString serverName = QStringLiteral("VizDbServer");
    QStringList listen{QStringLiteral("0.0.0.0")};
    quint16 namingPort = 19396;
    quint16 serverPort = 19397;
    QStringList advertise;
    int workers = 0;
    int maxSessions = 0;
    int orphanTimeout = 180;
    int pingInterval = 61;
    int shutdownGrace = 10;
    bool allowEmptyPasswords = false;
    bool hideUserList = false;
    bool allowRemoteShutdown = false;
    QString unlockPolicy = QStringLiteral("same-user");
    bool applyGroupDefaults = true;

    // [http] (web.md WEB§2, daemon.md D§3)
    QStringList httpListen{QStringLiteral("127.0.0.1")};
    quint16 httpPort = 19399;
    QString tlsCert;
    QString tlsKey;
    int sessionHours = 12;
    QStringList corsOrigins;
    QString localUser = QStringLiteral("Admin"); // WEB§4.2 one-time local login

    // [storage]
    QString blobDir = QStringLiteral("blobs");
    int minFreeMb = 1000;
    int keepDeletedDays = 7; // ST§4.3 trash (0 = deleted files are gone at once, as in GH)

    // [revisions] (ST§6.1)
    int revisionsKeep = 3;
    int revisionsKeepDays = 30;

    // [backup] (ST§6.2)
    QString backupDir = QStringLiteral("backups");
    QString backupSchedule = QStringLiteral("off"); // off | hourly | daily HH:MM | weekly <day> HH:MM
    int backupKeep = 7;
    bool backupOnShutdown = false;
    QString backupCommand;

    // [journal]
    QString journalLevel = QStringLiteral("changes");
    int journalKeepDays = 90;

    // [log]
    QString logLevel = QStringLiteral("info");
    QString logFile = QStringLiteral("logs/obc-db.log");
    int logMaxSizeMb = 20;
    int logKeepFiles = 5;

    // [control] (D§4.3)
    QString controlSocket = QStringLiteral("run/control.sock");

    QStringList warnings; // unknown keys etc.

    // Reads `<dataDir>/obc-db.conf` (a missing or empty file is valid).
    static DbConfig load(const QString &dataDir);
    // ST§2 default: $OBC_DB_DATA, else $XDG_DATA_HOME/obc-db (platform default).
    static QString defaultDataDir();
    // The commented configuration file `init` writes (every key at its default).
    static QByteArray templateText(const QString &serverName);
    QString absoluteBlobDir() const;
    QString absoluteLogFile() const;
    QString absoluteControlSocket() const;
    QString absoluteBackupDir() const;
    QString absolutePath(const QString &p) const; // relative to dataDir

    // Every key of D§3: default, whether a change needs a restart, kind
    // ("int", "bool", "string", "list", "enum:a|b|c"), one line of help.
    struct Key {
        const char *key; // "section/name"
        const char *def;
        bool restart;
        const char *kind;
        const char *help;
    };
    static const QList<Key> &keys();
    static const Key *findKey(const QString &key);
    // The raw text value of every key as the file has it (defaults otherwise).
    static QMap<QString, QString> rawValues(const QString &dataDir);
    // Writes `values` ("section/name" -> text) into `<dataDir>/obc-db.conf`,
    // keeping comments, order and unknown keys; values are validated by kind.
    static bool writeValues(const QString &dataDir, const QMap<QString, QString> &values, QString *error);
    static bool validValue(const Key &k, const QString &value);
};

} // namespace obc::db
