// Exports (specs/db/storage.md ST§8.3): `.via` archives for exchange with Viz
// Artist / Graphic Hub (specs/format/via-archive.md, cited AR§n) and `.vdb`
// directories (one blob per file with full link lists, plus tree.json).
#pragma once

#include "DbJobs.h"
#include "DbTypes.h"

#include <QString>
#include <QStringList>

namespace obc::db {

class DbStore;

struct ExportViaOptions {
    QList<GhUuid> nodes;          // folders/projects (their whole subtree) and files
    bool withReferences = false;  // add the files the exported files use, recursively (entry point 0)
    bool allLinks = false;        // every folder link of a file, not only those below the exported folders
    int userId = 1;               // the exporting user (header and user records)
    QByteArray serverText;        // "VizDbServer@host:port"; empty = from the configuration
};

struct ExportResult {
    int files = 0, folders = 0, users = 0, links = 0;
    qint64 bytes = 0;
    QStringList messages;
};

bool exportVia(DbStore &store, const ExportViaOptions &opt, const QString &outFile, ExportResult *result, QString *error,
               DbProgress *progress = nullptr);

// One `.vdb` per file under `dir` (sub-directories = folders, names from the
// link names) with list 0 (folders), list 1 (referenced by) and list 2
// (references) filled from the database, plus `tree.json`. Re-importable with
// import-vdb.
bool exportVdb(DbStore &store, const QList<GhUuid> &nodes, const QString &dir, ExportResult *result, QString *error,
               DbProgress *progress = nullptr);

// The ST§8.3 export form of one file (the web download): the stored blob with
// the current name, owner, rights and dates in its header and full link lists.
QByteArray exportBlob(DbStore &store, const GhUuid &file, QString *error = nullptr);

// A ustar archive of a directory (GNU long names for paths over 99 bytes), for
// downloading a `.vdb` export from the web interface.
bool writeTar(const QString &dir, const QString &tarFile, QString *error);

} // namespace obc::db
