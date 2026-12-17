// Read-only access to the files of an OBC Database store directory (the folder that holds
// meta.sqlite and blobs/): the blob of the current revision of every file, optionally of some
// object types only. The database is opened read-only and nothing in the store is written.
#pragma once

#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>

namespace obc::storero {

struct StoreFile {
    int type = 0;      // 48 SCENE, 50 GEOMETRY, 51 FONT, 148 BASE_FONT, …
    QString blobPath;  // <store>/blobs/<aa>/<bb>/<hash>.vdb
    QByteArray id;     // the file's id as the store keys it (16 bytes)
};

// The current blobs of the store at `dir`; `types` empty: every type. Empty with `error` set
// when the store cannot be read.
inline QList<StoreFile> currentFiles(const QString &dir, const QList<int> &types = {}, QString *error = nullptr)
{
    QList<StoreFile> out;
    const QString meta = QDir(dir).filePath(QStringLiteral("meta.sqlite"));
    if (!QFileInfo::exists(meta)) {
        if (error)
            *error = meta + QStringLiteral(": not found");
        return out;
    }
    const QString name = QStringLiteral("obc-store-readonly-%1").arg(quintptr(&out));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        // Read-only, and without creating a file in the store: while the database's own process
        // has it open (its -shm file is there) a plain read-only connection reads through the
        // write-ahead log; when it is closed, the file is read as it lies (immutable), which
        // makes SQLite create no -shm / -wal of its own.
        const bool live = QFileInfo::exists(meta + QStringLiteral("-shm"));
        db.setDatabaseName(QUrl::fromLocalFile(meta).toString(QUrl::FullyEncoded) + (live ? QStringLiteral("?mode=ro") : QStringLiteral("?immutable=1")));
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"));
        if (!db.open()) {
            if (error)
                *error = db.lastError().text();
        } else {
            QString sql = QStringLiteral("SELECT n.type, r.blob, n.id FROM nodes n JOIN revisions r ON r.file = n.id AND r.rev = n.rev");
            if (!types.isEmpty()) {
                QStringList list;
                for (const int t : types)
                    list << QString::number(t);
                sql += QStringLiteral(" WHERE n.type IN (%1)").arg(list.join(u','));
            }
            QSqlQuery q(db);
            if (!q.exec(sql)) {
                if (error)
                    *error = q.lastError().text();
            } else {
                const QDir blobs(QDir(dir).filePath(QStringLiteral("blobs")));
                while (q.next()) {
                    const QString hex = QString::fromLatin1(q.value(1).toByteArray().toHex());
                    if (hex.size() < 4)
                        continue;
                    out.append({q.value(0).toInt(), blobs.filePath(QStringLiteral("%1/%2/%3.vdb").arg(hex.mid(0, 2), hex.mid(2, 2), hex)), q.value(2).toByteArray()});
                }
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(name);
    return out;
}

} // namespace obc::storero
