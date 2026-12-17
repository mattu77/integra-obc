// Asynchronous client for the asset server (Graphic Hub protocol, specs
// specs/protocol/gh-corba.md and, for whole files, writes, locks and deletes,
// gh-corba-write.md; those parts are in AssetServerFiles.cpp). Everything runs on the thread that owns the
// object, driven by its event loop; no call ever blocks (except
// logoffAndWait(), meant for shutdown).
//
// Callbacks take (const GhError &, result). When a `context` object is given
// and it is destroyed before the reply arrives, the callback is dropped.
#pragma once

#include "GhError.h"
#include "GhFiles.h"
#include "GhRecords.h"
#include "GhUuid.h"
#include "Giop.h"

#include <QCache>
#include <QHostAddress>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVariant>

#include <deque>
#include <functional>

class QTcpServer;
class QTimer;

namespace obc::gh {

class GiopConnection;

struct GhServerConfig {
    QString namingHost = QStringLiteral("127.0.0.1");
    quint16 namingPort = 19396;
    QString serverName = QStringLiteral("VizDbServer");
};

struct GhUser {
    int id = 0;
    QString nickName;
    QString fullName;
};

struct GhObjectInfo {
    GhUuid id;
    QString name;
    int type = 0;
    QString path;          // relative to the root, "/folder/sub"
    int owner = 0;
    int lockedBy = 0;      // user id, 0 = free
    int checkedOutBy = 0;  // user id, 0 = not checked out
    int access = 0;
    quint32 created = 0;
    quint32 modified = 0;
};

struct HqlResult {
    HqlHeader header;
    QList<QList<HqlCell>> rows;
    bool empty = false; // HQLEngineError 100
};

// Folder/file change codes used with SendUpdateIn* (§9.2, W§13).
namespace Update {
constexpr int FolderAdded = 1024;
constexpr int FolderRemoved = 2048;
constexpr int FileAdded = 256;
constexpr int FileRemoved = 512;
constexpr int LockChanged = 1;
constexpr int FolderRenamed = 2;
constexpr int FileRenamed = 4;
constexpr int FileDeleted = 2048;
constexpr int FileOverwritten = 512; // SendUpdateInFile after an overwrite (W§5.3)
} // namespace Update

// UpdateInDBEngine event codes (§9.1).
namespace DbEvent {
constexpr int RowInserted = 13;
constexpr int RowDeleted = 15;
constexpr int FolderCreated = 100;
constexpr int FolderDeleted = 101;
constexpr int FolderRenamed = 103;
constexpr int FileAdded = 106;
constexpr int FileLinkRemoved = 107;
constexpr int FileMoved = 108;
constexpr int LinkRenamed = 111;
constexpr int FileLocked = 113;
constexpr int FileUnlocked = 114;
constexpr int CheckedOut = 115;
constexpr int CheckedIn = 116;
// W§13
constexpr int FileOverwritten = 109;
constexpr int FolderLinkAdded = 110;
constexpr int KeywordsChanged = 117;
constexpr int FileKilled = 120;
} // namespace DbEvent

class AssetServerClient : public QObject
{
    Q_OBJECT
public:
    enum class State { Disconnected, Connecting, Connected, LoggingIn, LoggedIn };
    Q_ENUM(State)

    template<typename T> using Callback = std::function<void(const GhError &, T)>;
    using Done = std::function<void(const GhError &)>;
    using RawCallback = std::function<void(const GhError &, const QVariantList &)>;

    explicit AssetServerClient(QObject *parent = nullptr);
    ~AssetServerClient() override;

    // --- session --------------------------------------------------------------
    // Naming bootstrap + pre-login queries. Emits connected() or connectionFailed().
    void connectToServer(const GhServerConfig &config);
    // Emits loggedIn() or loginFailed(). Connects first if needed.
    void login(const QString &user, const QString &password);
    // Logoff (W§9): releases every lock of the session at once.
    void logoff(Done done = {});
    // For application shutdown: Logoff, wait up to `msecs` for the reply, close.
    void logoffAndWait(int msecs = 1500);
    void disconnectFromServer();

    State state() const { return m_state; }
    bool isLoggedIn() const { return m_state == State::LoggedIn; }
    const GhServerConfig &config() const { return m_config; }
    qint32 sessionId() const { return m_session; }
    int userId() const { return m_userId; }
    QString userName() const { return m_userName; }
    QString userFullName() const { return m_userFullName; }
    QString groupName() const { return m_groupName; }
    GhUuid rootId() const { return m_root; }
    QString serverVersion() const { return m_version; }
    const QList<GhUser> &users() const { return m_users; }
    QString userNick(int id) const;
    quint16 receiverPort() const;

    // Client identity sent with Login (§5.2). Defaults: module "obc_editor",
    // flags 0x80000000 (GUI class). OBC_GH_MODULE / OBC_GH_CLIENT_FLAGS override.
    void setModuleName(const QString &m) { m_module = m; }
    QString moduleName() const { return m_module; }

    // Read-only mode (OBC Database import-hub, specs/db/storage.md ST§8.1):
    // every request on any connection of this client must pass `allow`, others
    // are refused locally (GhError::Refused) and never reach the hub; the
    // post-login notification and session setting (SendUpdateInUserCollection,
    // SetSessionCheckFrequency) are skipped. `trace` sees every request sent.
    void setRequestGuard(std::function<bool(const QString &operation)> allow) { m_guard = std::move(allow); }
    void setRequestTrace(std::function<void(const QString &operation)> trace) { m_trace = std::move(trace); }
    bool readOnly() const { return bool(m_guard); }

    // --- generic call on the VizDb object ---------------------------------------
    void invoke(const QString &operation, const QVariantList &args, QObject *context, RawCallback cb);
    // Same, with reply strings as the hub's bytes (QByteArray) instead of
    // decoded text: names are opaque bytes (W§10).
    void invokeRaw(const QString &operation, const QVariantList &args, QObject *context, RawCallback cb);

    // --- tree and files -----------------------------------------------------------
    // Projects then folders below `parent` (full records, mask 0x656).
    void listChildren(const GhUuid &parent, QObject *ctx, Callback<QList<FolderRecord>> cb);
    // All files of a folder (typeFilter 0 = all types).
    void listFiles(const GhUuid &folder, QObject *ctx, Callback<QList<FileRecord>> cb, int typeFilter = 0);
    void unitLists(const QList<GhUuid> &files, QObject *ctx, Callback<QList<UnitListRecord>> cb);
    // Encoded image (JPEG) of a file's icon unit; empty when the file has none.
    // Cached in memory and (optionally) on disk, keyed by id + modified time.
    void thumbnail(const GhUuid &file, quint32 modified, QObject *ctx, Callback<QByteArray> cb,
                   const QString &unit = QStringLiteral("Icon"));
    void setDiskCacheEnabled(bool on) { m_diskCache = on; }
    void objectInfo(const GhUuid &id, QObject *ctx, Callback<GhObjectInfo> cb);
    void pathName(const GhUuid &id, QObject *ctx, Callback<QString> cb);
    // Locking user and checked-out-by user of a file.
    void lockState(const GhUuid &file, QObject *ctx, Callback<QPair<int, int>> cb);
    void subFolderId(const GhUuid &parent, const QString &name, QObject *ctx, Callback<GhUuid> cb);
    void fileId(const GhUuid &folder, const QString &name, int type, QObject *ctx, Callback<GhUuid> cb);
    // "/a/b/c" (relative to the root) -> folder id.
    void resolveFolderPath(const QString &path, QObject *ctx, Callback<GhUuid> cb);
    void parentFolder(const GhUuid &id, QObject *ctx, Callback<GhUuid> cb);
    void typeExists(int type, QObject *ctx, Callback<bool> cb);

    // --- search and HQL ---------------------------------------------------------------
    void search(const QString &text, QObject *ctx, Callback<QList<SearchHit>> cb);
    void hql(const QString &statement, QObject *ctx, Callback<HqlResult> cb);

    // --- writes (each sends the SendUpdateIn* notifications of §10.7) -----------------
    void createFolder(const GhUuid &parent, const QString &name, QObject *ctx, Callback<GhUuid> cb);
    // CreateSubProject, the arguments of CreateSubFolder (W§12). The parent has
    // to be a project (the root is one): inside a folder the server refuses
    // ("Invalid FunctionCall") and the caller makes a folder.
    void createProject(const GhUuid &parent, const QString &name, QObject *ctx, Callback<GhUuid> cb);
    // What Viz Artist's archive import sends after a file or folder exists
    // (W§12a). SetDate(node, which, Unix seconds): 0 = created, 1 = modified;
    // a time of 0 means now. SetOwner puts the access mask back to 0x0FFF, so
    // SetAccess goes after it.
    void setDate(const GhUuid &node, int which, quint32 seconds, QObject *ctx, Done cb);
    void setAccess(const GhUuid &node, int access, QObject *ctx, Done cb);
    void setOwner(const GhUuid &node, int user, QObject *ctx, Done cb);
    void renameFolder(const GhUuid &folder, const QString &name, QObject *ctx, Done cb);
    void deleteFolder(const GhUuid &parent, const GhUuid &folder, QObject *ctx, Done cb);
    void duplicateFile(const GhUuid &folder, const GhUuid &file, const QString &newName, QObject *ctx,
                       Callback<GhUuid> cb);
    void copyFile(const GhUuid &srcFolder, const GhUuid &file, const GhUuid &dstFolder, QObject *ctx,
                  Callback<GhUuid> cb);
    void renameFile(const GhUuid &folder, const GhUuid &file, const QString &name, QObject *ctx, Done cb);
    void moveFile(const GhUuid &srcFolder, const GhUuid &file, const GhUuid &dstFolder, QObject *ctx, Done cb);
    // Removes the file's link from `folder`, after the W§7.2 pre-checks
    // (refused while other files use it, or while it is locked by another
    // session or checked out). Same as deleteFileGuarded() with no options.
    void deleteFile(const GhUuid &folder, const GhUuid &file, QObject *ctx, Done cb);
    void checkOut(const GhUuid &file, QObject *ctx, Done cb);
    void checkIn(const GhUuid &file, QObject *ctx, Done cb);

    // Names the hub accepts for files and folders: no spaces or reserved
    // characters, at most kMaxNameBytes UTF-8 bytes (W§10).
    static bool isValidName(const QString &name, QString *why = nullptr);

    // --- whole files (W§3) ----------------------------------------------------------
    // The file-level sequences below (reads, writes, delete checks) run one
    // at a time per client, in call order, so that a file is never opened
    // twice by this session. Each one closes what it opened, also on errors.
    //
    // Open, units with attributes and bytes (fragment by fragment), references,
    // optionally the header and the folder / referenced-by links, close.
    void readFile(const GhUuid &file, QObject *ctx, Callback<GhFileContent> cb, const GhReadOptions &options = {});
    // Only the stored VERSION unit's bytes (V§5.5; empty when the file has none).
    void versionUnit(const GhUuid &file, QObject *ctx, Callback<QByteArray> cb);
    // `root` and every file it references, recursively, each once (W§3.1).
    // The root comes first; at most `maxFiles` files.
    void readAssetClosure(const GhUuid &root, QObject *ctx, Callback<QList<GhFileContent>> cb, int maxFiles = 1000);
    // The three link lists with folder link names (W§4.1); opens the file.
    void fileLinks(const GhUuid &file, QObject *ctx, Callback<GhFileLinks> cb);
    // Metadata without opening (W§3.2).
    void fileChecksum(const GhUuid &file, QObject *ctx, Callback<quint64> cb); // lo | hi << 32
    void originalChecksum(const GhUuid &file, QObject *ctx, Callback<QByteArray> cb);
    void modifiedUser(const GhUuid &file, QObject *ctx, Callback<int> cb);
    // Number of files that reference each file, one GetSelectedFilePool
    // (mask 0x8000, W§3.3); in the order of `files`.
    void referencedByCounts(const QList<GhUuid> &files, QObject *ctx, Callback<QList<int>> cb);
    void objectTypes(QObject *ctx, Callback<QList<GhObjectType>> cb); // W§11
    // The id of an object type by name (ExistObjectTypeName, P§13); 0 when the server
    // does not know it.
    void objectTypeId(const QString &name, QObject *ctx, Callback<int> cb);
    // The id of a type of the client's own (OBC Control's CONTROL_PROJECT): looked up by
    // name, registered when absent with AddObjectType(id 0 = the server allocates,
    // specs/db/protocol.md P§8.8; an administrator's call on OBC Database and Graphic Hub).
    void ensureObjectType(const QString &name, QObject *ctx, Callback<int> cb);

    // --- writing (W§5) --------------------------------------------------------------------
    // Creates a file: existence check, client-generated id, attributes,
    // fragments, references in list-2 order, CloseFile, SendUpdateInFolder.
    // The caller provides the complete unit set including VERSION. On an
    // error after OpenFileCreate the file is closed and its link removed again.
    void createFile(const GhNewFile &file, QObject *ctx, Callback<GhUuid> cb);
    // Plain Save of a stored file (W§5.3): under this session's lock (taken
    // for the write and released afterwards when it was not held before),
    // OpenFileTruncate, every unit and reference again, CloseFile,
    // SendUpdateInFile(512). With `version` the stored VERSION unit is read
    // first and replaced by version(stored) (W§5.4); `content` must then have
    // a VERSION unit. A failed write is retried once from OpenFileTruncate.
    void overwriteFile(const GhUuid &file, const GhFileWrite &content, const GhVersionUpdate &version, QObject *ctx,
                       Done cb);

    // --- locks (W§6) ---------------------------------------------------------------------------
    // LockFileID + SendUpdateInFile(1); the file joins ownLocks().
    void lockFile(const GhUuid &file, QObject *ctx, Done cb);
    // Only for a lock this session took and the hub still lists as ours
    // (GetNextLockFileID); anything else is refused without calling
    // UnlockFileID (W§6.2: never unlock another session's lock).
    void unlockFile(const GhUuid &file, QObject *ctx, Done cb);
    // The session's own locks as the hub reports them (GetNextLockFileID).
    void listOwnLocks(QObject *ctx, Callback<QList<GhUuid>> cb);
    // Locks taken through this client (re-taken after a reconnect).
    QList<GhUuid> ownLocks() const { return m_ownLocks.values(); }
    bool holdsLock(const GhUuid &file) const { return m_ownLocks.contains(file); }

    // --- links and deletes (W§4.2, §7) -----------------------------------------------------------
    // Links an existing file into another folder under `linkName`.
    // `asStored`: a name from an archive, sent as it is (not checked as an editor's name).
    void linkFile(const GhUuid &file, const GhUuid &folder, const QString &linkName, QObject *ctx, Done cb,
                  bool asStored = false);
    // Computes what a delete of `file` from `folder` would do, with all the
    // W§7.2 pre-checks; nothing is changed.
    void planDelete(const GhUuid &folder, const GhUuid &file, const GhDeleteOptions &options, QObject *ctx,
                    Callback<GhDeletePlan> cb);
    // Runs a plan from planDelete() (refused if the plan has refusals). Each
    // referenced file is checked again right before its links are removed.
    void executeDelete(const GhDeletePlan &plan, QObject *ctx, Callback<GhDeleteResult> cb);
    void deleteFileGuarded(const GhUuid &folder, const GhUuid &file, const GhDeleteOptions &options, QObject *ctx,
                           Callback<GhDeleteResult> cb);
    // KillFile (W§7.1): deletes regardless of links. Not part of any normal
    // path; refused when any file references `file` or another session locked it.
    void killFileGuarded(const GhUuid &file, QObject *ctx, Done cb);

    // --- keywords (W§8) ----------------------------------------------------------------------------
    void listKeywords(QObject *ctx, Callback<QList<GhKeyword>> cb);
    void fileKeywords(const GhUuid &file, QObject *ctx, Callback<QList<int>> cb);
    // Id of a keyword text; 0 when it does not exist.
    void keywordId(const QString &text, QObject *ctx, Callback<int> cb);
    // Hub-wide keyword list: explicit user actions only (W§8).
    void addKeyword(const QString &text, QObject *ctx, Callback<int> cb);
    void renameKeyword(int id, const QString &text, QObject *ctx, Done cb);
    void deleteKeyword(int id, QObject *ctx, Done cb);
    // Replaces the file's keyword list (count 0 clears it).
    void setFileKeywords(const GhUuid &file, const QList<int> &ids, QObject *ctx, Done cb);
    // W§8 recipe: find or add the keyword, then set the file's list + the new id.
    // The callback gets the keyword id and whether it was newly added.
    void addFileKeyword(const GhUuid &file, const QString &text, QObject *ctx, Callback<QPair<int, bool>> cb);
    void removeFileKeyword(const GhUuid &file, int id, QObject *ctx, Done cb);

    // --- session lifetime (W§9) ---------------------------------------------------------------------
    // With auto-reconnect on, a lost connection is followed by naming
    // bootstrap + Login with the same user (the password is kept in memory
    // only), the own locks are re-taken and reconnected() is emitted. Off by
    // default. While logged in, a missing hub Ping for longer than
    // `liveCheckSecs` triggers one cheap round trip to detect a dead link.
    void setAutoReconnect(bool on) { m_autoReconnect = on; }
    bool autoReconnect() const { return m_autoReconnect; }
    void setLiveCheckSeconds(int secs) { m_liveCheckSecs = secs; }

signals:
    void stateChanged(obc::gh::AssetServerClient::State state);
    void connected();
    void connectionFailed(const QString &reason);
    void loggedIn();
    void loginFailed(const QString &reason);
    void disconnected(const QString &reason);

    // Receiver callbacks (§4, §9)
    void folderChanged(const obc::gh::GhUuid &folder, int what);
    void fileChanged(const obc::gh::GhUuid &id, int what);
    void dbEvent(const obc::gh::GhUuid &id1, const obc::gh::GhUuid &id2, const obc::gh::GhUuid &id3, int event);
    void userCollectionChanged(int userId, int what);
    void keywordCollectionChanged(int keywordId, int what); // W§8, after SendUpdateInKeywordCollection
    void pinged();

    // W§9 reconnect path.
    void reconnecting(int attempt);
    void reconnected();
    // A lock held before a reconnect could not be taken again.
    void lockLost(const obc::gh::GhUuid &file, const QString &reason);

private:
    struct Endpoint {
        QString host;
        quint16 port = 0;
        QByteArray key;
    };
    struct ThumbRequest {
        QString cacheKey;
        GhUuid id;
        QString unit;
        quint32 modified = 0;
    };
    struct ThumbWaiter {
        QPointer<QObject> ctx;
        bool hasCtx = false;
        Callback<QByteArray> cb;
    };

    void setState(State s);
    void fail(const QString &reason);
    void callOn(GiopConnection *conn, const QByteArray &key, const QString &op, const QVariantList &args,
                RawCallback cb, int timeoutMs = 30000, bool rawStrings = false);
    static QVariantList decodeReply(const GiopMessage &m, const char *sig, GhError *err, bool rawStrings = false);
    QList<Endpoint> endpointsFor(const Ior &ior, const QString &preferredHost) const;
    void connectFirst(QList<Endpoint> endpoints, std::function<void(GiopConnection *, const Endpoint &)> ok,
                      std::function<void(const QString &)> failed, QString lastError = {});
    GiopConnection *newConnection();
    QList<ListenPoint> listenPoints(const QHostAddress &local) const;
    void startListener();
    void namingIsA(GiopConnection *conn, const QByteArray &key, bool allowForward);
    void namingResolve(GiopConnection *conn, const QByteArray &key);
    void onHubConnected(GiopConnection *conn, const Endpoint &ep);
    void preLogin();
    void fetchUsers(qint16 prev);
    void doLogin(const QString &user, const QString &password);
    void postLogin();
    void serveRequest(GiopConnection *conn, const GiopMessage &m);
    void onHubDisconnected();

    // `filter` = the arguments between the cursor and the data buffer.
    void iteratePool(const QString &op, const GhUuid &parent, const QVariantList &filter,
                     std::function<GhUuid(const QByteArray &blob, int count)> page, std::function<void(const GhError &)> done,
                     GhUuid cursor = {}, int guard = 0);
    void pumpThumbnails();
    void finishThumbnail(const ThumbRequest &req, const QByteArray &image);
    QString diskCachePath(const QString &key) const;
    void sendUpdateInFolder(const GhUuid &folder, int what);
    void sendUpdateInFile(const GhUuid &id, int what);
    void runNextHql();
    void pollSearch(int generation, int attempts);

    // AssetServerFiles.cpp
    struct FileJobRunner;
    void enqueueFileJob(std::function<void(std::function<void()> finished)> job);
    void runNextFileJob();
    void doReadFile(const GhUuid &file, const GhReadOptions &options, Callback<GhFileContent> cb);
    void readLinks(const GhUuid &file, bool folders, bool referencedBy, bool references, Callback<GhFileLinks> cb);
    void doCreateFile(const GhNewFile &file, Callback<GhUuid> cb);
    void doOverwrite(const GhUuid &file, const GhFileWrite &content, const GhVersionUpdate &version, Done cb);
    void writeContent(const GhUuid &file, const GhFileWrite &content, Done cb);
    void readVersionUnit(const GhUuid &file, Callback<QByteArray> cb);
    struct FileState {
        GhUuid id;
        QString name;
        int lockedBy = 0;
        int checkedOutBy = 0;
        bool lockedByOther = false;
        GhFileLinks links;
    };
    void inspectFile(const GhUuid &file, const QSet<GhUuid> &ownLocks, Callback<FileState> cb);
    void doPlanDelete(const GhUuid &folder, const GhUuid &file, const GhDeleteOptions &options, Callback<GhDeletePlan> cb);
    void doExecuteDelete(const GhDeletePlan &plan, Callback<GhDeleteResult> cb);
    void iterateOwnLocks(Callback<QList<GhUuid>> cb);
    void notifyKeywords(int id);
    void scheduleReconnect();
    void retakeLocks(QList<GhUuid> files, int round);
    void checkAlive();

    GhServerConfig m_config;
    State m_state = State::Disconnected;
    GiopConnection *m_naming = nullptr;
    GiopConnection *m_db = nullptr;
    QByteArray m_dbKey;
    QTcpServer *m_listener = nullptr;
    QList<GiopConnection *> m_accepted;
    QByteArray m_receiverKey = QByteArrayLiteral("OBC/Receiver/0");
    QList<ListenPoint> m_listenPoints;
    QString m_clientHost;
    QString m_module;
    quint32 m_clientFlags = 0x80000000u;

    qint32 m_session = 0;
    int m_userId = 0;
    QString m_userName;
    QString m_userFullName;
    QString m_groupName;
    GhUuid m_root;
    QString m_version;
    QList<GhUser> m_users;
    QHash<int, QString> m_nickCache;
    QString m_pendingUser;
    QString m_pendingPassword;
    bool m_loginQueued = false;
    int m_bootstrapGeneration = 0;

    // thumbnails
    QCache<QString, QByteArray> m_thumbCache;
    QHash<QString, QList<ThumbWaiter>> m_thumbWaiters;
    std::deque<ThumbRequest> m_thumbQueue;
    int m_thumbInFlight = 0;
    bool m_diskCache = true;

    // HQL (one statement at a time per session)
    struct HqlJob {
        QString statement;
        QPointer<QObject> ctx;
        bool hasCtx = false;
        Callback<HqlResult> cb;
    };
    std::deque<HqlJob> m_hqlQueue;
    bool m_hqlBusy = false;

    // whole-file sequences (one at a time)
    std::deque<std::function<void(std::function<void()>)>> m_fileJobs;
    bool m_fileJobBusy = false;
    int m_fileJobGeneration = 0;
    QSet<GhUuid> m_ownLocks;

    // reconnect / liveness (W§9)
    bool m_autoReconnect = false;
    bool m_reconnecting = false;
    int m_reconnectAttempt = 0;
    QString m_sessionUser;
    QString m_sessionPassword; // memory only, for auto-reconnect
    QList<GhUuid> m_locksToRetake;
    QTimer *m_liveTimer = nullptr;
    qint64 m_lastPing = 0;
    int m_liveCheckSecs = 150;
    bool m_liveCheckBusy = false;

    // read-only guard (setRequestGuard)
    std::function<bool(const QString &)> m_guard;
    std::function<void(const QString &)> m_trace;

    // search
    int m_searchGeneration = 0;
    QPointer<QObject> m_searchCtx;
    bool m_searchHasCtx = false;
    Callback<QList<SearchHit>> m_searchCb;
};

} // namespace obc::gh
