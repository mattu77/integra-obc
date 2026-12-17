// `obc-db import-vdb` (specs/db/storage.md ST§8.2): loose `.vdb` blobs into
// the store; folder structure from sub-directories, names from the blob
// headers, ids, dates, owner, rights and references (list 2) kept.
#pragma once

#include "DbJobs.h"
#include "DbTypes.h"

#include <QString>
#include <QStringList>

namespace obc::db {

class DbStore;

struct ImportOptions {
    QString source;       // a .vdb file or a directory
    QByteArray toPath;    // folder path below the root ("/a/b"); created when missing
    // single-file overrides (test fixtures, specs/db/vectors/fixture.md)
    GhUuid id;
    QByteArray name;
    QList<GhUuid> refs;
    bool replaceRefs = false;
    int type = 0;
};

struct ImportResult {
    int files = 0;
    int folders = 0;
    qint64 bytes = 0;
    int skipped = 0;
    int overwritten = 0; // import-via: existing files that got a new revision
    int links = 0;       // import-via: further folder links added
    int users = 0, groups = 0, types = 0; // import-via: created for the archive's owners and types
    int mismatches = 0;  // archived checksum differs from the V§7 recomputation (references, V§7)
    int missingReferences = 0; // import-vdb: references of the imported files to files the database does not hold
    QStringList messages;
    QList<GhUuid> ids;
};

// `obc-db import-via` (ST§8.2): a `.via` archive (AR§) straight into the
// store, with the options of the GH import preferences.
struct ImportViaOptions {
    QString file;
    QByteArray toPath;            // target folder (under-target, target-only); created when missing
    enum Mode { Rebuild, UnderTarget, TargetOnly } mode = Rebuild;
    enum Conflict { Skip, Overwrite, Duplicate } overwrite = Overwrite; // a file of the same id or path exists
    bool keepOwner = true, keepDates = true, keepAccess = true;
    bool createUsers = true;      // owners missing here are created (password must be set, as import-hub)
    int user = 1;                 // the importing user (modified_by; owner when not kept)
    QString module = QStringLiteral("obc-db import-via");
};

// Creates the folders of `path` below the root as needed; returns the last one.
GhUuid ensureFolderPath(DbStore &store, const QByteArray &path, QString *error);
bool importVdb(DbStore &store, const ImportOptions &opt, ImportResult *result, QString *error);
bool importVia(DbStore &store, const ImportViaOptions &opt, ImportResult *result, QString *error, DbProgress *progress = nullptr);
ImportViaOptions::Mode importModeFromText(const QString &s, bool *ok = nullptr);
ImportViaOptions::Conflict overwriteFromText(const QString &s, bool *ok = nullptr);

} // namespace obc::db
