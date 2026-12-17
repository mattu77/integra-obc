#include "ViaImport.h"

#include "VdbFile.h"

#include <QHash>
#include <QSet>
#include <QtEndian>

#include <functional>

namespace obc::codec {

QByteArray versionWithImportRecord(const QByteArray &archived, const ViaImportRecord &record)
{
    std::optional<VersionUnit> v = VersionUnit::parse(archived);
    if (!v)
        return archived;
    VersionUnit::Revision rev;
    rev.time = record.time;
    rev.userId = record.user;
    rev.action = 0x50000300; // V§5.5 "restored from an archive"
    v->revisions.prepend(rev);
    VersionUnit::Note note;
    note.time = record.time;
    note.text = "app=" + record.application + ";ver=" + record.version + ";archive=" + record.archivePath;
    v->notes.prepend(note);
    return v->serialize();
}

ViaImportFile viaImportFile(const ViaFile &f, const ViaImportRecord &record)
{
    ViaImportFile out;
    out.id = f.id;
    out.type = f.type & 0x7FFF;
    for (const ViaLinkName &ln : f.links) {
        bool seen = false;
        for (const ViaImportLink &l : std::as_const(out.links))
            seen = seen || l.folder == ln.folderId;
        if (!seen)
            out.links.append({ln.folderId, ln.name.isEmpty() ? f.name : ln.name});
    }
    out.name = out.links.isEmpty() ? f.name : out.links.first().name;
    for (const ViaUnit &vu : f.units) {
        AssetUnit u;
        u.index = vu.index;
        // As archived: a unit the archive carries with one attribute keeps one
        // (Viz Artist's import stores it so; a missing parameter is not "-1" here).
        u.attributes = vu.attributes;
        u.framed = vu.name() != "VERSION";
        u.bytes = u.framed ? vu.bytes() : versionWithImportRecord(vu.bytes(), record);
        out.units.append(u);
    }
    for (const ViaReference &r : f.references)
        out.references.append(r.id);
    // AR§5.1: high word first in the archive.
    if (f.checksum.size() == 8)
        out.checksum = quint64(qFromLittleEndian<quint32>(f.checksum.constData() + 4))
            | quint64(qFromLittleEndian<quint32>(f.checksum.constData())) << 32;
    out.owner = f.owner;
    out.rights = (f.rights & 0x0FFF) ? int(f.rights & 0x0FFF) : 0x0FFF; // no rights archived: everyone
    out.created = quint32(f.created);
    out.modified = quint32(f.modified);
    return out;
}

AssetItem ViaImportFile::toItem() const
{
    AssetItem it;
    it.id = id;
    it.name = name;
    it.type = quint16(type);
    it.owner = quint16(owner);
    it.rights = quint32(rights);
    it.created = created;
    it.modified = modified;
    it.checksum = QByteArray(8, '\0');
    qToLittleEndian(quint32(checksum), it.checksum.data());
    qToLittleEndian(quint32(checksum >> 32), it.checksum.data() + 4);
    for (const AssetId &r : references)
        it.references.append({r, QByteArray(8, '\0'), 0});
    it.units = units;
    return it;
}

ViaImportFolder viaImportFolder(const ViaFolder &folder)
{
    ViaImportFolder out;
    out.name = folder.name;
    out.project = folder.kind == 2;
    out.created = folder.created > 0 ? quint32(folder.created) : 0;
    return out;
}

QList<int> viaImportOrder(const ViaArchive &archive, const QList<int> &chosen)
{
    QHash<AssetId, int> byId;
    for (int i : chosen)
        byId.insert(archive.files[i].id, i);
    QList<int> out;
    QSet<int> done, open;
    std::function<void(int)> visit = [&](int i) {
        if (done.contains(i) || open.contains(i)) // a cycle: the archive's order decides
            return;
        open.insert(i);
        for (const ViaReference &r : archive.files[i].references)
            if (auto it = byId.constFind(r.id); it != byId.constEnd())
                visit(*it);
        open.remove(i);
        done.insert(i);
        out.append(i);
    };
    for (int i : chosen)
        visit(i);
    return out;
}

int viaImportOwner(const ViaArchive &archive, quint32 archivedOwner, int importer,
                   const std::function<int(const QByteArray &)> &userByNick, const std::function<bool(int)> &userExists)
{
    for (const ViaUser &u : archive.users)
        if (u.id == archivedOwner && !u.login.isEmpty())
            if (const int local = userByNick(u.login))
                return local;
    return archivedOwner && userExists(int(archivedOwner)) ? int(archivedOwner) : importer;
}

QByteArray baseFontClashName(const QByteArray &name, const AssetId &id)
{
    return name + '_' + id.toFileName().left(8).toLatin1();
}

} // namespace obc::codec
