// What an import of a `.via` archive stores (specs/db/storage.md ST§8.2, measured
// against Viz Artist's own import): the rules that do not depend on the store.
// `obc-db import-via` (straight into the store) and the native `ARCHIVE IMPORT`
// (through the asset server protocol) both build their writes from this, so that
// the two imports cannot store an archive differently.
#pragma once

#include "AssetPackage.h"
#include "ViaArchive.h"

#include <functional>

namespace obc::codec {

// The record an import puts on top of a file's version history (V§5.5):
// revision {time, 0, user, 0x50000300} and the note
// "app=<application>;ver=<version>;archive=<archivePath>".
struct ViaImportRecord {
    QByteArray application; // "obc-db", "obc_editor"
    QByteArray version;
    QByteArray archivePath;
    quint32 user = 1;
    quint32 time = 0;
};

// The archived VERSION unit with the import's record prepended; bytes that
// are not a version unit come back unchanged.
QByteArray versionWithImportRecord(const QByteArray &archived, const ViaImportRecord &record);

struct ViaImportLink {
    AssetId folder; // the archive's folder record
    QByteArray name;
};

// One file as the import stores it.
struct ViaImportFile {
    AssetId id;
    int type = 0;
    QByteArray name;            // the first link's name (the file's own name without links)
    QList<ViaImportLink> links; // every folder link, in the archive's order, a folder once
    // Units with the attributes as archived (no "-1" added) and the bytes as
    // archived; VERSION carries the import's record.
    QList<AssetUnit> units;
    QList<AssetId> references; // link list 2 order
    quint64 checksum = 0;      // the archived value, lo | hi << 32 (V§7); a server computes its own
    quint32 owner = 1;         // the archive's user id (viaImportOwner maps it)
    int rights = 0x0FFF;
    quint32 created = 0;
    quint32 modified = 0;

    AssetItem toItem() const; // checksum in blob order, the name as above
};
ViaImportFile viaImportFile(const ViaFile &file, const ViaImportRecord &record);

// A folder or project the import has to create: the kind and the creation date
// as archived; the importing user owns it, access 0x0FFF, never modified.
struct ViaImportFolder {
    static constexpr int Access = 0x0FFF;
    static constexpr quint32 Modified = 0;
    QByteArray name;
    bool project = false;
    quint32 created = 0; // 0: the archive has none (the import time is used)
};
ViaImportFolder viaImportFolder(const ViaFolder &folder);
// A project is made in a project only (the root is one): a Graphic Hub refuses
// CreateSubProject inside a folder (W§12 [V]). A project record whose parent
// is a folder in the target becomes a folder, in both imports.
inline bool viaImportAsProject(const ViaImportFolder &folder, bool parentIsProject)
{
    return folder.project && parentIsProject;
}

// The order in which the chosen files (indices into archive.files) are stored:
// what a file references goes before it, otherwise the archive's order. A
// Graphic Hub refuses a reference to a file it does not hold (W§4.3 [V]), and
// Viz Artist's import stores a base font before its font.
QList<int> viaImportOrder(const ViaArchive &archive, const QList<int> &chosen);

// The owner of an imported file: the store's user of the archived owner's nick
// name, else the store's user with the archived id, else the importing user.
// `userByNick` answers 0 for an unknown name.
int viaImportOwner(const ViaArchive &archive, quint32 archivedOwner, int importer,
                   const std::function<int(const QByteArray &nick)> &userByNick, const std::function<bool(int id)> &userExists);

// Fonts reference their base font by id, and a hub holds several base fonts of
// one name: a BASE_FONT whose name is taken by a base font of another id is
// stored as `<name>_<first 8 hex digits of its id>` (ST§8.2).
QByteArray baseFontClashName(const QByteArray &name, const AssetId &id);

} // namespace obc::codec
