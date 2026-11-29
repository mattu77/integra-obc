#include "DbExport.h"

#include "DbStore.h"

#include "codec/AssetId.h"
#include "codec/AssetPackage.h"
#include "codec/VdbFile.h"
#include "codec/ViaArchive.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStringDecoder>
#include <QtEndian>

#include <cstring>
#include <functional>

#include <algorithm>

namespace obc::db {

namespace {

using codec::AssetId;

AssetId aid(const GhUuid &u)
{
    return AssetId::fromWire(u.wire());
}

QByteArray hiFirst(quint64 checksum) // AR§5.1: high word first
{
    QByteArray b(8, '\0');
    qToLittleEndian<quint32>(quint32(checksum >> 32), b.data());
    qToLittleEndian<quint32>(quint32(checksum), b.data() + 4);
    return b;
}

QString idText(const GhUuid &u)
{
    return u.toEngineString(false);
}

QString text(const QByteArray &b)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(b);
    return utf8.hasError() ? QString::fromLatin1(b) : s;
}

// Folders and projects below `root` (itself included), parents first.
void collectFolders(DbStore &st, const GhUuid &root, QList<GhUuid> *out, QSet<GhUuid> *seen)
{
    if (seen->contains(root))
        return;
    seen->insert(root);
    out->append(root);
    for (const DbNode &c : st.children(root, 0))
        collectFolders(st, c.id, out, seen);
}

// The files of the selection: folders contribute every file below them.
struct Selection {
    QList<GhUuid> files;            // in order, each once
    QSet<GhUuid> fileSet;
    QSet<GhUuid> scopeFolders;      // folders whose links count as "below the source"
    QSet<GhUuid> entryPoints;       // explicitly exported (AR§5.3 entry point 1)
    QSet<GhUuid> selectedFolders;
};

bool select(DbStore &st, const QList<GhUuid> &nodes, Selection *sel, QString *error)
{
    for (const GhUuid &id : nodes) {
        const DbNode n = st.node(id);
        if (!n.valid()) {
            *error = QStringLiteral("no such node %1").arg(id.toEngineString());
            return false;
        }
        if (n.isFile()) {
            if (!sel->fileSet.contains(id)) {
                sel->files.append(id);
                sel->fileSet.insert(id);
            }
            sel->entryPoints.insert(id);
            continue;
        }
        sel->selectedFolders.insert(id);
        QList<GhUuid> folders;
        QSet<GhUuid> seen;
        collectFolders(st, id, &folders, &seen);
        for (const GhUuid &f : folders) {
            sel->scopeFolders.insert(f);
            for (const DbFileEntry &e : st.filesInFolder(f)) {
                if (!sel->fileSet.contains(e.node.id)) {
                    sel->files.append(e.node.id);
                    sel->fileSet.insert(e.node.id);
                }
                sel->entryPoints.insert(e.node.id);
            }
        }
    }
    return true;
}

} // namespace

bool exportVia(DbStore &st, const ExportViaOptions &opt, const QString &outFile, ExportResult *res, QString *error,
               DbProgress *progress)
{
    Selection sel;
    if (!select(st, opt.nodes, &sel, error))
        return false;
    // Dependencies (list 2 of the current revisions), breadth first.
    if (opt.withReferences) {
        for (int i = 0; i < sel.files.size(); ++i)
            for (const GhUuid &r : st.revision(sel.files[i]).refs)
                if (!sel.fileSet.contains(r) && st.node(r).isFile()) {
                    sel.files.append(r);
                    sel.fileSet.insert(r);
                }
    }
    const DbConfig &cfg = st.config();
    codec::ViaArchive a;
    codec::ViaHeader &h = a.header;
    h.format = codec::ViaHeader::Format5x;
    h.archiveVersion = codec::ViaVersion::fromString(QStringLiteral("8.3.3.60002")); // AR§10.1: the engine accepts it
    h.serverVersion = codec::ViaVersion::fromString(QStringLiteral("3.1.1.77542"));
    h.clientVersion = codec::ViaVersion::fromString(QStringLiteral("8.3.3.60002"));
    h.appVersion = codec::ViaVersion::fromString(QStringLiteral("5.3.0.60024"));
    const qint64 started = QDateTime::currentSecsSinceEpoch();
    h.created = started;
    const auto exporter = st.user(opt.userId);
    h.userId = quint16(exporter ? exporter->id : 1);
    h.userName = codec::ViaPaddedString::padded(exporter ? exporter->nick : QByteArray("Admin"), 64);
    const QByteArray server = !opt.serverText.isEmpty()
                                  ? opt.serverText
                                  : (cfg.serverName + u'@' + QHostInfo::localHostName() + u':' + QString::number(cfg.namingPort)).toUtf8();
    h.server = codec::ViaPaddedString::padded(server.left(256), 256);
    h.application = codec::ViaPaddedString::padded("obc-db", 64);
    h.serverRoot = codec::ViaPaddedString::padded("/data", 256);

    QSet<GhUuid> folderIds;
    QSet<int> owners{int(h.userId)};
    int done = 0;
    for (const GhUuid &id : sel.files) {
        if (progress) {
            if (progress->cancelled()) {
                *error = QStringLiteral("cancelled");
                return false;
            }
            progress->progress(QStringLiteral("files"), done, sel.files.size());
        }
        ++done;
        const DbNode n = st.node(id);
        const DbRevision rev = st.revision(id);
        if (!n.isFile() || !rev.valid()) {
            res->messages << QStringLiteral("skipped %1: no content").arg(id.toEngineString());
            continue;
        }
        codec::ViaFile f;
        f.id = aid(id);
        f.checksum = hiFirst(rev.checksum);
        f.owner = quint16(n.owner);
        f.type = n.type == 148 ? quint16(0x8000 | n.type) : quint16(n.type); // AR§5.1 base fonts carry bit 15
        f.rights = quint32(n.access);
        f.created = n.created;
        f.modified = n.modified;
        f.name = n.name;
        const auto t = st.objectType(n.type);
        f.typeName = t ? t->name : codec::typeNameForType(quint16(n.type));
        f.originalChecksum = rev.originalChecksum.size() == 16 ? rev.originalChecksum.toHex().toUpper() : QByteArray(32, '0');
        owners.insert(n.owner);
        for (const GhUuid &r : rev.refs) {
            codec::ViaReference ref;
            ref.id = aid(r);
            const DbNode rn = st.node(r);
            if (rn.isFile()) {
                ref.checksum = hiFirst(st.revision(r).checksum);
                ref.type = quint32(rn.type);
            }
            f.references.append(ref);
        }
        const QList<DbLink> links = st.linksOfFile(id);
        const bool entry = sel.entryPoints.contains(id);
        for (const DbLink &l : links) {
            const bool inScope = sel.scopeFolders.contains(l.folder);
            // all links, the links below the exported folders, or (a file
            // selected alone, a dependency) its first link
            if (!opt.allLinks && !inScope)
                continue; // a file selected alone or a dependency: its first link below
            codec::ViaLinkName ln;
            ln.fileId = f.id;
            ln.folderId = l.folder == st.rootId() ? AssetId() : aid(l.folder);
            ln.folderId2 = ln.folderId;
            ln.entryPoint = entry ? 1 : 0;
            ln.name = l.name;
            f.links.append(ln);
            if (l.folder != st.rootId())
                folderIds.insert(l.folder);
            ++res->links;
        }
        if (f.links.isEmpty() && !links.isEmpty()) {
            const DbLink &l = links.first();
            codec::ViaLinkName ln;
            ln.fileId = f.id;
            ln.folderId = l.folder == st.rootId() ? AssetId() : aid(l.folder);
            ln.folderId2 = ln.folderId;
            ln.entryPoint = entry ? 1 : 0;
            ln.name = l.name;
            f.links.append(ln);
            if (l.folder != st.rootId())
                folderIds.insert(l.folder);
            ++res->links;
        }
        for (const DbUnit &u : rev.units) {
            codec::ViaUnit vu;
            vu.index = quint8(u.index);
            for (const DbAttr &at : u.attrs)
                vu.attributes.append(at.value);
            // AR§5.4: empty parameters ("-1" in the blob, V§4.1) are omitted
            while (vu.attributes.size() > 1 && vu.attributes.last() == "-1")
                vu.attributes.removeLast();
            const QByteArray bytes = st.readBlob(rev.blobId, u.offset, u.size);
            if (bytes.size() != u.size) {
                *error = QStringLiteral("cannot read unit %1 of %2").arg(u.index).arg(id.toEngineString());
                return false;
            }
            if (!bytes.isEmpty())
                vu.fragments.append({0, bytes, 0});
            vu.size = quint32(bytes.size());
            res->bytes += bytes.size();
            f.units.append(vu);
        }
        h.newestFile = std::max<qint64>(h.newestFile, n.modified);
        a.files.append(f);
        ++res->files;
    }
    // Folder records (AR§6): the root (zero ids) first, then every folder on
    // the items' paths, parents before children.
    QList<GhUuid> chain;
    QSet<GhUuid> all;
    for (const GhUuid &f : std::as_const(folderIds)) {
        for (GhUuid cur = f; !cur.isNull() && cur != st.rootId() && !all.contains(cur);) {
            all.insert(cur);
            chain.append(cur);
            cur = st.node(cur).parent;
        }
    }
    auto depth = [&](const GhUuid &id) {
        int d = 0;
        for (GhUuid cur = id; !cur.isNull() && cur != st.rootId() && d < 4096; cur = st.node(cur).parent)
            ++d;
        return d;
    };
    QHash<GhUuid, int> depths;
    for (const GhUuid &id : chain)
        depths.insert(id, depth(id));
    std::stable_sort(chain.begin(), chain.end(), [&](const GhUuid &x, const GhUuid &y) {
        return depths.value(x) != depths.value(y) ? depths.value(x) < depths.value(y) : x < y;
    });
    codec::ViaFolder root;
    root.kind = 0;
    root.owner = 0;
    root.rights = 0;
    a.folders.append(root);
    for (const GhUuid &id : chain) {
        const DbNode n = st.node(id);
        codec::ViaFolder fo;
        fo.id = aid(id);
        fo.parent = n.parent == st.rootId() || n.parent.isNull() ? AssetId() : aid(n.parent);
        fo.entryPoint = sel.selectedFolders.contains(id) ? 1 : 0;
        fo.name = n.name;
        fo.owner = quint16(n.owner);
        fo.kind = quint16(n.kind == NodeProject ? 2 : 1);
        fo.created = n.created;
        fo.modified = n.modified;
        fo.rights = quint32(n.access);
        owners.insert(n.owner);
        a.folders.append(fo);
        ++res->folders;
    }
    // User records for every owner (AR§7; never a password).
    QList<int> ownerList = owners.values();
    std::sort(ownerList.begin(), ownerList.end());
    for (int uid : ownerList) {
        const auto u = st.user(uid);
        if (!u)
            continue;
        codec::ViaUser vu;
        vu.id = quint32(u->id);
        vu.groupId = quint32(u->group);
        vu.rights = quint32(u->rights);
        vu.login = u->nick;
        vu.hasPassword = true;
        vu.password.clear();
        const auto g = st.group(u->group);
        vu.groupName = g ? g->name : QByteArray();
        vu.fullName = u->fullName;
        vu.active = u->active ? 1 : 0;
        a.users.append(vu);
        ++res->users;
    }
    h.modified = QDateTime::currentSecsSinceEpoch();
    if (progress)
        progress->progress(QStringLiteral("writing"), sel.files.size(), sel.files.size());
    QDir().mkpath(QFileInfo(outFile).absolutePath());
    QSaveFile out(outFile);
    if (!out.open(QIODevice::WriteOnly) || !a.write(&out) || !out.commit()) {
        *error = QStringLiteral("cannot write %1: %2").arg(outFile, out.errorString());
        return false;
    }
    return true;
}

QByteArray exportBlob(DbStore &st, const GhUuid &file, QString *error)
{
    const DbNode n = st.node(file);
    const DbRevision rev = st.revision(file);
    if (!n.isFile() || !rev.valid()) {
        if (error)
            *error = QStringLiteral("no such file");
        return {};
    }
    const qint64 size = QFileInfo(st.blobPath(rev.blobId)).size();
    const QByteArray raw = st.readBlob(rev.blobId, 0, size);
    QString e;
    auto v = codec::VdbFile::parse(raw, &e);
    if (!v) {
        if (error)
            *error = QStringLiteral("the stored blob does not parse: %1").arg(e);
        return {};
    }
    v->setName(n.name.left(256));
    v->setHeaderU32(codec::VdbHeader::Created, n.created);
    v->setHeaderU32(codec::VdbHeader::Modified, n.modified);
    v->setHeaderU16(codec::VdbHeader::Owner, quint16(n.owner));
    v->setHeaderU16(codec::VdbHeader::Rights, quint16(n.access));
    auto &lists = v->links();
    lists[codec::VdbFile::FolderLinks].clear();
    for (const DbLink &l : st.linksOfFile(file))
        lists[codec::VdbFile::FolderLinks].append(aid(l.folder));
    lists[codec::VdbFile::ReferencedBy].clear();
    for (const GhUuid &r : st.referencedBy(file))
        lists[codec::VdbFile::ReferencedBy].append(aid(r));
    lists[codec::VdbFile::References].clear();
    for (const GhUuid &r : rev.refs)
        lists[codec::VdbFile::References].append(aid(r));
    return v->write();
}

namespace {
QString safeName(const QByteArray &name, const GhUuid &id)
{
    QString s = text(name);
    for (QChar &c : s)
        if (c < u' ' || QStringLiteral("/\\:*?\"<>|").contains(c))
            c = u'_';
    if (s.isEmpty() || s == QLatin1String(".") || s == QLatin1String(".."))
        s = QString::fromLatin1(id.wire().toHex());
    return s.left(200);
}
} // namespace

bool exportVdb(DbStore &st, const QList<GhUuid> &nodes, const QString &dirIn, ExportResult *res, QString *error,
               DbProgress *progress)
{
    Selection sel;
    if (!select(st, nodes, &sel, error))
        return false;
    const QString dir = QDir(dirIn).absolutePath();
    if (!QDir().mkpath(dir)) {
        *error = QStringLiteral("cannot create %1").arg(dir);
        return false;
    }
    // Directory of each exported folder, relative to `dir`: a selected folder is
    // a top directory, its sub-folders nest inside it.
    QHash<GhUuid, QString> rel;
    QJsonArray folders;
    std::function<void(const GhUuid &, const QString &)> walk = [&](const GhUuid &id, const QString &path) {
        const DbNode n = st.node(id);
        rel.insert(id, path);
        QDir().mkpath(dir + u'/' + path);
        QJsonObject o{{QStringLiteral("id"), idText(id)},
                      {QStringLiteral("name"), text(n.name)},
                      {QStringLiteral("dir"), path},
                      {QStringLiteral("path"), text(st.pathName(id).value_or(QByteArray()))},
                      {QStringLiteral("kind"), n.kind == NodeProject ? QStringLiteral("project") : QStringLiteral("folder")},
                      {QStringLiteral("parent"), idText(n.parent)},
                      {QStringLiteral("owner"), n.owner},
                      {QStringLiteral("access"), QStringLiteral("0x%1").arg(n.access, 4, 16, QLatin1Char('0'))},
                      {QStringLiteral("created"), qint64(n.created)},
                      {QStringLiteral("modified"), qint64(n.modified)}};
        folders.append(o);
        ++res->folders;
        QSet<QString> used;
        for (const DbNode &c : st.children(id, 0)) {
            QString name = safeName(c.name, c.id);
            if (used.contains(name))
                name += u'~' + QString::fromLatin1(c.id.wire().toHex().left(8));
            used.insert(name);
            walk(c.id, path.isEmpty() ? name : path + u'/' + name);
        }
    };
    for (const GhUuid &id : sel.selectedFolders.values()) {
        if (rel.contains(id))
            continue;
        // a selected folder inside another selected one is walked with its parent
        bool nested = false;
        for (GhUuid cur = st.node(id).parent; !cur.isNull(); cur = st.node(cur).parent)
            if (sel.selectedFolders.contains(cur))
                nested = true;
        if (!nested)
            walk(id, id == st.rootId() ? QString() : safeName(st.node(id).name, id));
    }
    QJsonArray files;
    QSet<QString> taken;
    int done = 0;
    for (const GhUuid &id : sel.files) {
        if (progress) {
            if (progress->cancelled()) {
                *error = QStringLiteral("cancelled");
                return false;
            }
            progress->progress(QStringLiteral("files"), done, sel.files.size());
        }
        ++done;
        const DbNode n = st.node(id);
        QString e;
        const QByteArray blob = exportBlob(st, id, &e);
        if (blob.isEmpty()) {
            res->messages << QStringLiteral("skipped %1: %2").arg(id.toEngineString(), e);
            continue;
        }
        const QList<DbLink> links = st.linksOfFile(id);
        QString sub;
        QByteArray linkName = n.name;
        for (const DbLink &l : links)
            if (rel.contains(l.folder)) {
                sub = rel.value(l.folder);
                linkName = l.name;
                break;
            }
        QString name = safeName(linkName, id);
        QString relPath = (sub.isEmpty() ? QString() : sub + u'/') + name + QStringLiteral(".vdb");
        if (taken.contains(relPath.toLower()))
            relPath = (sub.isEmpty() ? QString() : sub + u'/') + name + u'~' + QString::fromLatin1(id.wire().toHex().left(8))
                      + QStringLiteral(".vdb");
        taken.insert(relPath.toLower());
        QSaveFile out(dir + u'/' + relPath);
        if (!out.open(QIODevice::WriteOnly) || out.write(blob) != blob.size() || !out.commit()) {
            *error = QStringLiteral("cannot write %1/%2").arg(dir, relPath);
            return false;
        }
        QJsonArray jl, kw;
        for (const DbLink &l : links)
            jl.append(QJsonObject{{QStringLiteral("folder"), idText(l.folder)},
                                  {QStringLiteral("path"), text(st.pathName(l.folder).value_or(QByteArray()))},
                                  {QStringLiteral("name"), text(l.name)}});
        for (int k : st.fileKeywords(id))
            if (const auto kk = st.keyword(k))
                kw.append(text(kk->text));
        const DbRevision rev = st.revision(id);
        files.append(QJsonObject{{QStringLiteral("id"), idText(id)},
                                 {QStringLiteral("name"), text(n.name)},
                                 {QStringLiteral("file"), relPath},
                                 {QStringLiteral("type"), n.type},
                                 {QStringLiteral("owner"), n.owner},
                                 {QStringLiteral("access"), QStringLiteral("0x%1").arg(n.access, 4, 16, QLatin1Char('0'))},
                                 {QStringLiteral("created"), qint64(n.created)},
                                 {QStringLiteral("modified"), qint64(n.modified)},
                                 {QStringLiteral("checksum"), QString::number(rev.checksum, 16).rightJustified(16, u'0')},
                                 {QStringLiteral("size"), rev.size},
                                 {QStringLiteral("links"), jl},
                                 {QStringLiteral("keywords"), kw}});
        res->bytes += blob.size();
        ++res->files;
    }
    QJsonArray users;
    for (const DbUser &u : st.users())
        users.append(QJsonObject{{QStringLiteral("id"), u.id}, {QStringLiteral("nick"), text(u.nick)}, {QStringLiteral("group"), u.group}});
    const QJsonObject tree{{QStringLiteral("format"), QStringLiteral("obc-db export-vdb 1")},
                           {QStringLiteral("exported"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                           {QStringLiteral("instance"), st.instanceId()},
                           {QStringLiteral("folders"), folders},
                           {QStringLiteral("files"), files},
                           {QStringLiteral("users"), users}};
    QSaveFile t(dir + QStringLiteral("/tree.json"));
    if (!t.open(QIODevice::WriteOnly) || t.write(QJsonDocument(tree).toJson()) < 0 || !t.commit()) {
        *error = QStringLiteral("cannot write %1/tree.json").arg(dir);
        return false;
    }
    return true;
}

// --- tar (ustar + GNU long names) ------------------------------------------------------------------

namespace {
void octal(char *field, int width, quint64 value)
{
    const QByteArray s = QByteArray::number(value, 8).rightJustified(width - 1, '0');
    memcpy(field, s.constData(), size_t(std::min<qsizetype>(s.size(), width - 1)));
    field[width - 1] = '\0';
}

QByteArray tarHeader(const QByteArray &name, quint64 size, char type, qint64 mtime)
{
    QByteArray h(512, '\0');
    memcpy(h.data(), name.constData(), size_t(std::min<qsizetype>(name.size(), 99)));
    octal(h.data() + 100, 8, type == '5' ? 0755 : 0644);
    octal(h.data() + 108, 8, 0);
    octal(h.data() + 116, 8, 0);
    octal(h.data() + 124, 12, size);
    octal(h.data() + 136, 12, quint64(std::max<qint64>(0, mtime)));
    memset(h.data() + 148, ' ', 8);
    h[156] = type;
    memcpy(h.data() + 257, "ustar  ", 8); // GNU magic (long names below)
    unsigned sum = 0;
    for (char c : h)
        sum += static_cast<unsigned char>(c);
    const QByteArray cs = QByteArray::number(sum, 8).rightJustified(6, '0');
    memcpy(h.data() + 148, cs.constData(), 6);
    h[154] = '\0';
    h[155] = ' ';
    return h;
}

bool writeEntry(QIODevice &out, const QByteArray &name, const QByteArray &data, char type, qint64 mtime)
{
    if (name.size() > 99) {
        const QByteArray longName = name + '\0';
        out.write(tarHeader("././@LongLink", quint64(longName.size()), 'L', 0));
        out.write(longName);
        out.write(QByteArray((512 - longName.size() % 512) % 512, '\0'));
    }
    out.write(tarHeader(name, quint64(data.size()), type, mtime));
    out.write(data);
    return out.write(QByteArray((512 - data.size() % 512) % 512, '\0')) >= 0;
}
} // namespace

bool writeTar(const QString &dirIn, const QString &tarFile, QString *error)
{
    const QDir dir(dirIn);
    QSaveFile out(tarFile);
    if (!out.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("cannot write %1").arg(tarFile);
        return false;
    }
    const QString top = dir.dirName();
    QDirIterator it(dir.absolutePath(), QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    QStringList entries;
    while (it.hasNext())
        entries << it.next();
    entries.sort();
    writeEntry(out, (top + u'/').toUtf8(), {}, '5', QDateTime::currentSecsSinceEpoch());
    for (const QString &path : std::as_const(entries)) {
        const QFileInfo fi(path);
        const QByteArray name = (top + u'/' + dir.relativeFilePath(path)).toUtf8();
        if (fi.isDir()) {
            writeEntry(out, name + '/', {}, '5', fi.lastModified().toSecsSinceEpoch());
            continue;
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot read %1").arg(path);
            return false;
        }
        writeEntry(out, name, f.readAll(), '0', fi.lastModified().toSecsSinceEpoch());
    }
    out.write(QByteArray(1024, '\0'));
    if (!out.commit()) {
        *error = QStringLiteral("cannot write %1").arg(tarFile);
        return false;
    }
    return true;
}

} // namespace obc::db
