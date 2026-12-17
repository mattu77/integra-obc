#include "DbRecords.h"

#include "DbStore.h"

#include <QtEndian>

namespace obc::db {

void BlobWriter::u16(quint16 v)
{
    char b[2];
    qToLittleEndian(v, b);
    m_b.append(b, 2);
}

void BlobWriter::u32(quint32 v)
{
    char b[4];
    qToLittleEndian(v, b);
    m_b.append(b, 4);
}

void BlobWriter::u64(quint64 v)
{
    char b[8];
    qToLittleEndian(v, b);
    m_b.append(b, 8);
}

void BlobWriter::patchU32(int at, quint32 v)
{
    if (at >= 0 && at + 4 <= m_b.size())
        qToLittleEndian(v, m_b.data() + at);
}

void writeFolderRecord(BlobWriter &w, const DbNode &n, int childCount, quint32 mask)
{
    // G§7.5: id and a zero byte always, then one field per set bit in
    // ascending bit order (measured on Graphic Hub 3.1.1, 2026-12-16).
    w.id(n.id);
    w.u8(0);
    if (mask & 0x2)
        w.lstring(n.name);
    if (mask & 0x4)
        w.u16(quint16(n.kind == NodeProject ? 2 : 1));
    if (mask & 0x8)
        w.u16(quint16(n.access));
    if (mask & 0x10)
        w.u16(quint16(n.owner));
    if (mask & 0x20)
        w.u16(0);
    if (mask & 0x40)
        w.u32(quint32(childCount));
    if (mask & 0x80)
        w.zeros(8);
    if (mask & 0x100)
        w.zeros(42); // the hub sends 42 bytes of stale memory here
    if (mask & 0x200)
        w.u32(n.created);
    if (mask & 0x400)
        w.u32(n.modified);
    if (mask & 0x800)
        w.u16(0);
}

void writeGroupRecord(BlobWriter &w, const DbGroup &g, int members)
{
    w.u16(quint16(g.id));
    w.lstring(g.name);
    w.u8(g.active ? 1 : 0);
    w.u16(quint16(g.rights));
    w.u32(quint32(members));
}

void writeUserRecord(BlobWriter &w, const DbUser &u)
{
    w.u16(quint16(u.id));
    w.u16(quint16(u.group));
    w.lstring(u.nick);
    w.lstring(u.fullName);
    w.u8(u.active ? 1 : 0);
    w.u16(quint16(u.rights));
}

void writeFileRecord(BlobWriter &w, const DbFileEntry &e, bool locked)
{
    w.id(e.node.id);
    w.u32(e.node.created);
    w.u32(e.node.modified);
    w.u32(quint32(e.linkName.size()));
    w.u64(e.checksum);
    w.u32(quint32(e.size));
    w.u16(quint16(e.node.access));
    w.u16(quint16(e.node.type));
    w.u16(quint16(e.keywords.size()));
    for (int k = 0; k < 20; ++k)
        w.u16(quint16(k < e.keywords.size() ? e.keywords[k] : 0));
    w.u16(quint16(e.node.owner));
    w.u16(0);
    w.u16(1);
    w.u16(locked ? 1 : 0);
    w.u32(quint32(std::max(1, e.linkCount)));
    w.raw(e.linkName);
}

namespace {
void writeUnits(BlobWriter &w, const DbRevision &rev)
{
    w.u16(quint16(rev.units.size()));
    for (const DbUnit &u : rev.units) {
        // A missing parameter is stored as the text `-1` (V§4); the hub's unit
        // lists leave it out (`Data` with its name only), and Viz Artist
        // crashed on a list that carried it [V live 2026-11-02].
        QList<QByteArray> strings;
        for (const DbAttr &a : u.attrs)
            if (a.value != "-1")
                strings << a.value;
        w.u16(quint16(u.index));
        w.u16(quint16(strings.size()));
        for (const QByteArray &v : strings)
            w.lstring(v);
    }
}
} // namespace

void writeUnitListRecord(BlobWriter &w, const GhUuid &id, const DbRevision &rev)
{
    const int start = w.size();
    w.id(id);
    w.u32(0);
    writeUnits(w, rev);
    w.patchU32(start + 16, quint32(w.size() - start));
}

void writeSearchHit(BlobWriter &w, const DbFileEntry &e, const DbRevision &rev)
{
    const int start = w.size();
    w.id(e.node.id);
    w.u32(0);
    w.lstring(e.linkName.isEmpty() ? e.node.name : e.linkName);
    w.u16(quint16(e.node.type));
    w.u16(quint16(e.node.owner));
    w.u16(0);
    w.u32(quint32(e.size));
    w.u32(e.node.created);
    w.u32(e.node.modified);
    w.u16(0);
    w.u32(1);
    writeUnits(w, rev);
    w.patchU32(start + 16, quint32(w.size() - start));
}

void writeMaskedFileRecord(BlobWriter &w, const DbFileEntry &e, const DbRevision &rev, quint32 mask)
{
    const int start = w.size();
    w.id(e.node.id);
    w.u32(0);
    if (mask & 0x2)
        w.lstring(e.linkName.isEmpty() ? e.node.name : e.linkName);
    if (mask & 0x4)
        w.u16(quint16(e.node.type));
    if (mask & 0x8)
        w.u16(quint16(e.node.access));
    if (mask & 0x10)
        w.u16(quint16(e.node.owner));
    if (mask & 0x20)
        w.u16(0);
    if (mask & 0x40)
        w.u32(quint32(e.size));
    if (mask & 0x80)
        w.u64(e.checksum);
    if (mask & 0x200)
        w.u32(e.node.created);
    if (mask & 0x400)
        w.u32(e.node.modified);
    if (mask & 0x800)
        w.u16(1);
    if (mask & 0x1000)
        w.u16(0);
    if (mask & 0x10000)
        w.u32(1);
    if (mask & 0x04000000)
        writeUnits(w, rev);
    w.patchU32(start + 16, quint32(w.size() - start));
}

QByteArray fileHeaderBlob(const DbStore &store, const DbNode &n, const DbRevision &rev)
{
    BlobWriter w;
    w.u64(rev.checksum);
    w.u32(0);
    w.u16(quint16(n.type));
    w.lstring(n.name);
    w.u32(n.created);
    w.u32(n.modified);
    w.u32(0);
    w.u16(1); // [U] send 1, 1
    w.u16(1);
    w.u16(quint16(n.access));
    w.u16(0);
    w.u32(0);
    w.u16(quint16(rev.units.size()));
    const DbUnit *version = nullptr;
    for (const DbUnit &u : rev.units) {
        w.u16(quint16(u.index));
        w.u32(quint32(u.fragments));
        w.u64(quint64(u.size));
        // Missing parameters are "-1" up to the file's attribute count (P§8.4
        // [V live 2026-11-02]: k = 2 for scenes, 3 for images, also for units
        // the import wrote only the name of).
        const int k = std::max<int>(int(u.attrs.size()), rev.maxAttr);
        w.u32(quint32(k));
        for (int i = 0; i < k; ++i) {
            if (i > 0)
                w.u16(i < u.attrs.size() ? u.attrs[i].key : quint16(i));
            w.lstring(i < u.attrs.size() ? u.attrs[i].value : QByteArray("-1"));
        }
        if (u.name() == "VERSION")
            version = &u;
    }
    // List 2 (the files this file uses), in order: the engine resolves a
    // scene's images from here [V live 2026-11-02, P§8.4].
    w.u32(quint32(rev.refs.size()));
    for (const GhUuid &r : rev.refs)
        w.id(r);
    if (version) {
        w.u64(quint64(version->size));
        w.raw(store.readBlob(rev.blobId, version->offset, version->size));
    } else {
        w.u64(0);
    }
    return w.data();
}

} // namespace obc::db
