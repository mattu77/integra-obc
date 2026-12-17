// `VIZ3ARCH` archives (.via) (specs/format/via-archive.md, cited AR§n).
//
// The reader keeps every field value and, for each record, the bytes it does
// not interpret (record tails), so that the writer can rebuild an archive from
// its records with all positions, sizes and checksums recomputed (AR§9.1).
#pragma once

#include "AssetId.h"
#include "BlockFraming.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

class QIODevice;

namespace obc::codec {

// 8-byte version field (AR§3.1).
struct ViaVersion {
    QByteArray raw = QByteArray(8, '\0');
    QString toString() const; // "8.3.3.60002"
    static ViaVersion fromString(const QString &s);
};

// Header string: u16 n + n bytes, at a fixed capacity (AR§3).
struct ViaPaddedString {
    QByteArray bytes; // n bytes as stored (normally space-padded to the capacity)
    QByteArray rest;  // capacity - n bytes after them
    QByteArray trimmed() const;
    static ViaPaddedString padded(const QByteArray &text, int capacity);
};

struct ViaHeader {
    static constexpr int Size = 0x338;
    static constexpr quint16 Format5x = 0x180;
    static constexpr quint16 Format4x = 0x148;

    QByteArray magic = "VIZ3ARCH";
    quint16 format = Format5x;
    ViaVersion archiveVersion;
    quint64 totalFileSize = 0;  // computed by the writer
    quint64 totalDataSize = 0;  // computed
    quint32 fileCount = 0;      // computed
    qint64 created = 0;
    qint64 modified = 0;
    qint64 newestFile = 0;
    quint64 firstFile = 0;      // computed
    quint64 firstKeyword = 0;
    quint64 firstFolder = 0;    // computed
    quint64 firstUser = 0;      // computed
    quint64 firstFree = 0;      // copied (old archives hold a stale value, AR§3)
    quint64 comment = 0;        // computed
    quint64 extHeader = 0;
    quint64 quickInfo = 0;
    quint64 firstAddon = 0;
    quint16 userId = 1;
    QByteArray appIdentifier = QByteArray(8, '\0');
    ViaVersion serverVersion;
    ViaVersion clientVersion;
    ViaVersion appVersion;
    QByteArray checksum = QByteArray(8, '\0'); // hi, lo (AR§3.3); computed
    ViaPaddedString userName;   // capacity 64
    ViaPaddedString server;     // 256
    ViaPaddedString application; // 64
    ViaPaddedString serverRoot; // 256
};

// Where a record was read from (absolute offsets; diagnostics only, the
// writer recomputes them).
struct ViaRecordPos {
    quint64 at = 0;
    quint64 end = 0;
    quint64 next = 0;
};

struct ViaReference {
    AssetId id;
    QByteArray checksum = QByteArray(8, '\0'); // high word first
    quint32 type = 0;
};

struct ViaLinkName {
    AssetId fileId;
    AssetId folderId;
    quint8 entryPoint = 1;
    QByteArray name;
    AssetId folderId2;
    QByteArray tail;
    ViaRecordPos read;
};

struct ViaUnit {
    // A writer of the original software cuts a unit into fragments of at most
    // this many bytes (AR§5.4); its reader stops at a longer one.
    static constexpr qsizetype MaxFragment = 51200;
    struct Fragment {
        quint16 index = 0;
        QByteArray data;
        quint64 readOffset = 0; // of the data, as read
    };
    quint8 index = 0;
    quint32 size = 0; // as read; the writer uses the fragment sizes
    QList<QByteArray> attributes; // name, parameter (empty parameters omitted)
    QList<Fragment> fragments;
    QByteArray tail; // bytes between the fragment table and the record end (none in samples)
    quint32 readTablePos = 0;
    ViaRecordPos read;

    QByteArray name() const { return attributes.value(0); }
    QByteArray bytes() const; // fragments concatenated (= the blob's unit bytes)
    qsizetype dataSize() const;
    // Replaces the unit's bytes: fragments 0, 1, … of MaxFragment bytes, the
    // last one shorter, none for an empty unit; sets `size`. Every writer of
    // an archive goes through here.
    void setBytes(const QByteArray &bytes);
};

struct ViaFile {
    AssetId id;
    QByteArray checksum = QByteArray(8, '\0'); // high word first (= blob checksum, halves swapped)
    quint32 usage = 0x80000001;
    quint16 owner = 1;
    quint16 type = 0;
    quint32 rights = 0x0FFF;
    qint64 created = 0;
    qint64 modified = 0;
    quint8 keywordCount = 0;
    quint8 zipped = 1;
    QByteArray name;
    QByteArray typeName; // SCENE, IMAGE, GEOM, MATERIAL, FONT, BASE_FONT
    QByteArray originalChecksum = QByteArray(32, '0'); // format 0x180 only
    qint64 expiration = 0;                               // format 0x180 only
    QByteArray headerTail; // bytes after the parsed header fields up to the first sub-record
    QList<ViaReference> references;
    QList<ViaLinkName> links;
    QByteArray addonBlock = QByteArray(2, '\0'); // u16 add-on count (+ add-ons) after the link names
    QList<ViaUnit> units;

    // Positions as read (relative to the record), for diagnostics.
    ViaRecordPos read;
    quint16 readUnitCount = 0;
    quint32 readRefCount = 0;
    quint64 readUnitsPos = 0, readRefsPos = 0, readKeywordsPos = 0, readLinkPos = 0, readIconPos = 0, readFirstIconPos = 0;

    const ViaUnit *unit(const QByteArray &name) const;
    ViaUnit *unit(const QByteArray &name);
};

struct ViaFolder {
    AssetId id;
    AssetId parent;
    quint8 entryPoint = 0;
    QByteArray name;
    quint16 owner = 1;
    quint16 kind = 1; // 0 root, 1 folder, 2 project
    qint64 created = 0;
    qint64 modified = 0;
    quint32 rights = 0x0FFF;
    quint8 keywordCount = 0;
    quint16 addonCount = 0;
    quint8 unknown = 0;
    qint64 expiration = 0; // format 0x180 only
    QByteArray tail;
    ViaRecordPos read;
    QByteArray readBody; // bytes after the record kind, as read
};

struct ViaUser {
    quint32 id = 1;
    quint32 groupId = 1;
    quint32 rights = 0x0FFF;
    QByteArray login;
    bool hasPassword = true;
    QByteArray password; // never written by OBC (AR§7)
    QByteArray groupName;
    QByteArray fullName;
    quint8 active = 1;
    QByteArray tail;
    ViaRecordPos read;
};

struct ViaComment {
    quint16 capacity = 80;
    QByteArray text;
    QByteArray padding; // after the text up to the record end
};

class ViaArchive
{
public:
    ViaHeader header;
    QList<ViaFile> files;
    QList<ViaFolder> folders;
    QList<ViaUser> users;
    std::optional<ViaComment> comment;

    // Parses an archive. With referenceInput the unit bytes point into `data`
    // (QByteArray::fromRawData), which must then outlive the archive; used for
    // memory-mapped multi-GB files.
    static std::optional<ViaArchive> parse(const QByteArray &data, QString *error = nullptr, bool referenceInput = false);
    static bool looksLikeArchive(QByteArrayView data);

    // The stored header checksum and the one computed over the data (AR§3.3).
    static CheckValue computeHeaderChecksum(QByteArrayView data);

    // Writer: positions, sizes, counts and the header checksum are recomputed.
    // The output as a list of pieces (unit data are shared, not copied).
    QList<QByteArray> serializePieces() const;
    QByteArray serialize() const;
    bool write(QIODevice *out) const;

    // "folder/sub/name" of an item through its first link name and the folder
    // parent chain (AR§6); empty if the folder is unknown.
    QString itemPath(const ViaFile &f, int link = 0) const;
    QString folderPath(const AssetId &folder) const;
    const ViaFolder *folder(const AssetId &id) const;
};

} // namespace obc::codec
