// One asset with its units, whether it came from a `.vdb` blob or from an
// archive file record (the unit bytes are identical in both, via-archive.md
// §1), and the archive writer for OBC's own archives (via-archive.md §10).
#pragma once

#include "AssetId.h"
#include "BlockFraming.h"
#include "VdbFile.h"
#include "ViaArchive.h"

#include <QByteArray>
#include <QList>
#include <QString>

namespace obc::codec {

struct AssetUnit {
    quint16 index = 0;
    QList<QByteArray> attributes; // name, parameter, … ("-1" where the blob has no parameter)
    QByteArray bytes;             // stored bytes (block framing included)
    bool framed = true;

    QByteArray name() const { return attributes.value(0); }
    // Unframed bytes (the element stream), or the bytes themselves for VERSION.
    UnframeResult decoded() const;
};

struct AssetItem {
    AssetId id;
    QByteArray name;
    quint16 type = 0; // 47 material, 48 scene, 49 image, 50 geometry, 51 font …
    quint16 owner = 1;
    quint32 rights = 0x0FFF;
    qint64 created = 0;
    qint64 modified = 0;
    QByteArray checksum; // 8 bytes, lo then hi (blob order, V§7)
    struct Reference {
        AssetId id;
        QByteArray checksum; // lo then hi
        quint32 type = 0;
    };
    QList<Reference> references; // link list 2 order
    QList<AssetUnit> units;
    QString path; // "folder/sub/name" when known

    const AssetUnit *unit(const QByteArray &name) const;
    AssetUnit *unit(const QByteArray &name);
    QList<AssetId> referenceIds() const;
    // V§7 over the units in index order, VERSION excluded.
    CheckValue computeChecksum() const;
    // Replaces a unit's content with a new element stream (re-framed with zlib).
    void setUnitStream(const QByteArray &unitName, const QByteArray &stream);
};

QByteArray typeNameForType(quint16 type); // SCENE, IMAGE, GEOM, MATERIAL, FONT, BASE_FONT

AssetItem itemFromVdb(const VdbFile &vdb);
// A fresh `.vdb` blob of an item (V§9 "Writing"): its units, link list 2 from
// the references; folder links are not known to an item.
QByteArray vdbFromItem(const AssetItem &item);
QList<AssetItem> itemsFromArchive(const ViaArchive &archive);

struct ArchiveBuildOptions {
    // Folders of the item path, outermost first, as {id, name}; each item is
    // linked into the last one. The ids must be the asset server's ids of
    // those folders (the import restores into them, via-archive.md §11).
    struct Folder {
        AssetId id;
        QByteArray name;
        qint64 created = 0;
        qint64 modified = 0;
    };
    QList<Folder> folders;
    qint64 created = 0;  // archive header times (Unix seconds)
    qint64 modified = 0;
    QByteArray userName = "Admin";
    quint16 userId = 1;
    QByteArray server = "VizDbServer@127.0.0.1:19396";
    QByteArray application = "viz";
    QByteArray serverRoot = "/data";
    QString archiveVersion = QStringLiteral("8.3.3.60002");
    QString serverVersion = QStringLiteral("3.1.1.77542");
    QString clientVersion = QStringLiteral("8.3.3.60002");
    QString appVersion = QStringLiteral("5.3.0.60024");
    // Entry points: items listed here (by id) get entry point 1; the others
    // are dependencies (0). Empty: every item is an entry point.
    QList<AssetId> entryPoints;
};

// Builds a 5.x archive (header format 0x180) from items, as via-archive.md §10
// describes: one fragment per unit, empty unit parameters omitted, folder
// records root first, one user record (Admin, empty password), no comment.
ViaArchive buildArchive(const QList<AssetItem> &items, const ArchiveBuildOptions &options);

} // namespace obc::codec
