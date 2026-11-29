// Backup and restore (specs/db/storage.md ST§6.2, §6.3).
//
// A restore point is `<backup.dir>/<YYYYMMDD-HHMMSS>/` with
//   meta.sqlite   a consistent copy taken while the server runs (VACUUM INTO)
//   MANIFEST      "<blob id hex> <size> <V§7 checksum hex>" per blob of that copy
//   obc-db.conf   the configuration at that time
//   INFO.json     time, instance, counts, result
// and the blobs themselves in `<backup.dir>/blobs-pool/<b0>/<b1>/<id>.vdb`,
// shared by all restore points (blobs are immutable, so each backup only adds
// new content; hard links when the pool is on the same file system).
#pragma once

#include "DbJobs.h"
#include "DbStore.h"

#include <QString>

namespace obc::db {

struct DbBackupResult {
    QString id;    // restore point name (YYYYMMDD-HHMMSS)
    QString path;  // its directory
    int files = 0, revisions = 0, blobs = 0;
    int copied = 0, linked = 0, reused = 0; // blobs copied / hard-linked / already in the pool
    qint64 bytes = 0;  // bytes of the blobs the point lists
    qint64 ms = 0;
    int pruned = 0;    // older restore points removed (backup.keep)
    QStringList warnings;
};

struct DbRestorePoint {
    QString id, path;
    qint64 time = 0; // ms since epoch (UTC)
    int files = 0, blobs = 0;
    qint64 bytes = 0;
    QString result;  // ok | warnings | incomplete
    QString instance;
};

// Online backup of a (possibly running) store. `destDir` empty = backup.dir.
// Applies backup.keep, journals the result, runs backup.command afterwards.
bool backupNow(DbStore &store, const QString &destDir, DbBackupResult *result, QString *error, DbProgress *progress = nullptr);

// Restore points under `backupDir`, newest first.
QList<DbRestorePoint> listRestorePoints(const QString &backupDir);
// Removes the oldest points beyond `keep` and pool blobs no remaining MANIFEST lists.
int pruneRestorePoints(const QString &backupDir, int keep, QStringList *messages = nullptr);

// ST§6.3: builds a complete new data directory from a restore point (new
// instance uuid), then runs the integrity check on it.
bool restoreToNewDir(const QString &pointPath, const QString &newDir, DbCheckReport *check, QString *error,
                     DbProgress *progress = nullptr);

// "off" | "hourly" | "daily HH:MM" | "weekly <day> HH:MM": the next run after
// `after` (local time), or an invalid QDateTime for off / unparsable.
QDateTime nextScheduledBackup(const QString &schedule, const QDateTime &after);
bool validBackupSchedule(const QString &schedule);

} // namespace obc::db
