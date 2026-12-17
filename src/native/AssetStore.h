// Where the native backend loads and saves assets (specs/native/persistence.md,
// cited NP§n): the editor's own hub session through GhAssetStore (NB§3.5), or
// an in-memory store for tests and tools (differential.md ND§2.3: the
// FakeGhHub of the offline corpus runs). The interface is asynchronous like
// the hub; the memory store answers at once.
#pragma once

#include "codec/AssetId.h"
#include "codec/AssetPackage.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>
#include <optional>

namespace obc::gh {
class AssetServerClient;
} // namespace obc::gh

namespace obc::native {

struct AssetInfo {
    codec::AssetId id;
    QString name;
    QString folderPath; // "/vizartist-qt-test"
    int type = 0;       // 48 scene, 15 image, … (V§3)
    int lockingUser = 0;
    bool lockedByUs = false;
    QString path() const { return folderPath == QLatin1String("/") ? u'/' + name : folderPath + u'/' + name; }
};

// One folder on the path of an archived file, from the archive's folder record
// (specs/db/storage.md ST§8.2): what a missing folder is created with.
struct ArchivedFolder {
    QString name;
    bool project = false; // a project (kind 2), not a folder
    quint32 created = 0;  // the archived creation date; 0 = none
};

class AssetStore
{
public:
    virtual ~AssetStore() = default;
    using Done = std::function<void(const QString &error)>; // empty error = success

    // The editor's hub session (offline when the client is not logged in).
    static std::shared_ptr<AssetStore> forHub(gh::AssetServerClient *client);

    virtual bool isOnline() const = 0;
    // `DATABASE STATUS` payload (H-05).
    virtual QString statusLine() const = 0;
    virtual QString userName() const = 0;

    // The file and every file it references, recursively, each once, the root first (NP§1).
    virtual void fetchClosure(const codec::AssetId &id, std::function<void(QList<codec::AssetItem>, QString error)> cb) = 0;
    virtual void info(const codec::AssetId &id, std::function<void(std::optional<AssetInfo>)> cb) = 0;
    // The stored VERSION unit of a file (V§5.5: who saved it); empty when unknown.
    virtual void versionUnit(const codec::AssetId &id, std::function<void(QByteArray)> cb) { Q_UNUSED(id); cb({}); }
    // "/folder/name" → the file of that name in the folder (any type when type = 0).
    virtual void findFile(const QString &path, int type, std::function<void(std::optional<codec::AssetId>)> cb) = 0;
    virtual void folderExists(const QString &folderPath, std::function<void(bool)> cb) = 0;
    // Every file of `type` in the store, in any folder (FONT_LIBRARY, the font import's
    // duplicate check); empty when offline.
    virtual void listType(int type, std::function<void(QList<AssetInfo>)> cb) = 0;
    // Creates missing folders on the way (archive import, NP§5.3 rule 3).
    virtual void ensureFolder(const QString &folderPath, Done cb) = 0;
    // The same from the archive's folder records, root downwards: a missing
    // one is created as Viz Artist's import creates it (ST§8.2) — a project
    // where the archive has a project, with the archived creation date, owned by
    // this session's user, access 0x0FFF, never modified. Existing folders are
    // left as they are. The default knows paths only.
    virtual void ensureArchivedFolders(const QList<ArchivedFolder> &chain, Done cb);
    // Links a stored file into a further folder under `linkName` (AR§5.3: a file
    // lies in every folder the archive links it into). No error when it is
    // linked there already; an error when another file of that name and type
    // is there. The default has one folder per file and does nothing.
    virtual void linkInto(const codec::AssetId &id, int type, const QString &folderPath, const QString &linkName, Done cb)
    {
        Q_UNUSED(id);
        Q_UNUSED(type);
        Q_UNUSED(folderPath);
        Q_UNUSED(linkName);
        cb({});
    }
    // The store's user of a nick name (0 = none) and whether a user id exists:
    // the owner of an imported file (codec::viaImportOwner).
    virtual int userIdOf(const QString &nickName) const
    {
        Q_UNUSED(nickName);
        return 0;
    }
    virtual bool hasUser(int id) const { return id == userId(); }
    virtual void isWritable(const QString &folderPath, std::function<void(bool)> cb) = 0;

    // A new file `name` in `folderPath` (W§5.2) with a client id (`id` null =
    // a fresh one; archive import keeps the archived id). Returns the id.
    virtual void create(const QString &folderPath, const QString &name, const codec::AssetItem &item,
                        const codec::AssetId &id, std::function<void(codec::AssetId, QString error)> cb) = 0;
    // Overwrites a stored file (W§5.3), the save record prepended to VERSION.
    virtual void overwrite(const codec::AssetId &id, const codec::AssetItem &item, Done cb) = 0;

    // Archive import (NP§5.3 rule 3–4, ST§8.2): the item with its archived id,
    // name and units as given (attributes as archived; the caller prepended the
    // import's record to VERSION), and what the item carries besides: a created
    // file gets its rights, owner (a user id of this store), creation and
    // modification dates; a replaced one its modification date. The checksum is
    // the server's (V§7). `replace` overwrites the existing file of that id,
    // else it is created. What a server refuses stays as the server made it.
    virtual void restore(const QString &folderPath, const codec::AssetItem &item, bool replace, Done cb) = 0;
    // The folder's id (archive folder records, NP§5.1).
    virtual void folderId(const QString &folderPath, std::function<void(std::optional<codec::AssetId>)> cb) = 0;
    virtual int userId() const = 0;
    // Removes a file (its folder link, W§7.2 pre-checks); tests and tools only.
    virtual void deleteFile(const codec::AssetId &id, Done cb) = 0;

    // Locks (NP§3).
    virtual void lock(const codec::AssetId &id, Done cb) = 0;
    virtual void unlock(const codec::AssetId &id, Done cb) = 0; // only own locks
    virtual void lockingUser(const codec::AssetId &id, std::function<void(int user, QString error)> cb) = 0;

    // The type id the store registers for a hub type name (W§11; 0 = none).
    // Database-dependent beyond the fixed ids (MATERIAL_DEFINITION, …).
    virtual void typeIdOf(const QString &typeName, std::function<void(int)> cb);
    // The id the in-memory store uses for MATERIAL_DEFINITION [I: the hub's
    // id is database-dependent; OBC's own stores use this one].
    static constexpr int kMemoryMaterialDefinitionType = 1047;
};

// An in-memory hub: files by id with a name and folder, locks by session.
class MemoryAssetStore : public AssetStore
{
public:
    struct File {
        codec::AssetItem item;
        QString folderPath;
        int lockingUser = 0;
    };
    MemoryAssetStore();
    // Seeds a file (its id, name and type from the item).
    void put(const codec::AssetItem &item, const QString &folderPath);
    // Seeds every item of a .vdb blob or a .via archive.
    bool putFile(const QString &path, const QString &folderPath, QString *error = nullptr);
    // A folder of .vdb / .via closures that mirrors the store (obc-renderer's
    // `assets.dir`, OO§6.1; the split tests' shared store, SM§4.1): its files
    // are loaded now and whenever one appears or changes (sub-folders are hub
    // folders); every create / overwrite / restore writes `<folder>/<id>.vdb`
    // there, a delete removes it. Two processes on one directory see each
    // other's files; locks stay per process.
    void setMirrorDirectory(const QString &dir);
    QString mirrorDirectory() const { return m_mirror; }
    const File *file(const codec::AssetId &id) const;
    std::optional<codec::AssetId> idOf(const QString &path) const;
    void remove(const codec::AssetId &id);
    QList<codec::AssetId> ids() const;
    void setOnline(bool on) { m_online = on; }
    void addFolder(const QString &path) { m_folders.insert(path); }

    bool isOnline() const override { return m_online; }
    QString statusLine() const override;
    QString userName() const override { return QStringLiteral("Admin"); }
    void fetchClosure(const codec::AssetId &id, std::function<void(QList<codec::AssetItem>, QString)> cb) override;
    void info(const codec::AssetId &id, std::function<void(std::optional<AssetInfo>)> cb) override;
    void findFile(const QString &path, int type, std::function<void(std::optional<codec::AssetId>)> cb) override;
    void folderExists(const QString &folderPath, std::function<void(bool)> cb) override;
    void listType(int type, std::function<void(QList<AssetInfo>)> cb) override;
    void ensureFolder(const QString &folderPath, Done cb) override;
    void isWritable(const QString &folderPath, std::function<void(bool)> cb) override;
    void create(const QString &folderPath, const QString &name, const codec::AssetItem &item, const codec::AssetId &id,
                std::function<void(codec::AssetId, QString)> cb) override;
    void overwrite(const codec::AssetId &id, const codec::AssetItem &item, Done cb) override;
    void restore(const QString &folderPath, const codec::AssetItem &item, bool replace, Done cb) override;
    void folderId(const QString &folderPath, std::function<void(std::optional<codec::AssetId>)> cb) override;
    int userId() const override { return m_user; }
    void deleteFile(const codec::AssetId &id, Done cb) override
    {
        remove(id);
        cb({});
    }
    void lock(const codec::AssetId &id, Done cb) override;
    void unlock(const codec::AssetId &id, Done cb) override;
    void lockingUser(const codec::AssetId &id, std::function<void(int, QString)> cb) override;
    void versionUnit(const codec::AssetId &id, std::function<void(QByteArray)> cb) override;
    // Tests: a lock held by another session.
    void lockAsOther(const codec::AssetId &id) { if (auto it = m_files.find(id); it != m_files.end()) it->lockingUser = 99; }
    void setReadOnlyFolder(const QString &path) { m_readOnly.insert(path); }

private:
    void rescan() const;
    void mirrorWrite(const File &f) const;
    void putScanned(const codec::AssetItem &item, const QString &folderPath) const;

    QSet<QString> m_readOnly;
    mutable QHash<codec::AssetId, File> m_files;
    mutable QSet<QString> m_folders;
    bool m_online = true;
    int m_user = 1;
    QString m_mirror;
    struct Seen {
        qint64 mtime = 0;
        qint64 size = 0;
    };
    mutable QHash<QString, Seen> m_seen;       // mirror file → what was loaded
    mutable QHash<codec::AssetId, QString> m_mirrorPath; // id → mirror file
};

} // namespace obc::native
