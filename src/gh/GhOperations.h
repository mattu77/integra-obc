// Operation signatures of the asset server's VizDb interface, the naming
// service and our Receiver callback object, as letter strings (spec
// gh-corba.md §3.2 and §6), plus a generic encoder/decoder.
//
// Letters:  l long, s short, b boolean, U 16-byte id, Q {long,long},
//           K short[20], O sequence<octet>, S string, R object reference,
//           N CosNaming::Name.
// Value mapping (QVariant): l/s -> int, b -> bool, U -> GhUuid, Q -> QVariantList{int,int},
//           K -> QVariantList of 20 ints, O -> QByteArray, S -> QString (hubBytes/hubText,
//           a QByteArray is sent as is), R -> Ior,
//           N -> QVariantList of QStringList{id, kind}.
#pragma once

#include "Cdr.h"
#include "Giop.h"

#include <QString>
#include <QVariant>

namespace obc::gh {

struct OpSignature {
    const char *name;
    const char *request; // in + inout parameters, in order
    const char *reply;   // return value (if any), then inout + out parameters
};

// nullptr if the operation is not known.
const OpSignature *findOperation(const QString &name);
const QList<OpSignature> &allOperations();

// Encodes `values` (one per letter) into `w`. Returns false (and writes
// nothing sensible) if a value does not fit its letter or counts differ.
bool encodeValues(CdrWriter &w, const char *sig, const QVariantList &values, QString *error = nullptr);
// Decodes one value per letter. `ok` is false on truncation. With
// `rawStrings` the letter 'S' gives the string's bytes (QByteArray, no NUL)
// instead of decoded text: the server keeps names as opaque bytes (W§10).
QVariantList decodeValues(CdrReader &r, const char *sig, bool *ok = nullptr, bool rawStrings = false);

// Exception_t body of a VizDb user exception (§6.9).
constexpr const char *kUserExceptionSig = "SssssS";
// Body of a CORBA system exception: repository id, minor, completion status.
constexpr const char *kSystemExceptionSig = "Sll";

// Helpers
QVariant uuidValue(const GhUuid &u);
QVariantList zeroKeywords();
QVariantList qword(qint32 a, qint32 b);

} // namespace obc::gh
