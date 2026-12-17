#include "AssetPackage.h"

#include "Bytes.h"

#include <algorithm>

namespace obc::codec {

namespace {

QByteArray swapHalves(const QByteArray &b) // lo,hi <-> hi,lo (V§7, AR§5.1)
{
    if (b.size() != 8)
        return QByteArray(8, '\0');
    return b.mid(4, 4) + b.left(4);
}

} // namespace

UnframeResult AssetUnit::decoded() const
{
    if (!framed) {
        UnframeResult r;
        r.ok = true;
        r.raw = bytes;
        return r;
    }
    return BlockFraming::unframe(bytes);
}

const AssetUnit *AssetItem::unit(const QByteArray &n) const
{
    for (const AssetUnit &u : units)
        if (u.name() == n)
            return &u;
    return nullptr;
}

AssetUnit *AssetItem::unit(const QByteArray &n)
{
    for (AssetUnit &u : units)
        if (u.name() == n)
            return &u;
    return nullptr;
}

QList<AssetId> AssetItem::referenceIds() const
{
    QList<AssetId> ids;
    for (const Reference &r : references)
        ids.append(r.id);
    return ids;
}

CheckValue AssetItem::computeChecksum() const
{
    QList<const AssetUnit *> order;
    for (const AssetUnit &u : units)
        order.append(&u);
    std::stable_sort(order.begin(), order.end(), [](const AssetUnit *a, const AssetUnit *b) { return a->index < b->index; });
    CheckValue cv;
    for (const AssetUnit *u : std::as_const(order))
        if (u->name() != "VERSION")
            cv.stepPieces(u->bytes, BlockFraming::FragmentSize);
    // V§7: the references follow the units, each as its blob name.
    for (const Reference &r : references)
        cv.step(r.id.toFileName().toLatin1());
    return cv;
}

void AssetItem::setUnitStream(const QByteArray &unitName, const QByteArray &stream)
{
    if (AssetUnit *u = unit(unitName)) {
        // V§5.1: icons are stored blocks: the 6 open bytes, the image body, the
        // 6 close bytes. Hub clients find the JPEG at a fixed offset in the
        // framed unit, so a compressed icon shows no thumbnail.
        const bool icon = unitName == "IconSmall" || unitName == "Icon" || unitName == "IconLarge";
        if (icon && stream.size() > 12) {
            const QByteArrayView all(stream);
            QList<QByteArrayView> pieces{all.first(6)};
            const QByteArrayView body = all.sliced(6, all.size() - 12);
            for (qsizetype pos = 0; pos < body.size(); pos += 51192)
                pieces.append(body.sliced(pos, std::min<qsizetype>(51192, body.size() - pos)));
            pieces.append(all.last(6));
            u->bytes = BlockFraming::frameStoredPieces(pieces);
        } else {
            u->bytes = BlockFraming::frame(stream);
        }
        u->framed = true;
    }
}

QByteArray typeNameForType(quint16 type)
{
    switch (type & 0x7FFF) {
    case 47:
        return "MATERIAL";
    case 48:
        return "SCENE";
    case 49:
        return "IMAGE";
    case 50:
        return "GEOM";
    case 51:
        return "FONT";
    case 148:
        return "BASE_FONT";
    default:
        return QByteArray::number(type);
    }
}

AssetItem itemFromVdb(const VdbFile &vdb)
{
    AssetItem it;
    it.id = vdb.id();
    it.name = vdb.name();
    it.type = vdb.type();
    it.owner = vdb.owner();
    it.rights = vdb.rights();
    it.created = vdb.created();
    it.modified = vdb.modified();
    it.checksum = vdb.header().mid(VdbHeader::Checksum, 8);
    for (const AssetId &id : vdb.links()[VdbFile::References])
        it.references.append({id, QByteArray(8, '\0'), 0});
    for (const VdbUnit &vu : vdb.units()) {
        AssetUnit u;
        u.index = vu.index;
        for (const VdbUnit::Attribute &a : vu.attributes)
            u.attributes.append(a.value);
        u.bytes = vu.bytes;
        u.framed = vu.framed;
        it.units.append(u);
    }
    return it;
}

QList<AssetItem> itemsFromArchive(const ViaArchive &a)
{
    QList<AssetItem> out;
    for (const ViaFile &f : a.files) {
        AssetItem it;
        it.id = f.id;
        it.name = f.name;
        it.type = f.type & 0x7FFF;
        it.owner = f.owner;
        it.rights = f.rights;
        it.created = f.created;
        it.modified = f.modified;
        it.checksum = swapHalves(f.checksum);
        for (const ViaReference &r : f.references)
            it.references.append({r.id, swapHalves(r.checksum), r.type});
        for (const ViaUnit &vu : f.units) {
            AssetUnit u;
            u.index = vu.index;
            u.attributes = vu.attributes;
            u.bytes = vu.bytes();
            u.framed = vu.name() != "VERSION";
            it.units.append(u);
        }
        it.path = a.itemPath(f);
        out.append(it);
    }
    return out;
}

ViaArchive buildArchive(const QList<AssetItem> &items, const ArchiveBuildOptions &o)
{
    ViaArchive a;
    ViaHeader &h = a.header;
    h.format = ViaHeader::Format5x;
    h.archiveVersion = ViaVersion::fromString(o.archiveVersion);
    h.serverVersion = ViaVersion::fromString(o.serverVersion);
    h.clientVersion = ViaVersion::fromString(o.clientVersion);
    h.appVersion = ViaVersion::fromString(o.appVersion);
    h.created = o.created;
    h.modified = o.modified;
    h.userId = o.userId;
    h.userName = ViaPaddedString::padded(o.userName, 64);
    h.server = ViaPaddedString::padded(o.server, 256);
    h.application = ViaPaddedString::padded(o.application, 64);
    h.serverRoot = ViaPaddedString::padded(o.serverRoot, 256);
    for (const AssetItem &it : items)
        h.newestFile = std::max(h.newestFile, it.modified);

    const AssetId folderId = o.folders.isEmpty() ? AssetId() : o.folders.last().id;
    for (const AssetItem &it : items) {
        ViaFile f;
        f.id = it.id;
        f.checksum = swapHalves(it.checksum);
        f.owner = it.owner;
        f.type = it.type == 148 ? quint16(0x8000 | it.type) : it.type;
        f.rights = it.rights;
        f.created = it.created;
        f.modified = it.modified;
        f.name = it.name;
        f.typeName = typeNameForType(it.type);
        for (const AssetItem::Reference &r : it.references) {
            ViaReference ref;
            ref.id = r.id;
            ref.type = r.type;
            ref.checksum = swapHalves(r.checksum);
            for (const AssetItem &other : items)
                if (other.id == r.id) {
                    ref.checksum = swapHalves(other.checksum);
                    ref.type = other.type;
                }
            f.references.append(ref);
        }
        ViaLinkName ln;
        ln.fileId = it.id;
        ln.folderId = folderId;
        ln.folderId2 = folderId;
        ln.entryPoint = o.entryPoints.isEmpty() || o.entryPoints.contains(it.id) ? 1 : 0;
        ln.name = it.name;
        f.links.append(ln);
        QList<const AssetUnit *> order;
        for (const AssetUnit &u : it.units)
            order.append(&u);
        for (const AssetUnit *u : std::as_const(order)) {
            ViaUnit vu;
            vu.index = quint8(u->index);
            vu.attributes = u->attributes;
            while (vu.attributes.size() > 1 && vu.attributes.last() == "-1")
                vu.attributes.removeLast();
            vu.setBytes(u->bytes); // AR§5.4: in fragments of 51200 bytes
            f.units.append(vu);
        }
        a.files.append(f);
    }

    ViaFolder root;
    root.kind = 0;
    root.owner = 0;
    root.rights = 0;
    a.folders.append(root);
    AssetId parent;
    for (const ArchiveBuildOptions::Folder &fo : o.folders) {
        ViaFolder f;
        f.id = fo.id;
        f.parent = parent;
        f.name = fo.name;
        f.owner = o.userId;
        f.kind = 1;
        f.created = fo.created;
        f.modified = fo.modified;
        a.folders.append(f);
        parent = fo.id;
    }

    ViaUser admin;
    admin.id = o.userId;
    admin.groupId = 1;
    admin.login = o.userName;
    admin.groupName = "Administrator";
    admin.fullName = "Administrator";
    a.users.append(admin);
    return a;
}

QByteArray vdbFromItem(const AssetItem &item)
{
    VdbFile v;
    v.header() = QByteArray(VdbHeader::Size, '\0');
    v.setId(item.id);
    v.setName(item.name);
    v.setHeaderU32(VdbHeader::Created, quint32(item.created));
    v.setHeaderU16(VdbHeader::Rights, quint16(item.rights));
    v.setHeaderU16(VdbHeader::Owner, item.owner);
    v.setHeaderU16(VdbHeader::Type, item.type);
    v.setHeaderU32(VdbHeader::Modified, quint32(item.modified));
    v.setHeaderU16(VdbHeader::One, 1);
    v.setHeaderU32(VdbHeader::Time18C, quint32(item.modified));
    for (const AssetUnit &u : item.units) {
        VdbUnit vu;
        vu.index = u.index;
        for (int k = 0; k < u.attributes.size(); ++k)
            vu.attributes.append({quint16(k), u.attributes[k]});
        vu.bytes = u.bytes;
        vu.framed = u.framed;
        vu.inDirectory = true;
        v.units().append(vu);
    }
    for (const AssetItem::Reference &r : item.references)
        v.links()[VdbFile::References].append(r.id);
    return v.write();
}

} // namespace obc::codec
