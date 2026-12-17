#include "GhRecords.h"

#include "Cdr.h"

#include <QDateTime>
#include <QTimeZone>
#include <QVariant>
#include <QtEndian>

namespace obc::gh {

QString objectTypeName(int type)
{
    switch (type) {
    case ObjectType::Folder:
        return QStringLiteral("Folder");
    case ObjectType::Project:
        return QStringLiteral("Project");
    case ObjectType::Material:
        return QStringLiteral("Material");
    case ObjectType::Scene:
        return QStringLiteral("Scene");
    case ObjectType::Image:
        return QStringLiteral("Image");
    case ObjectType::Geometry:
        return QStringLiteral("Geometry");
    case ObjectType::Font:
        return QStringLiteral("Font");
    case ObjectType::BaseFont:
        return QStringLiteral("Base font");
    case ObjectType::FontFile:
        return QStringLiteral("Font file");
    case ObjectType::FontFace:
        return QStringLiteral("Font face");
    default:
        return QStringLiteral("Type %1").arg(type);
    }
}

QList<FolderRecord> parseFolderPool(const QByteArray &blob, int count, qint32 mask, bool *ok)
{
    QList<FolderRecord> out;
    BlobReader r(blob);
    // G§7.5: id and a zero byte, then one field per set bit in ascending bit order.
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        FolderRecord f;
        f.id = r.uuid();
        r.u8();
        if (mask & 0x2)
            f.name = r.lstring();
        if (mask & 0x4)
            f.kind = r.u16();
        if (mask & 0x8)
            r.u16(); // access
        if (mask & 0x10)
            f.owner = r.u16();
        if (mask & 0x20)
            r.u16();
        if (mask & 0x40)
            f.childCount = r.u32();
        if (mask & 0x80)
            r.skip(8);
        if (mask & 0x100)
            r.skip(42);
        if (mask & 0x200)
            f.created = r.u32();
        if (mask & 0x400)
            f.modified = r.u32();
        if (mask & 0x800)
            r.u16();
        if (r.ok())
            out.append(f);
    }
    if (ok)
        *ok = r.ok() && r.atEnd() && out.size() == count;
    return out;
}

QList<FileRecord> parseFilePool(const QByteArray &blob, int count, bool *ok)
{
    QList<FileRecord> out;
    BlobReader r(blob);
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        FileRecord f;
        f.id = r.uuid();
        f.created = r.u32();
        f.modified = r.u32();
        const quint32 nameLen = r.u32();
        f.checksum = r.u64();
        f.size = r.u32();
        f.access = r.u16();
        f.type = r.u16();
        const int kwCount = r.u16();
        for (int k = 0; k < 20; ++k) {
            const int kw = qint16(r.u16());
            if (k < kwCount)
                f.keywords.append(kw);
        }
        f.owner = r.u16();
        r.u16(); // 0 [U]
        r.u16(); // 1 [U]
        f.locked = r.u16() != 0;
        f.links = r.u32();
        if (nameLen > quint32(r.remaining())) {
            r.raw(int(nameLen)); // marks failure
            break;
        }
        f.name = hubText(r.raw(int(nameLen)));
        if (r.ok())
            out.append(f);
    }
    if (ok)
        *ok = r.ok() && r.atEnd() && out.size() == count;
    return out;
}

namespace {
QList<FileUnit> readUnits(BlobReader &r, int unitCount)
{
    QList<FileUnit> units;
    for (int u = 0; u < unitCount && r.ok(); ++u) {
        FileUnit fu;
        fu.index = r.u16();
        const int k = r.u16();
        for (int s = 0; s < k && r.ok() && s < 16; ++s)
            fu.strings.append(r.lstring());
        units.append(fu);
    }
    return units;
}
} // namespace

QList<UnitListRecord> parseUnitLists(const QByteArray &blob, int count, bool *ok)
{
    QList<UnitListRecord> out;
    BlobReader r(blob);
    bool good = true;
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        const int start = r.pos();
        UnitListRecord rec;
        rec.id = r.uuid();
        const quint32 len = r.u32();
        const int unitCount = r.u16();
        rec.units = readUnits(r, unitCount);
        if (!r.ok())
            break;
        if (len >= 20 && int(start + len) <= int(blob.size())) {
            if (r.pos() != int(start + len))
                good = false;
            r.seek(int(start + len));
        }
        out.append(rec);
    }
    if (ok)
        *ok = good && r.ok() && r.atEnd() && out.size() == count;
    return out;
}

QList<UnitContentRecord> parseUnitContents(const QByteArray &blob, int count, bool *ok)
{
    QList<UnitContentRecord> out;
    BlobReader r(blob);
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        const int start = r.pos();
        UnitContentRecord rec;
        rec.id = r.uuid();
        const quint32 len = r.u32();
        const quint32 p = r.u32();
        rec.payload = r.raw(int(p));
        if (!r.ok())
            break;
        if (len >= 24 && int(start + len) <= int(blob.size()))
            r.seek(int(start + len));
        out.append(rec);
    }
    if (ok)
        *ok = r.ok() && r.atEnd() && out.size() == count;
    return out;
}

IconImage decodeIconPayload(const QByteArray &p)
{
    IconImage img;
    // Documented wrapper (§7.8): "JPEG" tag at 24, length at 28, size at 32/34,
    // data at 43.
    if (p.size() > 43 && p.mid(24, 4) == "JPEG") {
        const quint32 len = qFromLittleEndian<quint32>(p.constData() + 28);
        if (len > 0 && 43 + qint64(len) <= p.size() && quint8(p[43]) == 0xFF && quint8(p[44]) == 0xD8) {
            img.data = p.mid(43, int(len));
            img.format = "JPEG";
            img.width = qFromLittleEndian<quint16>(p.constData() + 32);
            img.height = qFromLittleEndian<quint16>(p.constData() + 34);
            return img;
        }
    }
    // Fallback: scan for an image signature.
    const qsizetype png = p.indexOf(QByteArray("\x89PNG\r\n\x1a\n", 8));
    if (png >= 0) {
        const qsizetype end = p.indexOf("IEND", png);
        img.data = end > 0 ? p.mid(png, end + 8 - png) : p.mid(png);
        img.format = "PNG";
        return img;
    }
    const qsizetype jpg = p.indexOf(QByteArray("\xFF\xD8\xFF", 3));
    if (jpg >= 0) {
        const qsizetype end = p.lastIndexOf(QByteArray("\xFF\xD9", 2));
        img.data = end > jpg ? p.mid(jpg, end + 2 - jpg) : p.mid(jpg);
        img.format = "JPEG";
    }
    return img;
}

QList<SearchHit> parseSearchHits(const QByteArray &blob, int count, bool *ok)
{
    QList<SearchHit> out;
    BlobReader r(blob);
    bool good = true;
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        const int start = r.pos();
        SearchHit h;
        h.id = r.uuid();
        const quint32 len = r.u32();
        h.name = r.lstring();
        h.type = r.u16();
        h.owner = r.u16();
        r.u16();
        h.size = r.u32();
        h.created = r.u32();
        h.modified = r.u32();
        r.u16();
        r.u32();
        const int unitCount = r.u16();
        h.units = readUnits(r, unitCount);
        if (!r.ok())
            break;
        if (len >= 20 && int(start + len) <= int(blob.size())) {
            if (r.pos() != int(start + len))
                good = false;
            r.seek(int(start + len));
        }
        out.append(h);
    }
    if (ok)
        *ok = good && r.ok() && r.atEnd() && out.size() == count;
    return out;
}

HqlHeader parseHqlHeader(const QByteArray &blob, bool *ok)
{
    HqlHeader h;
    BlobReader r(blob);
    r.u32();
    r.u8();
    r.u32();
    const quint32 cols = r.u32();
    r.u8();
    r.u8();
    r.u8();
    h.tableId = r.uuid();
    h.tableName = r.lstring();
    for (quint32 c = 0; c < cols && r.ok() && c < 1024; ++c) {
        HqlColumn col;
        col.id = r.uuid();
        col.type = r.u32();
        col.name = r.lstring();
        if (r.ok())
            h.columns.append(col);
    }
    if (ok)
        *ok = r.ok() && r.atEnd() && quint32(h.columns.size()) == cols;
    return h;
}

QList<QList<HqlCell>> parseHqlRows(const QByteArray &blob, int rowCount, int columns, bool *ok)
{
    QList<QList<HqlCell>> rows;
    BlobReader r(blob);
    for (int i = 0; i < rowCount && r.ok() && !r.atEnd(); ++i) {
        QList<HqlCell> row;
        for (int c = 0; c < columns && r.ok(); ++c) {
            HqlCell cell;
            cell.rowId = r.uuid();
            const quint32 len = r.u32();
            if (len == 0xFFFFFFFFu) {
                // NULL: length 0xFFFFFFFF and no flag byte (specs/db/protocol.md §10.1, vector 216).
                cell.isNull = true;
            } else {
                cell.isNull = r.u8() != 1;
                cell.raw = r.raw(int(len));
            }
            row.append(cell);
        }
        if (r.ok())
            rows.append(row);
    }
    if (ok)
        *ok = r.ok() && r.atEnd() && rows.size() == rowCount;
    return rows;
}

QVariant hqlCellValue(const HqlCell &cell, quint32 columnType)
{
    if (cell.isNull)
        return {};
    const QByteArray &b = cell.raw;
    auto intValue = [&]() -> qint64 {
        switch (b.size()) {
        case 1:
            return qint8(b[0]);
        case 2:
            return qFromLittleEndian<qint16>(b.constData());
        case 4:
            return qFromLittleEndian<qint32>(b.constData());
        case 8:
            return qFromLittleEndian<qint64>(b.constData());
        default:
            return 0;
        }
    };
    switch (columnType) {
    case 1:
        return intValue();
    case 7:
        return QDateTime::fromSecsSinceEpoch(intValue(), QTimeZone::UTC);
    default:
        return QString::fromLatin1(b);
    }
}

QList<OnlineSession> parseOnlineSessions(const QByteArray &blob, int count, bool *ok)
{
    QList<OnlineSession> out;
    BlobReader r(blob);
    r.u32();
    r.u32();
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        OnlineSession s;
        s.sessionId = r.u32();
        r.u32();
        r.raw(6);
        s.loginTime = r.u32();
        s.lastActivity = r.u32();
        s.userId = r.u16();
        r.u16();
        s.clientFlags = r.u32();
        s.module = r.lstring();
        s.host = r.lstring();
        if (r.ok())
            out.append(s);
    }
    if (ok)
        *ok = r.ok() && r.atEnd() && out.size() == count;
    return out;
}

QList<FieldValueRecord> parseFieldValueRecords(const QByteArray &blob, int count, bool *ok)
{
    QList<FieldValueRecord> out;
    BlobReader r(blob);
    bool good = true;
    for (int i = 0; i < count && r.ok() && !r.atEnd(); ++i) {
        const int start = r.pos();
        FieldValueRecord rec;
        rec.id = r.uuid();
        const quint32 len = r.u32();
        rec.value = r.u32();
        if (r.u32() != 1)
            good = false;
        if (!r.ok())
            break;
        if (len >= 24 && int(start + len) <= int(blob.size())) {
            if (r.pos() != int(start + len))
                good = false;
            r.seek(int(start + len));
        }
        out.append(rec);
    }
    if (ok)
        *ok = good && r.ok() && r.atEnd() && out.size() == count;
    return out;
}

} // namespace obc::gh
