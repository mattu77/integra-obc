// OBC Database storage layer (specs/db/storage.md, cited ST§n): one
// relocatable data directory, SQLite metadata (`meta.sqlite`, WAL) and
// immutable `.vdb` blob files written with the OBC codec (V§9).
//
// Thread safety: every method may be called from any thread. Each thread gets
// its own SQLite connection (WAL readers never block the writer); write
// transactions are serialised by one mutex. Small, hot tables (users, groups,
// object types, keywords, HQL table definitions) are cached in memory.
#pragma once

#include "DbConfig.h"
#include "DbTypes.h"

#include <QHash>
#include <QMap>
#include <QSet>
#include <QSqlDatabase>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>

namespace obc::db {

struct DbInitOptions {
    QString serverName = QStringLiteral("VizDbServer");
    QByteArray adminPassword;          // empty = generate (returned in generatedPassword)
    bool fixture = false;              // specs/db/vectors/fixture.md ids
    GhUuid rootId;                     // null = random (fixture: fixed)
    GhUuid fontsId;                    // the system folder /Fonts: null = random (fixture: fixed)
    int pbkdf2Iterations = 310000;     // ST§5.1
    QByteArray generatedPassword;      // out
};

// One stored revision of a file (ST§6.1), newest first in revisions().
struct DbRevisionInfo {
    int rev = 0;
    QByteArray blobId;
    qint64 size = 0;
    quint64 checksum = 0;
    quint32 written = 0;
    int writtenBy = 0;
    QString module;
    bool current = false;
};

// Result of `obc-db check` (ST§10).
struct DbCheckReport {
    QStringList problems; // integrity errors (exit code 10)
    QStringList warnings; // legal but noteworthy (dangling references, unknown owners)
    QStringList fixed;    // what --fix changed
    int files = 0, revisions = 0, blobs = 0;
    bool clean() const { return problems.isEmpty(); }
};

// A deleted file kept in the trash (ST§4.3, keep_deleted_days > 0): its node
// and link rows moved out of the tree, its revisions kept, so the protocol
// never sees it until it is restored.
struct DbTrashEntry {
    GhUuid id;
    int type = 0;
    QByteArray name;
    int owner = 1;
    quint32 deleted = 0;
    int deletedBy = 0;
    quint32 modified = 0;
    int rev = 0;
    qint64 size = 0;
    QList<DbLink> links; // the links it had, oldest first (folders may be gone)
};

// Disk-space guard (ST§12).
enum class DbSpace { Ok, ReadOnly, Critical };

// A file of the search index (P§9): the entry and its folded haystack.
struct DbSearchEntry {
    DbFileEntry entry;
    QStringList hay; // case-folded texts a free-text term may match
};

class DbStore
{
public:
    DbStore();
    ~DbStore();
    DbStore(const DbStore &) = delete;
    DbStore &operator=(const DbStore &) = delete;

    // `obc-db init` (ST§5.2). Fails if the directory already holds an instance.
    static bool initDataDir(const QString &dir, DbInitOptions &opt, QString *error);

    // Opens the directory and recovers from a crash (ST§4.1): blobs named by
    // commit intents in staging/ that no revision uses are removed, then
    // staging/ is cleared. No full scan of blobs/ (ST§11 start-up target).
    bool open(const DbConfig &config, QString *error);
    int recoveredBlobs() const { return m_recovered; }
    bool isOpen() const { return m_open; }
    const DbConfig &config() const { return m_config; }
    QString instanceId() const { return m_instance; }
    GhUuid rootId() const { return m_root; }
    GhUuid fontsFolderId() const { return m_fonts; }
    QString lastError() const;

    // --- cached tables -------------------------------------------------------
    QList<DbUser> users() const;
    std::optional<DbUser> user(int id) const;
    std::optional<DbUser> userByNick(const QByteArray &nick) const; // case-insensitive (P§13 GetUserID)
    QList<DbGroup> groups() const;
    std::optional<DbGroup> group(int id) const;
    QList<DbObjectType> objectTypes() const;
    std::optional<DbObjectType> objectType(int id) const;
    QList<DbKeyword> keywords() const;
    std::optional<DbKeyword> keyword(int id) const;
    std::optional<DbKeyword> keywordByText(const QByteArray &text) const;
    QList<DbHqlTable> hqlTables() const;
    std::optional<DbHqlTable> hqlTable(const QByteArray &name) const;
    std::optional<DbHqlTable> hqlTableById(const GhUuid &id) const;
    bool isAdmin(int userId) const;

    // --- rights (P§7.3); Admin = group 1 bypasses every check ----------------------
    // class(user, node): 0 = U (owner), 1 = G (owner's group), 2 = W.
    int accessClass(int userId, const DbNode &n) const;
    bool mayRead(int userId, const DbNode &n) const;
    bool mayWrite(int userId, const DbNode &n) const;
    bool mayCreateIn(int userId, const DbNode &folder) const;
    bool ownerOrAdmin(int userId, const DbNode &n) const;

    // --- users and groups (P§13 tier C, WEB§3.7); each change one transaction --------
    // u.id 0 = the next free id; returns the id, 0 on failure (error set).
    int addUser(const DbUser &u, const QByteArray &password, QString *error, int iterations = 310000);
    // nick, full name, group, rights, active, pw_state of u.id.
    bool updateUser(const DbUser &u, QString *error);
    // newOwner > 0: nodes owned by the user get that owner first (WEB§3.7).
    bool deleteUser(int id, int newOwner, QString *error);
    bool updateGroup(const DbGroup &g, QString *error);
    // Members move to `moveMembersTo` (CORBA DeleteGroup: Guest [I]; the web refuses non-empty groups).
    bool deleteGroup(int id, int moveMembersTo, QString *error);
    bool clearPassword(int userId, int pwState); // pw_state 1 must be set, 2 empty allowed
    struct LoginInfo {
        quint32 lastLogin = 0;
        QString lastHost;
    };
    QHash<int, LoginInfo> loginInfo() const;
    int nodesOwnedBy(int userId) const;
    int deleteUserSettings(int userId); // viz_UserSettings rows of the user
    // The last active administrator (group 1) must stay.
    int activeAdminCount() const;

    // --- web support (WEB§3, §4) ---------------------------------------------------
    QList<DbJournalEntry> journalEntries(const DbJournalFilter &f) const;
    int deleteJournal(const DbJournalFilter &f);
    DbStats stats() const;
    QHash<int, int> keywordUsage() const;
    QList<GhUuid> filesWithKeyword(int keyword) const;
    bool setNodeExpires(const GhUuid &node, quint32 expires);
    quint32 nodeExpires(const GhUuid &node) const;
    QList<DbHqlRow> addOnRows(const GhUuid &node) const; // sys_AddOn rows whose SystemID is the node
    QString sqliteVersion() const;
    // API tokens: returns the secret once ("obcdb_" + 43 base64url chars).
    QString createToken(int userId, const QString &label, quint32 expires, DbToken *out = nullptr);
    std::optional<DbToken> tokenFor(const QString &secret) const; // expired = none
    QList<DbToken> tokens(int userId) const; // 0 = all users
    bool deleteToken(const QString &id, int userId); // userId 0 = any

    bool verifyPassword(int userId, const QByteArray &password, bool allowEmpty) const;
    bool setPassword(int userId, const QByteArray &password, int iterations = 310000);
    static QString hashPassword(const QByteArray &password, int iterations);
    void recordLogin(int userId, const QString &host);

    // --- tree (reads) --------------------------------------------------------
    DbNode node(const GhUuid &id) const;
    QList<DbNode> children(const GhUuid &parent, int kind) const; // kind 0 = folders + projects; ordered by name
    DbNode childByName(const GhUuid &parent, const QByteArray &name) const;
    int childCount(const GhUuid &parent) const;
    QList<DbLink> linksOfFile(const GhUuid &file) const; // oldest first
    std::optional<DbLink> link(const GhUuid &folder, const GhUuid &file) const;
    // By link order; `after` = cursor file (its link's seq), `limit` 0 = all.
    // `pageBytes` > 0: only the files whose G§7.6 records fit that many bytes (at least one).
    QList<DbFileEntry> filesInFolder(const GhUuid &folder, int typeFilter = 0, const GhUuid &after = {}, int limit = 0,
                                     int pageBytes = 0) const;
    int fileCount(const GhUuid &folder) const;
    GhUuid fileByLinkName(const GhUuid &folder, const QByteArray &name, int type) const;
    DbRevision revision(const GhUuid &file) const; // current revision
    QList<GhUuid> referencedBy(const GhUuid &file) const;
    QList<int> fileKeywords(const GhUuid &file) const;
    // P§13 GetPathName: "/a/b" below the root ("" for the root); a file gets
    // its first folder's path + "/" + link name.
    std::optional<QByteArray> pathName(const GhUuid &id) const;
    QList<DbFileEntry> allFiles() const; // search (first link per file)
    QList<GhUuid> filesWithChecksum(quint64 checksum) const;

    // --- search index (P§9): rebuilt after any tree/content change ---------------
    std::shared_ptr<const QList<DbSearchEntry>> searchIndex() const;
    std::optional<DbFileEntry> fileEntry(const GhUuid &file) const; // first link's name and folder
    quint64 generation() const { return m_generation.load(); }

    // --- staging (ST§4.1): files being written ---------------------------------
    QString stagingDir() const;
    QString stagingPath(qint32 session, const GhUuid &file) const; // staging/<session>/<file>.part
    void removeSessionStaging(qint32 session) const;

    // --- disk-space guard (ST§12) -------------------------------------------------
    DbSpace space() const;        // measured at most every 2 s
    bool writable() const { return space() == DbSpace::Ok; }
    void refreshSpace() const;    // measure now
    void setMinFreeMb(int mb);    // live change of storage.min_free_mb
    void setFreeSpaceOverride(qint64 mb); // tests: pretend this much is free (-1 = measure)
    qint64 freeMb() const;

    // --- revisions (ST§6.1) ----------------------------------------------------
    QList<DbRevisionInfo> revisions(const GhUuid &file) const; // newest first
    // A new revision with the blob, units and references of `rev` (restore is
    // itself undoable). Returns the new revision number, 0 on failure.
    int restoreRevision(const GhUuid &file, int rev, int user, const QString &module, QString *error = nullptr);
    // Drops old revisions beyond revisions.keep and older than keep_days; returns how many.
    int pruneRevisions(const GhUuid &file);

    // Every file's revisions pruned now (Maintenance page); returns how many went.
    int pruneAllRevisions();

    // --- integrity check (ST§10) ------------------------------------------------
    // `online`: a server is using the store. The check then reads one consistent
    // snapshot, never flags blobs of commits in flight, and a fix holds the write
    // lock for its duration (saves wait).
    DbCheckReport check(bool fix, bool online = false);

    // --- trash (ST§4.3) -----------------------------------------------------------
    QList<DbTrashEntry> trash() const; // newest first
    bool inTrash(const GhUuid &file) const;
    int trashCount() const;
    // Back into its folders that still exist (else into `fallback`); refused when
    // a folder already has a file of that name and type.
    bool restoreFromTrash(const GhUuid &file, const GhUuid &fallback, QString *error);
    // Purges one entry (file not null), or every entry deleted before `before`
    // (0 = all). Blobs no revision uses any more are removed. Returns the count.
    int purgeTrash(const GhUuid &file = {}, quint32 before = 0);
    int purgeExpiredTrash(); // older than storage.keep_deleted_days

    // --- maintenance (WEB§3.9) ------------------------------------------------------
    QList<QList<GhUuid>> duplicateGroups() const; // files whose current content has the same checksum
    QList<GhUuid> expiredFiles(quint32 now) const;
    // A new revision of `file` (same blob and units) whose references name
    // `newRef` instead of `oldRef` (P§13 ReplaceReferenceID); 0 if none matched.
    int replaceReference(const GhUuid &file, const GhUuid &oldRef, const GhUuid &newRef, int user, QString *error);
    // A keyword with a given id (import-hub keeps the source's ids).
    bool addKeywordWithId(int id, const QByteArray &text);

    // --- backup support (ST§6.2) ----------------------------------------------------
    // A consistent copy of meta.sqlite (VACUUM INTO, a read transaction).
    bool snapshotMeta(const QString &path, QString *error) const;
    // While pinned, blob files that become unused stay on disk (a backup is
    // copying the blobs of its snapshot); unpinning removes them.
    void pinBlobs();
    void unpinBlobs();

    // --- blobs ---------------------------------------------------------------
    QByteArray readBlob(const QByteArray &blobId, qint64 offset, qint64 length) const;
    QString blobPath(const QByteArray &blobId) const;

    // --- writes (each one SQLite transaction) ---------------------------------
    bool createContainer(const DbNode &n, QString *error = nullptr);
    bool renameNode(const GhUuid &id, const QByteArray &name, int user);
    bool deleteFolder(const GhUuid &id);
    bool moveFolder(const GhUuid &id, const GhUuid &newParent);
    bool setLinkName(const GhUuid &folder, const GhUuid &file, const QByteArray &name);
    bool moveLink(const GhUuid &src, const GhUuid &file, const GhUuid &dst);
    // 0 link removed, 1 last link removed and file deleted, -1 refused (referenced), -2 no such link
    // With keep_deleted_days > 0 a deleted file goes to the trash (ST§4.3); `user` = who deleted it.
    int removeLink(const GhUuid &file, const GhUuid &folder, int user = 0);
    bool addLink(const GhUuid &folder, const GhUuid &file, const QByteArray &name);
    GhUuid copyFile(const GhUuid &src, const GhUuid &srcFolder, const GhUuid &dst, int owner);
    bool killFile(const GhUuid &file, int user = 0);
    bool setCheckedOut(const GhUuid &file, int user);
    // SetDate (P§13): which 0 = created, 1 = modified [I]; Unix seconds.
    bool setNodeDate(const GhUuid &node, int which, quint32 value);
    // Admin writes used by archive imports (P§13 tier B/C). addObjectType with id 0
    // allocates (P§8.8): an existing name is kept, a new one gets the first free id
    // from kFirstAllocatedType (OBC Control's CONTROL_PROJECT registers this way).
    static constexpr int kFirstAllocatedType = 30000;
    bool addObjectType(int id, const QByteArray &name, int flag);
    int addGroup(int requestedId, const QByteArray &name, int rights, bool active); // new id, 0 on failure
    bool setAccess(const GhUuid &node, int access);
    bool setOwner(const GhUuid &node, int user);
    bool setUserActive(int user, bool active);
    // Writes the blob (fsync + rename) and commits the metadata (ST§4.1).
    bool commit(const DbCommit &c, quint64 *checksum = nullptr, QString *error = nullptr, int *revOut = nullptr);
    int addKeyword(const QByteArray &text);
    bool setKeyword(int id, const QByteArray &text);
    bool deleteKeyword(int id);
    bool setFileKeywords(const GhUuid &file, const QList<int> &ids);

    // --- HQL tables and journal (P§10, ST§7) -----------------------------------
    QList<DbHqlRow> hqlRows(const GhUuid &tableId) const; // sys_Journal from the journal table
    std::optional<DbHqlRow> hqlRow(const GhUuid &rowId) const;
    bool insertHqlRow(const DbHqlRow &row);
    bool updateHqlRow(const DbHqlRow &row);
    bool deleteHqlRow(const GhUuid &tableId, const GhUuid &rowId);
    bool lockHqlRow(const GhUuid &rowId, int user);
    // Journal row (sys_Journal). Returns the new row id.
    GhUuid journal(int level, const QByteArray &data, const GhUuid &systemId = {}, quint32 date = 0,
                   const GhUuid &application = {}, const GhUuid &rowId = {});

    static GhUuid serverApplicationId();
    static QByteArray newBlobId();

private:
    QSqlDatabase db() const;
    // One write transaction; `tree` = the change can affect search results.
    bool writeTxn(const std::function<bool(QSqlDatabase &)> &fn, bool tree = true) const;
    // File-scoped changes pass tree = false and name the file here instead.
    void markSearchDirty(const GhUuid &file) const;
    // Commit intents (ST§4.1 crash safety): a durable list of blob ids written
    // before a blob is created or a blob may become unused; removed afterwards.
    QString writeIntent(const QList<QByteArray> &blobIds) const;
    void unlinkUnusedBlobs(const QList<QByteArray> &blobIds);
    // Removes a blob file now, or after the last backup pin goes.
    void dropBlobFile(const QByteArray &blobId);
    bool migrate(int from, QString *error);
    bool blobUsed(const QByteArray &blobId) const;
    QList<QByteArray> blobsOf(const GhUuid &file) const;
    int recover();
    void loadCaches();
    void loadHqlTables();
    QString m_connPrefix;

    DbConfig m_config;
    bool m_open = false;
    QString m_dbPath;
    QString m_instance;
    GhUuid m_root;
    GhUuid m_fonts;
    mutable std::recursive_mutex m_write; // recursive: an online check --fix holds it around its writes

    mutable std::shared_mutex m_cacheLock;
    QMap<int, DbUser> m_users;
    QMap<int, DbGroup> m_groups;
    QMap<int, DbObjectType> m_types;
    QMap<int, DbKeyword> m_keywords;
    QList<DbHqlTable> m_tables;

    struct BlobFiles;
    std::unique_ptr<BlobFiles> m_blobs;
    int m_recovered = 0;
    std::atomic<int> m_blobPins{0};
    std::mutex m_deferLock;
    QList<QByteArray> m_deferred; // unused blobs kept while pinned
    mutable std::atomic<quint64> m_generation{1};
    mutable std::atomic<quint64> m_intentSerial{0};
    // search index cache
    mutable std::mutex m_searchLock;
    mutable std::shared_ptr<const QList<DbSearchEntry>> m_search;
    mutable QHash<GhUuid, int> m_searchPos; // file -> index position
    mutable QSet<GhUuid> m_searchDirty;     // files changed since the last search
    mutable bool m_searchFull = true;       // rebuild everything
    // space guard
    mutable std::mutex m_spaceLock;
    mutable qint64 m_spaceCheckedMs = 0;
    mutable DbSpace m_space = DbSpace::Ok;
    mutable qint64 m_freeMb = -1;
    std::atomic<qint64> m_freeOverride{-1};
    std::atomic<int> m_minFreeMb{1000};
};

} // namespace obc::db
