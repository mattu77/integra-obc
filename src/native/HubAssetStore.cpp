// The editor's hub session as the native backend's asset store (NB§3.5,
// NP§1–§3): GhAssetStore for whole files, AssetServerClient for lookups and
// locks. Every call answers through the client's event loop.
#include "AssetStore.h"

#include "gh/AssetServerClient.h"
#include "gh/GhAsset.h"

#include "codec/ViaImport.h"

#include <QDateTime>
#include <QPointer>

#include <algorithm>

namespace obc::native {

namespace {

// GhObjectInfo::path is the folder for some calls and the full path for
// others (as served): the folder either way.
QString folderPathOf(const gh::GhObjectInfo &o)
{
    QString p = o.path;
    if (!o.name.isEmpty() && (p.endsWith(u'/' + o.name) || p == o.name))
        p.chop(o.name.size() + (p == o.name ? 0 : 1));
    while (p.size() > 1 && p.endsWith(u'/'))
        p.chop(1);
    if (!p.startsWith(u'/'))
        p.prepend(u'/');
    return p;
}

QString folderOf(const QString &path)
{
    QString f = path.section(u'/', 0, -2);
    return f.isEmpty() ? QStringLiteral("/") : f;
}

class HubAssetStore : public AssetStore
{
public:
    explicit HubAssetStore(gh::AssetServerClient *client)
        : m_client(client)
        , m_store(client)
    {
    }

    bool isOnline() const override { return m_client && m_client->isLoggedIn(); }

    QString statusLine() const override
    {
        if (!isOnline())
            return QStringLiteral("DISCONNECTED \"\" \"\" \"\" 0 0");
        const gh::GhServerConfig &c = m_client->config();
        return QStringLiteral("CONNECTED \"%1\" %2 %3 %4 15").arg(m_client->userName(), c.serverName, c.namingHost).arg(c.namingPort);
    }

    QString userName() const override { return m_client ? m_client->userName() : QString(); }

    void fetchClosure(const codec::AssetId &id, std::function<void(QList<codec::AssetItem>, QString)> cb) override
    {
        if (!isOnline())
            return cb({}, QStringLiteral("not logged in to the asset server"));
        m_store.fetchClosure(gh::toGhUuid(id), nullptr, [cb](const gh::GhError &e, const QList<gh::GhAssetStore::Asset> &assets) {
            if (e)
                return cb({}, e.message());
            QList<codec::AssetItem> out;
            for (const gh::GhAssetStore::Asset &a : assets) {
                codec::AssetItem it = a.item;
                gh::GhObjectInfo info = a.info;
                if (info.name.isEmpty()) // the path is the full path then (first folder link)
                    info.name = info.path.section(u'/', -1);
                QString p = folderPathOf(info);
                if (p.startsWith(u'/'))
                    p.remove(0, 1);
                it.path = p.isEmpty() ? info.name : p + u'/' + info.name;
                if (it.name.isEmpty())
                    it.name = info.name.toUtf8();
                if (!it.type)
                    it.type = quint16(info.type);
                out.append(it);
            }
            cb(out, {});
        });
    }

    void info(const codec::AssetId &id, std::function<void(std::optional<AssetInfo>)> cb) override
    {
        if (!isOnline())
            return cb(std::nullopt);
        gh::AssetServerClient *client = m_client;
        client->objectInfo(gh::toGhUuid(id), nullptr, [client, id, cb](const gh::GhError &e, const gh::GhObjectInfo &o) {
            if (e)
                return cb(std::nullopt);
            AssetInfo i;
            i.id = id;
            i.name = o.name;
            i.type = o.type;
            i.lockingUser = o.lockedBy;
            if (!o.path.isEmpty()) {
                i.folderPath = folderPathOf(o);
                return cb(i);
            }
            // A file's folder: its first folder link (GetPathName answers for folders, W§4.1).
            client->fileLinks(gh::toGhUuid(id), nullptr, [client, i, cb](const gh::GhError &e2, const gh::GhFileLinks &links) mutable {
                if (e2 || links.folders.isEmpty())
                {
                    i.folderPath = QStringLiteral("/");
                    return cb(i);
                }
                const gh::GhFolderLink link = links.folders.first();
                if (!link.linkName.isEmpty())
                    i.name = link.linkName;
                client->pathName(link.folder, nullptr, [i, cb](const gh::GhError &e3, const QString &path) mutable {
                    i.folderPath = e3 || path.isEmpty() ? QStringLiteral("/") : path;
                    cb(i);
                });
            });
        });
    }

    void typeIdOf(const QString &typeName, std::function<void(int)> cb) override
    {
        if (!isOnline())
            return cb(0);
        const QString want = typeName.toUpper();
        m_client->objectTypes(nullptr, [want, cb](const gh::GhError &e, const QList<gh::GhObjectType> &types) {
            if (!e)
                for (const gh::GhObjectType &t : types)
                    if (t.name.toUpper() == want)
                        return cb(t.id);
            cb(0);
        });
    }

    void findFile(const QString &path, int type, std::function<void(std::optional<codec::AssetId>)> cb) override
    {
        if (!isOnline())
            return cb(std::nullopt);
        gh::AssetServerClient *client = m_client;
        const QString name = path.section(u'/', -1);
        client->resolveFolderPath(folderOf(path), nullptr, [client, name, type, cb](const gh::GhError &e, const gh::GhUuid &folder) {
            if (e)
                return cb(std::nullopt);
            client->fileId(folder, name, type, nullptr, [cb](const gh::GhError &e2, const gh::GhUuid &id) {
                if (e2 || id.isNull())
                    return cb(std::nullopt);
                cb(gh::toAssetId(id));
            });
        });
    }

    void folderExists(const QString &folderPath, std::function<void(bool)> cb) override
    {
        if (!isOnline())
            return cb(false);
        m_client->resolveFolderPath(folderPath, nullptr, [cb](const gh::GhError &e, const gh::GhUuid &id) { cb(!e && !id.isNull()); });
    }

    void listType(int type, std::function<void(QList<AssetInfo>)> cb) override
    {
        if (!isOnline())
            return cb({});
        // The whole tree, folder by folder (the hub has no listing by type).
        struct Walk {
            QList<AssetInfo> out;
            int pending = 0;
            std::function<void(QList<AssetInfo>)> cb;
        };
        auto w = std::make_shared<Walk>();
        w->cb = std::move(cb);
        gh::AssetServerClient *client = m_client;
        auto visit = std::make_shared<std::function<void(gh::GhUuid, QString)>>();
        std::weak_ptr<std::function<void(gh::GhUuid, QString)>> weak = visit;
        *visit = [client, type, w, weak](const gh::GhUuid &folder, const QString &path) {
            auto self = weak.lock();
            w->pending += 2;
            auto finish = [w] {
                if (--w->pending == 0) {
                    std::sort(w->out.begin(), w->out.end(), [](const AssetInfo &a, const AssetInfo &b) { return a.path() < b.path(); });
                    w->cb(w->out);
                }
            };
            client->listFiles(
                folder, nullptr,
                [w, path, type, finish](const gh::GhError &e, const QList<gh::FileRecord> &files) {
                    if (!e)
                        for (const gh::FileRecord &f : files) {
                            if (f.type != type)
                                continue;
                            AssetInfo i;
                            i.id = gh::toAssetId(f.id);
                            i.name = f.name;
                            i.folderPath = path;
                            i.type = f.type;
                            w->out.append(i);
                        }
                    finish();
                },
                type);
            client->listChildren(folder, nullptr, [self, path, finish](const gh::GhError &e, const QList<gh::FolderRecord> &kids) {
                if (!e && self)
                    for (const gh::FolderRecord &k : kids)
                        (*self)(k.id, (path == QLatin1String("/") ? QString() : path) + u'/' + k.name);
                finish();
            });
        };
        (*visit)(client->rootId(), QStringLiteral("/"));
    }

    void ensureFolder(const QString &folderPath, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        const QStringList parts = folderPath.split(u'/', Qt::SkipEmptyParts);
        auto step = std::make_shared<std::function<void(int, gh::GhUuid)>>();
        gh::AssetServerClient *client = m_client;
        std::weak_ptr<std::function<void(int, gh::GhUuid)>> weak = step;
        *step = [client, parts, cb, weak](int i, gh::GhUuid parent) {
            auto self = weak.lock();
            if (i >= parts.size())
                return cb({});
            client->subFolderId(parent, parts[i], nullptr, [client, parts, cb, self, i, parent](const gh::GhError &e, const gh::GhUuid &id) {
                if (!e && !id.isNull())
                    return (*self)(i + 1, id);
                client->createFolder(parent, parts[i], nullptr, [cb, self, i](const gh::GhError &e2, const gh::GhUuid &nid) {
                    if (e2)
                        return cb(e2.message());
                    (*self)(i + 1, nid);
                });
            });
        };
        (*step)(0, m_client->rootId());
        m_keep.append(step);
    }

    void ensureArchivedFolders(const QList<ArchivedFolder> &chain, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        auto step = std::make_shared<std::function<void(int, gh::GhUuid)>>();
        gh::AssetServerClient *client = m_client;
        std::weak_ptr<std::function<void(int, gh::GhUuid)>> weak = step;
        *step = [client, chain, cb, weak](int i, gh::GhUuid parent) {
            auto self = weak.lock();
            if (i >= chain.size())
                return cb({});
            const ArchivedFolder f = chain[i];
            client->subFolderId(parent, f.name, nullptr, [client, f, cb, self, i, parent](const gh::GhError &e, const gh::GhUuid &id) {
                if (!e && !id.isNull())
                    return (*self)(i + 1, id);
                // As Viz Artist's import: the creation date as archived (SetDate with
                // which = 0); the creating session owns the folder, access 0x0FFF. A
                // refusal of either setter leaves the folder as the server made it.
                auto created = [client, f, cb, self, i](const gh::GhError &e2, const gh::GhUuid &nid) {
                    if (e2)
                        return cb(e2.message());
                    auto access = [client, self, i, nid] {
                        client->setAccess(nid, codec::ViaImportFolder::Access, nullptr,
                                          [self, i, nid](const gh::GhError &) { (*self)(i + 1, nid); });
                    };
                    if (!f.created)
                        return access();
                    client->setDate(nid, 0, f.created, nullptr, [access](const gh::GhError &) { access(); });
                };
                // A project where the archive has one (CreateSubProject). A server
                // makes projects in projects only: where it refuses (the parent is a
                // folder), the container becomes a folder.
                if (f.project)
                    return client->createProject(parent, f.name, nullptr,
                                                 [client, parent, f, created](const gh::GhError &e2, const gh::GhUuid &nid) {
                                                     if (!e2)
                                                         return created(e2, nid);
                                                     client->createFolder(parent, f.name, nullptr, created);
                                                 });
                client->createFolder(parent, f.name, nullptr, created);
            });
        };
        (*step)(0, m_client->rootId()); // the pending replies hold `step` from here on
    }

    void linkInto(const codec::AssetId &id, int type, const QString &folderPath, const QString &linkName, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        gh::AssetServerClient *client = m_client;
        const gh::GhUuid file = gh::toGhUuid(id);
        client->resolveFolderPath(folderPath, nullptr, [client, file, type, linkName, cb](const gh::GhError &e, const gh::GhUuid &folder) {
            if (e || folder.isNull())
                return cb(QStringLiteral("folder not found"));
            client->fileId(folder, linkName, type, nullptr, [client, file, folder, linkName, cb](const gh::GhError &e2, const gh::GhUuid &there) {
                if (!e2 && !there.isNull())
                    return cb(there == file ? QString() : QStringLiteral("another file of that name exists"));
                client->linkFile(
                    file, folder, linkName, nullptr,
                    [cb](const gh::GhError &e3) {
                        // Linked there under another name already: nothing to add.
                        cb(e3 && e3.kind != gh::GhError::Refused ? e3.message() : QString());
                    },
                    true);
            });
        });
    }

    int userIdOf(const QString &nickName) const override
    {
        if (m_client)
            for (const gh::GhUser &u : m_client->users())
                if (u.nickName.compare(nickName, Qt::CaseInsensitive) == 0)
                    return u.id;
        return 0;
    }

    bool hasUser(int id) const override
    {
        if (m_client)
            for (const gh::GhUser &u : m_client->users())
                if (u.id == id)
                    return true;
        return id != 0 && id == userId();
    }

    void isWritable(const QString &folderPath, std::function<void(bool)> cb) override
    {
        folderExists(folderPath, cb); // the hub refuses writes without rights (W§10); the check is the write itself
    }

    void create(const QString &folderPath, const QString &name, const codec::AssetItem &itemIn, const codec::AssetId &id,
                std::function<void(codec::AssetId, QString)> cb) override
    {
        if (!isOnline())
            return cb({}, QStringLiteral("not logged in to the asset server"));
        gh::AssetServerClient *client = m_client;
        client->resolveFolderPath(folderPath, nullptr, [client, name, itemIn, id, cb](const gh::GhError &e, const gh::GhUuid &folder) {
            if (e || folder.isNull())
                return cb({}, QStringLiteral("could not create object"));
            codec::AssetItem item = itemIn;
            const quint32 now = quint32(QDateTime::currentSecsSinceEpoch());
            const codec::AssetUnit *tmpl = item.unit("VERSION");
            const QByteArray version = gh::createVersionUnit(tmpl ? tmpl->bytes : QByteArray(), now, client->userId());
            if (codec::AssetUnit *vu = item.unit("VERSION")) {
                vu->bytes = version;
                vu->framed = false;
            }
            gh::GhNewFile f;
            f.folder = folder;
            f.name = name;
            f.type = item.type;
            f.content = gh::fileWriteFromItem(item);
            // FONT_FILE names are the import's `<stem>[ext]` (AD§5.1).
            f.engineName = item.type == 319;
            if (!id.isNull())
                f.id = gh::toGhUuid(id);
            client->createFile(f, nullptr, [cb](const gh::GhError &e2, const gh::GhUuid &nid) {
                if (e2)
                    return cb({}, e2.message());
                cb(gh::toAssetId(nid), {});
            });
        });
    }

    void overwrite(const codec::AssetId &id, const codec::AssetItem &item, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        m_store.overwrite(gh::toGhUuid(id), item, nullptr, [cb](const gh::GhError &e) { cb(e ? e.message() : QString()); });
    }

    void restore(const QString &folderPath, const codec::AssetItem &item, bool replace, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        const codec::AssetUnit *vu = item.unit("VERSION");
        const QByteArray version = vu ? vu->bytes : QByteArray();
        gh::AssetServerClient *client = m_client;
        // What the import restores besides the content (ST§8.2).
        gh::GhFileMeta meta;
        meta.modified = quint32(item.modified);
        if (replace) {
            gh::GhFileWrite w = gh::fileWriteFromItem(item);
            w.meta = meta;
            client->overwriteFile(gh::toGhUuid(item.id), w, [version](const QByteArray &) { return version; }, nullptr,
                                  [cb](const gh::GhError &e) { cb(e ? e.message() : QString()); });
            return;
        }
        meta.created = quint32(item.created);
        meta.access = int(item.rights & 0x0FFF);
        meta.owner = item.owner;
        client->resolveFolderPath(folderPath, nullptr, [client, item, meta, cb](const gh::GhError &e, const gh::GhUuid &folder) {
            if (e || folder.isNull())
                return cb(QStringLiteral("could not create object"));
            gh::GhNewFile f;
            f.folder = folder;
            f.name = QString::fromUtf8(item.name);
            f.type = item.type;
            f.content = gh::fileWriteFromItem(item); // VERSION as given (the restore record prepended)
            f.content.meta = meta;
            f.rights = meta.access; // the archived rights (W§5.2 `rights`)
            f.id = gh::toGhUuid(item.id);
            f.restored = true;
            client->createFile(f, nullptr, [cb](const gh::GhError &e2, const gh::GhUuid &) { cb(e2 ? e2.message() : QString()); });
        });
    }

    void folderId(const QString &folderPath, std::function<void(std::optional<codec::AssetId>)> cb) override
    {
        if (!isOnline())
            return cb(std::nullopt);
        m_client->resolveFolderPath(folderPath, nullptr, [cb](const gh::GhError &e, const gh::GhUuid &id) {
            if (e || id.isNull())
                return cb(std::nullopt);
            cb(gh::toAssetId(id));
        });
    }

    int userId() const override { return m_client ? m_client->userId() : 0; }

    void deleteFile(const codec::AssetId &id, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        gh::AssetServerClient *client = m_client;
        info(id, [client, id, cb](std::optional<AssetInfo> i) {
            if (!i)
                return cb(QStringLiteral("FileID not found"));
            client->resolveFolderPath(i->folderPath, nullptr, [client, id, cb](const gh::GhError &e, const gh::GhUuid &folder) {
                if (e || folder.isNull())
                    return cb(QStringLiteral("folder not found"));
                client->deleteFile(folder, gh::toGhUuid(id), nullptr, [cb](const gh::GhError &e2) { cb(e2 ? e2.message() : QString()); });
            });
        });
    }

    void lock(const codec::AssetId &id, Done cb) override
    {
        if (!isOnline())
            return cb(QStringLiteral("not logged in to the asset server"));
        m_client->lockFile(gh::toGhUuid(id), nullptr, [cb](const gh::GhError &e) { cb(e ? e.message() : QString()); });
    }

    void unlock(const codec::AssetId &id, Done cb) override
    {
        if (!isOnline() || !m_client->holdsLock(gh::toGhUuid(id)))
            return cb({}); // only our own locks (W§6.2)
        m_client->unlockFile(gh::toGhUuid(id), nullptr, [cb](const gh::GhError &) { cb({}); });
    }

    void versionUnit(const codec::AssetId &id, std::function<void(QByteArray)> cb) override
    {
        if (!isOnline())
            return cb({});
        m_client->versionUnit(gh::toGhUuid(id), nullptr, [cb](const gh::GhError &e, const QByteArray &bytes) { cb(e ? QByteArray() : bytes); });
    }

    void lockingUser(const codec::AssetId &id, std::function<void(int, QString)> cb) override
    {
        if (!isOnline())
            return cb(0, QStringLiteral("not logged in to the asset server"));
        m_client->lockState(gh::toGhUuid(id), nullptr, [cb](const gh::GhError &e, const QPair<int, int> &s) {
            cb(e ? 0 : s.first, e ? e.message() : QString());
        });
    }

private:
    QPointer<gh::AssetServerClient> m_client;
    gh::GhAssetStore m_store;
    QList<std::shared_ptr<std::function<void(int, gh::GhUuid)>>> m_keep;
};

} // namespace

std::shared_ptr<AssetStore> AssetStore::forHub(gh::AssetServerClient *client)
{
    return client ? std::make_shared<HubAssetStore>(client) : nullptr;
}

} // namespace obc::native
