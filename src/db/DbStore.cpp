#include "DbStore.h"

#include "DbPlatform.h"
#include "codec/AssetId.h"
#include "codec/VdbFile.h"
#include "gh/Cdr.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringDecoder>
#include <QFileInfo>
#include <QCoreApplication>
#include <QDirIterator>
#include <QStorageInfo>
#include <QElapsedTimer>
#include <QTimeZone>
#include <QUuid>
#include <QThread>
#include <QtEndian>

#include <atomic>
#include <cstdio>
#include <list>
#include <unordered_map>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcDbStore, "obc.db.store")

using obc::gh::hubText;

namespace obc::db {

namespace {

constexpr int kSchemaVersion = 2; // 2: trash table (DB4)

QVariant idOrNull(const GhUuid &u)
{
    return u.isNull() ? QVariant(QMetaType(QMetaType::QByteArray)) : QVariant(u.wire());
}

GhUuid toId(const QVariant &v)
{
    return GhUuid::fromWire(v.toByteArray());
}

quint32 nowSecs()
{
    return quint32(QDateTime::currentSecsSinceEpoch());
}

QString foldName(const QByteArray &b)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(b);
    if (utf8.hasError())
        return {};
    return s.toCaseFolded();
}

QVariant foldOrNull(const QByteArray &b)
{
    const QString f = foldName(b);
    return f.isNull() ? QVariant(QMetaType(QMetaType::QString)) : QVariant(f);
}

// Deterministic ids for HQL tables/columns that GH ids are not known for
// (P§10.3: "server-generated once, stored"; ours are the same on every
// instance, which answers DB-Q8 conservatively).
GhUuid derivedId(const QByteArray &what)
{
    return GhUuid::fromWire(QCryptographicHash::hash("obc-db:" + what, QCryptographicHash::Md5));
}

GhUuid hexId(const char *hex)
{
    return GhUuid::fromWire(QByteArray::fromHex(hex));
}

struct ColDef {
    const char *name;
    int type;
    int width;
    const char *idHex; // nullptr = derived
};

struct TableDef {
    const char *name;
    const char *idHex;
    QList<ColDef> cols;
};

// P§10.3. viz_UserSettings and sys_Journal carry this hub's ids (vectors 030, 215).
const QList<TableDef> &builtinTables()
{
    static const QList<TableDef> t = {
        {"viz_UserSettings", "49ae23abd3f42747b494c0cb2eb58fdc",
         {{"UserID", 1, 2, "f6be1a7dc77e07439d01c3ce27f0814d"},
          {"Application", 5, 0, "0fb44bc1f0812a41831b6545617fb58b"},
          {"DateTime", 7, 4, "8dcec3a795b05c44a23fa322b2f813bf"},
          {"CategoryID", 1, 2, "331e35dae4bb914c89f46a8ea93ea932"},
          {"Value", 5, 0, "163c6488638dcb409b176ff4aa9f2b0a"}}},
        {"sys_Journal", "10a29914618d9f438f58892f7a8b4127",
         {{"Date", 7, 4, "e530fd78911fb04db3e332f96474ae57"},
          {"ApplicationID", 6, 16, "91c6d27265a6ff4e884c7193b360880a"},
          {"AlertLevel", 1, 2, "f30b5de8f37da64a88d7225bb2014b8c"},
          {"SystemID", 6, 16, "c13609c824bcf6479098099512330cb3"},
          {"Data", 5, 0, "6611ea46d6076a468cb69ccfc2f60388"}}},
        {"sys_Application", nullptr, {{"ApplicationID", 6, 16, nullptr}, {"Name", 5, 0, nullptr}}},
        {"sys_Alert", nullptr,
         {{"Level", 1, 2, nullptr},
          {"ApplicationID", 6, 16, nullptr},
          {"Subject", 5, 0, nullptr},
          {"Description", 5, 0, nullptr},
          {"CollectForMinutes", 1, 4, nullptr},
          {"EmailAccount", 5, 0, nullptr}}},
        {"sys_AddOn", nullptr, {{"SystemID", 6, 16, nullptr}, {"Data", 5, 0, nullptr}}},
        {"sys_AddOn_Template", nullptr,
         {{"Name", 5, 0, nullptr},
          {"SortID", 1, 4, nullptr},
          {"StageID", 1, 4, nullptr},
          {"TypeID", 1, 4, nullptr},
          {"ModifiedBy", 1, 4, nullptr},
          {"ModifiedAt", 7, 4, nullptr},
          {"Data", 5, 0, nullptr},
          {"GroupID", 6, 16, nullptr}}},
        {"sys_AddOn_Template_GroupInfo", nullptr,
         {{"GroupID", 6, 16, nullptr},
          {"GroupName", 5, 0, nullptr},
          {"GroupSortID", 1, 4, nullptr},
          {"ParentID", 6, 16, nullptr}}},
    };
    return t;
}

GhUuid tableIdOf(const TableDef &t)
{
    return t.idHex ? hexId(t.idHex) : derivedId(QByteArray("table:") + t.name);
}

GhUuid columnIdOf(const TableDef &t, const ColDef &c)
{
    if (c.idHex) {
        QByteArray h(c.idHex);
        h.replace(' ', "");
        return hexId(h.constData());
    }
    return derivedId(QByteArray("column:") + t.name + '.' + c.name);
}

// The virtual SYSTEM_TREE_NODES table of the HQL VIEW forms (P§10.3).
DbHqlTable treeNodesTable()
{
    DbHqlTable t;
    t.name = "SYSTEM_TREE_NODES";
    t.id = derivedId("table:SYSTEM_TREE_NODES");
    t.system = true;
    t.virtualTable = true;
    const QList<QPair<const char *, QPair<int, int>>> cols = {
        {"SystemID", {6, 16}}, {"Name", {5, 0}},     {"Type", {1, 2}},    {"Owner", {1, 2}},
        {"Access", {1, 2}},    {"Created", {7, 4}}, {"Modified", {7, 4}}};
    for (const auto &c : cols)
        t.columns.append({derivedId(QByteArray("column:SYSTEM_TREE_NODES.") + c.first), c.first, c.second.first, c.second.second});
    return t;
}

QByteArray encodeCells(const QList<DbCell> &cells)
{
    QByteArray out;
    for (const DbCell &c : cells) {
        char len[4];
        qToLittleEndian<quint32>(c.isNull ? 0xFFFFFFFFu : quint32(c.bytes.size()), len);
        out.append(len, 4);
        if (!c.isNull)
            out.append(c.bytes);
    }
    return out;
}

QList<DbCell> decodeCells(const QByteArray &b)
{
    QList<DbCell> out;
    qsizetype pos = 0;
    while (pos + 4 <= b.size()) {
        const quint32 len = qFromLittleEndian<quint32>(b.constData() + pos);
        pos += 4;
        DbCell c;
        if (len != 0xFFFFFFFFu) {
            c.isNull = false;
            c.bytes = b.mid(pos, len);
            pos += len;
        }
        out.append(c);
    }
    return out;
}

QByteArray encodeAttrs(const QList<DbAttr> &attrs)
{
    QByteArray out;
    char b[4];
    qToLittleEndian<quint16>(quint16(attrs.size()), b);
    out.append(b, 2);
    for (const DbAttr &a : attrs) {
        qToLittleEndian<quint16>(a.key, b);
        out.append(b, 2);
        qToLittleEndian<quint32>(quint32(a.value.size()), b);
        out.append(b, 4);
        out.append(a.value);
    }
    return out;
}

QList<DbAttr> decodeAttrs(const QByteArray &b)
{
    QList<DbAttr> out;
    if (b.size() < 2)
        return out;
    const int n = qFromLittleEndian<quint16>(b.constData());
    qsizetype pos = 2;
    for (int i = 0; i < n && pos + 6 <= b.size(); ++i) {
        DbAttr a;
        a.key = qFromLittleEndian<quint16>(b.constData() + pos);
        const quint32 len = qFromLittleEndian<quint32>(b.constData() + pos + 2);
        pos += 6;
        a.value = b.mid(pos, len);
        pos += len;
        out.append(a);
    }
    return out;
}

// ST§4.3 trash (schema 2): the node row of a deleted file plus its links and
// keywords; its revisions/units/refs rows stay where they are.
const char kTrashTable[] = "CREATE TABLE trash(file BLOB PRIMARY KEY, deleted INTEGER, deleted_by INTEGER, type INTEGER,"
                           " name BLOB, owner INTEGER, access INTEGER, created INTEGER, modified INTEGER,"
                           " modified_by INTEGER, expires INTEGER, rev INTEGER, links BLOB, keywords BLOB)";

const char *kSchema[] = {
    "CREATE TABLE meta(key TEXT PRIMARY KEY, value)",
    "CREATE TABLE nodes(id BLOB PRIMARY KEY, kind INTEGER, type INTEGER, name BLOB, name_fold TEXT,"
    " parent BLOB REFERENCES nodes(id), owner INTEGER, access INTEGER, created INTEGER, modified INTEGER,"
    " modified_by INTEGER, checked_out_by INTEGER DEFAULT 0, expires INTEGER, tree_counter INTEGER DEFAULT 0,"
    " rev INTEGER, system INTEGER DEFAULT 0)",
    "CREATE INDEX nodes_parent ON nodes(parent)",
    "CREATE TABLE links(folder BLOB REFERENCES nodes(id), file BLOB REFERENCES nodes(id), link_name BLOB,"
    " link_fold TEXT, seq INTEGER, PRIMARY KEY(folder, file))",
    "CREATE UNIQUE INDEX links_name ON links(folder, link_name, file)",
    "CREATE INDEX links_file ON links(file)",
    "CREATE INDEX links_folder_seq ON links(folder, seq)",
    "CREATE TABLE revisions(file BLOB, rev INTEGER, blob BLOB, size INTEGER, checksum INTEGER,"
    " original_checksum BLOB, written INTEGER, written_by INTEGER, module TEXT, unit_count INTEGER,"
    " max_attr INTEGER, PRIMARY KEY(file, rev))",
    "CREATE INDEX revisions_blob ON revisions(blob)",
    "CREATE INDEX revisions_checksum ON revisions(checksum)",
    "CREATE TABLE units(file BLOB, rev INTEGER, idx INTEGER, framed INTEGER, size INTEGER, fragments INTEGER,"
    " offset INTEGER, attrs BLOB, PRIMARY KEY(file, rev, idx))",
    "CREATE TABLE refs(file BLOB, rev INTEGER, pos INTEGER, ref BLOB, PRIMARY KEY(file, rev, pos))",
    "CREATE INDEX refs_by_target ON refs(ref)",
    "CREATE TABLE keywords(id INTEGER PRIMARY KEY, text BLOB UNIQUE)",
    "CREATE TABLE file_keywords(file BLOB, pos INTEGER, keyword INTEGER, PRIMARY KEY(file, pos))",
    "CREATE INDEX file_keywords_kw ON file_keywords(keyword)",
    "CREATE TABLE object_types(id INTEGER PRIMARY KEY, name TEXT UNIQUE, flag INTEGER, default_folder BLOB)",
    "CREATE TABLE users(id INTEGER PRIMARY KEY, nick BLOB UNIQUE, full_name BLOB, pw_hash TEXT, pw_state INTEGER,"
    " active INTEGER, group_id INTEGER, rights INTEGER, created INTEGER, last_login INTEGER, last_host TEXT)",
    "CREATE INDEX users_nick ON users(nick)",
    "CREATE TABLE groups(id INTEGER PRIMARY KEY, name BLOB UNIQUE, active INTEGER, rights INTEGER)",
    "CREATE TABLE hql_tables(id BLOB PRIMARY KEY, name TEXT UNIQUE, system INTEGER)",
    // `width` (byte width of int columns) is an OBC addition to ST§3.
    "CREATE TABLE hql_columns(table_id BLOB, pos INTEGER, id BLOB, name TEXT, type INTEGER, width INTEGER,"
    " PRIMARY KEY(table_id, pos))",
    "CREATE TABLE hql_rows(table_id BLOB, row_id BLOB PRIMARY KEY, cells BLOB, created INTEGER, locked_by INTEGER)",
    "CREATE INDEX hql_rows_table ON hql_rows(table_id)",
    "CREATE TABLE journal(row_id BLOB PRIMARY KEY, date INTEGER, application BLOB, level INTEGER, system_id BLOB,"
    " data BLOB)",
    "CREATE INDEX journal_date ON journal(date)",
    "CREATE TABLE web_tokens(id TEXT PRIMARY KEY, user INTEGER, created INTEGER, expires INTEGER, label TEXT)",
    kTrashTable,
};

bool execOk(QSqlQuery &q, const char *what)
{
    if (q.exec())
        return true;
    qCWarning(lcDbStore) << what << q.lastError().text();
    return false;
}

} // namespace

// --- blob file handles (ST§11: bounded LRU of open descriptors) ----------------

struct DbStore::BlobFiles {
    struct Handle {
        QFile file;
        std::mutex lock; // only for platforms without pread
    };
    std::mutex lock;
    std::list<QByteArray> lru;
    std::unordered_map<std::string, std::pair<std::shared_ptr<Handle>, std::list<QByteArray>::iterator>> open;
    size_t limit = 256;

    std::shared_ptr<Handle> get(const QByteArray &blobId, const QString &path)
    {
        std::lock_guard g(lock);
        const std::string key = blobId.toStdString();
        auto it = open.find(key);
        if (it != open.end()) {
            lru.splice(lru.begin(), lru, it->second.second);
            return it->second.first;
        }
        auto h = std::make_shared<Handle>();
        h->file.setFileName(path);
        if (!platform::openShared(h->file)) // a blob stays deletable while it is being read
            return {};
        lru.push_front(blobId);
        open.emplace(key, std::make_pair(h, lru.begin()));
        while (open.size() > limit) {
            open.erase(lru.back().toStdString());
            lru.pop_back();
        }
        return h;
    }
    void forget(const QByteArray &blobId)
    {
        std::lock_guard g(lock);
        auto it = open.find(blobId.toStdString());
        if (it != open.end()) {
            lru.erase(it->second.second);
            open.erase(it);
        }
    }
};

// --- connections -------------------------------------------------------------

namespace {

struct ThreadConnections {
    QStringList names;
    ~ThreadConnections()
    {
        for (const QString &n : names) {
            {
                QSqlDatabase d = QSqlDatabase::database(n, false);
                if (d.isValid())
                    d.close();
            }
            QSqlDatabase::removeDatabase(n);
        }
    }
};
thread_local ThreadConnections t_connections;
std::atomic<int> g_storeSerial{0};

} // namespace

DbStore::DbStore()
    : m_blobs(std::make_unique<BlobFiles>())
{
    m_connPrefix = QStringLiteral("obcdb-%1-").arg(++g_storeSerial);
}

DbStore::~DbStore()
{
    // Only this thread's connection can be closed here; the others are
    // removed when their threads end.
    const QString name = m_connPrefix + QString::number(quintptr(QThread::currentThreadId()));
    if (t_connections.names.contains(name)) {
        {
            QSqlDatabase d = QSqlDatabase::database(name, false);
            if (d.isValid())
                d.close();
        }
        QSqlDatabase::removeDatabase(name);
        t_connections.names.removeAll(name);
    }
}

QSqlDatabase DbStore::db() const
{
    const QString name = m_connPrefix + QString::number(quintptr(QThread::currentThreadId()));
    if (t_connections.names.contains(name))
        return QSqlDatabase::database(name, false);
    QSqlDatabase d = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    d.setDatabaseName(m_dbPath);
    d.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=10000"));
    if (!d.open())
        qCWarning(lcDbStore) << "cannot open" << m_dbPath << d.lastError().text();
    QSqlQuery q(d);
    q.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    q.exec(QStringLiteral("PRAGMA synchronous=FULL"));
    // ST§11 (warm cache): reads through a shared memory map instead of each
    // connection's small page cache (2 MB default; a pool page was ~4x slower).
    q.exec(QStringLiteral("PRAGMA mmap_size=268435456"));
    q.exec(QStringLiteral("PRAGMA cache_size=-16384"));
    q.exec(QStringLiteral("PRAGMA foreign_keys=OFF")); // integrity is kept by the store (deletes in order)
    t_connections.names.append(name);
    return d;
}

QString DbStore::lastError() const
{
    return db().lastError().text();
}

bool DbStore::writeTxn(const std::function<bool(QSqlDatabase &)> &fn, bool tree) const
{
    std::lock_guard g(m_write);
    struct Bump {
        const DbStore *s;
        bool on;
        ~Bump()
        {
            if (!on)
                return;
            ++s->m_generation;
            std::lock_guard g(s->m_searchLock);
            s->m_searchFull = true; // any change that is not file-scoped rebuilds the index
        }
    } bump{this, tree};
    QSqlDatabase d = db();
    if (!d.transaction()) {
        qCWarning(lcDbStore) << "begin failed" << d.lastError().text();
        return false;
    }
    if (!fn(d)) {
        d.rollback();
        return false;
    }
    if (!d.commit()) {
        qCWarning(lcDbStore) << "commit failed" << d.lastError().text();
        d.rollback();
        return false;
    }
    return true;
}

// --- init / open -----------------------------------------------------------------

QString DbStore::hashPassword(const QByteArray &password, int iterations)
{
    QByteArray salt(16, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(salt.data()), 4);
    const QByteArray key = QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password, salt, iterations, 32);
    return QStringLiteral("pbkdf2-sha256$%1$%2$%3")
        .arg(iterations)
        .arg(QString::fromLatin1(salt.toBase64()), QString::fromLatin1(key.toBase64()));
}

bool DbStore::initDataDir(const QString &dirIn, DbInitOptions &opt, QString *error)
{
    const QString dir = QDir(dirIn).absolutePath();
    QDir d(dir);
    if (QFile::exists(d.filePath(QStringLiteral("meta.sqlite"))) || QFile::exists(d.filePath(QStringLiteral("INSTANCE")))) {
        *error = QStringLiteral("%1 already holds an OBC Database instance").arg(dir);
        return false;
    }
    QDir().mkpath(dir);
    for (const char *sub : {"blobs", "staging", "backups", "exports", "logs", "run"})
        if (!d.mkpath(QString::fromLatin1(sub))) {
            *error = QStringLiteral("cannot create %1/%2").arg(dir, QString::fromLatin1(sub));
            return false;
        }
    QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    {
        QFile conf(d.filePath(QStringLiteral("obc-db.conf")));
        if (!conf.exists() && (!conf.open(QIODevice::WriteOnly) || conf.write(DbConfig::templateText(opt.serverName)) < 0)) {
            *error = QStringLiteral("cannot write obc-db.conf");
            return false;
        }
    }
    const QString instance = QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        QFile inst(d.filePath(QStringLiteral("INSTANCE")));
        if (!inst.open(QIODevice::WriteOnly)) {
            *error = QStringLiteral("cannot write INSTANCE");
            return false;
        }
        inst.write(instance.toLatin1() + " obcdb-store 1\n");
    }
    DbStore s;
    s.m_dbPath = d.filePath(QStringLiteral("meta.sqlite"));
    QSqlDatabase db = s.db();
    if (!db.isOpen()) {
        *error = QStringLiteral("cannot create meta.sqlite: %1").arg(db.lastError().text());
        return false;
    }
    {
        QSqlQuery q(db);
        q.exec(QStringLiteral("PRAGMA page_size=8192"));
    }
    if (opt.adminPassword.isEmpty()) {
        QByteArray pw;
        static const char alphabet[] = "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        for (int i = 0; i < 16; ++i)
            pw += alphabet[QRandomGenerator::system()->bounded(int(sizeof(alphabet) - 1))];
        opt.adminPassword = pw;
        opt.generatedPassword = pw;
    }
    const GhUuid root = !opt.rootId.isNull() ? opt.rootId
                        : opt.fixture       ? GhUuid::parse(QStringLiteral("<C14F9B0C-635F-4FCA-BFEEE5EF2126B6EE>"))
                                            : GhUuid::createRandom();
    // The fixture's Fonts folder has the id the captured vectors use as a pool cursor (038).
    const GhUuid fonts = !opt.fontsId.isNull() ? opt.fontsId
                         : opt.fixture         ? GhUuid::parse(QStringLiteral("<FF92D55B-674C-B345-99CE8F9756473B0F>"))
                                               : GhUuid::createRandom();
    const quint32 now = nowSecs();
    const QString adminHash = hashPassword(opt.adminPassword, opt.pbkdf2Iterations);
    const bool ok = s.writeTxn([&](QSqlDatabase &dd) {
        QSqlQuery q(dd);
        for (const char *stmt : kSchema)
            if (!q.exec(QString::fromLatin1(stmt))) {
                *error = QStringLiteral("schema: %1 (%2)").arg(q.lastError().text(), QString::fromLatin1(stmt));
                return false;
            }
        auto meta = [&](const char *k, const QVariant &v) {
            q.prepare(QStringLiteral("INSERT INTO meta(key, value) VALUES(?, ?)"));
            q.addBindValue(QString::fromLatin1(k));
            q.addBindValue(v);
            return execOk(q, "meta");
        };
        meta("schema_version", kSchemaVersion);
        meta("instance", instance);
        meta("root_id", root.wire());
        meta("fonts_id", fonts.wire());
        meta("created", now);
        meta("server_name", opt.serverName);
        auto node = [&](const GhUuid &id, int kind, int type, const QByteArray &name, const GhUuid &parent, bool system) {
            q.prepare(QStringLiteral("INSERT INTO nodes(id, kind, type, name, name_fold, parent, owner, access, created,"
                                     " modified, modified_by, rev, system) VALUES(?,?,?,?,?,?,1,4095,?,0,1,0,?)"));
            q.addBindValue(id.wire());
            q.addBindValue(kind);
            q.addBindValue(type);
            q.addBindValue(name);
            q.addBindValue(foldOrNull(name));
            q.addBindValue(idOrNull(parent));
            q.addBindValue(now);
            q.addBindValue(system ? 1 : 0);
            return execOk(q, "node");
        };
        if (!node(root, NodeProject, 2, "data", {}, true) || !node(fonts, NodeFolder, 1, "Fonts", root, true))
            return false;
        if (opt.fixture
            && !node(GhUuid::parse(QStringLiteral("<958EAA59-123F-9C42-B2C8387181BDA316>")), NodeFolder, 1,
                     "vizartist-qt-test", root, false))
            return false;
        auto group = [&](int id, const char *name, int rights) {
            q.prepare(QStringLiteral("INSERT INTO groups(id, name, active, rights) VALUES(?,?,1,?)"));
            q.addBindValue(id);
            q.addBindValue(QByteArray(name));
            q.addBindValue(rights);
            return execOk(q, "group");
        };
        auto user = [&](int id, const char *nick, const char *full, const QString &hash, int state, bool active,
                        int groupId, int rights) {
            q.prepare(QStringLiteral("INSERT INTO users(id, nick, full_name, pw_hash, pw_state, active, group_id, rights,"
                                     " created) VALUES(?,?,?,?,?,?,?,?,?)"));
            q.addBindValue(id);
            q.addBindValue(QByteArray(nick));
            q.addBindValue(QByteArray(full));
            q.addBindValue(hash);
            q.addBindValue(state);
            q.addBindValue(active ? 1 : 0);
            q.addBindValue(groupId);
            q.addBindValue(rights);
            q.addBindValue(now);
            return execOk(q, "user");
        };
        if (!group(1, "Administrator", 0x0FFF) || !group(9999, "Guest", 0x0FFF)
            || !user(1, "Admin", "Administrator", adminHash, 0, true, 1, 0x0FFF)
            || !user(9999, "Guest", "Default-User", QString(), 1, false, 9999, 0x0DFF))
            return false;
        const QList<QPair<int, const char *>> types = {{1, "Folder"},  {2, "Project"},    {47, "MATERIAL"},
                                                       {48, "SCENE"},  {49, "IMAGE"},     {50, "GEOM"},
                                                       {51, "FONT"},   {148, "BASE_FONT"}, {274, "MATERIAL_DEFINITION"},
                                                       {319, "FONT_FILE"}, {321, "FONT_FACE"}};
        for (const auto &t : types) {
            const bool font = t.first == 51 || t.first == 148 || t.first == 319 || t.first == 321;
            q.prepare(QStringLiteral("INSERT INTO object_types(id, name, flag, default_folder) VALUES(?,?,0,?)"));
            q.addBindValue(t.first);
            q.addBindValue(QString::fromLatin1(t.second));
            q.addBindValue(font ? QVariant(fonts.wire()) : QVariant(QMetaType(QMetaType::QByteArray)));
            if (!execOk(q, "type"))
                return false;
        }
        for (const TableDef &t : builtinTables()) {
            const GhUuid tid = tableIdOf(t);
            q.prepare(QStringLiteral("INSERT INTO hql_tables(id, name, system) VALUES(?,?,?)"));
            q.addBindValue(tid.wire());
            q.addBindValue(QString::fromLatin1(t.name));
            q.addBindValue(QByteArray(t.name).startsWith("sys_") ? 1 : 0);
            if (!execOk(q, "table"))
                return false;
            for (int i = 0; i < t.cols.size(); ++i) {
                q.prepare(QStringLiteral("INSERT INTO hql_columns(table_id, pos, id, name, type, width) VALUES(?,?,?,?,?,?)"));
                q.addBindValue(tid.wire());
                q.addBindValue(i);
                q.addBindValue(columnIdOf(t, t.cols[i]).wire());
                q.addBindValue(QString::fromLatin1(t.cols[i].name));
                q.addBindValue(t.cols[i].type);
                q.addBindValue(t.cols[i].width);
                if (!execOk(q, "column"))
                    return false;
            }
        }
        return true;
    });
    if (!ok && error->isEmpty())
        *error = QStringLiteral("cannot initialise meta.sqlite: %1").arg(db.lastError().text());
    return ok;
}

namespace {
bool execBound(QSqlDatabase &d, const QString &sql, const QVariantList &binds, const char *what, bool oneRow);
} // namespace

bool DbStore::open(const DbConfig &config, QString *error)
{
    m_config = config;
    QDir d(config.dataDir);
    m_dbPath = d.filePath(QStringLiteral("meta.sqlite"));
    QFile inst(d.filePath(QStringLiteral("INSTANCE")));
    if (!QFile::exists(m_dbPath) || !inst.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1 is not an OBC Database data directory (run obc-db init)").arg(config.dataDir);
        return false;
    }
    const QList<QByteArray> parts = inst.readLine().trimmed().split(' ');
    m_instance = QString::fromLatin1(parts.value(0));
    if (parts.value(1) != "obcdb-store" || parts.value(2) != "1") {
        *error = QStringLiteral("unsupported storage format in %1/INSTANCE").arg(config.dataDir);
        return false;
    }
    QSqlDatabase db = this->db();
    if (!db.isOpen()) {
        *error = QStringLiteral("cannot open meta.sqlite: %1").arg(db.lastError().text());
        return false;
    }
    QSqlQuery q(db);
    q.exec(QStringLiteral("SELECT key, value FROM meta"));
    int version = 0;
    while (q.next()) {
        const QString k = q.value(0).toString();
        if (k == QLatin1String("root_id"))
            m_root = toId(q.value(1));
        else if (k == QLatin1String("fonts_id"))
            m_fonts = toId(q.value(1));
        else if (k == QLatin1String("schema_version"))
            version = q.value(1).toInt();
    }
    if (version > 0 && version < kSchemaVersion && !m_root.isNull()) {
        if (!migrate(version, error))
            return false;
        version = kSchemaVersion;
    }
    if (version != kSchemaVersion || m_root.isNull()) {
        *error = QStringLiteral("meta.sqlite: schema version %1 not supported").arg(version);
        return false;
    }
    m_minFreeMb = config.minFreeMb;
    d.mkpath(config.blobDir);
    // Repair: OBC Database up to 0.1.5 stored AddObjectType(0, name) literally as type id 0,
    // which ExistObjectTypeName reports as "absent" (0), so the name could never be used
    // (P§8.8: 0 = allocate). Such a type gets the first free allocated id, and files
    // written with type 0 follow it.
    {
        QSqlQuery z(db);
        z.exec(QStringLiteral("SELECT name FROM object_types WHERE id = 0"));
        if (z.next()) {
            const QString name = z.value(0).toString();
            int next = kFirstAllocatedType;
            QSqlQuery f(db);
            for (;; ++next) {
                f.prepare(QStringLiteral("SELECT 1 FROM object_types WHERE id = ?"));
                f.addBindValue(next);
                if (!f.exec() || !f.next() || next >= 32767)
                    break;
            }
            const bool ok = writeTxn([&](QSqlDatabase &w) {
                return execBound(w, QStringLiteral("UPDATE object_types SET id = ? WHERE id = 0"), {next}, "objecttype", true)
                    && execBound(w, QStringLiteral("UPDATE nodes SET type = ? WHERE type = 0 AND kind = 3"), {next},
                                 "objecttype", false);
            });
            qCInfo(lcDbStore).noquote() << QStringLiteral("object type %1 moved from id 0 to %2%3").arg(name).arg(next).arg(ok ? QString() : QStringLiteral(" FAILED"));
        }
    }
    loadCaches();
    // ST§4.1: blobs of interrupted commits are removed (named by their intent
    // files), then the staging files of interrupted writes are discarded.
    m_recovered = recover();
    QDir staging(d.filePath(QStringLiteral("staging")));
    if (staging.exists())
        staging.removeRecursively();
    d.mkpath(QStringLiteral("staging"));
    m_open = true;
    return true;
}

// ST§3 schema migrations: a copy of meta.sqlite first
// (`<backup.dir>/pre-migrate-<v>.sqlite`), then one transaction.
bool DbStore::migrate(int from, QString *error)
{
    const QString backupDir = m_config.absoluteBackupDir();
    QDir().mkpath(backupDir);
    const QString copy = QStringLiteral("%1/pre-migrate-%2.sqlite").arg(backupDir).arg(from);
    QFile::remove(copy);
    if (!snapshotMeta(copy, error))
        return false;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        if (from < 2 && !q.exec(QString::fromLatin1(kTrashTable)))
            return false;
        q.prepare(QStringLiteral("UPDATE meta SET value = ? WHERE key = 'schema_version'"));
        q.addBindValue(kSchemaVersion);
        return execOk(q, "migrate");
    });
    if (!ok) {
        *error = QStringLiteral("meta.sqlite: migration from schema %1 failed: %2").arg(from).arg(db().lastError().text());
        return false;
    }
    qCInfo(lcDbStore) << "meta.sqlite migrated from schema" << from << "to" << kSchemaVersion << "(copy in" << copy << ")";
    return true;
}

bool DbStore::snapshotMeta(const QString &path, QString *error) const
{
    QSqlQuery q(db());
    QString lit = path;
    lit.replace(u'\'', QStringLiteral("''"));
    if (!q.exec(QStringLiteral("VACUUM INTO '%1'").arg(lit))) {
        if (error)
            *error = QStringLiteral("cannot copy meta.sqlite to %1: %2").arg(path, q.lastError().text());
        return false;
    }
    return true;
}

void DbStore::loadCaches()
{
    QSqlDatabase d = db();
    QMap<int, DbUser> users;
    QMap<int, DbGroup> groups;
    QMap<int, DbObjectType> types;
    QMap<int, DbKeyword> keywords;
    QSqlQuery q(d);
    q.exec(QStringLiteral("SELECT id, nick, full_name, pw_hash, pw_state, active, group_id, rights FROM users"));
    while (q.next()) {
        DbUser u;
        u.id = q.value(0).toInt();
        u.nick = q.value(1).toByteArray();
        u.fullName = q.value(2).toByteArray();
        u.pwHash = q.value(3).toString();
        u.pwState = q.value(4).toInt();
        u.active = q.value(5).toInt() != 0;
        u.group = q.value(6).toInt();
        u.rights = q.value(7).toInt();
        users.insert(u.id, u);
    }
    q.exec(QStringLiteral("SELECT id, name, active, rights FROM groups"));
    while (q.next())
        groups.insert(q.value(0).toInt(), {q.value(0).toInt(), q.value(1).toByteArray(), q.value(2).toInt() != 0, q.value(3).toInt()});
    q.exec(QStringLiteral("SELECT id, name, flag, default_folder FROM object_types"));
    while (q.next())
        types.insert(q.value(0).toInt(), {q.value(0).toInt(), q.value(1).toByteArray(), q.value(2).toInt(), toId(q.value(3))});
    q.exec(QStringLiteral("SELECT id, text FROM keywords"));
    while (q.next())
        keywords.insert(q.value(0).toInt(), {q.value(0).toInt(), q.value(1).toByteArray()});
    {
        std::unique_lock g(m_cacheLock);
        m_users = users;
        m_groups = groups;
        m_types = types;
        m_keywords = keywords;
    }
    loadHqlTables();
}

void DbStore::loadHqlTables()
{
    QSqlDatabase d = db();
    QList<DbHqlTable> tables;
    QSqlQuery q(d);
    q.exec(QStringLiteral("SELECT id, name, system FROM hql_tables"));
    while (q.next()) {
        DbHqlTable t;
        t.id = toId(q.value(0));
        t.name = q.value(1).toString().toUtf8();
        t.system = q.value(2).toInt() != 0;
        tables.append(t);
    }
    for (DbHqlTable &t : tables) {
        QSqlQuery c(d);
        c.prepare(QStringLiteral("SELECT id, name, type, width FROM hql_columns WHERE table_id = ? ORDER BY pos"));
        c.addBindValue(t.id.wire());
        c.exec();
        while (c.next())
            t.columns.append({toId(c.value(0)), c.value(1).toString().toUtf8(), c.value(2).toInt(), c.value(3).toInt()});
    }
    tables.append(treeNodesTable());
    std::unique_lock g(m_cacheLock);
    m_tables = tables;
}

// --- cached getters ----------------------------------------------------------------

QList<DbUser> DbStore::users() const
{
    std::shared_lock g(m_cacheLock);
    return m_users.values();
}

std::optional<DbUser> DbStore::user(int id) const
{
    std::shared_lock g(m_cacheLock);
    auto it = m_users.constFind(id);
    if (it == m_users.cend())
        return std::nullopt;
    return *it;
}

std::optional<DbUser> DbStore::userByNick(const QByteArray &nick) const
{
    std::shared_lock g(m_cacheLock);
    for (const DbUser &u : m_users)
        if (u.nick == nick)
            return u;
    const QString f = foldName(nick);
    for (const DbUser &u : m_users)
        if (!f.isEmpty() && foldName(u.nick) == f)
            return u;
    return std::nullopt;
}

QList<DbGroup> DbStore::groups() const
{
    std::shared_lock g(m_cacheLock);
    return m_groups.values();
}

std::optional<DbGroup> DbStore::group(int id) const
{
    std::shared_lock g(m_cacheLock);
    auto it = m_groups.constFind(id);
    if (it == m_groups.cend())
        return std::nullopt;
    return *it;
}

QList<DbObjectType> DbStore::objectTypes() const
{
    std::shared_lock g(m_cacheLock);
    return m_types.values();
}

std::optional<DbObjectType> DbStore::objectType(int id) const
{
    std::shared_lock g(m_cacheLock);
    auto it = m_types.constFind(id);
    if (it == m_types.cend())
        return std::nullopt;
    return *it;
}

QList<DbKeyword> DbStore::keywords() const
{
    std::shared_lock g(m_cacheLock);
    return m_keywords.values();
}

std::optional<DbKeyword> DbStore::keyword(int id) const
{
    std::shared_lock g(m_cacheLock);
    auto it = m_keywords.constFind(id);
    if (it == m_keywords.cend())
        return std::nullopt;
    return *it;
}

std::optional<DbKeyword> DbStore::keywordByText(const QByteArray &text) const
{
    std::shared_lock g(m_cacheLock);
    for (const DbKeyword &k : m_keywords)
        if (k.text == text)
            return k;
    return std::nullopt;
}

QList<DbHqlTable> DbStore::hqlTables() const
{
    std::shared_lock g(m_cacheLock);
    return m_tables;
}

std::optional<DbHqlTable> DbStore::hqlTable(const QByteArray &name) const
{
    std::shared_lock g(m_cacheLock);
    for (const DbHqlTable &t : m_tables)
        if (t.name.compare(name, Qt::CaseInsensitive) == 0)
            return t;
    return std::nullopt;
}

std::optional<DbHqlTable> DbStore::hqlTableById(const GhUuid &id) const
{
    std::shared_lock g(m_cacheLock);
    for (const DbHqlTable &t : m_tables)
        if (t.id == id)
            return t;
    return std::nullopt;
}

bool DbStore::isAdmin(int userId) const
{
    const auto u = user(userId);
    return u && u->group == 1;
}

bool DbStore::verifyPassword(int userId, const QByteArray &password, bool allowEmpty) const
{
    const auto u = user(userId);
    if (!u || u->pwState == 1)
        return false;
    if (u->pwHash.isEmpty())
        return allowEmpty && (u->pwState == 2 || password.isEmpty());
    const QStringList p = u->pwHash.split(u'$');
    if (p.size() != 4 || p[0] != QLatin1String("pbkdf2-sha256"))
        return false;
    const QByteArray salt = QByteArray::fromBase64(p[2].toLatin1());
    const QByteArray want = QByteArray::fromBase64(p[3].toLatin1());
    const QByteArray got = QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password, salt, p[1].toInt(),
                                                               quint64(want.size()));
    if (got.size() != want.size() || want.isEmpty())
        return false;
    unsigned char diff = 0; // constant time
    for (qsizetype i = 0; i < want.size(); ++i)
        diff |= static_cast<unsigned char>(got[i] ^ want[i]);
    return diff == 0;
}

bool DbStore::setPassword(int userId, const QByteArray &password, int iterations)
{
    const QString h = hashPassword(password, iterations);
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE users SET pw_hash = ?, pw_state = 0 WHERE id = ?"));
        q.addBindValue(h);
        q.addBindValue(userId);
        return execOk(q, "password") && q.numRowsAffected() == 1;
    }, false);
    if (ok)
        loadCaches();
    return ok;
}

void DbStore::recordLogin(int userId, const QString &host)
{
    writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE users SET last_login = ?, last_host = ? WHERE id = ?"));
        q.addBindValue(nowSecs());
        q.addBindValue(host);
        q.addBindValue(userId);
        return execOk(q, "login");
    }, false);
}

// --- tree reads -------------------------------------------------------------------

namespace {
const char *kNodeCols = "id, kind, type, name, parent, owner, access, created, modified, modified_by, checked_out_by,"
                        " tree_counter, rev, system";

DbNode readNode(const QSqlQuery &q, int base = 0)
{
    DbNode n;
    n.id = toId(q.value(base + 0));
    n.kind = q.value(base + 1).toInt();
    n.type = q.value(base + 2).toInt();
    n.name = q.value(base + 3).toByteArray();
    n.parent = toId(q.value(base + 4));
    n.owner = q.value(base + 5).toInt();
    n.access = q.value(base + 6).toInt();
    n.created = quint32(q.value(base + 7).toLongLong());
    n.modified = quint32(q.value(base + 8).toLongLong());
    n.modifiedBy = q.value(base + 9).toInt();
    n.checkedOutBy = q.value(base + 10).toInt();
    n.treeCounter = q.value(base + 11).toLongLong();
    n.rev = q.value(base + 12).toInt();
    n.system = q.value(base + 13).toInt() != 0;
    return n;
}
} // namespace

DbNode DbStore::node(const GhUuid &id) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM nodes WHERE id = ?").arg(QLatin1String(kNodeCols)));
    q.addBindValue(id.wire());
    if (q.exec() && q.next())
        return readNode(q);
    return {};
}

QList<DbNode> DbStore::children(const GhUuid &parent, int kind) const
{
    QList<DbNode> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM nodes WHERE parent = ? AND kind IN (?, ?) ORDER BY name")
                  .arg(QLatin1String(kNodeCols)));
    q.addBindValue(parent.wire());
    q.addBindValue(kind == 0 ? int(NodeFolder) : kind);
    q.addBindValue(kind == 0 ? int(NodeProject) : kind);
    if (q.exec())
        while (q.next())
            out.append(readNode(q));
    return out;
}

DbNode DbStore::childByName(const GhUuid &parent, const QByteArray &name) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM nodes WHERE parent = ? AND name = ? AND kind IN (1, 2)")
                  .arg(QLatin1String(kNodeCols)));
    q.addBindValue(parent.wire());
    q.addBindValue(name);
    if (q.exec() && q.next())
        return readNode(q);
    return {};
}

int DbStore::childCount(const GhUuid &parent) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM nodes WHERE parent = ? AND kind IN (1, 2)"));
    q.addBindValue(parent.wire());
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

QList<DbLink> DbStore::linksOfFile(const GhUuid &file) const
{
    QList<DbLink> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT folder, link_name, seq FROM links WHERE file = ? ORDER BY seq"));
    q.addBindValue(file.wire());
    if (q.exec())
        while (q.next())
            out.append({toId(q.value(0)), file, q.value(1).toByteArray(), q.value(2).toLongLong()});
    return out;
}

std::optional<DbLink> DbStore::link(const GhUuid &folder, const GhUuid &file) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT link_name, seq FROM links WHERE folder = ? AND file = ?"));
    q.addBindValue(folder.wire());
    q.addBindValue(file.wire());
    if (q.exec() && q.next())
        return DbLink{folder, file, q.value(0).toByteArray(), q.value(1).toLongLong()};
    return std::nullopt;
}

QList<DbFileEntry> DbStore::filesInFolder(const GhUuid &folder, int typeFilter, const GhUuid &after, int limit,
                                          int pageBytes) const
{
    QList<DbFileEntry> out;
    QSqlDatabase d = db();
    // G§7.5: pools are in ascending id order (the order of the 16 id bytes)
    // and the cursor is the id of the last record received; the primary key
    // (folder, file) serves both.
    if (!after.isNull() && !link(folder, after))
        return out; // unknown cursor: nothing follows it (the protocol answers CantGetID)
    // One zero byte sorts before every 16-byte id (an empty array would bind as NULL).
    const QByteArray afterId = after.isNull() ? QByteArray(1, '\0') : after.wire();
    // Only the columns a file record needs (ST§11: a pool page <= 5 ms).
    QSqlQuery q(d);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT n.id, n.type, n.name, n.owner, n.access, n.created, n.modified, n.modified_by,"
                             " n.checked_out_by, n.rev, l.link_name, l.seq, r.size, r.checksum,"
                             " (SELECT COUNT(*) FROM links l2 WHERE l2.file = n.id)"
                             " FROM links l JOIN nodes n ON n.id = l.file"
                             " LEFT JOIN revisions r ON r.file = n.id AND r.rev = n.rev"
                             " WHERE l.folder = ? AND (? = 0 OR n.type = ?) AND l.file > ? ORDER BY l.file LIMIT ?"));
    q.addBindValue(folder.wire());
    q.addBindValue(typeFilter);
    q.addBindValue(typeFilter);
    q.addBindValue(afterId);
    q.addBindValue(limit > 0 ? limit : -1);
    if (!q.exec())
        return out;
    qint64 bytes = 0;
    while (q.next()) {
        DbFileEntry e;
        e.linkName = q.value(10).toByteArray();
        // A page of G§7.6 records (98 bytes + link name) up to pageBytes.
        if (pageBytes > 0) {
            const qint64 one = 98 + e.linkName.size();
            if (!out.isEmpty() && bytes + one > pageBytes)
                break;
            bytes += one;
        }
        e.node.id = toId(q.value(0));
        e.node.kind = NodeFile;
        e.node.type = q.value(1).toInt();
        e.node.name = q.value(2).toByteArray();
        e.node.owner = q.value(3).toInt();
        e.node.access = q.value(4).toInt();
        e.node.created = quint32(q.value(5).toLongLong());
        e.node.modified = quint32(q.value(6).toLongLong());
        e.node.modifiedBy = q.value(7).toInt();
        e.node.checkedOutBy = q.value(8).toInt();
        e.node.rev = q.value(9).toInt();
        e.linkSeq = q.value(11).toLongLong();
        e.size = q.value(12).toLongLong();
        e.checksum = quint64(q.value(13).toLongLong());
        e.linkCount = q.value(14).toInt();
        out.append(e);
    }
    if (out.isEmpty())
        return out;
    // Keywords of the listed files only: driven by the (folder, file) range of
    // this page (ST§11: pools from covering indexes).
    QSqlQuery k(d);
    k.setForwardOnly(true);
    k.prepare(QStringLiteral("SELECT fk.file, fk.keyword FROM links l CROSS JOIN file_keywords fk ON fk.file = l.file"
                             " WHERE l.folder = ? AND l.file > ? AND l.file <= ? ORDER BY fk.file, fk.pos"));
    k.addBindValue(folder.wire());
    k.addBindValue(afterId);
    k.addBindValue(out.last().node.id.wire());
    if (k.exec()) {
        QHash<GhUuid, QList<int>> kw;
        while (k.next())
            kw[toId(k.value(0))].append(k.value(1).toInt());
        if (!kw.isEmpty())
            for (DbFileEntry &e : out)
                e.keywords = kw.value(e.node.id);
    }
    return out;
}

int DbStore::fileCount(const GhUuid &folder) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM links WHERE folder = ?"));
    q.addBindValue(folder.wire());
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

GhUuid DbStore::fileByLinkName(const GhUuid &folder, const QByteArray &name, int type) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT n.id FROM links l JOIN nodes n ON n.id = l.file WHERE l.folder = ? AND"
                             " l.link_name = ? AND (? = 0 OR n.type = ?) ORDER BY l.seq LIMIT 1"));
    q.addBindValue(folder.wire());
    q.addBindValue(name);
    q.addBindValue(type);
    q.addBindValue(type);
    if (q.exec() && q.next())
        return toId(q.value(0));
    return {};
}

DbRevision DbStore::revision(const GhUuid &file) const
{
    DbRevision r;
    QSqlDatabase d = db();
    QSqlQuery q(d);
    q.prepare(QStringLiteral("SELECT r.rev, r.blob, r.size, r.checksum, r.original_checksum, r.max_attr FROM nodes n"
                             " JOIN revisions r ON r.file = n.id AND r.rev = n.rev WHERE n.id = ?"));
    q.addBindValue(file.wire());
    if (!q.exec() || !q.next())
        return r;
    r.file = file;
    r.rev = q.value(0).toInt();
    r.blobId = q.value(1).toByteArray();
    r.size = q.value(2).toLongLong();
    r.checksum = quint64(q.value(3).toLongLong());
    r.originalChecksum = q.value(4).toByteArray();
    r.maxAttr = q.value(5).toInt();
    QSqlQuery u(d);
    u.prepare(QStringLiteral("SELECT idx, framed, size, fragments, offset, attrs FROM units WHERE file = ? AND rev = ?"
                             " ORDER BY idx"));
    u.addBindValue(file.wire());
    u.addBindValue(r.rev);
    if (u.exec())
        while (u.next())
            r.units.append({u.value(0).toInt(), u.value(1).toInt() != 0, u.value(2).toLongLong(), u.value(3).toInt(),
                            u.value(4).toLongLong(), decodeAttrs(u.value(5).toByteArray())});
    QSqlQuery f(d);
    f.prepare(QStringLiteral("SELECT ref FROM refs WHERE file = ? AND rev = ? ORDER BY pos"));
    f.addBindValue(file.wire());
    f.addBindValue(r.rev);
    if (f.exec())
        while (f.next())
            r.refs.append(toId(f.value(0)));
    return r;
}

QList<GhUuid> DbStore::referencedBy(const GhUuid &file) const
{
    QList<GhUuid> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT DISTINCT r.file FROM refs r JOIN nodes n ON n.id = r.file AND n.rev = r.rev"
                             " WHERE r.ref = ? AND r.file <> ?"));
    q.addBindValue(file.wire());
    q.addBindValue(file.wire());
    if (q.exec())
        while (q.next())
            out.append(toId(q.value(0)));
    std::sort(out.begin(), out.end());
    return out;
}

QList<int> DbStore::fileKeywords(const GhUuid &file) const
{
    QList<int> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT keyword FROM file_keywords WHERE file = ? ORDER BY pos"));
    q.addBindValue(file.wire());
    if (q.exec())
        while (q.next())
            out.append(q.value(0).toInt());
    return out;
}

std::optional<QByteArray> DbStore::pathName(const GhUuid &id) const
{
    DbNode n = node(id);
    if (!n.valid())
        return std::nullopt;
    QByteArray tail;
    if (n.isFile()) {
        const QList<DbLink> l = linksOfFile(id);
        if (l.isEmpty())
            return std::nullopt;
        tail = '/' + l.first().name;
        n = node(l.first().folder);
    }
    QList<QByteArray> parts;
    for (int guard = 0; n.valid() && n.id != m_root && guard < 4096; ++guard) {
        parts.prepend(n.name);
        n = node(n.parent);
    }
    QByteArray p;
    for (const QByteArray &s : parts)
        p += '/' + s;
    return p + tail;
}

QList<DbFileEntry> DbStore::allFiles() const
{
    QList<DbFileEntry> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT n.id, n.kind, n.type, n.name, n.parent, n.owner, n.access, n.created, n.modified,"
                             " n.modified_by, n.checked_out_by, n.tree_counter, n.rev, n.system,"
                             " (SELECT link_name FROM links l WHERE l.file = n.id ORDER BY seq LIMIT 1),"
                             " (SELECT folder FROM links l WHERE l.file = n.id ORDER BY seq LIMIT 1),"
                             " r.size, r.checksum FROM nodes n"
                             " LEFT JOIN revisions r ON r.file = n.id AND r.rev = n.rev WHERE n.kind = 3"));
    if (!q.exec())
        return out;
    while (q.next()) {
        DbFileEntry e;
        e.node = readNode(q);
        e.linkName = q.value(14).toByteArray();
        e.node.parent = toId(q.value(15)); // first folder (search only)
        e.size = q.value(16).toLongLong();
        e.checksum = quint64(q.value(17).toLongLong());
        out.append(e);
    }
    return out;
}

QList<GhUuid> DbStore::filesWithChecksum(quint64 checksum) const
{
    QList<GhUuid> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT n.id FROM nodes n JOIN revisions r ON r.file = n.id AND r.rev = n.rev"
                             " WHERE r.checksum = ? ORDER BY n.id"));
    q.addBindValue(qint64(checksum));
    if (q.exec())
        while (q.next())
            out.append(toId(q.value(0)));
    return out;
}

// --- blobs ------------------------------------------------------------------------

QByteArray DbStore::newBlobId()
{
    QByteArray b(16, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(b.data()), 4);
    return b;
}

QString DbStore::blobPath(const QByteArray &blobId) const
{
    const QString hex = QString::fromLatin1(blobId.toHex());
    return QStringLiteral("%1/%2/%3/%4.vdb").arg(m_config.absoluteBlobDir(), hex.mid(0, 2), hex.mid(2, 2), hex);
}

QByteArray DbStore::readBlob(const QByteArray &blobId, qint64 offset, qint64 length) const
{
    if (length <= 0)
        return {};
    auto h = m_blobs->get(blobId, blobPath(blobId));
    if (!h)
        return {};
    QByteArray out(length, Qt::Uninitialized);
#ifdef Q_OS_UNIX
    qint64 done = 0;
    while (done < length) {
        const ssize_t n = ::pread(h->file.handle(), out.data() + done, size_t(length - done), off_t(offset + done));
        if (n <= 0)
            break;
        done += n;
    }
    out.truncate(done);
#else
    std::lock_guard g(h->lock);
    if (!h->file.seek(offset))
        return {};
    out = h->file.read(length);
#endif
    return out;
}

// --- writes ------------------------------------------------------------------------

bool DbStore::createContainer(const DbNode &n, QString *error)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO nodes(id, kind, type, name, name_fold, parent, owner, access, created,"
                                 " modified, modified_by, rev, system) VALUES(?,?,?,?,?,?,?,?,?,?,?,0,?)"));
        q.addBindValue(n.id.wire());
        q.addBindValue(n.kind);
        q.addBindValue(n.kind == NodeProject ? 2 : 1);
        q.addBindValue(n.name);
        q.addBindValue(foldOrNull(n.name));
        q.addBindValue(n.parent.wire());
        q.addBindValue(n.owner);
        q.addBindValue(n.access);
        q.addBindValue(n.created ? n.created : nowSecs());
        q.addBindValue(n.modified);
        q.addBindValue(n.modifiedBy);
        q.addBindValue(n.system ? 1 : 0);
        if (!q.exec()) {
            if (error)
                *error = q.lastError().text();
            return false;
        }
        return true;
    }, false);
}

bool DbStore::renameNode(const GhUuid &id, const QByteArray &name, int user)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE nodes SET name = ?, name_fold = ?, modified = ?, modified_by = ?,"
                                 " tree_counter = tree_counter + 1 WHERE id = ?"));
        q.addBindValue(name);
        q.addBindValue(foldOrNull(name));
        q.addBindValue(nowSecs());
        q.addBindValue(user);
        q.addBindValue(id.wire());
        return execOk(q, "rename") && q.numRowsAffected() == 1;
    });
}

bool DbStore::deleteFolder(const GhUuid &id)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("DELETE FROM nodes WHERE id = ? AND kind IN (1, 2) AND system = 0"));
        q.addBindValue(id.wire());
        return execOk(q, "rmdir") && q.numRowsAffected() == 1;
    }, false);
}

bool DbStore::moveFolder(const GhUuid &id, const GhUuid &newParent)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE nodes SET parent = ?, tree_counter = tree_counter + 1 WHERE id = ? AND kind IN (1, 2)"
                                 " AND system = 0"));
        q.addBindValue(newParent.wire());
        q.addBindValue(id.wire());
        return execOk(q, "move folder") && q.numRowsAffected() == 1;
    }, false);
}

bool DbStore::setLinkName(const GhUuid &folder, const GhUuid &file, const QByteArray &name)
{
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE links SET link_name = ?, link_fold = ? WHERE folder = ? AND file = ?"));
        q.addBindValue(name);
        q.addBindValue(foldOrNull(name));
        q.addBindValue(folder.wire());
        q.addBindValue(file.wire());
        if (!execOk(q, "link name") || q.numRowsAffected() != 1)
            return false;
        // A file's own name follows the name of its first link.
        QSqlQuery f(d);
        f.prepare(QStringLiteral("UPDATE nodes SET name = ?, name_fold = ?, tree_counter = tree_counter + 1 WHERE id = ?"
                                 " AND (SELECT folder FROM links WHERE file = ? ORDER BY seq LIMIT 1) = ?"));
        f.addBindValue(name);
        f.addBindValue(foldOrNull(name));
        f.addBindValue(file.wire());
        f.addBindValue(file.wire());
        f.addBindValue(folder.wire());
        return execOk(f, "own name");
    }, false);
    if (searchOk)
        markSearchDirty(file);
    return searchOk;
}

bool DbStore::moveLink(const GhUuid &src, const GhUuid &file, const GhUuid &dst)
{
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE links SET folder = ? WHERE folder = ? AND file = ?"));
        q.addBindValue(dst.wire());
        q.addBindValue(src.wire());
        q.addBindValue(file.wire());
        return execOk(q, "move") && q.numRowsAffected() == 1;
    }, false);
    if (searchOk)
        markSearchDirty(file);
    return searchOk;
}

namespace {
QByteArray encodeLinks(const QList<DbLink> &links)
{
    QByteArray b;
    QDataStream ds(&b, QIODevice::WriteOnly);
    ds << quint32(links.size());
    for (const DbLink &l : links)
        ds << l.folder.wire() << l.name << qint64(l.seq);
    return b;
}

// Deletes a file's rows; returns the blob ids that may now be unused. With
// `trashTime` (ST§4.3) the node, links and keywords move to the trash and the
// revisions stay: nothing becomes unused.
QList<QByteArray> deleteFileRows(QSqlDatabase &d, const GhUuid &file, quint32 trashTime = 0, int user = 0,
                                 const QList<DbLink> &removed = {})
{
    QList<QByteArray> blobs;
    QSqlQuery q(d);
    if (trashTime) {
        QList<DbLink> links = removed; // the link the caller just removed

        q.prepare(QStringLiteral("SELECT folder, link_name, seq FROM links WHERE file = ? ORDER BY seq"));
        q.addBindValue(file.wire());
        if (q.exec())
            while (q.next())
                links.append({toId(q.value(0)), file, q.value(1).toByteArray(), q.value(2).toLongLong()});
        std::sort(links.begin(), links.end(), [](const DbLink &a, const DbLink &b) { return a.seq < b.seq; });
        QStringList kw;
        q.prepare(QStringLiteral("SELECT keyword FROM file_keywords WHERE file = ? ORDER BY pos"));
        q.addBindValue(file.wire());
        if (q.exec())
            while (q.next())
                kw << q.value(0).toString();
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO trash(file, deleted, deleted_by, type, name, owner, access, created,"
                                 " modified, modified_by, expires, rev, links, keywords) SELECT id, ?, ?, type, name, owner,"
                                 " access, created, modified, modified_by, expires, rev, ?, ? FROM nodes WHERE id = ? AND kind = 3"));
        q.addBindValue(qint64(trashTime));
        q.addBindValue(user);
        q.addBindValue(encodeLinks(links));
        q.addBindValue(kw.join(u','));
        q.addBindValue(file.wire());
        if (q.exec() && q.numRowsAffected() == 1) {
            for (const char *sql : {"DELETE FROM links WHERE file = ?", "DELETE FROM file_keywords WHERE file = ?",
                                    "DELETE FROM nodes WHERE id = ?"}) {
                QSqlQuery x(d);
                x.prepare(QString::fromLatin1(sql));
                x.addBindValue(file.wire());
                x.exec();
            }
            return {};
        }
    }
    q.prepare(QStringLiteral("SELECT DISTINCT blob FROM revisions WHERE file = ?"));
    q.addBindValue(file.wire());
    if (q.exec())
        while (q.next())
            blobs.append(q.value(0).toByteArray());
    for (const char *sql : {"DELETE FROM links WHERE file = ?", "DELETE FROM file_keywords WHERE file = ?",
                            "DELETE FROM units WHERE file = ?", "DELETE FROM refs WHERE file = ?",
                            "DELETE FROM revisions WHERE file = ?", "DELETE FROM nodes WHERE id = ?",
                            "DELETE FROM trash WHERE file = ?"}) {
        QSqlQuery x(d);
        x.prepare(QString::fromLatin1(sql));
        x.addBindValue(file.wire());
        x.exec();
    }
    QList<QByteArray> unused;
    for (const QByteArray &b : blobs) {
        QSqlQuery c(d);
        c.prepare(QStringLiteral("SELECT COUNT(*) FROM revisions WHERE blob = ?"));
        c.addBindValue(b);
        if (c.exec() && c.next() && c.value(0).toInt() == 0)
            unused.append(b);
    }
    return unused;
}
} // namespace

QList<QByteArray> DbStore::blobsOf(const GhUuid &file) const
{
    QList<QByteArray> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT DISTINCT blob FROM revisions WHERE file = ?"));
    q.addBindValue(file.wire());
    if (q.exec())
        while (q.next())
            out.append(q.value(0).toByteArray());
    return out;
}

int DbStore::removeLink(const GhUuid &file, const GhUuid &folder, int user)
{
    const quint32 trashTime = m_config.keepDeletedDays > 0 ? nowSecs() : 0;
    int result = -2;
    QList<QByteArray> unused;
    const bool referenced = !referencedBy(file).isEmpty();
    // The blobs may become unused: name them first (ST§4.3 + crash safety).
    const QList<QByteArray> candidates = blobsOf(file);
    struct IntentGuard {
        QString path;
        ~IntentGuard()
        {
            if (!path.isEmpty())
                QFile::remove(path);
        }
    } intent{linksOfFile(file).size() <= 1 ? writeIntent(candidates) : QString()};
    writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("SELECT COUNT(*) FROM links WHERE file = ?"));
        q.addBindValue(file.wire());
        const int links = q.exec() && q.next() ? q.value(0).toInt() : 0;
        const std::optional<DbLink> gone = link(folder, file);
        if (!gone)
            return false;
        if (links <= 1 && referenced) {
            result = -1;
            return false;
        }
        QSqlQuery del(d);
        del.prepare(QStringLiteral("DELETE FROM links WHERE folder = ? AND file = ?"));
        del.addBindValue(folder.wire());
        del.addBindValue(file.wire());
        if (!execOk(del, "unlink"))
            return false;
        if (links <= 1) {
            unused = deleteFileRows(d, file, trashTime, user, {*gone});
            result = 1;
        } else {
            result = 0;
        }
        return true;
    }, false);
    markSearchDirty(file);
    for (const QByteArray &b : unused)
        dropBlobFile(b);
    return result;
}

bool DbStore::addLink(const GhUuid &folder, const GhUuid &file, const QByteArray &name)
{
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO links(folder, file, link_name, link_fold, seq)"
                                 " VALUES(?, ?, ?, ?, (SELECT COALESCE(MAX(seq), 0) + 1 FROM links))"));
        q.addBindValue(folder.wire());
        q.addBindValue(file.wire());
        q.addBindValue(name);
        q.addBindValue(foldOrNull(name));
        return execOk(q, "link");
    }, false);
    if (searchOk)
        markSearchDirty(file);
    return searchOk;
}

GhUuid DbStore::copyFile(const GhUuid &src, const GhUuid &srcFolder, const GhUuid &dst, int owner)
{
    const DbNode n = node(src);
    const DbRevision r = revision(src);
    const auto l = link(srcFolder, src);
    if (!n.isFile() || !r.valid())
        return {};
    const QByteArray linkName = l ? l->name : n.name;
    const QList<int> kw = fileKeywords(src);
    const GhUuid id = GhUuid::createRandom();
    const quint32 now = nowSecs();
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO nodes(id, kind, type, name, name_fold, owner, access, created, modified,"
                                 " modified_by, rev) VALUES(?,3,?,?,?,?,?,?,?,?,1)"));
        q.addBindValue(id.wire());
        q.addBindValue(n.type);
        q.addBindValue(linkName);
        q.addBindValue(foldOrNull(linkName));
        q.addBindValue(owner);
        q.addBindValue(n.access);
        q.addBindValue(now);
        q.addBindValue(now);
        q.addBindValue(owner);
        if (!execOk(q, "copy node"))
            return false;
        q.prepare(QStringLiteral("INSERT INTO revisions(file, rev, blob, size, checksum, original_checksum, written,"
                                 " written_by, module, unit_count, max_attr) SELECT ?, 1, blob, size, checksum,"
                                 " original_checksum, ?, ?, module, unit_count, max_attr FROM revisions WHERE file = ? AND rev = ?"));
        q.addBindValue(id.wire());
        q.addBindValue(now);
        q.addBindValue(owner);
        q.addBindValue(src.wire());
        q.addBindValue(r.rev);
        if (!execOk(q, "copy rev"))
            return false;
        q.prepare(QStringLiteral("INSERT INTO units(file, rev, idx, framed, size, fragments, offset, attrs)"
                                 " SELECT ?, 1, idx, framed, size, fragments, offset, attrs FROM units WHERE file = ? AND rev = ?"));
        q.addBindValue(id.wire());
        q.addBindValue(src.wire());
        q.addBindValue(r.rev);
        if (!execOk(q, "copy units"))
            return false;
        q.prepare(QStringLiteral("INSERT INTO refs(file, rev, pos, ref) SELECT ?, 1, pos, ref FROM refs WHERE file = ? AND rev = ?"));
        q.addBindValue(id.wire());
        q.addBindValue(src.wire());
        q.addBindValue(r.rev);
        if (!execOk(q, "copy refs"))
            return false;
        for (int i = 0; i < kw.size(); ++i) {
            q.prepare(QStringLiteral("INSERT INTO file_keywords(file, pos, keyword) VALUES(?,?,?)"));
            q.addBindValue(id.wire());
            q.addBindValue(i);
            q.addBindValue(kw[i]);
            if (!execOk(q, "copy kw"))
                return false;
        }
        q.prepare(QStringLiteral("INSERT INTO links(folder, file, link_name, link_fold, seq)"
                                 " VALUES(?, ?, ?, ?, (SELECT COALESCE(MAX(seq), 0) + 1 FROM links))"));
        q.addBindValue(dst.wire());
        q.addBindValue(id.wire());
        q.addBindValue(linkName);
        q.addBindValue(foldOrNull(linkName));
        return execOk(q, "copy link");
    }, false);
    if (ok)
        markSearchDirty(id);
    return ok ? id : GhUuid();
}

bool DbStore::killFile(const GhUuid &file, int user)
{
    const quint32 trashTime = m_config.keepDeletedDays > 0 ? nowSecs() : 0;
    QList<QByteArray> unused;
    struct IntentGuard {
        QString path;
        ~IntentGuard()
        {
            if (!path.isEmpty())
                QFile::remove(path);
        }
    } intent{writeIntent(blobsOf(file))};
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        unused = deleteFileRows(d, file, trashTime, user);
        return true;
    }, false);
    markSearchDirty(file);
    for (const QByteArray &b : unused)
        dropBlobFile(b);
    return ok;
}

bool DbStore::setNodeDate(const GhUuid &node, int which, quint32 value)
{
    if (which != 0 && which != 1)
        return false;
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(which == 0 ? QStringLiteral("UPDATE nodes SET created = ? WHERE id = ?")
                             : QStringLiteral("UPDATE nodes SET modified = ? WHERE id = ?"));
        q.addBindValue(qint64(value));
        q.addBindValue(node.wire());
        return execOk(q, "setdate") && q.numRowsAffected() == 1;
    }, false);
    if (searchOk)
        markSearchDirty(node);
    return searchOk;
}

namespace {
bool execBound(QSqlDatabase &d, const QString &sql, const QVariantList &binds, const char *what, bool oneRow)
{
    QSqlQuery q(d);
    q.prepare(sql);
    for (const QVariant &v : binds)
        q.addBindValue(v);
    return execOk(q, what) && (!oneRow || q.numRowsAffected() == 1);
}
} // namespace

bool DbStore::addObjectType(int id, const QByteArray &name, int flag)
{
    if (id == 0) {
        // P§8.8: id 0 = allocate. A name that exists already (as ExistObjectTypeName
        // compares it) is kept; a new one gets the first free id from kFirstAllocatedType
        // up, away from the ids hubs and archives bring (P§8.9, DB-Q5).
        int next = kFirstAllocatedType;
        for (const DbObjectType &o : objectTypes()) {
            if (o.name.compare(name, Qt::CaseInsensitive) == 0)
                return true;
        }
        while (objectType(next) && next < 32767)
            ++next;
        if (objectType(next) || name.isEmpty())
            return false;
        id = next;
    }
    if (objectType(id))
        return true;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        return execBound(d, QStringLiteral("INSERT INTO object_types(id, name, flag) VALUES (?, ?, ?)"),
                         {id, QString::fromLatin1(name), flag}, "objecttype", true);
    });
    if (ok)
        loadCaches();
    return ok;
}

int DbStore::addGroup(int requestedId, const QByteArray &name, int rights, bool active)
{
    for (const DbGroup &g : groups())
        if (g.name == name)
            return g.id;
    int id = requestedId > 0 && !group(requestedId) ? requestedId : 0;
    if (!id) {
        id = 2;
        while (group(id))
            ++id;
    }
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        return execBound(d, QStringLiteral("INSERT INTO groups(id, name, active, rights) VALUES (?, ?, ?, ?)"),
                         {id, name, active ? 1 : 0, rights & 0x0FFF}, "group", true);
    }, false);
    if (!ok)
        return 0;
    loadCaches();
    return id;
}

bool DbStore::setAccess(const GhUuid &node, int access)
{
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        return execBound(d, QStringLiteral("UPDATE nodes SET access = ?, tree_counter = tree_counter + 1 WHERE id = ?"),
                         {access & 0x0FFF, node.wire()}, "access", true);
    }, false);
    if (searchOk)
        markSearchDirty(node);
    return searchOk;
}

bool DbStore::setOwner(const GhUuid &node, int user)
{
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        return execBound(d, QStringLiteral("UPDATE nodes SET owner = ?, tree_counter = tree_counter + 1 WHERE id = ?"),
                         {user, node.wire()}, "owner", true);
    }, false);
    if (searchOk)
        markSearchDirty(node);
    return searchOk;
}

bool DbStore::setUserActive(int user, bool active)
{
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        return execBound(d, QStringLiteral("UPDATE users SET active = ? WHERE id = ?"), {active ? 1 : 0, user}, "user", true);
    }, false);
    if (ok)
        loadCaches();
    return ok;
}

bool DbStore::setCheckedOut(const GhUuid &file, int user)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE nodes SET checked_out_by = ?, tree_counter = tree_counter + 1 WHERE id = ?"));
        q.addBindValue(user);
        q.addBindValue(file.wire());
        return execOk(q, "checkout") && q.numRowsAffected() == 1;
    }, false);
}

bool DbStore::commit(const DbCommit &c, quint64 *checksumOut, QString *error, int *revOut)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    if (!writable())
        return fail(QStringLiteral("Server is read-only (free disk space below storage.min_free_mb)"));
    const quint32 now = nowSecs();
    DbNode existing;
    QList<DbLink> links;
    if (!c.create) {
        existing = node(c.id);
        if (!existing.isFile())
            return fail(QStringLiteral("no such file"));
        links = linksOfFile(c.id);
    }
    const quint32 created = c.create ? (c.created ? c.created : now) : existing.created;
    const quint32 modified = c.modified ? c.modified : (c.create && c.created ? c.created : now);
    const QByteArray name = c.create ? c.name : existing.name;
    const int type = c.create ? c.type : existing.type;
    const int owner = c.create ? c.owner : existing.owner;
    const int access = c.create ? c.access : existing.access;

    // The blob (V§9 "Writing", via the codec).
    codec::VdbFile v;
    v.header() = QByteArray(codec::VdbHeader::Size, '\0');
    v.setId(codec::AssetId::fromWire(c.id.wire()));
    v.setName(name.left(256));
    v.setHeaderU32(codec::VdbHeader::Created, created);
    v.setHeaderU32(codec::VdbHeader::Modified, modified);
    v.setHeaderU16(codec::VdbHeader::Rights, quint16(access));
    v.setHeaderU16(codec::VdbHeader::Owner, quint16(owner));
    v.setHeaderU16(codec::VdbHeader::Type, quint16(type));
    v.setHeaderU16(codec::VdbHeader::One, 1);
    QList<DbUnitData> units = c.units;
    std::sort(units.begin(), units.end(), [](const DbUnitData &a, const DbUnitData &b) { return a.index < b.index; });
    for (const DbUnitData &u : units) {
        codec::VdbUnit vu;
        vu.index = quint16(u.index);
        for (const DbAttr &a : u.attrs)
            vu.attributes.append({a.key, a.value});
        vu.bytes = u.bytes;
        vu.framed = u.framed;
        vu.inDirectory = true;
        v.units().append(vu);
    }
    if (c.create)
        v.links()[0].append(codec::AssetId::fromWire(c.folder.wire()));
    else
        for (const DbLink &l : links)
            v.links()[0].append(codec::AssetId::fromWire(l.folder.wire()));
    for (const GhUuid &r : c.refs)
        v.links()[2].append(codec::AssetId::fromWire(r.wire()));
    QByteArray bytes = v.write();
    // V§7 value (units, then the references) as write() stored it in the header (computed once).
    const quint64 checksum = quint64(qFromLittleEndian<quint32>(bytes.constData() + codec::VdbHeader::Checksum))
                             | quint64(qFromLittleEndian<quint32>(bytes.constData() + codec::VdbHeader::Checksum + 4)) << 32;
    // V§9 layout of a fresh blob: header, attribute table, then the unit bytes
    // contiguously in unit order (no parse-back of the whole blob; `check`
    // verifies these offsets against the blob directory).
    QHash<int, qint64> offsets;
    {
        qint64 at = codec::VdbHeader::Size + codec::VdbFile::serializeAttributeTable(v.units()).size();
        for (const codec::VdbUnit &u : v.units()) {
            offsets.insert(u.index, u.bytes.isEmpty() ? 0 : at);
            at += u.bytes.size();
        }
    }
    qint64 total = 0;
    int maxAttr = c.maxAttr;
    for (const DbUnitData &u : units) {
        total += u.bytes.size();
        maxAttr = std::max(maxAttr, int(u.attrs.size()));
    }

    // An id that is in the trash (re-import of a deleted file): the old
    // revisions go first, the new content replaces them.
    if (c.create && inTrash(c.id))
        purgeTrash(c.id);
    const QByteArray blobId = newBlobId();
    const QString path = blobPath(blobId);
    const QString dir = QFileInfo(path).absolutePath();
    QDir().mkpath(dir);
    // ST§4.1: the intent names the blob before it exists, so a crash at any
    // later point leaves nothing that start-up cannot find and remove.
    const QString intent = writeIntent({blobId});
    if (intent.isEmpty())
        return fail(QStringLiteral("cannot write the commit intent in %1").arg(stagingDir()));
    struct IntentGuard {
        QString path;
        ~IntentGuard()
        {
            if (!path.isEmpty())
                QFile::remove(path);
        }
    } intentGuard{intent};
    {
        QFile f(path + QStringLiteral(".tmp"));
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !platform::syncFile(f))
            return fail(QStringLiteral("cannot write blob %1: %2").arg(path, f.errorString()));
    }
    if (!platform::rename(path + QStringLiteral(".tmp"), path, true))
        return fail(QStringLiteral("cannot rename blob %1").arg(path));
    platform::syncPath(dir, true);

    QString sqlError;
    int rev = 1;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        if (!c.create) {
            q.prepare(QStringLiteral("SELECT COALESCE(MAX(rev), 0) + 1 FROM revisions WHERE file = ?"));
            q.addBindValue(c.id.wire());
            if (q.exec() && q.next())
                rev = q.value(0).toInt();
        }
        q.prepare(QStringLiteral("INSERT INTO revisions(file, rev, blob, size, checksum, original_checksum, written,"
                                 " written_by, module, unit_count, max_attr) VALUES(?,?,?,?,?,?,?,?,?,?,?)"));
        q.addBindValue(c.id.wire());
        q.addBindValue(rev);
        q.addBindValue(blobId);
        q.addBindValue(total);
        q.addBindValue(qint64(checksum));
        q.addBindValue(c.originalChecksum.size() == 16 ? QVariant(c.originalChecksum) : QVariant(QMetaType(QMetaType::QByteArray)));
        q.addBindValue(now);
        q.addBindValue(c.user);
        q.addBindValue(c.module);
        q.addBindValue(int(units.size()));
        q.addBindValue(maxAttr);
        if (!q.exec()) {
            sqlError = q.lastError().text();
            return false;
        }
        for (const DbUnitData &u : units) {
            q.prepare(QStringLiteral("INSERT INTO units(file, rev, idx, framed, size, fragments, offset, attrs)"
                                     " VALUES(?,?,?,?,?,?,?,?)"));
            q.addBindValue(c.id.wire());
            q.addBindValue(rev);
            q.addBindValue(u.index);
            q.addBindValue(u.framed ? 1 : 0);
            q.addBindValue(qint64(u.bytes.size()));
            q.addBindValue(int((u.bytes.size() + kFragmentSize - 1) / kFragmentSize));
            q.addBindValue(offsets.value(u.index));
            q.addBindValue(encodeAttrs(u.attrs));
            if (!q.exec()) {
                sqlError = q.lastError().text();
                return false;
            }
        }
        for (int i = 0; i < c.refs.size(); ++i) {
            q.prepare(QStringLiteral("INSERT INTO refs(file, rev, pos, ref) VALUES(?,?,?,?)"));
            q.addBindValue(c.id.wire());
            q.addBindValue(rev);
            q.addBindValue(i);
            q.addBindValue(c.refs[i].wire());
            if (!q.exec()) {
                sqlError = q.lastError().text();
                return false;
            }
        }
        if (c.create) {
            q.prepare(QStringLiteral("INSERT INTO nodes(id, kind, type, name, name_fold, owner, access, created, modified,"
                                     " modified_by, rev) VALUES(?,3,?,?,?,?,?,?,?,?,?)"));
            q.addBindValue(c.id.wire());
            q.addBindValue(type);
            q.addBindValue(name);
            q.addBindValue(foldOrNull(name));
            q.addBindValue(owner);
            q.addBindValue(access);
            q.addBindValue(created);
            q.addBindValue(modified);
            q.addBindValue(c.user);
            q.addBindValue(rev);
            if (!q.exec()) {
                sqlError = q.lastError().text();
                return false;
            }
            q.prepare(QStringLiteral("INSERT INTO links(folder, file, link_name, link_fold, seq)"
                                     " VALUES(?, ?, ?, ?, (SELECT COALESCE(MAX(seq), 0) + 1 FROM links))"));
            q.addBindValue(c.folder.wire());
            q.addBindValue(c.id.wire());
            q.addBindValue(name);
            q.addBindValue(foldOrNull(name));
            if (!q.exec()) {
                sqlError = q.lastError().text();
                return false;
            }
            for (int i = 0; i < c.keywords.size(); ++i) {
                q.prepare(QStringLiteral("INSERT INTO file_keywords(file, pos, keyword) VALUES(?,?,?)"));
                q.addBindValue(c.id.wire());
                q.addBindValue(i);
                q.addBindValue(c.keywords[i]);
                q.exec();
            }
        } else {
            q.prepare(QStringLiteral("UPDATE nodes SET rev = ?, modified = ?, modified_by = ?,"
                                     " tree_counter = tree_counter + 1 WHERE id = ?"));
            q.addBindValue(rev);
            q.addBindValue(modified);
            q.addBindValue(c.user);
            q.addBindValue(c.id.wire());
            if (!q.exec()) {
                sqlError = q.lastError().text();
                return false;
            }
        }
        return true;
    }, false);
    if (ok)
        markSearchDirty(c.id);
    if (!ok) {
        QFile::remove(path); // orphan blob of a failed commit
        return fail(QStringLiteral("metadata commit failed: %1").arg(sqlError));
    }
    if (checksumOut)
        *checksumOut = checksum;
    if (revOut)
        *revOut = rev;
    if (!c.create)
        pruneRevisions(c.id); // ST§4.1 step 5 / §6.1
    return true;
}

int DbStore::addKeyword(const QByteArray &text)
{
    int id = 0;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.exec(QStringLiteral("SELECT COALESCE(MAX(id), 0) + 1 FROM keywords"));
        id = q.next() ? q.value(0).toInt() : 1;
        q.prepare(QStringLiteral("INSERT INTO keywords(id, text) VALUES(?, ?)"));
        q.addBindValue(id);
        q.addBindValue(text);
        return execOk(q, "keyword");
    }, false);
    if (ok)
        loadCaches();
    return ok ? id : 0;
}

bool DbStore::setKeyword(int id, const QByteArray &text)
{
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE keywords SET text = ? WHERE id = ?"));
        q.addBindValue(text);
        q.addBindValue(id);
        return execOk(q, "keyword") && q.numRowsAffected() == 1;
    });
    if (ok)
        loadCaches();
    return ok;
}

bool DbStore::deleteKeyword(int id)
{
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("DELETE FROM keywords WHERE id = ?"));
        q.addBindValue(id);
        if (!execOk(q, "keyword") || q.numRowsAffected() != 1)
            return false;
        q.prepare(QStringLiteral("DELETE FROM file_keywords WHERE keyword = ?"));
        q.addBindValue(id);
        return execOk(q, "keyword");
    });
    if (ok)
        loadCaches();
    return ok;
}

bool DbStore::setFileKeywords(const GhUuid &file, const QList<int> &ids)
{
    const bool searchOk = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("DELETE FROM file_keywords WHERE file = ?"));
        q.addBindValue(file.wire());
        if (!execOk(q, "kw"))
            return false;
        for (int i = 0; i < ids.size(); ++i) {
            q.prepare(QStringLiteral("INSERT INTO file_keywords(file, pos, keyword) VALUES(?,?,?)"));
            q.addBindValue(file.wire());
            q.addBindValue(i);
            q.addBindValue(ids[i]);
            if (!execOk(q, "kw"))
                return false;
        }
        return true;
    }, false);
    if (searchOk)
        markSearchDirty(file);
    return searchOk;
}

// --- HQL rows and journal -------------------------------------------------------------

namespace {
const GhUuid &journalTableId()
{
    static const GhUuid id = hexId("10a29914618d9f438f58892f7a8b4127");
    return id;
}

DbCell u32Cell(quint32 v)
{
    DbCell c;
    c.isNull = false;
    c.bytes.resize(4);
    qToLittleEndian<quint32>(v, c.bytes.data());
    return c;
}

DbHqlRow journalRow(const QSqlQuery &q)
{
    DbHqlRow r;
    r.tableId = journalTableId();
    r.rowId = toId(q.value(0));
    r.cells.append(u32Cell(quint32(q.value(1).toLongLong())));
    DbCell app;
    app.isNull = q.value(2).isNull();
    app.bytes = q.value(2).toByteArray();
    r.cells.append(app);
    DbCell level;
    level.isNull = false;
    level.bytes.resize(2);
    qToLittleEndian<qint16>(qint16(q.value(3).toInt()), level.bytes.data());
    r.cells.append(level);
    DbCell sys;
    sys.isNull = q.value(4).isNull();
    sys.bytes = q.value(4).toByteArray();
    r.cells.append(sys);
    DbCell data;
    data.isNull = q.value(5).isNull();
    data.bytes = q.value(5).toByteArray();
    r.cells.append(data);
    r.created = q.value(1).toLongLong();
    return r;
}
} // namespace

GhUuid DbStore::serverApplicationId()
{
    return derivedId("application:OBC DB");
}

QList<DbHqlRow> DbStore::hqlRows(const GhUuid &tableId) const
{
    QList<DbHqlRow> out;
    QSqlQuery q(db());
    if (tableId == journalTableId()) {
        q.exec(QStringLiteral("SELECT row_id, date, application, level, system_id, data FROM journal ORDER BY date, rowid"));
        while (q.next())
            out.append(journalRow(q));
        return out;
    }
    q.prepare(QStringLiteral("SELECT row_id, cells, created, locked_by FROM hql_rows WHERE table_id = ? ORDER BY created, rowid"));
    q.addBindValue(tableId.wire());
    if (q.exec())
        while (q.next())
            out.append({tableId, toId(q.value(0)), decodeCells(q.value(1).toByteArray()), q.value(2).toLongLong(),
                        q.value(3).toInt()});
    return out;
}

std::optional<DbHqlRow> DbStore::hqlRow(const GhUuid &rowId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT table_id, cells, created, locked_by FROM hql_rows WHERE row_id = ?"));
    q.addBindValue(rowId.wire());
    if (q.exec() && q.next())
        return DbHqlRow{toId(q.value(0)), rowId, decodeCells(q.value(1).toByteArray()), q.value(2).toLongLong(),
                        q.value(3).toInt()};
    q.prepare(QStringLiteral("SELECT row_id, date, application, level, system_id, data FROM journal WHERE row_id = ?"));
    q.addBindValue(rowId.wire());
    if (q.exec() && q.next())
        return journalRow(q);
    return std::nullopt;
}

bool DbStore::insertHqlRow(const DbHqlRow &row)
{
    if (row.tableId == journalTableId()) {
        auto cell = [&](int i) { return row.cells.value(i); };
        const DbCell date = cell(0), app = cell(1), level = cell(2), sys = cell(3), data = cell(4);
        const quint32 d = date.bytes.size() >= 4 ? qFromLittleEndian<quint32>(date.bytes.constData()) : nowSecs();
        const int lv = level.bytes.size() >= 2 ? qFromLittleEndian<qint16>(level.bytes.constData()) : 0;
        journal(lv, data.bytes, sys.isNull ? GhUuid() : GhUuid::fromWire(sys.bytes), d,
                app.isNull ? GhUuid() : GhUuid::fromWire(app.bytes), row.rowId);
        return true;
    }
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO hql_rows(table_id, row_id, cells, created, locked_by) VALUES(?,?,?,?,0)"));
        q.addBindValue(row.tableId.wire());
        q.addBindValue(row.rowId.wire());
        q.addBindValue(encodeCells(row.cells));
        q.addBindValue(row.created ? row.created : QDateTime::currentMSecsSinceEpoch());
        return execOk(q, "hql insert");
    }, false);
}

bool DbStore::updateHqlRow(const DbHqlRow &row)
{
    if (row.tableId == journalTableId())
        return false; // the journal is append-only (HQL DEL removes rows)
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE hql_rows SET cells = ? WHERE row_id = ?"));
        q.addBindValue(encodeCells(row.cells));
        q.addBindValue(row.rowId.wire());
        return execOk(q, "hql update") && q.numRowsAffected() == 1;
    }, false);
}

bool DbStore::deleteHqlRow(const GhUuid &tableId, const GhUuid &rowId)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        if (tableId == journalTableId())
            q.prepare(QStringLiteral("DELETE FROM journal WHERE row_id = ?"));
        else
            q.prepare(QStringLiteral("DELETE FROM hql_rows WHERE row_id = ?"));
        q.addBindValue(rowId.wire());
        return execOk(q, "hql delete") && q.numRowsAffected() == 1;
    }, false);
}

bool DbStore::lockHqlRow(const GhUuid &rowId, int user)
{
    return writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("UPDATE hql_rows SET locked_by = ? WHERE row_id = ?"));
        q.addBindValue(user);
        q.addBindValue(rowId.wire());
        return execOk(q, "hql lock");
    }, false);
}

GhUuid DbStore::journal(int level, const QByteArray &data, const GhUuid &systemId, quint32 date,
                        const GhUuid &application, const GhUuid &rowIdIn)
{
    if (space() == DbSpace::Critical)
        return {}; // ST§12: below 50 MB not even journal rows are written
    const GhUuid rowId = rowIdIn.isNull() ? GhUuid::createRandom() : rowIdIn;
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("INSERT INTO journal(row_id, date, application, level, system_id, data) VALUES(?,?,?,?,?,?)"));
        q.addBindValue(rowId.wire());
        q.addBindValue(date ? date : nowSecs());
        q.addBindValue(application.wire());
        q.addBindValue(level);
        q.addBindValue(idOrNull(systemId));
        q.addBindValue(data);
        return execOk(q, "journal");
    }, false);
    return ok ? rowId : GhUuid();
}


// --- staging, intents and crash recovery (ST§4.1) --------------------------------------

QString DbStore::stagingDir() const
{
    return QDir(m_config.dataDir).filePath(QStringLiteral("staging"));
}

QString DbStore::stagingPath(qint32 session, const GhUuid &file) const
{
    return QStringLiteral("%1/%2/%3.part")
        .arg(stagingDir(), QString::number(quint32(session), 16).rightJustified(8, u'0'), QString::fromLatin1(file.wire().toHex()));
}

void DbStore::removeSessionStaging(qint32 session) const
{
    QDir(stagingDir()).rmdir(QString::number(quint32(session), 16).rightJustified(8, u'0')); // only when empty
}

QString DbStore::writeIntent(const QList<QByteArray> &blobIds) const
{
    const QString dir = stagingDir();
    QDir().mkpath(dir);
    const QString path = QStringLiteral("%1/%2-%3.intent")
                             .arg(dir)
                             .arg(QCoreApplication::applicationPid())
                             .arg(++m_intentSerial);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return {};
    for (const QByteArray &b : blobIds)
        f.write(b.toHex() + '\n');
    if (!platform::syncFile(f))
        return {};
    f.close();
    platform::syncPath(dir, true);
    return path;
}

bool DbStore::blobUsed(const QByteArray &blobId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM revisions WHERE blob = ? LIMIT 1"));
    q.addBindValue(blobId);
    return !q.exec() || q.next(); // a failed query keeps the blob
}

void DbStore::unlinkUnusedBlobs(const QList<QByteArray> &blobIds)
{
    for (const QByteArray &b : blobIds) {
        if (blobUsed(b))
            continue;
        dropBlobFile(b);
    }
}

void DbStore::dropBlobFile(const QByteArray &blobId)
{
    {
        std::lock_guard g(m_deferLock);
        if (m_blobPins.load() > 0) {
            m_deferred.append(blobId);
            return;
        }
    }
    m_blobs->forget(blobId);
    platform::remove(blobPath(blobId));
}

void DbStore::pinBlobs()
{
    std::lock_guard g(m_deferLock);
    ++m_blobPins;
}

void DbStore::unpinBlobs()
{
    QList<QByteArray> later;
    {
        std::lock_guard g(m_deferLock);
        if (--m_blobPins > 0)
            return;
        later.swap(m_deferred);
    }
    unlinkUnusedBlobs(later);
}

int DbStore::recover()
{
    int removed = 0;
    QDir staging(stagingDir());
    const QStringList intents = staging.entryList({QStringLiteral("*.intent")}, QDir::Files);
    for (const QString &name : intents) {
        QFile f(staging.filePath(name));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        while (!f.atEnd()) {
            const QByteArray id = QByteArray::fromHex(f.readLine().trimmed());
            if (id.size() != 16)
                continue;
            const QString path = blobPath(id);
            if (QFile::remove(path + QStringLiteral(".tmp")))
                ++removed;
            if (!blobUsed(id) && QFile::remove(path)) {
                ++removed;
                qCInfo(lcDbStore) << "recovery: removed the blob of an interrupted commit" << path;
            }
        }
    }
    if (!intents.isEmpty())
        qCInfo(lcDbStore) << "recovery:" << intents.size() << "interrupted commit(s)," << removed << "file(s) removed";
    return removed;
}

// --- disk-space guard (ST§12) ------------------------------------------------------------

void DbStore::refreshSpace() const
{
    DbSpace before, after;
    qint64 free;
    {
        std::lock_guard g(m_spaceLock);
        const qint64 ov = m_freeOverride.load();
        if (ov >= 0) {
            free = ov;
        } else {
            const QStorageInfo blobs(m_config.absoluteBlobDir());
            const QStorageInfo meta(m_config.dataDir);
            free = std::min(blobs.bytesAvailable(), meta.bytesAvailable()) / (1024 * 1024);
        }
        m_freeMb = free;
        m_spaceCheckedMs = QDateTime::currentMSecsSinceEpoch();
        before = m_space;
        after = free < 50 ? DbSpace::Critical : free < m_minFreeMb.load() ? DbSpace::ReadOnly : DbSpace::Ok;
        m_space = after;
    }
    if (before == after)
        return;
    if (after == DbSpace::Ok) {
        qCInfo(lcDbStore) << "free disk space" << free << "MB: writable again";
        const_cast<DbStore *>(this)->journal(0, QByteArray("Disk space recovered (") + QByteArray::number(free)
                                                    + " MB free): server writable again");
    } else {
        qCWarning(lcDbStore) << "free disk space" << free << "MB below" << (after == DbSpace::Critical ? 50 : m_minFreeMb.load())
                             << "MB: server is read-only" << (after == DbSpace::Critical ? "(journal stopped)" : "");
        const_cast<DbStore *>(this)->journal(2, QByteArray("Disk space low (") + QByteArray::number(free)
                                                    + " MB free): server is read-only");
    }
}

DbSpace DbStore::space() const
{
    {
        std::lock_guard g(m_spaceLock);
        if (m_spaceCheckedMs && QDateTime::currentMSecsSinceEpoch() - m_spaceCheckedMs < 2000)
            return m_space;
    }
    refreshSpace();
    std::lock_guard g(m_spaceLock);
    return m_space;
}

qint64 DbStore::freeMb() const
{
    space();
    std::lock_guard g(m_spaceLock);
    return m_freeMb;
}

void DbStore::setMinFreeMb(int mb)
{
    m_minFreeMb = mb;
    refreshSpace();
}

void DbStore::setFreeSpaceOverride(qint64 mb)
{
    m_freeOverride = mb;
    refreshSpace();
}

// --- revisions (ST§6.1) ----------------------------------------------------------------------

QList<DbRevisionInfo> DbStore::revisions(const GhUuid &file) const
{
    QList<DbRevisionInfo> out;
    const int cur = node(file).rev;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT rev, blob, size, checksum, written, written_by, module FROM revisions WHERE file = ?"
                             " ORDER BY rev DESC"));
    q.addBindValue(file.wire());
    if (q.exec())
        while (q.next()) {
            DbRevisionInfo r;
            r.rev = q.value(0).toInt();
            r.blobId = q.value(1).toByteArray();
            r.size = q.value(2).toLongLong();
            r.checksum = quint64(q.value(3).toLongLong());
            r.written = quint32(q.value(4).toLongLong());
            r.writtenBy = q.value(5).toInt();
            r.module = q.value(6).toString();
            r.current = r.rev == cur;
            out.append(r);
        }
    return out;
}

int DbStore::restoreRevision(const GhUuid &file, int rev, int user, const QString &module, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return 0;
    };
    if (!writable())
        return fail(QStringLiteral("Server is read-only"));
    const DbNode n = node(file);
    if (!n.isFile())
        return fail(QStringLiteral("no such file"));
    int newRev = 0;
    const quint32 now = nowSecs();
    const bool ok = writeTxn([&](QSqlDatabase &d) {
        QSqlQuery q(d);
        q.prepare(QStringLiteral("SELECT COUNT(*), (SELECT COALESCE(MAX(rev), 0) + 1 FROM revisions WHERE file = ?)"
                                 " FROM revisions WHERE file = ? AND rev = ?"));
        q.addBindValue(file.wire());
        q.addBindValue(file.wire());
        q.addBindValue(rev);
        if (!q.exec() || !q.next() || q.value(0).toInt() != 1)
            return false;
        newRev = q.value(1).toInt();
        q.prepare(QStringLiteral("INSERT INTO revisions(file, rev, blob, size, checksum, original_checksum, written,"
                                 " written_by, module, unit_count, max_attr) SELECT file, ?, blob, size, checksum,"
                                 " original_checksum, ?, ?, ?, unit_count, max_attr FROM revisions WHERE file = ? AND rev = ?"));
        q.addBindValue(newRev);
        q.addBindValue(now);
        q.addBindValue(user);
        q.addBindValue(module);
        q.addBindValue(file.wire());
        q.addBindValue(rev);
        if (!execOk(q, "restore rev"))
            return false;
        for (const char *sql : {"INSERT INTO units(file, rev, idx, framed, size, fragments, offset, attrs) SELECT file, ?,"
                                " idx, framed, size, fragments, offset, attrs FROM units WHERE file = ? AND rev = ?",
                                "INSERT INTO refs(file, rev, pos, ref) SELECT file, ?, pos, ref FROM refs WHERE file = ? AND rev = ?"}) {
            q.prepare(QString::fromLatin1(sql));
            q.addBindValue(newRev);
            q.addBindValue(file.wire());
            q.addBindValue(rev);
            if (!execOk(q, "restore rows"))
                return false;
        }
        q.prepare(QStringLiteral("UPDATE nodes SET rev = ?, modified = ?, modified_by = ?, tree_counter = tree_counter + 1"
                                 " WHERE id = ?"));
        q.addBindValue(newRev);
        q.addBindValue(now);
        q.addBindValue(user);
        q.addBindValue(file.wire());
        return execOk(q, "restore node");
    }, false);
    markSearchDirty(file);
    if (!ok)
        return fail(QStringLiteral("revision %1 not found").arg(rev));
    pruneRevisions(file);
    return newRev;
}

int DbStore::pruneRevisions(const GhUuid &file)
{
    const QList<DbRevisionInfo> all = revisions(file);
    const quint32 cutoff = nowSecs() - quint32(m_config.revisionsKeepDays) * 86400u;
    QList<int> drop;
    QList<QByteArray> blobs;
    int previous = 0;
    for (const DbRevisionInfo &r : all) {
        if (r.current)
            continue;
        // ST§6.1: keep `keep` generations and `keep_days` days, whichever keeps more.
        if (previous++ < m_config.revisionsKeep)
            continue;
        if (m_config.revisionsKeepDays > 0 && r.written >= cutoff)
            continue;
        drop.append(r.rev);
        blobs.append(r.blobId);
    }
    if (drop.isEmpty())
        return 0;
    const QString intent = writeIntent(blobs);
    const bool ok = writeTxn(
        [&](QSqlDatabase &d) {
            QSqlQuery q(d);
            for (int rev : drop)
                for (const char *sql : {"DELETE FROM units WHERE file = ? AND rev = ?", "DELETE FROM refs WHERE file = ? AND rev = ?",
                                        "DELETE FROM revisions WHERE file = ? AND rev = ?"}) {
                    q.prepare(QString::fromLatin1(sql));
                    q.addBindValue(file.wire());
                    q.addBindValue(rev);
                    if (!execOk(q, "prune"))
                        return false;
                }
            return true;
        },
        false);
    if (ok)
        unlinkUnusedBlobs(blobs);
    if (!intent.isEmpty())
        QFile::remove(intent);
    return ok ? int(drop.size()) : 0;
}

// --- search index (P§9) ---------------------------------------------------------------------

namespace {
// ISO 8601 "yyyy-MM-ddTHH:mm:ss" of a Unix time (UTC), as Qt::ISODate writes
// it for a local-time-less QDateTime, without QDateTime's cost (50 000 files
// x 2 dates are formatted per index build).
QString isoDate(quint32 secs)
{
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(secs, QTimeZone::UTC);
    const QDate d = dt.date();
    const qint64 t = secs % 86400;
    char b[20];
    std::snprintf(b, sizeof b, "%04d-%02d-%02dT%02d:%02d:%02d", d.year(), d.month(), d.day(), int(t / 3600), int(t / 60 % 60),
                  int(t % 60));
    return QString::fromLatin1(b, 19);
}
} // namespace

void DbStore::markSearchDirty(const GhUuid &file) const
{
    std::lock_guard g(m_searchLock);
    m_searchDirty.insert(file);
}

std::shared_ptr<const QList<DbSearchEntry>> DbStore::searchIndex() const
{
    std::lock_guard g(m_searchLock);
    if (m_search && !m_searchFull && m_searchDirty.isEmpty())
        return m_search;
    QElapsedTimer timer;
    timer.start();
    QSqlDatabase d = db();
    // Folder names, keywords of files, user/type/keyword texts: one query each.
    QHash<GhUuid, QString> folders;
    {
        QSqlQuery q(d);
        q.setForwardOnly(true);
        q.exec(QStringLiteral("SELECT id, name FROM nodes WHERE kind IN (1, 2)"));
        while (q.next())
            folders.insert(toId(q.value(0)), hubText(q.value(1).toByteArray()).toCaseFolded());
    }
    QHash<int, QString> users, types, keywords;
    {
        std::shared_lock c(m_cacheLock);
        for (const DbUser &u : m_users)
            users.insert(u.id, hubText(u.nick).toCaseFolded());
        for (const DbObjectType &t : m_types)
            types.insert(t.id, QString::fromLatin1(t.name).toCaseFolded());
        for (const DbKeyword &k : m_keywords)
            keywords.insert(k.id, hubText(k.text).toCaseFolded());
    }
    auto build = [&](const DbFileEntry &e) {
        DbSearchEntry se;
        se.entry = e;
        QStringList &hay = se.hay;
        hay.reserve(10 + e.keywords.size());
        hay << hubText(e.linkName).toCaseFolded() << hubText(e.node.name).toCaseFolded();
        if (!e.node.parent.isNull())
            hay << folders.value(e.node.parent);
        hay << users.value(e.node.owner) << e.node.id.toEngineString(false).toCaseFolded()
            << e.node.id.toCallbackHex().toCaseFolded() << types.value(e.node.type);
        for (int k : e.keywords)
            hay << keywords.value(k);
        hay << isoDate(e.node.created) << isoDate(e.node.modified);
        return se;
    };
    auto keywordsOf = [&](const QString &where, const QVariant &bind) {
        QHash<GhUuid, QList<int>> kw;
        QSqlQuery q(d);
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT file, keyword FROM file_keywords %1 ORDER BY file, pos").arg(where));
        if (bind.isValid())
            q.addBindValue(bind);
        if (q.exec())
            while (q.next())
                kw[toId(q.value(0))].append(q.value(1).toInt());
        return kw;
    };
    // Many changed files (an import): a rebuild is cheaper than patching each.
    const bool full = !m_search || m_searchFull || m_searchDirty.size() > 2000;
    std::shared_ptr<QList<DbSearchEntry>> out;
    if (full) {
        out = std::make_shared<QList<DbSearchEntry>>();
        const QHash<GhUuid, QList<int>> kw = keywordsOf({}, {});
        QList<DbFileEntry> files = allFiles();
        out->reserve(files.size());
        for (DbFileEntry &e : files) {
            e.keywords = kw.value(e.node.id);
            out->append(build(e));
        }
        m_searchPos.clear();
        for (int k = 0; k < out->size(); ++k)
            m_searchPos.insert(out->at(k).entry.node.id, k);
    } else {
        // Only the files changed since the last search (commits, links,
        // renames, keywords, owners): patch a copy of the index.
        out = std::make_shared<QList<DbSearchEntry>>(*m_search);
        for (const GhUuid &id : std::as_const(m_searchDirty)) {
            auto pos = m_searchPos.find(id);
            const std::optional<DbFileEntry> e = fileEntry(id);
            if (!e) {
                if (pos != m_searchPos.end()) { // deleted: swap with the last entry
                    const int k = *pos;
                    const int last = int(out->size()) - 1;
                    if (k != last) {
                        (*out)[k] = std::move((*out)[last]);
                        m_searchPos[out->at(k).entry.node.id] = k;
                    }
                    out->removeLast();
                    m_searchPos.erase(pos);
                }
                continue;
            }
            DbFileEntry fe = *e;
            fe.keywords = keywordsOf(QStringLiteral("WHERE file = ?"), id.wire()).value(id);
            if (pos != m_searchPos.end()) {
                (*out)[*pos] = build(fe);
            } else {
                m_searchPos.insert(id, int(out->size()));
                out->append(build(fe));
            }
        }
    }
    qCDebug(lcDbStore) << "search index" << (full ? "built" : "patched") << out->size() << "files," << m_searchDirty.size()
                       << "changed, in" << timer.elapsed() << "ms";
    m_searchDirty.clear();
    m_searchFull = false;
    m_search = out;
    return m_search;
}

std::optional<DbFileEntry> DbStore::fileEntry(const GhUuid &file) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT n.id, n.kind, n.type, n.name, n.parent, n.owner, n.access, n.created, n.modified,"
                             " n.modified_by, n.checked_out_by, n.tree_counter, n.rev, n.system,"
                             " (SELECT link_name FROM links l WHERE l.file = n.id ORDER BY seq LIMIT 1),"
                             " (SELECT folder FROM links l WHERE l.file = n.id ORDER BY seq LIMIT 1),"
                             " r.size, r.checksum FROM nodes n"
                             " LEFT JOIN revisions r ON r.file = n.id AND r.rev = n.rev WHERE n.id = ? AND n.kind = 3"));
    q.addBindValue(file.wire());
    if (!q.exec() || !q.next())
        return std::nullopt;
    DbFileEntry e;
    e.node = readNode(q);
    e.linkName = q.value(14).toByteArray();
    e.node.parent = toId(q.value(15));
    e.size = q.value(16).toLongLong();
    e.checksum = quint64(q.value(17).toLongLong());
    return e;
}

// --- integrity check (ST§10) ------------------------------------------------------------------

DbCheckReport DbStore::check(bool fix, bool online)
{
    DbCheckReport rep;
    QSqlDatabase d = db();
    const qint64 startedMs = QDateTime::currentMSecsSinceEpoch();
    // Online: a fix holds the write lock (no save runs meanwhile); a plain
    // check reads one snapshot (a read transaction) without blocking anyone.
    std::unique_lock<std::recursive_mutex> hold(m_write, std::defer_lock);
    bool readTxn = false;
    if (online && fix)
        hold.lock();
    else if (online)
        readTxn = d.transaction();
    auto hexOf = [](const QVariant &v) { return GhUuid::fromWire(v.toByteArray()).toEngineString(); };
    QSet<QByteArray> nodeIds, containers, fileIds, trashIds;
    {
        QSqlQuery t(d);
        t.exec(QStringLiteral("SELECT file, rev, (SELECT COUNT(*) FROM revisions r WHERE r.file = trash.file AND r.rev = trash.rev),"
                              " (SELECT COUNT(*) FROM nodes n WHERE n.id = trash.file) FROM trash"));
        while (t.next()) {
            trashIds.insert(t.value(0).toByteArray());
            if (t.value(2).toInt() != 1)
                rep.problems << QStringLiteral("trashed file %1 has no current revision (%2)").arg(hexOf(t.value(0))).arg(t.value(1).toInt());
            if (t.value(3).toInt() != 0)
                rep.problems << QStringLiteral("file %1 is both in the tree and in the trash").arg(hexOf(t.value(0)));
        }
    }
    {
        QSqlQuery q(d);
        q.exec(QStringLiteral("SELECT id, kind, parent, rev, owner FROM nodes"));
        QList<QPair<QByteArray, QByteArray>> parents;
        while (q.next()) {
            const QByteArray id = q.value(0).toByteArray();
            nodeIds.insert(id);
            const int kind = q.value(1).toInt();
            if (kind == NodeFolder || kind == NodeProject) {
                containers.insert(id);
                if (GhUuid::fromWire(id) != m_root)
                    parents.append({id, q.value(2).toByteArray()});
            } else if (kind == NodeFile) {
                fileIds.insert(id);
            } else {
                rep.problems << QStringLiteral("node %1 has unknown kind %2").arg(hexOf(id)).arg(kind);
            }
            if (!user(q.value(4).toInt()))
                rep.warnings << QStringLiteral("node %1 is owned by unknown user %2").arg(hexOf(id)).arg(q.value(4).toInt());
        }
        for (const auto &p : parents)
            if (!containers.contains(p.second))
                rep.problems << QStringLiteral("folder %1 has no parent folder").arg(hexOf(p.first));
    }
    rep.files = int(fileIds.size());
    // Files: a current revision and at least one link.
    {
        QSqlQuery q(d);
        q.exec(QStringLiteral("SELECT n.id, n.rev, (SELECT COUNT(*) FROM revisions r WHERE r.file = n.id AND r.rev = n.rev),"
                              " (SELECT COUNT(*) FROM links l WHERE l.file = n.id) FROM nodes n WHERE n.kind = 3"));
        while (q.next()) {
            if (q.value(2).toInt() != 1)
                rep.problems << QStringLiteral("file %1 has no current revision (%2)").arg(hexOf(q.value(0))).arg(q.value(1).toInt());
            if (q.value(3).toInt() < 1)
                rep.problems << QStringLiteral("file %1 has no folder link").arg(hexOf(q.value(0)));
        }
    }
    // Links: folder and file exist.
    {
        QSqlQuery q(d);
        q.exec(QStringLiteral("SELECT folder, file FROM links"));
        QList<QPair<QByteArray, QByteArray>> bad;
        while (q.next()) {
            const QByteArray folder = q.value(0).toByteArray(), file = q.value(1).toByteArray();
            if (!containers.contains(folder) || !fileIds.contains(file)) {
                rep.problems << QStringLiteral("link %1 -> %2 points at a missing %3")
                                    .arg(hexOf(folder), hexOf(file), containers.contains(folder) ? QStringLiteral("file")
                                                                                                 : QStringLiteral("folder"));
                bad.append({folder, file});
            }
        }
        if (fix)
            for (const auto &b : bad) {
                writeTxn([&](QSqlDatabase &w) {
                    QSqlQuery x(w);
                    x.prepare(QStringLiteral("DELETE FROM links WHERE folder = ? AND file = ?"));
                    x.addBindValue(b.first);
                    x.addBindValue(b.second);
                    return execOk(x, "fix link");
                });
                rep.fixed << QStringLiteral("removed link %1 -> %2").arg(hexOf(b.first), hexOf(b.second));
            }
    }
    // Revisions: blob present and parseable, unit rows as in the blob, checksum.
    QSet<QByteArray> usedBlobs;
    {
        struct Rev {
            QByteArray file;
            int rev;
            QByteArray blob;
            quint64 checksum;
        };
        QList<Rev> revs;
        QSqlQuery q(d);
        q.exec(QStringLiteral("SELECT file, rev, blob, checksum FROM revisions"));
        while (q.next())
            revs.append({q.value(0).toByteArray(), q.value(1).toInt(), q.value(2).toByteArray(), quint64(q.value(3).toLongLong())});
        rep.revisions = int(revs.size());
        QHash<QByteArray, std::optional<codec::VdbFile>> parsed; // shared blobs (CopyFile) are read once
        QHash<QByteArray, quint64> headerSums;
        QList<Rev> orphanRevs;
        for (const Rev &r : revs) {
            usedBlobs.insert(r.blob);
            const QString what = QStringLiteral("file %1 revision %2").arg(GhUuid::fromWire(r.file).toEngineString()).arg(r.rev);
            if (!fileIds.contains(r.file) && !trashIds.contains(r.file)) {
                rep.problems << QStringLiteral("%1 belongs to no file").arg(what);
                orphanRevs.append(r);
                continue;
            }
            auto it = parsed.find(r.blob);
            if (it == parsed.end()) {
                QFile f(blobPath(r.blob));
                std::optional<codec::VdbFile> v;
                if (f.open(QIODevice::ReadOnly)) {
                    const QByteArray all = f.readAll();
                    v = codec::VdbFile::parse(all);
                    if (v && all.size() >= codec::VdbHeader::Checksum + 8)
                        headerSums.insert(r.blob, quint64(qFromLittleEndian<quint32>(all.constData() + codec::VdbHeader::Checksum))
                                                      | quint64(qFromLittleEndian<quint32>(all.constData() + codec::VdbHeader::Checksum + 4)) << 32);
                }
                it = parsed.insert(r.blob, v);
            }
            if (!*it) {
                rep.problems << QStringLiteral("%1: blob %2 missing or unreadable").arg(what, blobPath(r.blob));
                continue;
            }
            const codec::VdbFile &v = **it;
            // The value in the blob's header. It is the V§7 value of the units and the
            // references for everything written since that rule is known (2026-12-16); older revisions with
            // references carry the value of the units alone, or an archived one.
            const quint64 sum = headerSums.value(r.blob);
            if (sum != r.checksum)
                rep.problems << QStringLiteral("%1: stored checksum differs from the blob's").arg(what);
            // unit rows
            QSqlQuery u(d);
            u.prepare(QStringLiteral("SELECT idx, framed, size, offset FROM units WHERE file = ? AND rev = ? ORDER BY idx"));
            u.addBindValue(r.file);
            u.addBindValue(r.rev);
            QList<std::array<qint64, 4>> rows;
            if (u.exec())
                while (u.next())
                    rows.append({u.value(0).toLongLong(), u.value(1).toLongLong(), u.value(2).toLongLong(), u.value(3).toLongLong()});
            QList<std::array<qint64, 4>> want;
            QList<const codec::VdbUnit *> wantUnits;
            for (const codec::VdbUnit &vu : v.units()) {
                want.append({vu.index, vu.framed ? 1 : 0, vu.bytes.size(), vu.fragments.isEmpty() ? 0 : qint64(vu.fragments.first().offset)});
                wantUnits.append(&vu);
            }
            std::sort(want.begin(), want.end());
            if (rows != want) {
                rep.problems << QStringLiteral("%1: unit table differs from the blob directory").arg(what);
                if (fix) {
                    writeTxn([&](QSqlDatabase &w) {
                        QSqlQuery x(w);
                        x.prepare(QStringLiteral("DELETE FROM units WHERE file = ? AND rev = ?"));
                        x.addBindValue(r.file);
                        x.addBindValue(r.rev);
                        if (!execOk(x, "fix units"))
                            return false;
                        for (const codec::VdbUnit *vu : wantUnits) {
                            QList<DbAttr> attrs;
                            for (const auto &a : vu->attributes)
                                attrs.append({a.key, a.value});
                            x.prepare(QStringLiteral("INSERT INTO units(file, rev, idx, framed, size, fragments, offset, attrs)"
                                                     " VALUES(?,?,?,?,?,?,?,?)"));
                            x.addBindValue(r.file);
                            x.addBindValue(r.rev);
                            x.addBindValue(int(vu->index));
                            x.addBindValue(vu->framed ? 1 : 0);
                            x.addBindValue(qint64(vu->bytes.size()));
                            x.addBindValue(int((vu->bytes.size() + kFragmentSize - 1) / kFragmentSize));
                            x.addBindValue(vu->fragments.isEmpty() ? 0 : qint64(vu->fragments.first().offset));
                            x.addBindValue(encodeAttrs(attrs));
                            if (!execOk(x, "fix units"))
                                return false;
                        }
                        return true;
                    });
                    rep.fixed << QStringLiteral("%1: unit rows rebuilt from the blob").arg(what);
                }
            }
        }
        if (fix)
            for (const Rev &r : orphanRevs) {
                writeTxn([&](QSqlDatabase &w) {
                    QSqlQuery x(w);
                    for (const char *sql : {"DELETE FROM units WHERE file = ? AND rev = ?", "DELETE FROM refs WHERE file = ? AND rev = ?",
                                            "DELETE FROM revisions WHERE file = ? AND rev = ?"}) {
                        x.prepare(QString::fromLatin1(sql));
                        x.addBindValue(r.file);
                        x.addBindValue(r.rev);
                        x.exec();
                    }
                    return true;
                });
                usedBlobs.remove(r.blob);
                rep.fixed << QStringLiteral("removed orphan revision %1 of %2").arg(r.rev).arg(GhUuid::fromWire(r.file).toEngineString());
            }
    }
    // References (dangling ones are legal, W§7) and keywords.
    {
        QSqlQuery q(d);
        q.exec(QStringLiteral("SELECT r.file, r.ref FROM refs r JOIN nodes n ON n.id = r.file AND n.rev = r.rev"));
        // Which file it is goes into the line (type and first path): the ids
        // alone do not tell a test scene from a font without its base font.
        QList<QPair<QByteArray, QByteArray>> dangling;
        while (q.next())
            if (!nodeIds.contains(q.value(1).toByteArray()))
                dangling.append({q.value(0).toByteArray(), q.value(1).toByteArray()});
        for (const auto &dr : std::as_const(dangling)) {
            const GhUuid file = GhUuid::fromWire(dr.first);
            const DbNode n = node(file);
            const auto t = objectType(n.type);
            const QByteArray path = pathName(file).value_or(n.name);
            rep.warnings << QStringLiteral("file %1 (%2 %3) references the missing %4")
                                .arg(file.toEngineString(), t ? QString::fromUtf8(t->name) : QString::number(n.type),
                                     QString::fromUtf8(path), GhUuid::fromWire(dr.second).toEngineString());
        }
        QSqlQuery k(d);
        k.exec(QStringLiteral("SELECT file, keyword FROM file_keywords"));
        while (k.next()) {
            if (!keyword(k.value(1).toInt()))
                rep.problems << QStringLiteral("file %1 carries the unknown keyword %2").arg(hexOf(k.value(0))).arg(k.value(1).toInt());
            if (!fileIds.contains(k.value(0).toByteArray()))
                rep.problems << QStringLiteral("keyword row of the missing file %1").arg(hexOf(k.value(0)));
        }
        QSqlQuery u(d);
        u.exec(QStringLiteral("SELECT COUNT(*) FROM units u WHERE NOT EXISTS (SELECT 1 FROM revisions r WHERE r.file = u.file AND r.rev = u.rev)"));
        if (u.next() && u.value(0).toInt() > 0) {
            rep.problems << QStringLiteral("%1 unit row(s) of no revision").arg(u.value(0).toInt());
            if (fix) {
                writeTxn([](QSqlDatabase &w) {
                    QSqlQuery x(w);
                    return x.exec(QStringLiteral("DELETE FROM units WHERE NOT EXISTS (SELECT 1 FROM revisions r WHERE"
                                                 " r.file = units.file AND r.rev = units.rev)"));
                });
                rep.fixed << QStringLiteral("removed orphan unit rows");
            }
        }
    }
    if (readTxn)
        d.commit();
    // Blob files: every file in blobs/ is used by a revision; no leftovers.
    {
        // Online, a commit may be writing a blob right now (named by its
        // intent, newer than the check, or committed after our snapshot); a
        // commit writes its blob before it takes the write lock, so even a
        // fix (which holds the lock) must leave such blobs alone.
        QSet<QByteArray> inFlight;
        if (online) {
            QDir staging(stagingDir());
            for (const QString &n : staging.entryList({QStringLiteral("*.intent")}, QDir::Files)) {
                QFile f(staging.filePath(n));
                if (f.open(QIODevice::ReadOnly))
                    while (!f.atEnd())
                        inFlight.insert(QByteArray::fromHex(f.readLine().trimmed()));
            }
        }
        QDirIterator it(m_config.absoluteBlobDir(), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString name = it.fileName();
            ++rep.blobs;
            const bool tmp = name.endsWith(QLatin1String(".tmp"));
            const QByteArray id = QByteArray::fromHex(name.left(32).toLatin1());
            if (!tmp && name.endsWith(QLatin1String(".vdb")) && id.size() == 16 && usedBlobs.contains(id))
                continue;
            if (online
                && (inFlight.contains(id) || QFileInfo(path).lastModified().toMSecsSinceEpoch() >= startedMs - 5000
                    || (!tmp && blobUsed(id)))) {
                --rep.blobs;
                continue;
            }
            if (m_blobPins.load() > 0 && !tmp && !blobUsed(id))
                continue; // kept for a running backup (dropBlobFile removes it afterwards)
            rep.problems << QStringLiteral("%1 blob file %2").arg(tmp ? QStringLiteral("unfinished") : QStringLiteral("orphan"), path);
            if (fix && QFile::remove(path))
                rep.fixed << QStringLiteral("removed %1").arg(path);
        }
    }
    // Staging is empty on a stopped directory (open() clears it).
    if (!online && !QDir(stagingDir()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty())
        rep.warnings << QStringLiteral("staging/ is not empty (a server is writing, or it was not opened)");
    return rep;
}

} // namespace obc::db
