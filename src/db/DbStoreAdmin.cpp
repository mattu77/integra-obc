// DbStore: rights (protocol.md P§7.3), user/group administration (P§13 tier
// C, web.md WEB§3.7) and the read helpers of the web interface (WEB§3).
#include "DbStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QLoggingCategory>
#include <QRandomGenerator>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringDecoder>
#include <QtEndian>

Q_DECLARE_LOGGING_CATEGORY(lcDbStore)

namespace obc::db {

namespace {

bool run(QSqlQuery &q, const char *what)
{
    if (q.exec())
        return true;
    qCWarning(lcDbStore) << what << q.lastError().text();
    return false;
}

bool bound(QSqlDatabase &d, const QString &sql, const QVariantList &binds, const char *what, int *rows = nullptr)
{
    QSqlQuery q(d);
    q.prepare(sql);
    for (const QVariant &v : binds)
        q.addBindValue(v);
    if (!run(q, what))
        return false;
    if (rows)
        *rows = q.numRowsAffected();
    return true;
}

QString fold(const QByteArray &b)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(b);
    return utf8.hasError() ? QString::fromLatin1(b).toCaseFolded() : s.toCaseFolded();
}

quint32 now()
{
    return quint32(QDateTime::currentSecsSinceEpoch());
}

QString tokenHash(const QString &secret)
{
    return QString::fromLatin1(QCryptographicHash::hash(secret.toUtf8(), QCryptographicHash::Sha256).toHex());
}

} // namespace

// --- rights (P§7.3) -------------------------------------------------------------------

int DbStore::accessClass(int userId, const DbNode &n) const
{
    if (n.owner == userId)
        return 0;
    const auto u = user(userId);
    const auto o = user(n.owner);
    if (u && o && u->group == o->group)
        return 1;
    return 2;
}

bool DbStore::mayRead(int userId, const DbNode &n) const
{
    if (isAdmin(userId))
        return true;
    return (n.access >> (4 * accessClass(userId, n))) & 0x1;
}

bool DbStore::mayWrite(int userId, const DbNode &n) const
{
    if (isAdmin(userId))
        return true;
    const auto u = user(userId);
    if (!u)
        return false;
    const int cls = accessClass(userId, n);
    return ((n.access >> (4 * cls)) & 0x2) && ((u->rights >> (4 * cls)) & 0x2);
}

bool DbStore::mayCreateIn(int userId, const DbNode &folder) const
{
    if (isAdmin(userId))
        return true;
    const auto u = user(userId);
    return u && (u->rights & 0x2) && mayWrite(userId, folder);
}

bool DbStore::ownerOrAdmin(int userId, const DbNode &n) const
{
    return n.owner == userId || isAdmin(userId);
}

// --- users and groups ---------------------------------------------------------------------

int DbStore::activeAdminCount() const
{
    int n = 0;
    for (const DbUser &u : users())
        n += u.group == 1 && u.active;
    return n;
}

int DbStore::addUser(const DbUser &uIn, const QByteArray &password, QString *error, int iterations)
{
    DbUser u = uIn;
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return 0;
    };
    if (u.nick.isEmpty() || u.nick.size() > 255)
        return fail(QStringLiteral("invalid nick name"));
    if (userByNick(u.nick))
        return fail(QStringLiteral("nick name already in use"));
    if (!group(u.group))
        return fail(QStringLiteral("no such group"));
    if (u.id < 0 || u.id > 32767)
        return fail(QStringLiteral("user id out of range (1-32767)"));
    if (u.id && user(u.id))
        return fail(QStringLiteral("user id already in use"));
    if (!u.id) {
        u.id = 2;
        while (user(u.id) && u.id < 32767)
            ++u.id;
        if (user(u.id))
            return fail(QStringLiteral("no free user id"));
    }
    const QString hash = password.isEmpty() ? QString() : hashPassword(password, iterations);
    const int state = password.isEmpty() ? (u.pwState == 2 ? 2 : 1) : 0;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        return bound(d,
                     QStringLiteral("INSERT INTO users(id, nick, full_name, pw_hash, pw_state, active, group_id, rights,"
                                    " created) VALUES(?,?,?,?,?,?,?,?,?)"),
                     {u.id, u.nick, u.fullName, hash, state, u.active ? 1 : 0, u.group, u.rights & 0x0FFF, now()}, "user add");
    }, false);
    if (!ok)
        return fail(QStringLiteral("cannot store the user"));
    loadCaches();
    return u.id;
}

bool DbStore::updateUser(const DbUser &u, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const auto old = user(u.id);
    if (!old)
        return fail(QStringLiteral("no such user"));
    if (u.nick.isEmpty() || u.nick.size() > 255)
        return fail(QStringLiteral("invalid nick name"));
    if (const auto other = userByNick(u.nick); other && other->id != u.id)
        return fail(QStringLiteral("nick name already in use"));
    if (!group(u.group))
        return fail(QStringLiteral("no such group"));
    if (u.id == 1 && (u.group != 1 || !u.active))
        return fail(QStringLiteral("the built-in Admin stays an active administrator"));
    if (old->group == 1 && old->active && (u.group != 1 || !u.active) && activeAdminCount() <= 1)
        return fail(QStringLiteral("the last active administrator cannot be removed"));
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        int rows = 0;
        return bound(d,
                     QStringLiteral("UPDATE users SET nick = ?, full_name = ?, group_id = ?, rights = ?, active = ?,"
                                    " pw_state = ? WHERE id = ?"),
                     {u.nick, u.fullName, u.group, u.rights & 0x0FFF, u.active ? 1 : 0, u.pwState, u.id}, "user update", &rows)
               && rows == 1;
    }, true);
    if (!ok)
        return fail(QStringLiteral("cannot store the user"));
    loadCaches();
    return true;
}

bool DbStore::clearPassword(int userId, int pwState)
{
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        int rows = 0;
        return bound(d, QStringLiteral("UPDATE users SET pw_hash = '', pw_state = ? WHERE id = ?"), {pwState, userId},
                     "password", &rows)
               && rows == 1;
    }, false);
    if (ok)
        loadCaches();
    return ok;
}

bool DbStore::deleteUser(int id, int newOwner, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    const auto u = user(id);
    if (!u)
        return fail(QStringLiteral("no such user"));
    if (id == 1)
        return fail(QStringLiteral("the built-in Admin cannot be deleted"));
    if (u->group == 1 && u->active && activeAdminCount() <= 1)
        return fail(QStringLiteral("the last active administrator cannot be deleted"));
    if (newOwner > 0 && (newOwner == id || !user(newOwner)))
        return fail(QStringLiteral("no such new owner"));
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        if (newOwner > 0 && !bound(d, QStringLiteral("UPDATE nodes SET owner = ?, tree_counter = tree_counter + 1 WHERE owner = ?"),
                                   {newOwner, id}, "owner"))
            return false;
        int rows = 0;
        return bound(d, QStringLiteral("DELETE FROM web_tokens WHERE user = ?"), {id}, "tokens")
               && bound(d, QStringLiteral("DELETE FROM users WHERE id = ?"), {id}, "user delete", &rows) && rows == 1;
    }, true);
    if (!ok)
        return fail(QStringLiteral("cannot delete the user"));
    loadCaches();
    return true;
}

bool DbStore::updateGroup(const DbGroup &g, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (!group(g.id))
        return fail(QStringLiteral("no such group"));
    if (g.name.isEmpty() || g.name.size() > 255)
        return fail(QStringLiteral("invalid group name"));
    for (const DbGroup &o : groups())
        if (o.id != g.id && fold(o.name) == fold(g.name))
            return fail(QStringLiteral("group name already in use"));
    if (g.id == 1 && !g.active)
        return fail(QStringLiteral("the Administrator group stays active"));
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        int rows = 0;
        return bound(d, QStringLiteral("UPDATE groups SET name = ?, active = ?, rights = ? WHERE id = ?"),
                     {g.name, g.active ? 1 : 0, g.rights & 0x0FFF, g.id}, "group update", &rows)
               && rows == 1;
    }, false);
    if (!ok)
        return fail(QStringLiteral("cannot store the group"));
    loadCaches();
    return true;
}

bool DbStore::deleteGroup(int id, int moveMembersTo, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (!group(id))
        return fail(QStringLiteral("no such group"));
    if (id == 1 || id == 9999)
        return fail(QStringLiteral("built-in groups cannot be deleted"));
    int members = 0;
    for (const DbUser &u : users())
        members += u.group == id;
    if (members && (moveMembersTo <= 0 || moveMembersTo == id || !group(moveMembersTo)))
        return fail(QStringLiteral("the group has members"));
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        int rows = 0;
        return (!members || bound(d, QStringLiteral("UPDATE users SET group_id = ? WHERE group_id = ?"), {moveMembersTo, id}, "members"))
               && bound(d, QStringLiteral("DELETE FROM groups WHERE id = ?"), {id}, "group delete", &rows) && rows == 1;
    }, true);
    if (!ok)
        return fail(QStringLiteral("cannot delete the group"));
    loadCaches();
    return true;
}

QHash<int, DbStore::LoginInfo> DbStore::loginInfo() const
{
    QHash<int, LoginInfo> out;
    QSqlQuery q(db());
    q.exec(QStringLiteral("SELECT id, last_login, last_host FROM users"));
    while (q.next())
        out.insert(q.value(0).toInt(), {quint32(q.value(1).toLongLong()), q.value(2).toString()});
    return out;
}

int DbStore::nodesOwnedBy(int userId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM nodes WHERE owner = ?"));
    q.addBindValue(userId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int DbStore::deleteUserSettings(int userId)
{
    const auto t = hqlTable("viz_UserSettings");
    if (!t)
        return 0;
    const int col = t->columnIndex("UserID");
    int n = 0;
    for (const DbHqlRow &r : hqlRows(t->id)) {
        const DbCell c = r.cells.value(col);
        if (c.isNull || c.bytes.size() < 2)
            continue;
        const int uid = c.bytes.size() >= 4 ? qFromLittleEndian<qint32>(c.bytes.constData())
                                            : qFromLittleEndian<qint16>(c.bytes.constData());
        if (uid == userId && deleteHqlRow(t->id, r.rowId))
            ++n;
    }
    return n;
}

// --- journal ------------------------------------------------------------------------------

QList<DbJournalEntry> DbStore::journalEntries(const DbJournalFilter &f) const
{
    QList<DbJournalEntry> out;
    QString sql = QStringLiteral("SELECT rowid, row_id, date, application, level, system_id, data FROM journal WHERE 1");
    QVariantList binds;
    if (f.from) {
        sql += QStringLiteral(" AND date >= ?");
        binds << f.from;
    }
    if (f.to) {
        sql += QStringLiteral(" AND date <= ?");
        binds << f.to;
    }
    if (f.level >= 0) {
        sql += QStringLiteral(" AND level = ?");
        binds << f.level;
    }
    if (!f.application.isNull()) {
        sql += QStringLiteral(" AND application = ?");
        binds << f.application.wire();
    }
    if (!f.object.isNull()) {
        sql += QStringLiteral(" AND system_id = ?");
        binds << f.object.wire();
    }
    if (f.before > 0) {
        sql += QStringLiteral(" AND rowid < ?");
        binds << f.before;
    }
    sql += QStringLiteral(" ORDER BY rowid DESC");
    QSqlQuery q(db());
    q.prepare(sql);
    for (const QVariant &v : binds)
        q.addBindValue(v);
    if (!q.exec())
        return out;
    const QString inc = f.contains.toCaseFolded(), exc = f.notContains.toCaseFolded();
    while (q.next()) {
        DbJournalEntry e;
        e.seq = q.value(0).toLongLong();
        e.rowId = GhUuid::fromWire(q.value(1).toByteArray());
        e.date = quint32(q.value(2).toLongLong());
        e.application = GhUuid::fromWire(q.value(3).toByteArray());
        e.level = q.value(4).toInt();
        e.systemId = GhUuid::fromWire(q.value(5).toByteArray());
        e.data = q.value(6).toByteArray();
        if (!inc.isEmpty() || !exc.isEmpty()) {
            const QString text = fold(e.data);
            if (!inc.isEmpty() && !text.contains(inc))
                continue;
            if (!exc.isEmpty() && text.contains(exc))
                continue;
        }
        out.append(e);
        if (f.limit > 0 && out.size() >= f.limit)
            break;
    }
    return out;
}

int DbStore::deleteJournal(const DbJournalFilter &fIn)
{
    DbJournalFilter f = fIn;
    f.limit = 0;
    const QList<DbJournalEntry> rows = journalEntries(f);
    if (rows.isEmpty())
        return 0;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("DELETE FROM journal WHERE rowid = ?"));
        for (const DbJournalEntry &e : rows) {
            q.addBindValue(e.seq);
            if (!run(q, "journal delete"))
                return false;
        }
        return true;
    }, false);
    return ok ? int(rows.size()) : 0;
}

// --- statistics and small lookups ------------------------------------------------------------

DbStats DbStore::stats() const
{
    DbStats s;
    QSqlQuery q(db());
    q.exec(QStringLiteral("SELECT kind, COUNT(*) FROM nodes GROUP BY kind"));
    while (q.next()) {
        const int k = q.value(0).toInt(), n = q.value(1).toInt();
        if (k == NodeFolder)
            s.folders = n;
        else if (k == NodeProject)
            s.projects = n;
        else if (k == NodeFile)
            s.files = n;
    }
    q.exec(QStringLiteral("SELECT n.type, COUNT(*), COALESCE(SUM(r.size), 0) FROM nodes n JOIN revisions r ON r.file = n.id"
                          " AND r.rev = n.rev WHERE n.kind = 3 GROUP BY n.type"));
    while (q.next()) {
        s.perType.insert(q.value(0).toInt(), {q.value(1).toInt(), q.value(2).toLongLong()});
        s.bytes += q.value(2).toLongLong();
    }
    q.exec(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(size), 0) FROM revisions"));
    if (q.next()) {
        s.revisions = q.value(0).toInt();
        s.revisionBytes = q.value(1).toLongLong();
    }
    q.exec(QStringLiteral("SELECT COUNT(*) FROM nodes WHERE checked_out_by != 0"));
    if (q.next())
        s.checkedOut = q.value(0).toInt();
    return s;
}

QHash<int, int> DbStore::keywordUsage() const
{
    QHash<int, int> out;
    QSqlQuery q(db());
    q.exec(QStringLiteral("SELECT keyword, COUNT(DISTINCT file) FROM file_keywords GROUP BY keyword"));
    while (q.next())
        out.insert(q.value(0).toInt(), q.value(1).toInt());
    return out;
}

QList<GhUuid> DbStore::filesWithKeyword(int keyword) const
{
    QList<GhUuid> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT DISTINCT file FROM file_keywords WHERE keyword = ?"));
    q.addBindValue(keyword);
    if (q.exec())
        while (q.next())
            out.append(GhUuid::fromWire(q.value(0).toByteArray()));
    return out;
}

bool DbStore::setNodeExpires(const GhUuid &node, quint32 expires)
{
    return writeTxn([&](QSqlDatabase &d) {
        int rows = 0;
        return bound(d, QStringLiteral("UPDATE nodes SET expires = ? WHERE id = ?"),
                     {expires ? QVariant(expires) : QVariant(QMetaType(QMetaType::LongLong)), node.wire()}, "expires", &rows)
               && rows == 1;
    }, false);
}

quint32 DbStore::nodeExpires(const GhUuid &node) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT expires FROM nodes WHERE id = ?"));
    q.addBindValue(node.wire());
    return q.exec() && q.next() ? quint32(q.value(0).toLongLong()) : 0;
}

QList<DbHqlRow> DbStore::addOnRows(const GhUuid &node) const
{
    QList<DbHqlRow> out;
    const auto t = hqlTable("sys_AddOn");
    if (!t)
        return out;
    const int col = t->columnIndex("SystemID");
    for (const DbHqlRow &r : hqlRows(t->id))
        if (!r.cells.value(col).isNull && r.cells.value(col).bytes == node.wire())
            out.append(r);
    return out;
}

QString DbStore::sqliteVersion() const
{
    QSqlQuery q(db());
    return q.exec(QStringLiteral("SELECT sqlite_version()")) && q.next() ? q.value(0).toString() : QString();
}

// --- API tokens (WEB§4.1) -----------------------------------------------------------------

QString DbStore::createToken(int userId, const QString &label, quint32 expires, DbToken *out)
{
    QByteArray raw(32, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(raw.data()), 8);
    const QString secret = QStringLiteral("obcdb_")
                           + QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    const QString hash = tokenHash(secret);
    DbToken t{hash.left(12), userId, now(), expires, label.left(200)};
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        return bound(d, QStringLiteral("INSERT INTO web_tokens(id, user, created, expires, label) VALUES(?,?,?,?,?)"),
                     {hash, userId, t.created, expires, t.label}, "token");
    }, false);
    if (!ok)
        return {};
    if (out)
        *out = t;
    return secret;
}

std::optional<DbToken> DbStore::tokenFor(const QString &secret) const
{
    if (!secret.startsWith(QLatin1String("obcdb_")))
        return std::nullopt;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT id, user, created, expires, label FROM web_tokens WHERE id = ?"));
    q.addBindValue(tokenHash(secret));
    if (!q.exec() || !q.next())
        return std::nullopt;
    DbToken t{q.value(0).toString().left(12), q.value(1).toInt(), quint32(q.value(2).toLongLong()),
              quint32(q.value(3).toLongLong()), q.value(4).toString()};
    if (t.expires && t.expires < now())
        return std::nullopt;
    if (!user(t.user))
        return std::nullopt;
    return t;
}

QList<DbToken> DbStore::tokens(int userId) const
{
    QList<DbToken> out;
    QSqlQuery q(db());
    q.prepare(userId ? QStringLiteral("SELECT id, user, created, expires, label FROM web_tokens WHERE user = ? ORDER BY created")
                     : QStringLiteral("SELECT id, user, created, expires, label FROM web_tokens ORDER BY created"));
    if (userId)
        q.addBindValue(userId);
    if (q.exec())
        while (q.next())
            out.append({q.value(0).toString().left(12), q.value(1).toInt(), quint32(q.value(2).toLongLong()),
                        quint32(q.value(3).toLongLong()), q.value(4).toString()});
    return out;
}

bool DbStore::deleteToken(const QString &id, int userId)
{
    if (id.size() != 12)
        return false;
    return writeTxn([&](QSqlDatabase &d) {
        int rows = 0;
        const QString like = id + QLatin1Char('%');
        const bool ok = userId ? bound(d, QStringLiteral("DELETE FROM web_tokens WHERE id LIKE ? AND user = ?"), {like, userId},
                                       "token delete", &rows)
                               : bound(d, QStringLiteral("DELETE FROM web_tokens WHERE id LIKE ?"), {like}, "token delete", &rows);
        return ok && rows == 1;
    }, false);
}

} // namespace obc::db
