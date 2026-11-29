#include "DbBackup.h"

#include "DbPlatform.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUuid>

#include <atomic>
#include <mutex>

Q_LOGGING_CATEGORY(lcDbBackup, "obc.db.backup")

namespace obc::db {

namespace {

std::mutex g_backupLock;
std::atomic<int> g_connSerial{0};

int pruneImpl(const QString &backupDir, int keep, QStringList *messages, bool backupRunning);

QString poolPath(const QString &pool, const QByteArray &id)
{
    const QString hex = QString::fromLatin1(id.toHex());
    return QStringLiteral("%1/%2/%3/%4.vdb").arg(pool, hex.mid(0, 2), hex.mid(2, 2), hex);
}

// Hard link when possible (same file system), else a copy; through a
// temporary name and a rename, so a crash never leaves a partial file at `dst`.
// Returns 1 linked, 2 copied, 0 failed.
int linkOrCopy(const QString &src, const QString &dst, QString *error)
{
    QDir().mkpath(QFileInfo(dst).absolutePath());
    const QString tmp = dst + QStringLiteral(".tmp");
    platform::remove(tmp);
    if (platform::hardLink(src, tmp)) {
        if (platform::rename(tmp, dst))
            return 1;
        platform::remove(tmp);
    }
    {
        QFile in(src);
        QFile out(tmp);
        if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) {
            *error = QStringLiteral("cannot copy %1 to %2: %3").arg(src, tmp, in.isOpen() ? out.errorString() : in.errorString());
            return 0;
        }
        QByteArray buf;
        while (!(buf = in.read(1 << 20)).isEmpty())
            if (out.write(buf) != buf.size()) {
                *error = QStringLiteral("cannot write %1: %2").arg(tmp, out.errorString());
                out.close();
                QFile::remove(tmp);
                return 0;
            }
        platform::syncFile(out);
    }
    if (!platform::rename(tmp, dst)) {
        platform::remove(tmp);
        *error = QStringLiteral("cannot rename %1").arg(tmp);
        return 0;
    }
    return 2;
}

struct ManifestEntry {
    QByteArray id;
    qint64 size = 0;
    quint64 checksum = 0;
};

QList<ManifestEntry> readManifest(const QString &path, bool *ok)
{
    QList<ManifestEntry> out;
    QFile f(path);
    *ok = f.open(QIODevice::ReadOnly);
    while (*ok && !f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QList<QByteArray> p = line.split(' ');
        ManifestEntry e;
        e.id = QByteArray::fromHex(p.value(0));
        e.size = p.value(1).toLongLong();
        e.checksum = p.value(2).toULongLong(nullptr, 16);
        if (e.id.size() != 16) {
            *ok = false;
            break;
        }
        out.append(e);
    }
    return out;
}

// A scoped SQLite connection to a file other than the store's.
struct SideDb {
    QString name;
    QSqlDatabase db;
    explicit SideDb(const QString &path)
    {
        name = QStringLiteral("obcdb-side-%1").arg(++g_connSerial);
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        db.open();
    }
    ~SideDb()
    {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
};

} // namespace

bool backupNow(DbStore &store, const QString &destDir, DbBackupResult *result, QString *error, DbProgress *progress)
{
    std::unique_lock busy(g_backupLock, std::try_to_lock);
    if (!busy.owns_lock()) {
        *error = QStringLiteral("a backup is already running");
        return false;
    }
    QElapsedTimer clock;
    clock.start();
    DbBackupResult r;
    // The [backup] keys are live (D§3): read them now, not at server start.
    const DbConfig cfg = DbConfig::load(store.config().dataDir);
    const QString base = destDir.isEmpty() ? cfg.absoluteBackupDir() : QDir(destDir).absolutePath();
    const QString pool = base + QStringLiteral("/blobs-pool");
    auto failed = [&](const QString &why) {
        *error = why;
        qCWarning(lcDbBackup).noquote() << "backup failed:" << why;
        store.journal(2, QByteArray("Backup failed: ") + why.toUtf8(), {}, 0, DbStore::serverApplicationId());
        return false;
    };
    if (!QDir().mkpath(pool))
        return failed(QStringLiteral("cannot create %1").arg(pool));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    r.id = now.toString(QStringLiteral("yyyyMMdd-HHmmss"));
    for (int n = 2; QFileInfo::exists(base + u'/' + r.id); ++n)
        r.id = now.toString(QStringLiteral("yyyyMMdd-HHmmss")) + QStringLiteral("-%1").arg(n);
    const QString part = base + QStringLiteral("/.") + r.id + QStringLiteral(".part");
    QDir(part).removeRecursively();
    if (!QDir().mkpath(part))
        return failed(QStringLiteral("cannot create %1").arg(part));
    struct Cleanup {
        QString dir;
        bool keep = false;
        ~Cleanup()
        {
            if (!keep)
                QDir(dir).removeRecursively();
        }
    } cleanup{part};

    // 1. Pin, then snapshot: no blob the snapshot lists can disappear until unpinned.
    store.pinBlobs();
    struct Unpin {
        DbStore &s;
        ~Unpin() { s.unpinBlobs(); }
    } unpin{store};
    if (progress)
        progress->progress(QStringLiteral("snapshot"), 0, 0);
    QString err;
    if (!store.snapshotMeta(part + QStringLiteral("/meta.sqlite"), &err))
        return failed(err);

    // 2. The blobs of the snapshot.
    QList<ManifestEntry> entries;
    {
        SideDb side(part + QStringLiteral("/meta.sqlite"));
        if (!side.db.isOpen())
            return failed(QStringLiteral("cannot open the snapshot: %1").arg(side.db.lastError().text()));
        QSqlQuery q(side.db);
        q.exec(QStringLiteral("SELECT blob, MAX(checksum) FROM revisions GROUP BY blob ORDER BY blob"));
        while (q.next())
            entries.append({q.value(0).toByteArray(), 0, quint64(q.value(1).toLongLong())});
        q.exec(QStringLiteral("SELECT COUNT(*) FROM nodes WHERE kind = 3"));
        r.files = q.next() ? q.value(0).toInt() : 0;
        q.exec(QStringLiteral("SELECT COUNT(*) FROM revisions"));
        r.revisions = q.next() ? q.value(0).toInt() : 0;
    }
    r.blobs = int(entries.size());
    int i = 0;
    for (ManifestEntry &e : entries) {
        if (progress) {
            if (progress->cancelled())
                return failed(QStringLiteral("cancelled"));
            progress->progress(QStringLiteral("blobs"), i, entries.size());
        }
        ++i;
        const QString src = store.blobPath(e.id);
        const QFileInfo si(src);
        if (!si.exists()) {
            r.warnings << QStringLiteral("blob %1 is missing in the data directory").arg(QString::fromLatin1(e.id.toHex()));
            continue;
        }
        e.size = si.size();
        r.bytes += e.size;
        const QString dst = poolPath(pool, e.id);
        const QFileInfo di(dst);
        if (di.exists() && di.size() == e.size) {
            ++r.reused;
            continue;
        }
        const int how = linkOrCopy(src, dst, &err);
        if (!how)
            return failed(err);
        ++(how == 1 ? r.linked : r.copied);
    }
    if (progress)
        progress->progress(QStringLiteral("blobs"), entries.size(), entries.size());

    // 3. MANIFEST, configuration, INFO.json; then the point becomes visible.
    {
        QSaveFile m(part + QStringLiteral("/MANIFEST"));
        if (!m.open(QIODevice::WriteOnly))
            return failed(QStringLiteral("cannot write the MANIFEST"));
        m.write("# obc-db restore point 1: <blob id> <size> <checksum>\n");
        for (const ManifestEntry &e : entries)
            if (e.size > 0 || QFileInfo::exists(poolPath(pool, e.id)))
                m.write(e.id.toHex() + ' ' + QByteArray::number(e.size) + ' '
                        + QByteArray::number(e.checksum, 16).rightJustified(16, '0') + '\n');
        if (!m.commit())
            return failed(QStringLiteral("cannot write the MANIFEST"));
    }
    QFile::copy(cfg.dataDir + QStringLiteral("/obc-db.conf"), part + QStringLiteral("/obc-db.conf"));
    r.ms = clock.elapsed();
    const QString verdict = r.warnings.isEmpty() ? QStringLiteral("ok") : QStringLiteral("warnings");
    {
        QJsonObject info{{QStringLiteral("format"), 1},
                         {QStringLiteral("time"), now.toString(Qt::ISODateWithMs)},
                         {QStringLiteral("instance"), store.instanceId()},
                         {QStringLiteral("files"), r.files},
                         {QStringLiteral("revisions"), r.revisions},
                         {QStringLiteral("blobs"), r.blobs},
                         {QStringLiteral("bytes"), r.bytes},
                         {QStringLiteral("copied"), r.copied},
                         {QStringLiteral("linked"), r.linked},
                         {QStringLiteral("reused"), r.reused},
                         {QStringLiteral("ms"), r.ms},
                         {QStringLiteral("result"), verdict},
                         {QStringLiteral("warnings"), QJsonArray::fromStringList(r.warnings)}};
        QSaveFile f(part + QStringLiteral("/INFO.json"));
        if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(info).toJson()) < 0 || !f.commit())
            return failed(QStringLiteral("cannot write INFO.json"));
    }
    platform::syncPath(part, true);
    r.path = base + u'/' + r.id;
    if (!platform::rename(part, r.path))
        return failed(QStringLiteral("cannot rename %1 to %2").arg(part, r.path));
    cleanup.keep = true;
    platform::syncPath(base, true);
    r.pruned = pruneImpl(base, cfg.backupKeep, nullptr, false); // this thread holds the backup lock
    qCInfo(lcDbBackup).noquote() << QStringLiteral("restore point %1: %2 files, %3 blobs (%4 copied, %5 linked, %6 already kept), %7 ms")
                                        .arg(r.path).arg(r.files).arg(r.blobs).arg(r.copied).arg(r.linked).arg(r.reused).arg(r.ms);
    store.journal(r.warnings.isEmpty() ? 0 : 1,
                  QStringLiteral("Backup %1: %2 files, %3 blobs, %4 MB%5")
                      .arg(r.id)
                      .arg(r.files)
                      .arg(r.blobs)
                      .arg(double(r.bytes) / 1048576.0, 0, 'f', 1)
                      .arg(r.warnings.isEmpty() ? QString() : QStringLiteral(", %1 warning(s)").arg(r.warnings.size()))
                      .toUtf8(),
                  {}, 0, DbStore::serverApplicationId());
    if (!cfg.backupCommand.isEmpty()) {
        const bool started = QProcess::startDetached(cfg.absolutePath(cfg.backupCommand), {r.path});
        if (!started)
            r.warnings << QStringLiteral("backup.command %1 could not be started").arg(cfg.backupCommand);
    }
    if (result)
        *result = r;
    return true;
}

QList<DbRestorePoint> listRestorePoints(const QString &backupDir)
{
    QList<DbRestorePoint> out;
    const QDir base(backupDir);
    for (const QFileInfo &fi : base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed)) {
        if (fi.fileName().startsWith(u'.') || fi.fileName() == QLatin1String("blobs-pool"))
            continue;
        QFile f(fi.absoluteFilePath() + QStringLiteral("/INFO.json"));
        if (!f.open(QIODevice::ReadOnly) || !QFileInfo::exists(fi.absoluteFilePath() + QStringLiteral("/MANIFEST")))
            continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        DbRestorePoint p;
        p.id = fi.fileName();
        p.path = fi.absoluteFilePath();
        p.time = QDateTime::fromString(o.value(QStringLiteral("time")).toString(), Qt::ISODateWithMs).toMSecsSinceEpoch();
        p.files = o.value(QStringLiteral("files")).toInt();
        p.blobs = o.value(QStringLiteral("blobs")).toInt();
        p.bytes = qint64(o.value(QStringLiteral("bytes")).toDouble());
        p.result = o.value(QStringLiteral("result")).toString();
        p.instance = o.value(QStringLiteral("instance")).toString();
        out.append(p);
    }
    return out;
}

int pruneRestorePoints(const QString &backupDir, int keep, QStringList *messages)
{
    // A backup being written lists its blobs only at the end: never prune the pool while one runs.
    std::unique_lock busy(g_backupLock, std::try_to_lock);
    return pruneImpl(backupDir, keep, messages, !busy.owns_lock());
}

namespace {
int pruneImpl(const QString &backupDir, int keep, QStringList *messages, bool backupRunning)
{
    const QList<DbRestorePoint> points = listRestorePoints(backupDir);
    int removed = 0;
    for (int i = std::max(1, keep); i < points.size(); ++i) {
        if (QDir(points[i].path).removeRecursively()) {
            ++removed;
            if (messages)
                *messages << QStringLiteral("removed restore point %1").arg(points[i].id);
        }
    }
    // Pool blobs no remaining restore point lists.
    QSet<QString> listed;
    for (const DbRestorePoint &p : listRestorePoints(backupDir)) {
        bool ok = false;
        for (const ManifestEntry &e : readManifest(p.path + QStringLiteral("/MANIFEST"), &ok))
            listed.insert(QString::fromLatin1(e.id.toHex()));
        if (!ok)
            return removed; // an unreadable manifest: keep the whole pool
    }
    if (!backupRunning) {
        QDirIterator it(backupDir + QStringLiteral("/blobs-pool"), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString hex = it.fileName().left(32);
            if (!listed.contains(hex))
                platform::remove(path);
        }
    }
    return removed;
}
} // namespace

bool restoreToNewDir(const QString &pointPath, const QString &newDirIn, DbCheckReport *check, QString *error, DbProgress *progress)
{
    const QString point = QDir(pointPath).absolutePath();
    const QString newDir = QDir(newDirIn).absolutePath();
    if (!QFileInfo::exists(point + QStringLiteral("/meta.sqlite"))) {
        *error = QStringLiteral("%1 is not a restore point (no meta.sqlite)").arg(point);
        return false;
    }
    if (QFileInfo::exists(newDir) && !QDir(newDir).isEmpty()) {
        *error = QStringLiteral("%1 exists and is not empty (restore builds a new data directory)").arg(newDir);
        return false;
    }
    bool ok = false;
    const QList<ManifestEntry> entries = readManifest(point + QStringLiteral("/MANIFEST"), &ok);
    if (!ok) {
        *error = QStringLiteral("cannot read %1/MANIFEST").arg(point);
        return false;
    }
    const QString pool = QFileInfo(point).absolutePath() + QStringLiteral("/blobs-pool");
    QDir d;
    for (const char *sub : {"", "/blobs", "/staging", "/backups", "/exports", "/logs", "/run"})
        if (!d.mkpath(newDir + QString::fromLatin1(sub))) {
            *error = QStringLiteral("cannot create %1%2").arg(newDir, QString::fromLatin1(sub));
            return false;
        }
    QFile::setPermissions(newDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    if (!QFile::copy(point + QStringLiteral("/meta.sqlite"), newDir + QStringLiteral("/meta.sqlite"))) {
        *error = QStringLiteral("cannot copy meta.sqlite");
        return false;
    }
    QFile::setPermissions(newDir + QStringLiteral("/meta.sqlite"), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (QFileInfo::exists(point + QStringLiteral("/obc-db.conf"))) {
        QFile::copy(point + QStringLiteral("/obc-db.conf"), newDir + QStringLiteral("/obc-db.conf"));
        QFile::setPermissions(newDir + QStringLiteral("/obc-db.conf"), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        // The new directory holds its own blobs (an absolute blob_dir would be the old instance's).
        if (QDir::isAbsolutePath(DbConfig::load(newDir).blobDir)) {
            QString e;
            DbConfig::writeValues(newDir, {{QStringLiteral("storage/blob_dir"), QStringLiteral("blobs")}}, &e);
        }
    } else {
        QFile conf(newDir + QStringLiteral("/obc-db.conf"));
        if (conf.open(QIODevice::WriteOnly))
            conf.write(DbConfig::templateText(QStringLiteral("VizDbServer")));
    }
    const DbConfig cfg = DbConfig::load(newDir);
    const QString instance = QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QFile inst(newDir + QStringLiteral("/INSTANCE"));
        if (!inst.open(QIODevice::WriteOnly) || inst.write(instance.toLatin1() + " obcdb-store 1\n") < 0) {
            *error = QStringLiteral("cannot write INSTANCE");
            return false;
        }
    }
    {
        SideDb side(newDir + QStringLiteral("/meta.sqlite"));
        QSqlQuery q(side.db);
        q.prepare(QStringLiteral("UPDATE meta SET value = ? WHERE key = 'instance'"));
        q.addBindValue(instance);
        if (!q.exec()) {
            *error = QStringLiteral("cannot update the instance id: %1").arg(q.lastError().text());
            return false;
        }
    }
    int i = 0;
    for (const ManifestEntry &e : entries) {
        if (progress) {
            if (progress->cancelled()) {
                *error = QStringLiteral("cancelled");
                return false;
            }
            progress->progress(QStringLiteral("blobs"), i, entries.size());
        }
        ++i;
        const QString src = poolPath(pool, e.id);
        const QFileInfo si(src);
        if (!si.exists() || si.size() != e.size) {
            *error = QStringLiteral("blob %1 is missing or has the wrong size in %2").arg(QString::fromLatin1(e.id.toHex()), pool);
            return false;
        }
        const QString hex = QString::fromLatin1(e.id.toHex());
        const QString dst = QStringLiteral("%1/%2/%3/%4.vdb").arg(cfg.absoluteBlobDir(), hex.mid(0, 2), hex.mid(2, 2), hex);
        QString err;
        if (!linkOrCopy(src, dst, &err)) {
            *error = err;
            return false;
        }
    }
    platform::syncPath(newDir, true);
    if (progress)
        progress->progress(QStringLiteral("check"), entries.size(), entries.size());
    // ST§6.3: the check runs on the restored copy.
    DbStore st;
    QString err;
    if (!st.open(cfg, &err)) {
        *error = QStringLiteral("the restored directory does not open: %1").arg(err);
        return false;
    }
    const DbCheckReport rep = st.check(false);
    if (check)
        *check = rep;
    st.journal(0, QStringLiteral("Restored from restore point %1").arg(QFileInfo(point).fileName()).toUtf8(), {}, 0,
               DbStore::serverApplicationId());
    return true;
}

// --- schedule (D§3 backup.schedule) ---------------------------------------------------------------

namespace {
bool parseHm(const QString &s, int *h, int *m)
{
    const QStringList p = s.split(u':');
    bool a = false, b = false;
    if (p.size() != 2)
        return false;
    *h = p[0].toInt(&a);
    *m = p[1].toInt(&b);
    return a && b && *h >= 0 && *h < 24 && *m >= 0 && *m < 60;
}
int dayOfWeek(const QString &d)
{
    static const char *names[] = {"mon", "tue", "wed", "thu", "fri", "sat", "sun"};
    const QString l = d.toLower();
    for (int i = 0; i < 7; ++i)
        if (l.size() >= 3 && QString::fromLatin1(names[i]).startsWith(l.left(3)))
            return i + 1;
    return 0;
}
} // namespace

bool validBackupSchedule(const QString &schedule)
{
    const QString s = schedule.trimmed().toLower();
    return s.isEmpty() || s == QLatin1String("off") || nextScheduledBackup(s, QDateTime::currentDateTime()).isValid();
}

QDateTime nextScheduledBackup(const QString &schedule, const QDateTime &after)
{
    const QStringList p = schedule.trimmed().toLower().split(u' ', Qt::SkipEmptyParts);
    if (p.isEmpty() || p[0] == QLatin1String("off"))
        return {};
    if (p[0] == QLatin1String("hourly") && p.size() == 1) {
        QDateTime t = after;
        t.setTime(QTime(after.time().hour(), 0));
        return t.addSecs(3600);
    }
    int h = 0, m = 0;
    if (p[0] == QLatin1String("daily") && p.size() == 2 && parseHm(p[1], &h, &m)) {
        QDateTime t(after.date(), QTime(h, m), after.timeZone());
        return t > after ? t : t.addDays(1);
    }
    if (p[0] == QLatin1String("weekly") && p.size() == 3 && parseHm(p[2], &h, &m)) {
        const int dow = dayOfWeek(p[1]);
        if (!dow)
            return {};
        QDateTime t(after.date(), QTime(h, m), after.timeZone());
        t = t.addDays((dow - after.date().dayOfWeek() + 7) % 7);
        return t > after ? t : t.addDays(7);
    }
    return {};
}

} // namespace obc::db
