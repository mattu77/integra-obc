// Whole files on the asset server: units, references, links, keywords, and
// the request/plan types of the write and delete sequences (spec
// specs/protocol/gh-corba-write.md, cited W§n; the stored form is
// specs/format/vdb-container.md, V§n).
#pragma once

#include "GhUuid.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc::gh {

// The hub stores units in fragments of at most this many bytes (W§2, V§4.2).
constexpr int kFragmentSize = 51200;
// Names are opaque bytes; OBC sends UTF-8 and stays below this (W§10).
constexpr int kMaxNameBytes = 255;
// A file carries at most 20 keyword ids (G§3.2).
constexpr int kMaxKeywords = 20;

// One unit of a file (W§2): 1–3 attributes ([0] name, [1] parameter, [2]
// optional) and the stored bytes. `framed` is the V§4.2 flag: the bytes carry
// V§5.1 block framing, which the hub neither adds nor removes; only VERSION
// is unframed.
struct GhUnit {
    int index = 0;
    QList<QByteArray> attributes;
    QByteArray bytes;
    bool framed = true;

    QByteArray name() const { return attributes.value(0); }
    QByteArray parameter() const { return attributes.value(1); }
    bool isVersion() const { return name() == "VERSION"; }
    int fragmentCount() const { return int((bytes.size() + kFragmentSize - 1) / kFragmentSize); }
};

// A folder that links a file, with the link name (G§7.3, W§4.1).
struct GhFolderLink {
    GhUuid folder;
    QString linkName;
};

// The three link lists of a file (W§4.1, V§6).
struct GhFileLinks {
    QList<GhFolderLink> folders;  // list 0, oldest link first
    QList<GhUuid> referencedBy;   // list 1: files that use this file
    QList<GhUuid> references;     // list 2: files this file uses, in index order
};

// Everything readFile() returns (W§3.1).
struct GhFileContent {
    GhUuid id;
    QByteArray header;          // ReadFileData(-1, -2), G§7.4; only when asked for
    QList<GhUnit> units;        // in index order
    QList<GhUuid> references;   // list 2, in index order
    GhFileLinks links;          // folders / referenced-by: only when asked for

    const GhUnit *unit(const QByteArray &name) const
    {
        for (const GhUnit &u : units)
            if (u.name() == name)
                return &u;
        return nullptr;
    }
    qint64 byteCount() const
    {
        qint64 n = 0;
        for (const GhUnit &u : units)
            n += u.bytes.size();
        return n;
    }
};

struct GhReadOptions {
    bool header = false;  // also read the G§7.4 file header
    bool links = false;   // also read folder links and referenced-by
    bool verifyCounts = true; // compare with GetTotalByteCount (W§3.1)
};

// The build number OBC Database reports in GetServerVersion_v2 (P§13); Graphic
// Hub 3.1.1 reports 77542. No client behaviour depends on it.
constexpr int kObcDatabaseBuild = 90010;

// What an archive import restores with a file besides its content (ST§8.2),
// sent between the open and CloseFile with the operations of Viz Artist's own
// import (W§12a, measured on Graphic Hub 3.1.1): SetOwner, SetDate(file, 0, t)
// for the creation date, SetDate(file, 1, t) for the modification date,
// SetAccess. Zero / -1 = not sent. The checksum is not among them: the
// server computes it at CloseFile from the units and the references (V§7).
struct GhFileMeta {
    quint32 created = 0;
    quint32 modified = 0;
    int access = -1;
    int owner = 0;
};

// The contents of a new file or of an overwrite (W§5): units in index order
// (0, 1, …; empty units allowed), references in link-list-2 order.
struct GhFileWrite {
    QList<GhUnit> units;
    QList<GhUuid> references;
    GhFileMeta meta;

    int maxAttributes() const
    {
        int m = 0;
        for (const GhUnit &u : units)
            m = qMax(m, int(u.attributes.size()));
        return m;
    }
};

struct GhNewFile {
    GhUuid folder;
    QString name;
    int type = 0;
    GhFileWrite content;
    QList<int> keywords; // ids, at most kMaxKeywords
    GhUuid id;           // null: a fresh random id (W§5.2 step 3)
    int rights = 0x0FFF;
    bool restored = false; // from an archive: the name as stored (a font file is `x[ttf]`), not an editor's name
    bool engineName = false; // a name the renderer makes itself (an imported font file `x[ttf]`, AD§5.1): not checked either
};

// Overwrite hook (W§5.4): gets the stored VERSION unit's bytes (empty if the
// file has none) and returns the new bytes with the revision record prepended.
using GhVersionUpdate = std::function<QByteArray(const QByteArray &storedVersion)>;

struct GhKeyword {
    int id = 0;
    QString text;
};

struct GhObjectType {
    int id = 0;
    QString name;
};

// Client delete feature (W§7.2). `folderAllowed` decides which folders the
// user's selection covers for "delete references" (a referenced file is only
// deleted when every folder link of it is allowed); null allows none.
struct GhDeleteOptions {
    bool allLinks = false;   // remove every folder link of the file
    bool references = false; // then delete the files it used, when nothing else uses them
    std::function<bool(const GhUuid &folder)> folderAllowed;
};

// What a delete will do, for the user to confirm before it runs (W§7.2).
struct GhDeletePlan {
    struct Step {
        GhUuid file;
        GhUuid folder;
        QString name;       // the file's name (GetName)
        bool lastLink = false; // removing this link deletes the file
    };
    GhUuid root;
    QList<Step> steps;      // in execution order
    QList<GhUuid> files;    // files that will be deleted (last link removed)
    QStringList refusals;   // why the delete is refused (empty = may run)
    QStringList kept;       // referenced files that stay, with the reason
    QList<GhUuid> usedBy;   // files that reference the root (refusal)
    bool ok() const { return refusals.isEmpty() && !steps.isEmpty(); }
};

struct GhDeleteResult {
    int linksRemoved = 0;
    QList<GhUuid> deleted; // files whose last link went (RemoveFolderLink returned 1)
};

} // namespace obc::gh
