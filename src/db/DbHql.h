// OBC Database: the small HQL of specs/db/protocol.md P§10 (exactly the
// statement shapes of vectors/hql-statements.txt), executed on the store.
#pragma once

#include "DbTypes.h"

#include <QByteArray>
#include <QList>
#include <QString>

namespace obc::db {

class DbStore;

struct HqlEvent {
    GhUuid tableId;
    GhUuid rowId;
    int event = 13; // 13 insert, 14 update, 15 delete (P§6.2)
};

struct HqlResult {
    enum Status {
        Rows,        // IsDBResultAvailable -> 1
        Empty,       // HQLEngineError 100 (header still available)
        Deleted,     // HQLEngineError 909 "successfully deleted" (sic)
        Error,       // HQLEngineError with `errorCode` / `reason`
    };
    Status status = Empty;
    int errorCode = 0;
    QString reason;
    DbHqlTable table;      // header table (selected columns only)
    QList<int> columns;    // indices into the stored row cells, per header column
    QList<DbHqlRow> rows;
    quint8 rowIdFlag = 1;
    int nextRow = 0;        // paging of GetNextDBResult(mode 0)
    QList<HqlEvent> events; // to broadcast as UpdateInDBEngine

    QByteArray headerBlob() const;
    // Rows from `nextRow` that fit into maxBytes (at least one); advances nextRow.
    QByteArray takeRows(int maxBytes, int *count);
};

struct HqlContext {
    int userId = 1;
    bool admin = true;
    QString module;
};

// Parses and runs one statement. Syntax errors give status Error, code 1.
HqlResult executeHql(DbStore &store, const QByteArray &statement, const HqlContext &ctx);

// True if the statement parses (vectors/hql-statements.txt test list).
bool parseHqlOnly(const QByteArray &statement, QString *error = nullptr);

} // namespace obc::db
