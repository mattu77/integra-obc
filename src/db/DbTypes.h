// OBC Database: plain data types shared by the storage layer, the protocol
// handlers and the CLI (specs/db/storage.md ST§3, protocol.md P§7–§8).
#pragma once

#include "gh/GhUuid.h"

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>

namespace obc::db {

using gh::GhUuid;

constexpr int kFragmentSize = 51200; // V§4.2, W§2

enum NodeKind { NodeFolder = 1, NodeProject = 2, NodeFile = 3 };

struct DbUser {
    int id = 0;
    QByteArray nick;
    QByteArray fullName;
    QString pwHash;
    int pwState = 0; // ST§5.1: 0 normal, 1 must be set, 2 empty allowed
    bool active = true;
    int group = 0;
    int rights = 0x0FFF;
};

struct DbGroup {
    int id = 0;
    QByteArray name;
    bool active = true;
    int rights = 0x0FFF;
};

struct DbObjectType {
    int id = 0;
    QByteArray name;
    int flag = 0;
    GhUuid defaultFolder;
};

struct DbKeyword {
    int id = 0;
    QByteArray text;
};

struct DbNode {
    GhUuid id;
    int kind = 0; // NodeKind; 0 = not found
    int type = 0; // 1 folder, 2 project, object type for files
    QByteArray name;
    GhUuid parent; // folders/projects only
    int owner = 1;
    int access = 0x0FFF;
    quint32 created = 0;
    quint32 modified = 0;
    int modifiedBy = 0;
    int checkedOutBy = 0;
    qint64 treeCounter = 0;
    int rev = 0;
    bool system = false;
    bool valid() const { return kind != 0; }
    bool isFile() const { return kind == NodeFile; }
    bool isContainer() const { return kind == NodeFolder || kind == NodeProject; }
};

struct DbLink {
    GhUuid folder;
    GhUuid file;
    QByteArray name;
    qint64 seq = 0;
};

struct DbAttr {
    quint16 key = 0;
    QByteArray value;
};

struct DbUnit {
    int index = 0;
    bool framed = true;
    qint64 size = 0;
    int fragments = 0;
    qint64 offset = 0; // first fragment in the blob; fragments are contiguous
    QList<DbAttr> attrs;
    QByteArray name() const { return attrs.isEmpty() ? QByteArray() : attrs.first().value; }
};

// One content revision of a file (ST§3 revisions + units + refs).
struct DbRevision {
    GhUuid file;
    int rev = 0;
    QByteArray blobId; // 16 random bytes
    qint64 size = 0;
    quint64 checksum = 0; // lo | hi << 32 (V§7)
    QByteArray originalChecksum;
    int maxAttr = 0;
    QList<DbUnit> units;
    QList<GhUuid> refs; // list 2, in order
    bool valid() const { return rev > 0; }
    const DbUnit *unit(int index) const
    {
        for (const DbUnit &u : units)
            if (u.index == index)
                return &u;
        return nullptr;
    }
    const DbUnit *unitByName(const QByteArray &name) const
    {
        for (const DbUnit &u : units)
            if (u.name() == name)
                return &u;
        return nullptr;
    }
};

// A file as listed in a folder (pool records, G§7.6).
struct DbFileEntry {
    DbNode node;
    QByteArray linkName;
    qint64 linkSeq = 0;
    int linkCount = 0;
    qint64 size = 0;
    quint64 checksum = 0;
    QList<int> keywords;
};

// Unit content handed to a commit (protocol writes, import-vdb).
struct DbUnitData {
    int index = 0;
    bool framed = true;
    QList<DbAttr> attrs;
    QByteArray bytes;
};

struct DbCommit {
    bool create = true;     // false = overwrite (OpenFileTruncate)
    GhUuid id;
    GhUuid folder;          // create only
    QByteArray name;        // create only: own name = link name
    int type = 0;           // create only
    int owner = 1;
    int access = 0x0FFF;
    int user = 1;           // modified_by
    QString module;
    QList<DbUnitData> units;
    QList<GhUuid> refs;
    QList<int> keywords;    // create only
    int maxAttr = 0;
    quint32 created = 0;    // 0 = now (import keeps blob dates)
    quint32 modified = 0;
    QByteArray originalChecksum; // 16 bytes or empty (GetFileOriginalChecksum, import-hub)
};

// HQL table metadata (P§10.3).
struct DbHqlColumn {
    GhUuid id;
    QByteArray name;
    int type = 5;  // 1 int, 5 string, 6 uuid, 7 date-time
    int width = 0; // byte width of int columns (2 or 4)
};

struct DbHqlTable {
    GhUuid id;
    QByteArray name;
    bool system = false;
    bool virtualTable = false; // SYSTEM_TREE_NODES
    QList<DbHqlColumn> columns;
    int columnIndex(const QByteArray &name) const
    {
        for (int i = 0; i < columns.size(); ++i)
            if (columns[i].name.compare(name, Qt::CaseInsensitive) == 0)
                return i;
        return -1;
    }
};

// One cell as stored and sent (P§10.1): bytes, or NULL.
struct DbCell {
    bool isNull = true;
    QByteArray bytes;
};

struct DbHqlRow {
    GhUuid tableId;
    GhUuid rowId;
    QList<DbCell> cells;
    qint64 created = 0;
    int lockedBy = 0;
};

// Journal row as the web UI and the CLI see it (ST§7, WEB§3.6).
struct DbJournalEntry {
    qint64 seq = 0; // SQLite rowid: cursor for paging (newest first)
    GhUuid rowId;
    quint32 date = 0;
    GhUuid application;
    int level = 0; // AlertLevel: 0 change/info, 1 warning, 2 error [I]
    GhUuid systemId;
    QByteArray data;
};

struct DbJournalFilter {
    quint32 from = 0, to = 0; // Unix seconds, 0 = open
    int level = -1;           // -1 any
    GhUuid application;       // null = any
    GhUuid object;            // null = any (SystemID)
    QString contains, notContains;
    qint64 before = 0;        // seq cursor: rows with seq < before (0 = newest)
    int limit = 200;          // 0 = all
};

// Content summary (WEB§3.1).
struct DbStats {
    int projects = 0, folders = 0, files = 0, revisions = 0, checkedOut = 0;
    qint64 bytes = 0;                 // current revisions
    qint64 revisionBytes = 0;         // all revisions
    QMap<int, QPair<int, qint64>> perType; // type -> (files, bytes)
};

// API token (WEB§4.1): only the SHA-256 of the secret is stored.
struct DbToken {
    QString id; // first 12 hex digits of the hash: public handle
    int user = 0;
    quint32 created = 0;
    quint32 expires = 0; // 0 = never
    QString label;
};

} // namespace obc::db
