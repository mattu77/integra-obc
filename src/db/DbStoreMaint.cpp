// DbStore: trash (specs/db/storage.md ST§4.3), maintenance helpers of the
// web interface's Maintenance page (web.md WEB§3.9) and of import-hub (ST§8.1).
#include "DbStore.h"

#include <QDataStream>
#include <QDateTime>
#include <QFile>
#include <QLoggingCategory>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringDecoder>

Q_DECLARE_LOGGING_CATEGORY(lcDbStore)

namespace obc::db {

namespace {

GhUuid toId(const QVariant &v)
{
    return GhUuid::fromWire(v.toByteArray());
}

quint32 nowSecs()
{
    return quint32(QDateTime::currentSecsSinceEpoch());
}

QVariant foldOrNull(const QByteArray &b)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(b);
    return utf8.hasError() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(s.toCaseFolded());
}

QList<DbLink> decodeLinks(const QByteArray &b, const GhUuid &file)
{
    QList<DbLink> out;
    QDataStream ds(b);
    quint32 n = 0;
    ds >> n;
    for (quint32 i = 0; i < n && ds.status() == QDataStream::Ok; ++i) {
        QByteArray folder, name;
        qint64 seq = 0;
        ds >> folder >> name >> seq;
        out.append({GhUuid::fromWire(folder), file, name, seq});
    }
    return out;
}

bool exec(QSqlQuery &q, const char *what)
{
    if (q.exec())
        return true;
    qCWarning(lcDbStore) << what << q.lastError().text();
    return false;
}

} // namespace

// --- trash (ST§4.3) ---------------------------------------------------------------------------

QList<DbTrashEntry> DbStore::trash() const
{
    QList<DbTrashEntry> out;
    QSqlQuery q(db());
    q.exec(QStringLiteral("SELECT t.file, t.type, t.name, t.owner, t.deleted, t.deleted_by, t.modified, t.rev, t.links,"
                          " (SELECT size FROM revisions r WHERE r.file = t.file AND r.rev = t.rev) FROM trash t"
                          " ORDER BY t.deleted DESC, t.name"));
    while (q.next()) {
        DbTrashEntry e;
        e.id = toId(q.value(0));
        e.type = q.value(1).toInt();
        e.name = q.value(2).toByteArray();
        e.owner = q.value(3).toInt();
        e.deleted = quint32(q.value(4).toLongLong());
        e.deletedBy = q.value(5).toInt();
        e.modified = quint32(q.value(6).toLongLong());
        e.rev = q.value(7).toInt();
        e.links = decodeLinks(q.value(8).toByteArray(), e.id);
        e.size = q.value(9).toLongLong();
        out.append(e);
    }
    return out;
}

int DbStore::trashCount() const
{
    QSqlQuery q(db());
    return q.exec(QStringLiteral("SELECT COUNT(*) FROM trash")) && q.next() ? q.value(0).toInt() : 0;
}

bool DbStore::inTrash(const GhUuid &file) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM trash WHERE file = ?"));
    q.addBindValue(file.wire());
    return q.exec() && q.next();
}

bool DbStore::restoreFromTrash(const GhUuid &file, const GhUuid &fallback, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    if (!writable())
        return fail(QStringLiteral("Server is read-only"));
    DbTrashEntry entry;
    for (const DbTrashEntry &e : trash())
        if (e.id == file)
            entry = e;
    if (entry.id.isNull())
        return fail(QStringLiteral("not in the trash"));
    if (node(file).valid())
        return fail(QStringLiteral("a file with this id exists again"));
    QList<DbLink> links;
    for (const DbLink &l : entry.links)
        if (node(l.folder).isContainer())
            links.append(l);
    if (links.isEmpty()) {
        if (!node(fallback).isContainer())
            return fail(QStringLiteral("none of the file's folders exists any more; choose a folder to restore it into"));
        DbLink l;
        l.folder = fallback;
        l.file = file;
        l.name = entry.links.isEmpty() ? entry.name : entry.links.first().name;
        links.append(l);
    }
    for (const DbLink &l : links)
        if (!fileByLinkName(l.folder, l.name, entry.type).isNull())
            return fail(QStringLiteral("\"%1\" of this type already exists in %2")
                            .arg(QString::fromUtf8(l.name), QString::fromUtf8(pathName(l.folder).value_or(QByteArray("/")))));
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO nodes(id, kind, type, name, name_fold, owner, access, created, modified,"
                                 " modified_by, expires, rev) SELECT file, 3, type, name, ?, owner, access, created, modified,"
                                 " modified_by, expires, rev FROM trash WHERE file = ?"));
        q.addBindValue(foldOrNull(entry.name));
        q.addBindValue(file.wire());
        if (!exec(q, "untrash node") || q.numRowsAffected() != 1)
            return false;
        for (const DbLink &l : links) {
            q.prepare(QStringLiteral("INSERT INTO links(folder, file, link_name, link_fold, seq)"
                                     " VALUES(?, ?, ?, ?, (SELECT COALESCE(MAX(seq), 0) + 1 FROM links))"));
            q.addBindValue(l.folder.wire());
            q.addBindValue(file.wire());
            q.addBindValue(l.name);
            q.addBindValue(foldOrNull(l.name));
            if (!exec(q, "untrash link"))
                return false;
        }
        q.prepare(QStringLiteral("SELECT keywords FROM trash WHERE file = ?"));
        q.addBindValue(file.wire());
        QStringList kw;
        if (q.exec() && q.next())
            kw = q.value(0).toString().split(u',', Qt::SkipEmptyParts);
        int pos = 0;
        for (const QString &k : kw) {
            if (!keyword(k.toInt()))
                continue; // keyword deleted meanwhile
            q.prepare(QStringLiteral("INSERT INTO file_keywords(file, pos, keyword) VALUES(?,?,?)"));
            q.addBindValue(file.wire());
            q.addBindValue(pos++);
            q.addBindValue(k.toInt());
            if (!exec(q, "untrash keyword"))
                return false;
        }
        q.prepare(QStringLiteral("DELETE FROM trash WHERE file = ?"));
        q.addBindValue(file.wire());
        return exec(q, "untrash");
    }, false);
    markSearchDirty(file);
    if (!ok)
        return fail(QStringLiteral("restore failed: %1").arg(lastError()));
    return true;
}

int DbStore::purgeTrash(const GhUuid &file, quint32 before)
{
    QList<GhUuid> ids;
    {
        QSqlQuery q(db());
        if (!file.isNull()) {
            q.prepare(QStringLiteral("SELECT file FROM trash WHERE file = ?"));
            q.addBindValue(file.wire());
        } else if (before) {
            q.prepare(QStringLiteral("SELECT file FROM trash WHERE deleted < ?"));
            q.addBindValue(qint64(before));
        } else {
            q.prepare(QStringLiteral("SELECT file FROM trash"));
        }
        if (q.exec())
            while (q.next())
                ids.append(toId(q.value(0)));
    }
    int count = 0;
    for (const GhUuid &id : ids) {
        const QList<QByteArray> blobs = blobsOf(id);
        const QString intent = writeIntent(blobs);
        const bool ok = writeTxn([&](QSqlDatabase &d) {
            QSqlQuery q(d);
            for (const char *sql : {"DELETE FROM units WHERE file = ?", "DELETE FROM refs WHERE file = ?",
                                    "DELETE FROM revisions WHERE file = ?", "DELETE FROM trash WHERE file = ?"}) {
                q.prepare(QString::fromLatin1(sql));
                q.addBindValue(id.wire());
                if (!exec(q, "purge"))
                    return false;
            }
            return true;
        }, false);
        if (ok) {
            ++count;
            unlinkUnusedBlobs(blobs);
        }
        if (!intent.isEmpty())
            QFile::remove(intent);
    }
    return count;
}

int DbStore::purgeExpiredTrash()
{
    if (m_config.keepDeletedDays <= 0)
        return purgeTrash(); // the trash was switched off: nothing is kept
    const quint32 cutoff = nowSecs() - quint32(m_config.keepDeletedDays) * 86400u;
    return purgeTrash({}, cutoff);
}

// --- maintenance (WEB§3.9) ----------------------------------------------------------------------

int DbStore::pruneAllRevisions()
{
    QList<GhUuid> files;
    {
        QSqlQuery q(db());
        q.exec(QStringLiteral("SELECT file FROM revisions GROUP BY file HAVING COUNT(*) > 1"));
        while (q.next())
            files.append(toId(q.value(0)));
    }
    int n = 0;
    for (const GhUuid &f : files)
        if (node(f).isFile())
            n += pruneRevisions(f);
    return n;
}

QList<QList<GhUuid>> DbStore::duplicateGroups() const
{
    QList<QList<GhUuid>> out;
    QSqlQuery q(db());
    // Same checksum (WEB§3.9). Not the size: the version history is outside the
    // checksum (V§7) and grows with every import, so two copies of one content
    // differ in size.
    q.exec(QStringLiteral("SELECT r.checksum, n.id FROM nodes n JOIN revisions r ON r.file = n.id AND r.rev = n.rev"
                          " WHERE n.kind = 3 AND r.checksum != 0 AND r.checksum IN (SELECT r2.checksum FROM nodes n2 JOIN revisions r2"
                          " ON r2.file = n2.id AND r2.rev = n2.rev WHERE n2.kind = 3 GROUP BY r2.checksum"
                          " HAVING COUNT(*) > 1) ORDER BY r.checksum, n.id"));
    qint64 lastSum = 0;
    while (q.next()) {
        const qint64 sum = q.value(0).toLongLong();
        if (out.isEmpty() || sum != lastSum)
            out.append(QList<GhUuid>());
        out.last().append(toId(q.value(1)));
        lastSum = sum;
    }
    out.removeIf([](const QList<GhUuid> &g) { return g.size() < 2; });
    return out;
}

QList<GhUuid> DbStore::expiredFiles(quint32 now) const
{
    QList<GhUuid> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT id FROM nodes WHERE expires IS NOT NULL AND expires > 0 AND expires <= ? ORDER BY expires"));
    q.addBindValue(qint64(now));
    if (q.exec())
        while (q.next())
            out.append(toId(q.value(0)));
    return out;
}

int DbStore::replaceReference(const GhUuid &file, const GhUuid &oldRef, const GhUuid &newRef, int user, QString *error)
{
    if (!writable()) {
        if (error)
            *error = QStringLiteral("Server is read-only");
        return 0;
    }
    const DbRevision cur = revision(file);
    if (!cur.valid() || !cur.refs.contains(oldRef))
        return 0;
    int newRev = 0;
    const quint32 now = nowSecs();
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("SELECT COALESCE(MAX(rev), 0) + 1 FROM revisions WHERE file = ?"));
        q.addBindValue(file.wire());
        if (!q.exec() || !q.next())
            return false;
        newRev = q.value(0).toInt();
        q.prepare(QStringLiteral("INSERT INTO revisions(file, rev, blob, size, checksum, original_checksum, written,"
                                 " written_by, module, unit_count, max_attr) SELECT file, ?, blob, size, checksum,"
                                 " original_checksum, ?, ?, 'replace-references', unit_count, max_attr FROM revisions"
                                 " WHERE file = ? AND rev = ?"));
        q.addBindValue(newRev);
        q.addBindValue(now);
        q.addBindValue(user);
        q.addBindValue(file.wire());
        q.addBindValue(cur.rev);
        if (!exec(q, "replace rev"))
            return false;
        q.prepare(QStringLiteral("INSERT INTO units(file, rev, idx, framed, size, fragments, offset, attrs) SELECT file, ?,"
                                 " idx, framed, size, fragments, offset, attrs FROM units WHERE file = ? AND rev = ?"));
        q.addBindValue(newRev);
        q.addBindValue(file.wire());
        q.addBindValue(cur.rev);
        if (!exec(q, "replace units"))
            return false;
        for (int i = 0; i < cur.refs.size(); ++i) {
            q.prepare(QStringLiteral("INSERT INTO refs(file, rev, pos, ref) VALUES(?,?,?,?)"));
            q.addBindValue(file.wire());
            q.addBindValue(newRev);
            q.addBindValue(i);
            q.addBindValue((cur.refs[i] == oldRef ? newRef : cur.refs[i]).wire());
            if (!exec(q, "replace refs"))
                return false;
        }
        q.prepare(QStringLiteral("UPDATE nodes SET rev = ?, modified = ?, modified_by = ?, tree_counter = tree_counter + 1"
                                 " WHERE id = ?"));
        q.addBindValue(newRev);
        q.addBindValue(now);
        q.addBindValue(user);
        q.addBindValue(file.wire());
        return exec(q, "replace node");
    }, false);
    markSearchDirty(file);
    if (!ok) {
        if (error)
            *error = QStringLiteral("cannot write the new revision: %1").arg(lastError());
        return 0;
    }
    pruneRevisions(file);
    return newRev;
}

bool DbStore::addKeywordWithId(int id, const QByteArray &text)
{
    if (id <= 0 || id > 0xFFFF || keyword(id) || keywordByText(text))
        return false;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO keywords(id, text) VALUES(?, ?)"));
        q.addBindValue(id);
        q.addBindValue(text);
        return exec(q, "keyword");
    });
    if (ok)
        loadCaches();
    return ok;
}

} // namespace obc::db
