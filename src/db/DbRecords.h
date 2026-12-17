// OBC Database: the packed record blobs the server returns in sequence<octet>
// values (G§7.4–7.10, P§5.6, §8.3, §8.4, W§3.3). The inverse of
// src/gh/GhRecords (the client parsers), little-endian, no alignment.
#pragma once

#include "DbTypes.h"

#include <QByteArray>

namespace obc::db {

class DbStore;

class BlobWriter
{
public:
    void u8(quint8 v) { m_b.append(char(v)); }
    void u16(quint16 v);
    void u32(quint32 v);
    void u64(quint64 v);
    void raw(const QByteArray &b) { m_b.append(b); }
    void id(const GhUuid &u) { m_b.append(u.wire()); }
    void lstring(const QByteArray &s) { u32(quint32(s.size())); m_b.append(s); }
    void zeros(int n) { m_b.append(QByteArray(n, '\0')); }
    void patchU32(int at, quint32 v);
    int size() const { return int(m_b.size()); }
    const QByteArray &data() const { return m_b; }

private:
    QByteArray m_b;
};

// G§7.5 folder/project pool record for `mask`: id and a zero byte, then one
// field per set bit, ascending: 0x2 name, 0x4 kind, 0x8 access, 0x10 owner,
// 0x20 u16 0, 0x40 child count, 0x80 8 zero bytes, 0x100 42 bytes, 0x200
// created, 0x400 modified, 0x800 u16 0.
void writeFolderRecord(BlobWriter &w, const DbNode &n, int childCount, quint32 mask);
// The bits of a folder/project pool mask Graphic Hub refuses ("Invalid Filter").
constexpr quint32 kFolderMaskInvalid = 0x0001F001;
// G§7.9 group and user pool records (GetOnlineUserIDPool with -1 / -2).
void writeGroupRecord(BlobWriter &w, const DbGroup &g, int members);
void writeUserRecord(BlobWriter &w, const DbUser &u);
// G§7.6 file pool record (98 bytes + link name).
void writeFileRecord(BlobWriter &w, const DbFileEntry &e, bool locked);
// G§7.7 unit list record.
void writeUnitListRecord(BlobWriter &w, const GhUuid &id, const DbRevision &rev);
// G§7.10 search hit record.
void writeSearchHit(BlobWriter &w, const DbFileEntry &e, const DbRevision &rev);
// A file record built from a field mask (G§7.10 / W§3.3): id, u32 record
// length, then one field per known set bit in increasing bit order; unknown
// bits add nothing. 0x04000000 = the unit list (G§7.7), 0x04011676 = the
// search-hit layout.
void writeMaskedFileRecord(BlobWriter &w, const DbFileEntry &e, const DbRevision &rev, quint32 mask);
// P§8.4 file header (ReadFileData unit -1, fragment -2).
QByteArray fileHeaderBlob(const DbStore &store, const DbNode &n, const DbRevision &rev);

} // namespace obc::db
