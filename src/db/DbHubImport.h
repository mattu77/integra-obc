// `obc-db import-hub` (specs/db/storage.md ST§8.1): a one-way, read-only copy
// from a running Graphic Hub (or another OBC Database) through OBC's own
// asset-server client (src/gh/AssetServerClient), keeping ids, names, link
// names and link order, owners, access, dates, references, keywords, users and
// groups (passwords must be set again) and object types.
//
// Read-only is enforced in code: the client gets a request guard that lets
// only the operations of hubReadOperations() reach the wire (anything else is
// refused locally), and HQL statements must be SELECTs.
//
// Runs synchronously on the calling thread, which must not be the thread of a
// server's event loop it needs (it spins its own loop for the client).
#pragma once

#include "DbJobs.h"
#include "DbTypes.h"

#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc::db {

class DbStore;

struct HubImportOptions {
    QString host = QStringLiteral("127.0.0.1"); // naming service host
    quint16 port = 19396;                         // naming port
    QString server = QStringLiteral("VizDbServer");
    QString user = QStringLiteral("Admin");
    QByteArray password;                          // used for the login only, never stored or logged
    QByteArray from = "/";                        // source folder path ("/" = everything below the root)
    QByteArray to = "/";                          // target folder path here (created when missing)
    bool users = false;      // users and groups (pw_state 1: an admin sets passwords afterwards)
    bool keywords = false;   // the keyword table (same ids) and the files' keywords
    bool settings = false;   // viz_UserSettings rows
    bool addons = false;     // sys_AddOn* rows
    bool dryRun = false;     // walk the source and count, change nothing
    bool resume = false;     // skip folders a previous run completed (state file)
    double rate = 0;         // files per second, 0 = unlimited
    int timeoutMs = 60000;   // per request
    QString stateDir;        // default <data>/imports
    // Every operation put on the wire (tests: the GIOP trace).
    std::function<void(const QString &operation)> trace;
};

struct HubImportResult {
    int folders = 0, files = 0, links = 0, users = 0, groups = 0, keywords = 0, types = 0;
    int settings = 0, addons = 0;
    int present = 0;     // files that were already here (same id)
    int skipped = 0;     // could not be imported (reason in messages)
    int mismatches = 0;  // source checksum != V§7 recomputation (expected for files with references)
    int refused = 0;     // requests the read-only guard refused (0 in a correct run)
    qint64 bytes = 0;
    QStringList messages;
};

// The operations import-hub may send (P§13 tier A/B reads, naming, Login/Logoff).
const QSet<QString> &hubReadOperations();

bool importHub(DbStore &store, const HubImportOptions &opt, HubImportResult *result, QString *error,
               DbProgress *progress = nullptr);

} // namespace obc::db
