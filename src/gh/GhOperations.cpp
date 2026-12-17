#include "GhOperations.h"

#include <QHash>

namespace obc::gh {

namespace {

// Signatures from gh-corba.md §6 (and §4 for Receiver callbacks), with the
// corrections and additions of gh-corba-write.md (cited W§n).
const QList<OpSignature> kOps = {
    // standard / naming (§6.1)
    {"_is_a", "S", "b"},
    {"_non_existent", "", "b"},
    {"resolve", "N", "R"},
    // server, users, groups (§6.2)
    {"GetServerName", "l", "S"},
    // gh-corba-write.md §1 corrections: declared `l (inout l)` and
    // `l (inout l ×5, inout S)`; wire-identical to the G§6 readings.
    {"GetServerVersion", "l", "ll"},
    {"GetServerVersion_v2", "lllllS", "llllllS"},
    {"GetCurrentClusterState", "slss", "lslss"},
    {"GetNextUserID", "ls", "s"},
    {"GetNickName", "ls", "S"},
    {"GetUserFullName", "ls", "S"},
    {"GetUserStatus", "ls", "b"},
    {"GetUserGroupID", "ls", "s"},
    {"GetUserRights", "ls", "s"},
    {"GetNextGroupID", "ls", "s"},
    {"GetGroupName", "ls", "S"},
    {"GetGroupStatus", "ls", "b"},
    {"GetGroupRights", "ls", "s"},
    {"GetUserID", "lS", "s"},
    {"Login", "sSRSSssll", "l"},  // W§1: us a, us b, ul flags, l c
    {"Logoff", "l", "l"},         // W§9: Logoff(l session) -> 0, releases the session's locks
    {"SetSessionCheckFrequency", "ll", ""},
    {"SendUpdateInUserCollection", "lslb", ""},
    {"GetOnlineUserIDPool", "lllO", "llO"},
    {"GetSessionCheckFrequency", "l", "l"},
    // W§9: "no longer supported" on this hub (DatabaseError -999); never
    // called, listed for vector 103 only.
    {"GetSessionTimeout", "l", "l"},
    // tree and metadata (§6.3)
    {"GetRootFolderID", "lS", "U"},
    {"GetType", "lU", "sU"},
    {"GetName", "lU", "SU"},
    {"GetLinkName", "lUU", "SUU"},
    {"GetPathName", "lUU", "SUU"},
    {"GetMainFolderID", "lUs", "UUs"},
    {"GetSubFolderID", "lUS", "UU"},
    {"GetFileID", "lUSs", "UU"},
    {"GetCheckedOutBy", "lU", "sU"},
    {"GetLockingUserID", "lU", "sU"},
    {"GetOwner", "lU", "sU"},
    {"GetAccess", "lU", "sU"},
    {"GetDate", "lUs", "lU"},
    // W§1: folder/project pools take (ul mask, inout l size); the file pool
    // keeps G§6.3's (l, s typeFilter, b withFiles).
    {"GetNextFolderPool", "lUUllO", "lUUlO"},
    {"GetNextProjectPool", "lUUllO", "lUUlO"},
    {"GetNextFilePool", "lUUlsbO", "lUUlO"},
    {"GetNextSubFileID", "lUU", "UUUs"},
    {"GetSelectedFilePool_v2", "lsllSsSsO", "llO"}, // W§1: mask, name1, s, name2, s
    {"GetSelectedFilePool", "lsllSsO", "llO"},      // W§1: a u16 0 follows the unit name
    {"GetNextKeywordID", "ls", "s"},
    {"GetKeyword", "ls", "S"},
    {"GetKeywords", "lUK", "sUK"},
    {"GetFileUnitCount", "lU", "sU"}, // W§3.1: needs the file open
    {"GetFileIDFromPath", "lSs", "U"},
    {"ExistObjectTypeID", "ls", "b"},
    {"GetFileOriginalChecksum", "lUO", "bO"}, // W§1: inout octet sequence (empty so far)
    {"GetFileChecksum", "lU", "QU"},
    {"GetModifiedUser", "lU", "sU"},
    // object types (W§11)
    {"GetNextObjectTypeID", "ls", "s"},
    {"GetObjectTypeName", "ls", "S"},
    {"ExistObjectTypeName", "lS", "s"},  // P§13: name -> id, 0 when absent
    {"AddObjectType", "lsSb", "s"},      // P§8.8: (sess, id, name, flag); id 0 = allocate (OBC Database)
    // file read (§6.4)
    {"OpenFileRead", "lU", "sU"},
    // W§1: the 4th argument is the fragment index; reply: size of this
    // fragment and the "framed" flag (V§4.2). unit -1 / fragment -2 = header.
    {"ReadFileData", "lUslO", "sUlbO"},
    {"CloseFile", "lU", "UU"},
    // whole-file reads (W§3.1); the file must be open. Return types of the
    // byte/fragment counts are not in the spec (QUESTIONS.md G-I1).
    {"GetAttributeCount", "lUs", "sU"},
    {"GetAttribute", "lUss", "SU"},
    {"GetByteCount", "lUs", "lU"},
    {"GetFragmentCount", "lUs", "lU"},
    {"GetTotalByteCount", "lU", "lU"},
    {"GetTotalFragmentCount", "lU", "lU"},
    // references and links (W§4.1); the file must be open
    {"ReadNextReferenceID", "lUlss", "UUs"},
    {"ReadNextFolderLink", "lUUs", "UUUs"},
    {"ReadNextFileLink", "lUUss", "UUUs"},
    // search (§6.5)
    {"StartSearch_v4", "lUss" "llllll" "b" "lllllll" "b" "S" "lll", "Usl"},
    {"GetSearchStatus", "ll", "ll"},
    {"GetNextSearchResult", "lUllllO", "lUlO"},
    // HQL (§6.6)
    {"ExecuteHQLStatement", "lS", "lb"},
    {"IsDBResultAvailable", "l", "l"},
    {"GetNextDBResult", "lllO", "llO"},
    // writes (§6.7)
    {"CreateSubFolder", "lUUSssKb", "UUUK"},
    {"SetName", "lUS", "UU"},
    {"DeleteFolder", "lU", "sU"},
    {"CopyFile", "lUUUU", "UUUUU"},
    {"SetLinkName", "lUUS", "UUU"},
    {"MoveFile", "lUUU", "sUUU"},
    {"RemoveFolderLink", "lUU", "sUU"},
    {"WriteFolderLink", "lUUS", "sUU"}, // W§4.2
    // Archive import (W§12a): the operations of Viz Artist's own import, their
    // replies measured on Graphic Hub 3.1.1 [V 2026-12-16]. WriteFileChecksum
    // is not sent by the import: the hub computes the checksum at CloseFile.
    {"SetDate", "lUsl", "sU"},
    {"SetAccess", "lUs", "sU"},
    {"SetOwner", "lUs", "U"},
    {"CreateSubProject", "lUUSssKb", "UUUK"},
    {"WriteFileChecksum", "lUQ", "sUQ"},
    {"KillFile", "lU", "sU"},           // W§7.1: never in the normal delete path
    {"CheckOut", "lU", "U"},
    {"CheckIn", "lU", "U"},
    {"SendUpdateInFolder", "lUlb", "U"},
    {"SendUpdateInFile", "lUlb", "U"},
    {"SendUpdateInKeywordCollection", "lslb", ""}, // W§8 [I]; `what` codes unknown
    // file writes (W§5)
    {"OpenFileCreate", "lUUsSssKQss", "UUUKQ"},
    {"OpenFileTruncate", "lUQss", "sUQ"},
    {"WriteAttribute", "lUssS", "sU"},
    {"WriteFileData", "lUsllbO", "sUO"}, // fragment index, length, framed, inout buffer
    {"WriteFileReference", "lUU", "sUU"},
    // locks (W§6)
    {"LockFileID", "lU", "sU"},
    {"UnlockFileID", "lU", "sU"},
    {"GetNextLockFileID", "lUs", "UUs"},
    // keywords (W§8)
    {"GetKeywordID", "lS", "s"},
    {"AddKeyword", "lsS", "s"},
    {"SetKeyword", "lsS", "s"},
    {"DeleteKeyword", "ls", "s"},
    {"SetTreeNodeKeywords", "lUsK", "sUK"},
    // Receiver callbacks (§4)
    {"Ping", "", ""},
    {"UpdateInDBEngine", "SSSl", ""},
    {"UpdateInFolder", "Sl", ""},
    {"UpdateInFile", "Sl", ""},
    {"UpdateInUserCollection", "sl", ""},
    // Relay of SendUpdateInKeywordCollection (W§8); same shape as the user collection [I].
    {"UpdateInKeywordCollection", "sl", ""},
};

} // namespace

const QList<OpSignature> &allOperations()
{
    return kOps;
}

const OpSignature *findOperation(const QString &name)
{
    static const QHash<QString, int> index = [] {
        QHash<QString, int> h;
        for (int i = 0; i < kOps.size(); ++i)
            h.insert(QString::fromLatin1(kOps[i].name), i);
        return h;
    }();
    const auto it = index.constFind(name);
    return it == index.cend() ? nullptr : &kOps[*it];
}

QVariant uuidValue(const GhUuid &u)
{
    return QVariant::fromValue(u);
}

QVariantList zeroKeywords()
{
    QVariantList k;
    for (int i = 0; i < 20; ++i)
        k.append(0);
    return k;
}

QVariantList qword(qint32 a, qint32 b)
{
    return {a, b};
}

bool encodeValues(CdrWriter &w, const char *sig, const QVariantList &values, QString *error)
{
    const int n = int(qstrlen(sig));
    if (n != values.size()) {
        if (error)
            *error = QStringLiteral("expected %1 values, got %2").arg(n).arg(values.size());
        return false;
    }
    for (int i = 0; i < n; ++i) {
        const QVariant &v = values[i];
        switch (sig[i]) {
        case 'l':
            w.writeI32(qint32(v.toLongLong()));
            break;
        case 's':
            w.writeI16(qint16(v.toInt()));
            break;
        case 'b':
            w.writeBool(v.toBool());
            break;
        case 'U':
            if (!v.canConvert<GhUuid>()) {
                if (error)
                    *error = QStringLiteral("value %1 is not an id").arg(i);
                return false;
            }
            w.writeUuid(v.value<GhUuid>());
            break;
        case 'Q': {
            const QVariantList q = v.toList();
            w.writeI32(qint32(q.value(0).toLongLong()));
            w.writeI32(qint32(q.value(1).toLongLong()));
            break;
        }
        case 'K': {
            const QVariantList k = v.toList();
            w.align(2);
            for (int j = 0; j < 20; ++j)
                w.writeI16(qint16(k.value(j).toInt()));
            break;
        }
        case 'O':
            w.writeOctetSeq(v.toByteArray());
            break;
        case 'S':
            // A QByteArray is sent as is (opaque bytes, W§10); text as UTF-8.
            w.writeStringBytes(v.typeId() == QMetaType::QByteArray ? v.toByteArray() : hubBytes(v.toString()));
            break;
        case 'R':
            v.value<Ior>().encode(w);
            break;
        case 'N': {
            const QVariantList name = v.toList();
            w.writeU32(quint32(name.size()));
            for (const QVariant &c : name) {
                const QStringList idKind = c.toStringList();
                w.writeString(idKind.value(0));
                w.writeString(idKind.value(1));
            }
            break;
        }
        default:
            if (error)
                *error = QStringLiteral("unknown signature letter '%1'").arg(QLatin1Char(sig[i]));
            return false;
        }
    }
    return true;
}

QVariantList decodeValues(CdrReader &r, const char *sig, bool *ok, bool rawStrings)
{
    QVariantList out;
    for (const char *c = sig; *c && r.ok(); ++c) {
        switch (*c) {
        case 'l':
            out.append(r.readI32());
            break;
        case 's':
            out.append(int(r.readI16()));
            break;
        case 'b':
            out.append(r.readBool());
            break;
        case 'U':
            out.append(uuidValue(r.readUuid()));
            break;
        case 'Q': {
            const qint32 a = r.readI32();
            const qint32 b = r.readI32();
            out.append(QVariant(qword(a, b)));
            break;
        }
        case 'K': {
            QVariantList k;
            for (int j = 0; j < 20; ++j)
                k.append(int(r.readI16()));
            out.append(QVariant(k));
            break;
        }
        case 'O':
            out.append(r.readOctetSeq());
            break;
        case 'S':
            if (rawStrings)
                out.append(r.readStringBytes());
            else
                out.append(hubText(r.readStringBytes()));
            break;
        case 'R':
            out.append(QVariant::fromValue(Ior::decode(r)));
            break;
        case 'N': {
            const quint32 n = r.readU32();
            QVariantList name;
            for (quint32 j = 0; j < n && r.ok() && j < 64; ++j) {
                const QString id = r.readString();
                const QString kind = r.readString();
                name.append(QStringList{id, kind});
            }
            out.append(QVariant(name));
            break;
        }
        default:
            r.fail();
            break;
        }
    }
    if (ok)
        *ok = r.ok();
    return out;
}

} // namespace obc::gh
