#include "DbImport.h"

#include "DbStore.h"

#include "codec/VdbFile.h"
#include "codec/ViaArchive.h"
#include "codec/ViaImport.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QtEndian>

namespace obc::db {

GhUuid ensureFolderPath(DbStore &store, const QByteArray &path, QString *error)
{
    GhUuid cur = store.rootId();
    for (const QByteArray &part : path.split('/')) {
        if (part.isEmpty())
            continue;
        const DbNode n = store.childByName(cur, part);
        if (n.valid()) {
            cur = n.id;
            continue;
        }
        DbNode f;
        f.id = GhUuid::createRandom();
        f.kind = NodeFolder;
        f.name = part;
        f.parent = cur;
        f.owner = 1;
        f.access = 0x0FFF;
        f.created = quint32(QDateTime::currentSecsSinceEpoch());
        if (!store.createContainer(f, error))
            return {};
        cur = f.id;
    }
    return cur;
}

namespace {

bool importOne(DbStore &store, const QString &file, const GhUuid &folder, const ImportOptions &opt, bool single,
               ImportResult *res, QString *error)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1: %2").arg(file, f.errorString());
        return false;
    }
    const QByteArray data = f.readAll();
    QString e;
    const auto v = codec::VdbFile::looksLikeBlob(data) ? codec::VdbFile::parse(data, &e) : std::nullopt;
    if (!v) {
        res->messages << QStringLiteral("skipped %1: not a .vdb blob %2").arg(file, e);
        ++res->skipped;
        return true;
    }
    DbCommit c;
    c.create = true;
    c.id = single && !opt.id.isNull() ? opt.id : GhUuid::fromWire(v->id().wire());
    if (c.id.isNull())
        c.id = GhUuid::createRandom();
    if (store.node(c.id).valid()) {
        res->messages << QStringLiteral("skipped %1: id %2 already in the database").arg(file, c.id.toEngineString());
        ++res->skipped;
        return true;
    }
    c.folder = folder;
    c.name = single && !opt.name.isEmpty() ? opt.name : v->name();
    if (c.name.isEmpty())
        c.name = QFileInfo(file).completeBaseName().toUtf8();
    c.type = single && opt.type ? opt.type : v->type();
    if (!store.objectType(c.type)) {
        res->messages << QStringLiteral("skipped %1: object type %2 is not registered").arg(file).arg(c.type);
        ++res->skipped;
        return true;
    }
    if (!store.fileByLinkName(folder, c.name, c.type).isNull()) {
        res->messages << QStringLiteral("skipped %1: \"%2\" already exists in the folder").arg(file, QString::fromUtf8(c.name));
        ++res->skipped;
        return true;
    }
    c.owner = store.user(v->owner()) ? v->owner() : 1;
    c.access = v->rights() ? v->rights() : 0x0FFF;
    c.user = c.owner;
    c.module = QStringLiteral("obc-db import-vdb");
    c.created = v->created();
    c.modified = v->modified() ? v->modified() : v->created();
    for (const codec::VdbUnit &u : v->units()) {
        DbUnitData d;
        d.index = u.index;
        d.framed = u.framed;
        for (const auto &a : u.attributes)
            d.attrs.append({a.key, a.value});
        d.bytes = u.bytes;
        c.units.append(d);
        res->bytes += u.bytes.size();
    }
    if (single && opt.replaceRefs)
        c.refs = opt.refs;
    else
        for (const codec::AssetId &r : v->links()[codec::VdbFile::References])
            c.refs.append(GhUuid::fromWire(r.wire()));
    if (!store.commit(c, nullptr, error))
        return false;
    ++res->files;
    res->ids.append(c.id);
    return true;
}

bool importDir(DbStore &store, const QDir &dir, const GhUuid &folder, const ImportOptions &opt, ImportResult *res,
               QString *error)
{
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &fi : entries) {
        if (fi.isDir()) {
            const QByteArray name = fi.fileName().toUtf8();
            DbNode n = store.childByName(folder, name);
            if (!n.valid()) {
                n.id = GhUuid::createRandom();
                n.kind = NodeFolder;
                n.name = name;
                n.parent = folder;
                n.created = quint32(QDateTime::currentSecsSinceEpoch());
                if (!store.createContainer(n, error))
                    return false;
                ++res->folders;
            }
            if (!importDir(store, QDir(fi.absoluteFilePath()), n.id, opt, res, error))
                return false;
        } else if (fi.suffix().compare(QLatin1String("vdb"), Qt::CaseInsensitive) == 0) {
            if (!importOne(store, fi.absoluteFilePath(), folder, opt, false, res, error))
                return false;
        }
    }
    return true;
}

// A blob names the files it uses by id, and the store takes a reference to a
// file it does not hold (W§7). After the import (a directory may bring the
// referenced files itself, in any order) every imported file whose references
// still lead nowhere is named: a scene then has no image, a font no glyphs.
void reportMissingReferences(DbStore &store, ImportResult *res)
{
    for (const GhUuid &id : std::as_const(res->ids)) {
        QStringList missing;
        for (const GhUuid &r : store.revision(id).refs)
            if (!store.node(r).valid())
                missing << r.toEngineString();
        if (missing.isEmpty())
            continue;
        res->missingReferences += int(missing.size());
        res->messages << QStringLiteral("warning: %1 (%2) references %3 file(s) that are not in the database: %4")
                             .arg(id.toEngineString(), QString::fromUtf8(store.pathName(id).value_or(store.node(id).name)))
                             .arg(missing.size())
                             .arg(missing.join(u' '));
    }
}

} // namespace

bool importVdb(DbStore &store, const ImportOptions &opt, ImportResult *result, QString *error)
{
    const GhUuid folder = ensureFolderPath(store, opt.toPath, error);
    if (folder.isNull())
        return false;
    const QFileInfo fi(opt.source);
    bool ok;
    if (fi.isDir()) {
        ok = importDir(store, QDir(fi.absoluteFilePath()), folder, opt, result, error);
    } else if (!fi.exists()) {
        *error = QStringLiteral("%1 does not exist").arg(opt.source);
        return false;
    } else {
        ok = importOne(store, fi.absoluteFilePath(), folder, opt, true, result, error);
    }
    reportMissingReferences(store, result);
    return ok;
}

// --- import-via (ST§8.2) ---------------------------------------------------------------------

ImportViaOptions::Mode importModeFromText(const QString &s, bool *ok)
{
    if (ok)
        *ok = true;
    if (s.isEmpty() || s == QLatin1String("rebuild"))
        return ImportViaOptions::Rebuild;
    if (s == QLatin1String("under-target"))
        return ImportViaOptions::UnderTarget;
    if (s == QLatin1String("target-only"))
        return ImportViaOptions::TargetOnly;
    if (ok)
        *ok = false;
    return ImportViaOptions::Rebuild;
}

ImportViaOptions::Conflict overwriteFromText(const QString &s, bool *ok)
{
    if (ok)
        *ok = true;
    if (s.isEmpty() || s == QLatin1String("overwrite"))
        return ImportViaOptions::Overwrite;
    if (s == QLatin1String("skip"))
        return ImportViaOptions::Skip;
    if (s == QLatin1String("duplicate"))
        return ImportViaOptions::Duplicate;
    if (ok)
        *ok = false;
    return ImportViaOptions::Overwrite;
}

namespace {

GhUuid gid(const codec::AssetId &a)
{
    return GhUuid::fromWire(a.wire());
}

QByteArray uniqueName(DbStore &store, const GhUuid &folder, const QByteArray &name, int type)
{
    for (int n = 1; n < 10000; ++n) {
        const QByteArray candidate = name + '_' + QByteArray::number(n);
        if (store.fileByLinkName(folder, candidate, type).isNull())
            return candidate;
    }
    return name + '_' + GhUuid::createRandom().wire().toHex().left(8);
}

} // namespace

bool importVia(DbStore &store, const ImportViaOptions &opt, ImportResult *res, QString *error, DbProgress *progress)
{
    QFile file(opt.file);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1: %2").arg(opt.file, file.errorString());
        return false;
    }
    // Memory-mapped: unit bytes point into the mapping (multi-GB archives).
    uchar *map = file.size() > 0 ? file.map(0, file.size()) : nullptr;
    const QByteArray data = map ? QByteArray::fromRawData(reinterpret_cast<const char *>(map), file.size()) : file.readAll();
    QString e;
    auto parsed = codec::ViaArchive::parse(data, &e, map != nullptr);
    if (!parsed) {
        *error = QStringLiteral("%1 is not a readable .via archive: %2").arg(opt.file, e);
        return false;
    }
    const codec::ViaArchive &a = *parsed;
    if (!store.writable()) {
        *error = QStringLiteral("Server is read-only (free disk space below storage.min_free_mb)");
        return false;
    }
    // Target folder of the import.
    GhUuid base = store.rootId();
    if (opt.mode != ImportViaOptions::Rebuild || !opt.toPath.isEmpty()) {
        base = ensureFolderPath(store, opt.toPath, error);
        if (base.isNull())
            return false;
        if (opt.mode == ImportViaOptions::Rebuild)
            base = store.rootId(); // rebuild = the stored paths below the root (AR§11)
    }

    // Users (AR§7): matched by nick name; missing owners are created like
    // import-hub creates users (no password yet), groups by name like Viz's
    // archive import (AddGroup with 0x0133, P§13).
    QHash<quint32, int> userMap;
    for (const codec::ViaUser &u : a.users) {
        if (const auto local = store.userByNick(u.login)) {
            userMap.insert(u.id, local->id);
            continue;
        }
        if (!opt.createUsers || u.login.isEmpty())
            continue;
        int group = 0;
        for (const DbGroup &g : store.groups())
            if (g.name == u.groupName)
                group = g.id;
        if (!group && !u.groupName.isEmpty()) {
            group = store.addGroup(int(u.groupId), u.groupName, 0x0133, true);
            if (group)
                ++res->groups;
        }
        if (!group)
            group = 9999;
        DbUser nu;
        nu.id = store.user(int(u.id)) ? 0 : int(u.id);
        nu.nick = u.login;
        nu.fullName = u.fullName;
        nu.active = u.active != 0;
        nu.group = group;
        nu.rights = int(u.rights & 0x0FFF);
        nu.pwState = 1;
        QString ue;
        const int id = store.addUser(nu, {}, &ue);
        if (id) {
            userMap.insert(u.id, id);
            ++res->users;
            res->messages << QStringLiteral("created user %1 (id %2): set a password before it can log in")
                                 .arg(QString::fromUtf8(u.login))
                                 .arg(id);
        } else {
            res->messages << QStringLiteral("user %1 not created: %2").arg(QString::fromUtf8(u.login), ue);
        }
    }
    // The rules shared with the native ARCHIVE IMPORT (codec/ViaImport.h).
    auto owner = [&](quint32 archived) {
        if (!opt.keepOwner)
            return opt.user;
        if (userMap.contains(archived))
            return userMap.value(archived);
        return codec::viaImportOwner(
            a, archived, opt.user,
            [&](const QByteArray &nick) {
                const auto u = store.userByNick(nick);
                return u ? u->id : 0;
            },
            [&](int id) { return store.user(id).has_value(); });
    };

    // Folders (AR§6): parents first, merged by name with what exists.
    QHash<GhUuid, GhUuid> folderMap; // archive folder id -> store folder id
    folderMap.insert(GhUuid(), base);
    std::function<GhUuid(const GhUuid &, int)> mapFolder = [&](const GhUuid &id, int depth) -> GhUuid {
        if (opt.mode == ImportViaOptions::TargetOnly)
            return base;
        if (folderMap.contains(id))
            return folderMap.value(id);
        const codec::ViaFolder *fo = a.folder(codec::AssetId::fromWire(id.wire()));
        if (!fo || depth > 256)
            return base;
        const GhUuid parent = mapFolder(gid(fo->parent), depth + 1);
        if (parent.isNull())
            return {};
        DbNode n = store.childByName(parent, fo->name);
        if (!n.isContainer()) {
            n = DbNode();
            const GhUuid wanted = gid(fo->id);
            n.id = !wanted.isNull() && !store.node(wanted).valid() && !store.inTrash(wanted) ? wanted : GhUuid::createRandom();
            const codec::ViaImportFolder pf = codec::viaImportFolder(*fo);
            n.kind = codec::viaImportAsProject(pf, store.node(parent).kind == NodeProject) ? NodeProject : NodeFolder;
            n.type = n.kind;
            n.name = pf.name;
            n.parent = parent;
            // As Viz Artist's import creates a folder [V 2026-12-16, 96 folders]: the
            // importing user owns it, everyone may use it, the archived creation
            // date, never modified. (Files keep their archived owner, rights and dates.)
            n.owner = opt.user;
            n.access = codec::ViaImportFolder::Access;
            n.created = opt.keepDates && pf.created ? pf.created : quint32(QDateTime::currentSecsSinceEpoch());
            n.modified = codec::ViaImportFolder::Modified;
            QString ce;
            if (!store.createContainer(n, &ce)) {
                res->messages << QStringLiteral("cannot create folder %1: %2").arg(QString::fromUtf8(fo->name), ce);
                return {};
            }
            if (n.modified)
                store.setNodeDate(n.id, 1, n.modified);
            ++res->folders;
        }
        folderMap.insert(id, n.id);
        return n.id;
    };

    int done = 0;
    // V§5.5: an import adds its record to the version history, newest first
    // (action 0x50000300 "restored from an archive", the importing user, a note
    // naming the importer and the archive), as Viz Artist's import does.
    codec::ViaImportRecord record;
    record.application = "obc-db";
    record.version = OBC_VERSION;
    record.archivePath = QFileInfo(opt.file).absoluteFilePath().toUtf8();
    record.user = quint32(opt.user);
    record.time = quint32(QDateTime::currentSecsSinceEpoch());
    for (const codec::ViaFile &f : a.files) {
        if (progress) {
            if (progress->cancelled()) {
                *error = QStringLiteral("cancelled");
                return false;
            }
            progress->progress(QStringLiteral("files"), done, a.files.size());
        }
        ++done;
        const int type = f.type & 0x7FFF;
        if (!store.objectType(type)) {
            // P§13 AddObjectType: Viz's import registers an archive's unknown type too.
            if (!store.addObjectType(type, f.typeName.isEmpty() ? QByteArray::number(type) : f.typeName, 0)) {
                res->messages << QStringLiteral("skipped %1: cannot register object type %2").arg(QString::fromUtf8(f.name)).arg(type);
                ++res->skipped;
                continue;
            }
            ++res->types;
        }
        // What the import stores of the file (attributes as archived, the import's
        // record in VERSION, the archived checksum): codec/ViaImport.h.
        const codec::ViaImportFile pf = codec::viaImportFile(f, record);
        // Folders and link names of the item.
        QList<QPair<GhUuid, QByteArray>> links;
        for (const codec::ViaImportLink &ln : pf.links) {
            const GhUuid folder = mapFolder(gid(ln.folder), 0);
            if (folder.isNull())
                continue;
            bool dup = false;
            for (const auto &l : links)
                dup |= l.first == folder;
            if (!dup)
                links.append({folder, ln.name});
        }
        if (links.isEmpty())
            links.append({base, f.name});
        const GhUuid primary = links.first().first;
        QByteArray linkName = links.first().second;

        DbCommit c;
        c.id = gid(pf.id);
        c.user = opt.user;
        c.module = opt.module;
        c.modified = opt.keepDates ? pf.modified : 0;
        for (const codec::AssetUnit &u : pf.units) {
            DbUnitData d;
            d.index = u.index;
            d.framed = u.framed;
            for (int k = 0; k < u.attributes.size(); ++k)
                d.attrs.append({quint16(k), u.attributes[k]});
            d.bytes = u.bytes;
            res->bytes += d.bytes.size();
            c.units.append(d);
        }
        for (const codec::AssetId &r : pf.references)
            c.refs.append(gid(r));
        // The checksum is computed, as a hub computes it at CloseFile: for an
        // archive a hub wrote it comes out as archived (V§7, the references are
        // part of it); a difference is reported below.

        const DbNode same = store.node(c.id);
        GhUuid target; // existing file to overwrite
        if (same.valid() && !same.isFile()) {
            res->messages << QStringLiteral("skipped %1: its id is a folder here").arg(QString::fromUtf8(f.name));
            ++res->skipped;
            continue;
        }
        if (same.isFile()) {
            if (opt.overwrite == ImportViaOptions::Skip) {
                ++res->skipped;
                continue;
            }
            if (opt.overwrite == ImportViaOptions::Overwrite)
                target = c.id;
            else
                c.id = GhUuid::createRandom();
        }
        if (target.isNull()) {
            const GhUuid clash = store.fileByLinkName(primary, linkName, type);
            if (!clash.isNull() && type == 148) {
                // Fonts find their base font by id: another id is another base font, never the
                // same item (ST§8.2).
                linkName = codec::baseFontClashName(linkName, pf.id);
                if (!store.fileByLinkName(primary, linkName, type).isNull())
                    linkName = uniqueName(store, primary, linkName, type);
            } else if (!clash.isNull()) {
                if (opt.overwrite == ImportViaOptions::Skip) {
                    res->messages << QStringLiteral("skipped %1: a file of that name exists").arg(QString::fromUtf8(linkName));
                    ++res->skipped;
                    continue;
                }
                if (opt.overwrite == ImportViaOptions::Overwrite)
                    target = clash; // AR§11: the item of the same path is overwritten
                else
                    linkName = uniqueName(store, primary, linkName, type);
            }
        }
        quint64 sum = 0;
        QString ce;
        if (!target.isNull()) {
            c.create = false;
            c.id = target;
            if (!store.commit(c, &sum, &ce)) {
                *error = QStringLiteral("%1: %2").arg(QString::fromUtf8(f.name), ce);
                return false;
            }
            ++res->overwritten;
        } else {
            c.create = true;
            c.folder = primary;
            c.name = linkName; // the own name follows the first link's name in this store
            c.type = type;
            c.owner = owner(pf.owner);
            c.access = opt.keepAccess && pf.rights ? pf.rights : 0x0FFF;
            c.created = opt.keepDates ? pf.created : 0;
            if (!store.commit(c, &sum, &ce)) {
                *error = QStringLiteral("%1: %2").arg(QString::fromUtf8(f.name), ce);
                return false;
            }
            ++res->files;
        }
        res->ids.append(c.id);
        if (sum != pf.checksum && pf.checksum != 0) {
            ++res->mismatches;
            res->messages << QStringLiteral("%1: archived checksum %2, stored %3 (the V§7 value of what the archive holds)")
                                 .arg(QString::fromUtf8(f.name))
                                 .arg(pf.checksum, 16, 16, QLatin1Char('0'))
                                 .arg(sum, 16, 16, QLatin1Char('0'));
        }
        // Further folder links (AR§5.3).
        for (int i = 1; i < links.size(); ++i) {
            const GhUuid folder = links[i].first;
            if (store.link(folder, c.id))
                continue;
            if (!store.fileByLinkName(folder, links[i].second, type).isNull()) {
                res->messages << QStringLiteral("%1: not linked into a folder that has a file of that name")
                                     .arg(QString::fromUtf8(links[i].second));
                continue;
            }
            if (store.addLink(folder, c.id, links[i].second))
                ++res->links;
        }
        if (!target.isNull() && !store.link(primary, c.id) && store.fileByLinkName(primary, linkName, type).isNull()
            && store.addLink(primary, c.id, linkName))
            ++res->links;
    }
    if (progress)
        progress->progress(QStringLiteral("files"), a.files.size(), a.files.size());
    return true;
}

} // namespace obc::db
