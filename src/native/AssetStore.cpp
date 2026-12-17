#include "AssetStore.h"

#include "codec/VdbFile.h"
#include "gh/GhAsset.h"
#include "codec/ViaArchive.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>

namespace obc::native {

void AssetStore::typeIdOf(const QString &typeName, std::function<void(int)> cb)
{
    static const QHash<QString, int> fixed{{QStringLiteral("MATERIAL"), 47},  {QStringLiteral("SCENE"), 48},
                                           {QStringLiteral("IMAGE"), 49},     {QStringLiteral("GEOM"), 50},
                                           {QStringLiteral("FONT"), 51},      {QStringLiteral("BASE_FONT"), 148},
                                           {QStringLiteral("FONT_FILE"), 319}, {QStringLiteral("FONT_FACE"), 321},
                                           {QStringLiteral("MATERIAL_DEFINITION"), kMemoryMaterialDefinitionType}};
    cb(fixed.value(typeName.toUpper()));
}


namespace {

QString normFolder(QString p)
{
    if (!p.startsWith(u'/'))
        p.prepend(u'/');
    while (p.size() > 1 && p.endsWith(u'/'))
        p.chop(1);
    return p;
}

} // namespace

MemoryAssetStore::MemoryAssetStore()
{
    m_folders.insert(QStringLiteral("/"));
}

void MemoryAssetStore::putScanned(const codec::AssetItem &item, const QString &folderPath) const
{
    File f;
    f.item = item;
    f.folderPath = normFolder(folderPath);
    if (auto it = m_files.find(item.id); it != m_files.end())
        f.lockingUser = it->lockingUser; // locks are this process's
    m_files.insert(item.id, f);
    // Every folder on the path exists.
    QString p = f.folderPath;
    while (!p.isEmpty()) {
        m_folders.insert(p);
        const qsizetype i = p.lastIndexOf(u'/');
        p = i <= 0 ? QString() : p.left(i);
    }
}

void MemoryAssetStore::put(const codec::AssetItem &item, const QString &folderPath)
{
    putScanned(item, folderPath);
    if (!m_mirror.isEmpty())
        mirrorWrite(m_files.value(item.id));
}

void MemoryAssetStore::remove(const codec::AssetId &id)
{
    m_files.remove(id);
    if (const QString path = m_mirrorPath.take(id); !path.isEmpty()) {
        QFile::remove(path);
        m_seen.remove(path);
    }
}

QList<codec::AssetId> MemoryAssetStore::ids() const
{
    rescan();
    return m_files.keys();
}

void MemoryAssetStore::setMirrorDirectory(const QString &dir)
{
    m_mirror = QDir(dir).absolutePath();
    QDir().mkpath(m_mirror);
    rescan();
}

void MemoryAssetStore::mirrorWrite(const File &f) const
{
    const QString dir = m_mirror + (f.folderPath == QLatin1String("/") ? QString() : f.folderPath);
    QDir().mkpath(dir);
    QString path = m_mirrorPath.value(f.item.id);
    if (path.isEmpty())
        path = dir + u'/' + f.item.id.toFileName() + QStringLiteral(".vdb");
    QSaveFile w(path);
    if (!w.open(QIODevice::WriteOnly))
        return;
    w.write(codec::vdbFromItem(f.item));
    if (!w.commit())
        return;
    const QFileInfo fi(path);
    m_seen.insert(path, Seen{fi.lastModified().toMSecsSinceEpoch(), fi.size()});
    m_mirrorPath.insert(f.item.id, path);
}

void MemoryAssetStore::rescan() const
{
    if (m_mirror.isEmpty())
        return;
    const QDir root(m_mirror);
    // Every sub-directory is a hub folder, files or not (SAVE_AS into an empty folder).
    QDirIterator dirs(m_mirror, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (dirs.hasNext())
        m_folders.insert(u'/' + root.relativeFilePath(dirs.next()));
    QDirIterator it(m_mirror, {QStringLiteral("*.vdb"), QStringLiteral("*.via")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo fi(path);
        const Seen now{fi.lastModified().toMSecsSinceEpoch(), fi.size()};
        if (const auto s = m_seen.find(path); s != m_seen.end() && s->mtime == now.mtime && s->size == now.size)
            continue;
        QString folder = u'/' + root.relativeFilePath(fi.absolutePath());
        if (folder == QLatin1String("/."))
            folder = QStringLiteral("/");
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = f.readAll();
        if (bytes.startsWith("VIZ3ARCH") || path.endsWith(QLatin1String(".via"))) {
            if (auto archive = codec::ViaArchive::parse(bytes, nullptr))
                for (const codec::AssetItem &item : codec::itemsFromArchive(*archive))
                    putScanned(item, folder);
        } else if (auto vdb = codec::VdbFile::parse(bytes, nullptr)) {
            const codec::AssetItem item = codec::itemFromVdb(*vdb);
            putScanned(item, folder);
            m_mirrorPath.insert(item.id, path);
        }
        m_seen.insert(path, now);
    }
}

bool MemoryAssetStore::putFile(const QString &path, const QString &folderPath, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    const QByteArray bytes = f.readAll();
    if (bytes.startsWith("VIZ3ARCH") || path.endsWith(QLatin1String(".via"))) {
        auto archive = codec::ViaArchive::parse(bytes, error);
        if (!archive)
            return false;
        for (const codec::AssetItem &it : codec::itemsFromArchive(*archive))
            put(it, folderPath);
        return true;
    }
    auto vdb = codec::VdbFile::parse(bytes, error);
    if (!vdb)
        return false;
    put(codec::itemFromVdb(*vdb), folderPath);
    return true;
}

const MemoryAssetStore::File *MemoryAssetStore::file(const codec::AssetId &id) const
{
    rescan();
    auto it = m_files.find(id);
    return it == m_files.end() ? nullptr : &*it;
}

std::optional<codec::AssetId> MemoryAssetStore::idOf(const QString &path) const
{
    rescan();
    const QString folder = normFolder(path.section(u'/', 0, -2));
    const QByteArray name = path.section(u'/', -1).toUtf8();
    for (auto it = m_files.begin(); it != m_files.end(); ++it)
        if (it->folderPath == folder && it->item.name == name)
            return it.key();
    return std::nullopt;
}

QString MemoryAssetStore::statusLine() const
{
    return m_online ? QStringLiteral("CONNECTED \"Admin\" MemoryHub 127.0.0.1 0 15")
                    : QStringLiteral("DISCONNECTED \"\" \"\" \"\" 0 0");
}

void MemoryAssetStore::fetchClosure(const codec::AssetId &id, std::function<void(QList<codec::AssetItem>, QString)> cb)
{
    if (!m_online)
        return cb({}, QStringLiteral("not logged in to the asset server"));
    rescan();
    if (!m_files.contains(id))
        return cb({}, QStringLiteral("could not load scene"));
    QList<codec::AssetItem> out;
    QList<codec::AssetId> todo{id};
    QSet<codec::AssetId> seen;
    while (!todo.isEmpty()) {
        const codec::AssetId cur = todo.takeFirst();
        if (seen.contains(cur))
            continue;
        seen.insert(cur);
        const File *f = file(cur);
        if (!f)
            continue; // a dangling reference does not fail the load (NP§1 rule 6)
        codec::AssetItem it = f->item;
        it.path = (f->folderPath.mid(1) + u'/' + QString::fromUtf8(it.name));
        if (it.path.startsWith(u'/'))
            it.path.remove(0, 1);
        out.append(it);
        for (const auto &r : f->item.references)
            todo.append(r.id);
    }
    cb(out, {});
}

void MemoryAssetStore::info(const codec::AssetId &id, std::function<void(std::optional<AssetInfo>)> cb)
{
    const File *f = file(id);
    if (!f || !m_online)
        return cb(std::nullopt);
    AssetInfo i;
    i.id = id;
    i.name = QString::fromUtf8(f->item.name);
    i.folderPath = f->folderPath;
    i.type = f->item.type;
    i.lockingUser = f->lockingUser;
    i.lockedByUs = f->lockingUser == m_user;
    cb(i);
}

void MemoryAssetStore::findFile(const QString &path, int type, std::function<void(std::optional<codec::AssetId>)> cb)
{
    auto id = idOf(path);
    if (id && type && m_files.value(*id).item.type != type)
        id.reset();
    cb(id);
}

void MemoryAssetStore::folderExists(const QString &folderPath, std::function<void(bool)> cb)
{
    rescan();
    cb(m_folders.contains(normFolder(folderPath)));
}

void MemoryAssetStore::listType(int type, std::function<void(QList<AssetInfo>)> cb)
{
    QList<AssetInfo> out;
    if (!m_online)
        return cb(out);
    rescan();
    for (auto it = m_files.cbegin(); it != m_files.cend(); ++it) {
        if (it->item.type != type)
            continue;
        AssetInfo i;
        i.id = it.key();
        i.name = QString::fromUtf8(it->item.name);
        i.folderPath = it->folderPath;
        i.type = type;
        i.lockingUser = it->lockingUser;
        i.lockedByUs = it->lockingUser == m_user;
        out.append(i);
    }
    std::sort(out.begin(), out.end(), [](const AssetInfo &a, const AssetInfo &b) { return a.path() < b.path(); });
    cb(out);
}

void MemoryAssetStore::ensureFolder(const QString &folderPath, Done cb)
{
    QString p = normFolder(folderPath);
    while (!p.isEmpty()) {
        m_folders.insert(p);
        const qsizetype i = p.lastIndexOf(u'/');
        p = i <= 0 ? QString() : p.left(i);
    }
    cb({});
}

void AssetStore::ensureArchivedFolders(const QList<ArchivedFolder> &chain, Done cb)
{
    QString path;
    for (const ArchivedFolder &f : chain)
        path += u'/' + f.name;
    ensureFolder(path.isEmpty() ? QStringLiteral("/") : path, std::move(cb));
}

void MemoryAssetStore::isWritable(const QString &folderPath, std::function<void(bool)> cb)
{
    const QString f = normFolder(folderPath);
    bool ro = false;
    for (const QString &r : std::as_const(m_readOnly))
        ro = ro || f == r || f.startsWith(r + u'/');
    cb(m_online && !ro && m_folders.contains(f));
}

void MemoryAssetStore::restore(const QString &folderPath, const codec::AssetItem &itemIn, bool replace, Done cb)
{
    if (!m_online)
        return cb(QStringLiteral("not logged in to the asset server"));
    if (!m_folders.contains(normFolder(folderPath)))
        return cb(QStringLiteral("could not create object"));
    auto it = m_files.find(itemIn.id);
    if (it != m_files.end()) {
        if (!replace)
            return cb(QStringLiteral("FileID already exists"));
        if (it->lockingUser && it->lockingUser != m_user)
            return cb(QStringLiteral("FileID locked"));
    }
    codec::AssetItem item = itemIn;
    item.modified = QDateTime::currentSecsSinceEpoch();
    put(item, folderPath);
    cb({});
}

void MemoryAssetStore::folderId(const QString &folderPath, std::function<void(std::optional<codec::AssetId>)> cb)
{
    const QString f = normFolder(folderPath);
    if (!m_folders.contains(f))
        return cb(std::nullopt);
    // A stable id per path (the fake hub has no folder objects).
    const QByteArray h = QCryptographicHash::hash(f.toUtf8(), QCryptographicHash::Md5);
    cb(codec::AssetId::fromWire(h));
}

void MemoryAssetStore::create(const QString &folderPath, const QString &name, const codec::AssetItem &itemIn,
                              const codec::AssetId &id, std::function<void(codec::AssetId, QString)> cb)
{
    if (!m_online)
        return cb({}, QStringLiteral("not logged in to the asset server"));
    if (!m_folders.contains(normFolder(folderPath)))
        return cb({}, QStringLiteral("could not create object"));
    codec::AssetItem item = itemIn;
    item.id = id.isNull() ? codec::AssetId::createRandom() : id;
    item.name = name.toUtf8();
    item.created = item.modified = QDateTime::currentSecsSinceEpoch();
    // VERSION as the hub writer makes it (W§5.4): a fresh create record.
    if (codec::AssetUnit *vu = item.unit("VERSION")) {
        vu->bytes = gh::createVersionUnit(vu->bytes, quint32(item.created), m_user);
        vu->framed = false;
    }
    put(item, folderPath);
    cb(item.id, {});
}

void MemoryAssetStore::overwrite(const codec::AssetId &id, const codec::AssetItem &itemIn, Done cb)
{
    rescan();
    auto it = m_files.find(id);
    if (it == m_files.end())
        return cb(QStringLiteral("FileID not found"));
    if (it->lockingUser && it->lockingUser != m_user)
        return cb(QStringLiteral("FileID locked"));
    codec::AssetItem item = itemIn;
    item.id = id;
    item.name = it->item.name;
    item.created = it->item.created;
    item.modified = QDateTime::currentSecsSinceEpoch();
    if (codec::AssetUnit *vu = item.unit("VERSION")) {
        const codec::AssetUnit *old = it->item.unit("VERSION");
        vu->bytes = gh::prependSaveRecord(old ? old->bytes : vu->bytes, quint32(item.modified), m_user);
        vu->framed = false;
    }
    it->item = item;
    if (!m_mirror.isEmpty())
        mirrorWrite(*it);
    cb({});
}

void MemoryAssetStore::lock(const codec::AssetId &id, Done cb)
{
    rescan();
    auto it = m_files.find(id);
    if (it == m_files.end())
        return cb(QStringLiteral("FileID not found"));
    if (it->lockingUser && it->lockingUser != m_user)
        return cb(QStringLiteral("FileID locked by another session"));
    it->lockingUser = m_user;
    cb({});
}

void MemoryAssetStore::unlock(const codec::AssetId &id, Done cb)
{
    auto it = m_files.find(id);
    if (it != m_files.end() && it->lockingUser == m_user)
        it->lockingUser = 0;
    cb({});
}

void MemoryAssetStore::versionUnit(const codec::AssetId &id, std::function<void(QByteArray)> cb)
{
    const File *f = file(id);
    const codec::AssetUnit *vu = f ? f->item.unit("VERSION") : nullptr;
    cb(vu ? vu->bytes : QByteArray());
}

void MemoryAssetStore::lockingUser(const codec::AssetId &id, std::function<void(int, QString)> cb)
{
    const File *f = file(id);
    cb(f ? f->lockingUser : 0, f ? QString() : QStringLiteral("FileID not found"));
}

} // namespace obc::native
