// Parsers for the packed record blobs the hub returns in sequence<octet>
// values (spec gh-corba.md §7.4–7.10, §8). All little-endian, no alignment.
#pragma once

#include "GhUuid.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace obc::gh {

// Object type ids (§7.2). Database-dependent beyond these.
namespace ObjectType {
constexpr int Folder = 1;
constexpr int Project = 2;
constexpr int Material = 47;
constexpr int Scene = 48;
constexpr int Image = 49;
constexpr int Geometry = 50;
constexpr int Font = 51;
constexpr int BaseFont = 148;
constexpr int FontFile = 319;
constexpr int FontFace = 321;
} // namespace ObjectType

QString objectTypeName(int type);

// Field masks for folder/project pools (§7.5).
constexpr qint32 kFolderMaskShort = 0x46;
constexpr qint32 kFolderMaskFull = 0x656;

struct FolderRecord {
    GhUuid id;
    QString name;
    int kind = 0;          // 1 folder, 2 project
    int owner = 0;         // mask 0x656 only
    quint32 childCount = 0;
    quint32 created = 0;   // mask 0x656 only
    quint32 modified = 0;  // mask 0x656 only
};

struct FileRecord {
    GhUuid id;
    quint32 created = 0;
    quint32 modified = 0;
    quint64 checksum = 0;
    quint32 size = 0;
    int access = 0;
    int type = 0;
    QList<int> keywords;   // only the valid ones
    int owner = 0;
    bool locked = false;   // [I]
    quint32 links = 1;     // [I]
    QString name;          // link name in this folder
};

struct FileUnit {
    int index = 0;
    QStringList strings;   // [0] unit name, [1] parameter (optional)
    QString name() const { return strings.value(0); }
    QString parameter() const { return strings.value(1); }
};

struct UnitListRecord {
    GhUuid id;
    QList<FileUnit> units;
};

struct UnitContentRecord {
    GhUuid id;
    QByteArray payload;
};

struct IconImage {
    QByteArray data;   // encoded image file (JPEG in all samples)
    QByteArray format; // "JPEG", "PNG", …
    int width = 0;
    int height = 0;
    bool isNull() const { return data.isEmpty(); }
};

struct SearchHit {
    GhUuid id;
    QString name;
    int type = 0;
    int owner = 0;
    quint32 size = 0;
    quint32 created = 0;
    quint32 modified = 0;
    QList<FileUnit> units;
};

struct HqlColumn {
    GhUuid id;
    quint32 type = 0; // 1 int, 5 string, 7 date-time [I]
    QString name;
};

struct HqlHeader {
    GhUuid tableId;
    QString tableName;
    QList<HqlColumn> columns;
};

struct HqlCell {
    GhUuid rowId;
    bool isNull = false;
    QByteArray raw;
};

struct OnlineSession {
    quint32 sessionId = 0;
    quint32 loginTime = 0;
    quint32 lastActivity = 0;
    int userId = 0;
    quint32 clientFlags = 0;
    QString module;
    QString host;
};

// All parsers return what they could read; `ok` (if given) tells whether the
// blob had exactly the expected structure.
QList<FolderRecord> parseFolderPool(const QByteArray &blob, int count, qint32 mask, bool *ok = nullptr);
QList<FileRecord> parseFilePool(const QByteArray &blob, int count, bool *ok = nullptr);
QList<UnitListRecord> parseUnitLists(const QByteArray &blob, int count, bool *ok = nullptr);
QList<UnitContentRecord> parseUnitContents(const QByteArray &blob, int count, bool *ok = nullptr);
IconImage decodeIconPayload(const QByteArray &payload);
QList<SearchHit> parseSearchHits(const QByteArray &blob, int count, bool *ok = nullptr);
HqlHeader parseHqlHeader(const QByteArray &blob, bool *ok = nullptr);
// Rows as lists of cells; `columns` from the header.
QList<QList<HqlCell>> parseHqlRows(const QByteArray &blob, int rowCount, int columns, bool *ok = nullptr);
QVariant hqlCellValue(const HqlCell &cell, quint32 columnType);
QList<OnlineSession> parseOnlineSessions(const QByteArray &blob, int count, bool *ok = nullptr);
// GetSelectedFilePool with one u32 field bit plus 0x10000 (W§3.3, e.g. 0x8000
// = number of files referencing the file): {id, u32 length, u32 value, u32 1}.
struct FieldValueRecord {
    GhUuid id;
    quint32 value = 0;
};
QList<FieldValueRecord> parseFieldValueRecords(const QByteArray &blob, int count, bool *ok = nullptr);

} // namespace obc::gh
