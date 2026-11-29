// Error type of asset-server calls.
#pragma once

#include <QLoggingCategory>
#include <QMetaType>
#include <QString>

namespace obc::gh {

Q_DECLARE_LOGGING_CATEGORY(lcGh)

struct GhError {
    enum Kind {
        None,
        Transport,       // connection lost / refused / timed out
        UserException,   // IDL:VizDb/… with the Exception_t body (§6.9)
        SystemException, // standard CORBA system exception
        Protocol,        // malformed or unexpected reply
        NotConnected,
        Cancelled,
        Refused,         // a client-side pre-check refused the operation (nothing was changed)
    };
    Kind kind = None;
    QString repoId;   // e.g. "IDL:VizDb/CantGetID:1.0"
    int exceptionId = 0, classId = 0, functionId = 0, errorCode = 0;
    quint32 minor = 0;
    quint32 completed = 0;
    QString reason;

    bool ok() const { return kind == None; }
    explicit operator bool() const { return kind != None; } // true = error
    // "CantGetID" for IDL:VizDb/CantGetID:1.0
    QString name() const;
    bool is(const char *exceptionName) const { return name() == QLatin1String(exceptionName); }
    QString message() const;

    static GhError transport(const QString &why) { GhError e; e.kind = Transport; e.reason = why; return e; }
    static GhError protocol(const QString &why) { GhError e; e.kind = Protocol; e.reason = why; return e; }
    static GhError notConnected() { GhError e; e.kind = NotConnected; e.reason = QStringLiteral("not connected"); return e; }
    static GhError refused(const QString &why) { GhError e; e.kind = Refused; e.reason = why; return e; }
};

} // namespace obc::gh

Q_DECLARE_METATYPE(obc::gh::GhError)
