// Request dispatch and the VizDb operation handlers (specs/db/protocol.md).
#include "DbHql.h"
#include "DbRecords.h"
#include "DbServer.h"
#include "DbStore.h"

#include "gh/Cdr.h"
#include "gh/GhFiles.h"
#include "gh/GhOperations.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QStorageInfo>

#include <QtEndian>

#include <algorithm>
#include <functional>
#include <optional>

Q_DECLARE_LOGGING_CATEGORY(lcDbCorba)
Q_LOGGING_CATEGORY(lcDbTrace, "obc.db.trace")

namespace obc::db {

using namespace obc::gh;

namespace {

#include "DbOpInventory.inc"

// GetServerVersion_v2 build number: OBC DB 0.1.0 (P§13: report 3.1.1 and our build).
// OBC's own client recognises OBC Database by it (gh/GhFiles.h).
constexpr int kServerBuild = kObcDatabaseBuild;

const QByteArray kNameServiceKey = QByteArrayLiteral("NameService");
const QString kNamingContext = QStringLiteral("IDL:omg.org/CosNaming/NamingContext:1.0");
const QString kNamingContextExt = QStringLiteral("IDL:omg.org/CosNaming/NamingContextExt:1.0");

int functionId(const QString &op)
{
    static const QHash<QString, int> idx = [] {
        QHash<QString, int> h;
        int i = 1;
        for (const OpInventoryEntry &e : kOpInventory)
            h.insert(QString::fromLatin1(e.name), i++);
        return h;
    }();
    return idx.value(op, 0);
}

char opTier(const QString &op)
{
    static const QHash<QString, char> t = [] {
        QHash<QString, char> h;
        for (const OpInventoryEntry &e : kOpInventory)
            h.insert(QString::fromLatin1(e.name), e.tier);
        return h;
    }();
    return t.value(op, 0);
}

// sExceptionID per repository id: the observed values (G§6.9, W§14), else the
// position in the G§14 list (stable, ours).
int exceptionId(const QString &name)
{
    static const QHash<QString, int> known = {
        {"CantGetKeyword", 36}, {"CantGetID", 85},       {"CantGetName", 64},   {"CantGetType", 54},
        {"HQLEngineError", 87}, {"FileIDNotOpen", 78},   {"AccessDenied", 71},  {"DatabaseError", 86},
        {"FileIDAlreadyOpen", 79}, {"CantLogin", 48},     {"CantGetAccess", 57}, {"CantGetKeywordIDs", 66},
        {"CantGetFileUnitID", 80}, {"CantGetAttributeID", 81}, {"CantSetID", 84}, {"CantSetKeywordIDs", 67},
    };
    if (known.contains(name))
        return known.value(name);
    static const QStringList all = QStringLiteral(
        "AccessDenied CantAddFile CantAddGroup CantAddKeyword CantAddUser CantCloseFile CantDeleteFile CantDeleteFolder "
        "CantDeleteGroup CantDeleteKeyword CantDeleteUser CantGetAccess CantGetAttributeID CantGetChecksum CantGetCreation "
        "CantGetFileUnitID CantGetFragmentID CantGetFreeMemoryFrequency CantGetGroupID CantGetGroupMemberCount "
        "CantGetGroupName CantGetGroupRights CantGetGroupStatus CantGetID CantGetKeyword CantGetKeywordID "
        "CantGetKeywordIDs CantGetModified CantGetName CantGetNextFileName CantGetNextKeyword CantGetObjectType "
        "CantGetSessionCheckFrequency CantGetSessionTimeout CantGetTimeoutReminder CantGetType CantGetUserFullName "
        "CantGetUserGroupID CantGetUserID CantGetUserNickName CantGetUserPassWord CantGetUserRights CantGetUserStatus "
        "CantLoadGroupCollection CantLoadKeywordCollection CantLoadUserCollection CantLogin CantLogoff CantOpenCreate "
        "CantOpenRead CantOpenTruncate CantOpenUpdateUnit CantOpenWrite CantSaveGroupCollection CantSaveKeywordCollection "
        "CantSaveUserCollection CantSendMessage CantSetAccess CantSetCheckedOutBy CantSetChecksum CantSetCreation "
        "CantSetFreeMemoryFrequency CantSetGroupID CantSetGroupName CantSetGroupRights CantSetGroupStatus CantSetID "
        "CantSetKeyword CantSetKeywordID CantSetKeywordIDs CantSetModified CantSetName CantSetOwner "
        "CantSetSessionCheckFrequency CantSetSessionTimeout CantSetTimeoutReminder CantSetType CantSetUserFullName "
        "CantSetUserGroupID CantSetUserNickName CantSetUserPassWord CantSetUserRights CantSetUserStatus CVException "
        "DatabaseError FileIDAlreadyOpen FileIDNotFound FileIDNotOpen HQLEngineError TimeOut")
                                         .split(u' ');
    return int(all.indexOf(name)) + 1;
}

// Server-side signatures of operations the client table (gh/GhOperations)
// does not carry, in the same letter notation (request = in + inout; reply =
// return, inout, out). Wire forms per P§13.
const QList<OpSignature> kServerOps = {
    {"GetTimeoutReminder", "l", "l"},
    {"GetAutoFileClose", "l", "l"},
    {"GetSessionLimit", "l", "l"},
    {"GetActiveSessions", "l", "l"},
    {"SetSendNotification", "ll", ""},
    {"AddObjectType", "lsSb", "s"},
    {"AddGroup", "lsSsb", "s"},
    {"SetUserStatus", "lsb", "s"},
    {"OpenFileWrite", "lU", "sU"},
    {"OpenFileCreate_v2", "lUUsSssKOssl", "UUUK"},
    {"OpenFileTruncate_v2", "lUOssl", "sU"},
    {"Reconnect", "l", "l"},
    {"GetUserPassWord", "ls", "S"},
    {"ExistObjectTypeName", "lS", "s"},
    {"GetObjectDefaultFolder", "ls", "b"},
    {"IsSystemFolder", "lU", "bU"},
    {"GetNextSubFolderID", "lUU", "UUUs"},
    {"GetNextSubProjectID", "lUU", "UUUs"},
    {"GetNextTreeNodeID", "lUU", "UUUs"},
    {"GetNextRootFolderID", "lU", "UUs"},
    {"GetNextProjectID", "lU", "UUs"},
    {"GetNextFilePool_v2", "lUUllsO", "lUUlO"},
    {"GetNextCSumID", "lQsUs", "UQUs"},
    {"SendUpdateFileInFolder", "lUUlb", "UU"},
    {"SendUpdateInDBEngine", "lUUUlb", "UUU"},
    {"SendUpdateInGroupCollection", "lslb", ""},
    {"SendUpdateInObjectTypeCollection", "lslb", ""},
    {"CancelSearch", "l", ""},
    {"ExecuteBlockingHQLStatement", "lSl", "lb"},
    {"GetNextDBTablePool", "lUlO", "lUllO"},
    {"GetSelectedDBTablePool", "lllO", "llO"},
    {"GetSelectedDBFieldPool", "lllO", "llO"},
    {"GetDBFieldPoolFromTable", "lUUllO", "lUUllO"},
    {"GetLargeDBResult", "lUlllO", "lUlO"},
    {"GetDBComment", "lU", "SU"},
    {"GetSerialNo", "l", "S"},
    {"GetServerState", "lbb", "lbb"},
    {"GetFreeDiskSpace", "lllll", "bllll"},
    {"GetMemoryStatus", "llll", "blll"},
    {"GetMonitorData", "lO", "slO"},
    {"GetMonitorDataEx", "lO", "slO"},
    {"GetGroupID", "lS", "s"},
    {"GetGroupMemberCount", "ls", "l"},
    {"GetTreeCounter", "lU", "lU"},
    {"GetTreeNodeCount", "lsl", "ll"},
    {"GetTotalFileKByteCount", "ls", "l"},
    {"GetServerChecksum", "lQ", "sQ"},
    {"CreateFolder", "lUSssKb", "UUK"},
    {"CreateFolder_v2", "lUSssKbl", "UUK"},
    {"CreateProject", "lUSssKb", "UUK"},
    {"CreateProject_v2", "lUSssKbl", "UUK"},
    {"CreateSubFolder_v2", "lUUSssKbl", "UUUK"},
    {"CreateSubProject_v2", "lUUSssKbl", "UUUK"},
    {"RestoreFile", "lU", "sU"},
    {"MoveFolder", "lUU", "sUU"},
    {"SendCommand", "lssSSSb", ""},
    // administration (P§13 tier C, P§7.5)
    {"AddUser", "lssSSSsb", "s"},
    {"DeleteUser", "ls", "s"},
    {"DeleteGroup", "ls", "s"},
    {"SetGroupID", "lsS", "s"},
    {"SetGroupName", "lsS", "s"},
    {"SetGroupRights", "lss", "s"},
    {"SetGroupStatus", "lsb", "s"},
    {"SetSessionLimit", "ll", ""},
    {"SetUserFullName", "lsS", "s"},
    {"SetUserGroupID", "lss", "s"},
    {"SetUserNickName", "lsS", "s"},
    {"SetUserPassWord", "lsSS", "s"},
    {"SetUserRights", "lss", "s"},
    {"ServerShutdown", "lbb", "s"},
    {"SendAllMessage", "lS", ""},
    {"SendGroupMessage", "lSs", ""},
    {"SendUserMessage", "lSs", ""},
};

// Server forms that differ from the client table. GetOnlineUserIDPool is
// decoded in its stub form `l (l sess, l~ size, O~ data)` (P§5.6): the GUI's
// call (sess, a = 4, size = 4, empty data) is wire-identical with it, and so is
// the engine's (sess, 0, 4, -1 | -2) — size 0 and a 4-byte sequence holding
// -1 / -2 — which the four-long client form could not decode (MARSHAL).
const QList<OpSignature> kServerOverrides = {
    {"GetOnlineUserIDPool", "llO", "llO"},
};

const OpSignature *signatureFor(const QString &op)
{
    static const QHash<QString, const OpSignature *> extra = [] {
        QHash<QString, const OpSignature *> h;
        for (const OpSignature &s : kServerOps)
            h.insert(QString::fromLatin1(s.name), &s);
        return h;
    }();
    static const QHash<QString, const OpSignature *> overrides = [] {
        QHash<QString, const OpSignature *> h;
        for (const OpSignature &s : kServerOverrides)
            h.insert(QString::fromLatin1(s.name), &s);
        return h;
    }();
    if (const OpSignature *s = overrides.value(op, nullptr))
        return s;
    if (const OpSignature *s = findOperation(op))
        return s;
    return extra.value(op, nullptr);
}

QByteArray encode(const char *sig, const QVariantList &v)
{
    CdrWriter w;
    QString e;
    if (!encodeValues(w, sig, v, &e))
        qCWarning(lcDbCorba) << "cannot encode reply" << sig << e;
    return w.data();
}

EncodedReply okReply(const char *sig, const QVariantList &v)
{
    return {true, NoException, encode(sig, v)};
}

EncodedReply rawReply(const QByteArray &body)
{
    return {true, NoException, body};
}

EncodedReply userException(const QString &name, int cls, int func, int err, const QString &reason)
{
    CdrWriter w;
    w.writeString(QStringLiteral("IDL:VizDb/%1:1.0").arg(name));
    w.writeI16(qint16(exceptionId(name)));
    w.writeI16(qint16(cls));
    w.writeI16(qint16(func));
    w.writeI16(qint16(err));
    w.writeStringBytes(reason.toUtf8());
    return {true, UserException, w.data()};
}

EncodedReply systemException(const char *name, quint32 minor = 0, quint32 completed = 1)
{
    CdrWriter w;
    w.writeString(QStringLiteral("IDL:omg.org/CORBA/%1:1.0").arg(QLatin1String(name)));
    w.writeU32(minor);
    w.writeU32(completed); // 1 = COMPLETED_NO
    return {true, SystemException, w.data()};
}

QVariant U(const GhUuid &u)
{
    return QVariant::fromValue(u);
}

QVariantList Q(quint64 v)
{
    return {qint32(quint32(v & 0xFFFFFFFFu)), qint32(quint32(v >> 32))};
}

quint32 nowSecs()
{
    return quint32(QDateTime::currentSecsSinceEpoch());
}

// Two peer addresses of one machine: equal, or both addresses of this host
// (Viz Artist logged in from 127.0.0.1 and used the session from the host's
// LAN address [V live 2026-11-02]).
static bool sameHost(const QHostAddress &a, const QHostAddress &b)
{
    if (a.isEqual(b, QHostAddress::TolerantConversion))
        return true;
    static const QList<QHostAddress> own = QNetworkInterface::allAddresses();
    auto local = [](const QHostAddress &x) {
        if (x.isLoopback())
            return true;
        for (const QHostAddress &o : own)
            if (o.isEqual(x, QHostAddress::TolerantConversion))
                return true;
        return false;
    };
    return local(a) && local(b);
}

struct Call {
    DbServer &srv;
    DbStore &st;
    const RequestContext &ctx;
    const GiopMessage &m;
    QString op;
    QVariantList a;
    const char *rep = "";
    std::shared_ptr<Session> s;
    int fid = 0;

    int i(int k) const { return a.value(k).toInt(); }
    GhUuid u(int k) const { return a.value(k).value<GhUuid>(); }
    QByteArray b(int k) const { return a.value(k).toByteArray(); }
    EncodedReply ok(const QVariantList &v) const { return okReply(rep, v); }
    EncodedReply ex(const QString &name, int cls, int err, const QString &reason, int func = -1) const
    {
        return userException(name, cls, func < 0 ? fid : func, err, reason);
    }
    // The common "no such object" answers.
    EncodedReply noId(int cls = 1) const { return ex(QStringLiteral("CantGetID"), cls, 37, QStringLiteral("FileID not found")); }
    EncodedReply notOpen(int cls = 4, int func = -1) const
    {
        return ex(QStringLiteral("FileIDNotOpen"), cls, 60, QStringLiteral("FileID not open"), func);
    }
    EncodedReply noTypeFound() const
    {
        return ex(QStringLiteral("CantGetType"), 8, 35, QStringLiteral("FileID or FolderID not found"), 23);
    }
    EncodedReply notSupported(int func) const
    {
        return ex(QStringLiteral("DatabaseError"), 1, -999, QStringLiteral("Function is no longer supported"), func);
    }
    EncodedReply denied(const QString &reason, int cls = 1, int err = 2) const
    {
        return ex(QStringLiteral("AccessDenied"), cls, err, reason);
    }
    // P§7.3 refusal: AccessDenied (71, 1, func, 2) "Insufficient access rights".
    EncodedReply noRights() const { return denied(QStringLiteral("Insufficient access rights")); }
    int user() const { return s ? s->userId : 0; }
    bool admin() const { return st.isAdmin(user()); }
};

using Handler = std::function<EncodedReply(Call &)>;

// --- helpers -----------------------------------------------------------------------

QByteArray hexId(const GhUuid &u)
{
    return u.toCallbackHex().toLatin1();
}

void relay(Call &c, quint32 bit, const char *op, const QByteArray &body)
{
    c.srv.broadcast(bit, QString::fromLatin1(op), body);
}

QByteArray body(const char *sig, const QVariantList &v)
{
    return encode(sig, v);
}

int lockingUser(Call &c, const GhUuid &file)
{
    const qint32 h = c.srv.sessions().lockHolder(file);
    if (!h)
        return 0;
    const auto s = c.srv.sessions().find(h);
    return s ? s->userId : 0;
}

// Pool paging (G§7.5): records after `cursor` in `ids` order, <= 51200 bytes.
template<typename T, typename IdOf, typename Write>
int page(const QList<T> &items, const GhUuid &cursor, IdOf idOf, Write write, BlobWriter &w)
{
    int start = 0;
    if (!cursor.isNull()) {
        start = int(items.size());
        for (int k = 0; k < items.size(); ++k)
            if (idOf(items[k]) == cursor) {
                start = k + 1;
                break;
            }
    }
    int n = 0;
    for (int k = start; k < items.size(); ++k) {
        BlobWriter one;
        write(one, items[k]);
        if (n > 0 && w.size() + one.size() > kFragmentSize)
            break;
        w.raw(one.data());
        ++n;
    }
    return n;
}

QByteArray onlineSessionsBlob(Call &c, int *count)
{
    BlobWriter w;
    w.u32(c.srv.startTime());
    w.u32(nowSecs());
    auto all = c.srv.sessions().all();
    std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return quint32(a->id) < quint32(b->id); }); // as the hub lists them
    for (const auto &s : all) {
        w.u32(quint32(s->id));
        w.u32(1);
        w.zeros(6);
        w.u32(s->loginTime);
        w.u32(s->lastActivity.load());
        w.u16(quint16(s->userId));
        w.u16(2);
        w.u32(s->flags);
        w.lstring(s->module);
        w.lstring(s->host);
    }
    *count = int(all.size());
    return w.data();
}

// --- search (P§9) --------------------------------------------------------------------

// One free-text term (P§9), prepared once per search.
struct SearchTerm {
    bool neg = false;
    bool idPrefix = false; // <uuid> / {uuid}, prefix allowed
    QString text;          // case-folded
    std::optional<QRegularExpression> rx; // wildcards * ? [a-z]
};

SearchTerm prepareTerm(QString t)
{
    SearchTerm st;
    if (t.startsWith(u'-') && t.size() > 1) {
        st.neg = true;
        t = t.mid(1);
    }
    if ((t.startsWith(u'<') || t.startsWith(u'{')) && t.size() > 2) {
        QString idt = t.mid(1);
        if (idt.endsWith(u'>') || idt.endsWith(u'}'))
            idt.chop(1);
        st.idPrefix = true;
        st.text = idt;
        return st;
    }
    st.text = t.toCaseFolded();
    if (!(t.contains(u'*') || t.contains(u'?') || t.contains(u'[')))
        return st;
    QString re;
    for (int i = 0; i < t.size(); ++i) {
        const QChar ch = t[i];
        if (ch == u'*')
            re += QStringLiteral(".*");
        else if (ch == u'?')
            re += u'.';
        else if (ch == u'[') {
            const int e = int(t.indexOf(u']', i));
            if (e > i) {
                re += t.mid(i, e - i + 1);
                i = e;
            } else {
                re += QStringLiteral("\\[");
            }
        } else
            re += QRegularExpression::escape(QString(ch));
    }
    st.rx = QRegularExpression(QStringLiteral("^%1$").arg(re), QRegularExpression::CaseInsensitiveOption);
    return st;
}

bool termMatches(const SearchTerm &t, const DbSearchEntry &e)
{
    if (t.idPrefix)
        return e.entry.node.id.toEngineString(false).startsWith(t.text, Qt::CaseInsensitive);
    for (const QString &h : e.hay)
        if (t.rx ? t.rx->match(h).hasMatch() : h.contains(t.text))
            return true;
    return false;
}

QList<DbFileEntry> runSearch(DbStore &st, const QByteArray &queryIn)
{
    QString q = hubText(queryIn);
    if (q.startsWith(QLatin1String("$freetext$")))
        q = q.mid(10);
    QList<SearchTerm> terms;
    for (const QString &t : q.split(u' ', Qt::SkipEmptyParts))
        terms.append(prepareTerm(t));
    QList<DbFileEntry> out;
    // An empty query finds nothing: Viz Artist 5.3 starts such a search of the
    // root at start-up when its remembered folder is missing, with a record
    // mask (0x00860200) whose fields are not known yet [V live 2026-11-02, DB-Q4].
    if (terms.isEmpty())
        return out;
    // The index (name, link name, folder, owner, id, type, keywords, dates) is
    // cached by the store and rebuilt after changes (ST§11: <= 50 ms).
    const auto index = st.searchIndex();
    QList<const DbSearchEntry *> hits;
    for (const DbSearchEntry &e : *index) {
        bool match = true;
        for (const SearchTerm &t : terms)
            if (termMatches(t, e) == t.neg) {
                match = false;
                break;
            }
        if (match)
            hits.append(&e);
    }
    // Ordered by name (hay[0] = the case-folded link name).
    std::sort(hits.begin(), hits.end(), [](const DbSearchEntry *a, const DbSearchEntry *b) {
        const int c = a->hay.first().compare(b->hay.first());
        return c != 0 ? c < 0 : a->entry.node.id < b->entry.node.id;
    });
    out.reserve(hits.size());
    for (const DbSearchEntry *e : hits)
        out.append(e->entry);
    return out;
}

// --- file handles ------------------------------------------------------------------------

OpenFile *openHandle(Call &c, const GhUuid &file)
{
    auto it = c.s->open.find(file);
    return it == c.s->open.end() ? nullptr : &*it;
}

EncodedReply readFileData(Call &c)
{
    const GhUuid file = c.u(1);
    const int unit = c.i(2);
    const int frag = c.i(3);
    std::lock_guard g(c.s->lock);
    OpenFile *of = openHandle(c, file);
    if (!of)
        return c.notOpen(4);
    const DbRevision &rev = of->rev;
    if (unit == -1 && frag == -2) {
        const QByteArray h = fileHeaderBlob(c.st, of->node, rev);
        return c.ok({0, U(file), int(h.size()), true, h});
    }
    const DbUnit *u = rev.unit(unit);
    // Past the end: ret -3, size 0, empty data; framed = the unit's flag (vector
    // 112: a framed unit answers true), 0 for an empty or unknown unit (P§8.4).
    if (!u || frag < 0 || qint64(frag) * kFragmentSize >= u->size)
        return c.ok({-3, U(file), 0, u && u->size > 0 && u->framed, QByteArray()});
    const qint64 off = qint64(frag) * kFragmentSize;
    const qint64 len = std::min<qint64>(kFragmentSize, u->size - off);
    const QByteArray data = c.st.readBlob(rev.blobId, u->offset + off, len);
    if (data.size() != len)
        return c.ex(QStringLiteral("DatabaseError"), 1, 40, QStringLiteral("Cannot read stored content"));
    return c.ok({0, U(file), int(len), u->framed, data});
}

EncodedReply readOnlyReply(const Call &c)
{
    return c.ex(QStringLiteral("DatabaseError"), 1, 50, QStringLiteral("Server is read-only")); // P§11.3
}

QByteArray journalName(DbStore &st, const GhUuid &id)
{
    return st.pathName(id).value_or(QByteArray()) + " (" + id.toEngineString().toLatin1() + ')';
}

EncodedReply closeFile(Call &c)
{
    const GhUuid file = c.u(1);
    OpenFile of;
    {
        std::lock_guard g(c.s->lock);
        auto it = c.s->open.find(file);
        if (it == c.s->open.end()) {
            if (!c.st.node(file).valid())
                return c.ex(QStringLiteral("DatabaseError"), 1, 37, QStringLiteral("FileID not found"), 36);
            return c.notOpen(1, 36);
        }
        of = std::move(*it);
        c.s->open.erase(it);
    }
    if (of.mode == OpenFile::Read)
        return c.ok({U(file), U(file)});
    if (!of.part)
        return c.ex(QStringLiteral("CantCloseFile"), 1, 1, QStringLiteral("No staged content"));
    // ST§12: no commit while read-only; the pending write is discarded (P§8.5 rule 7).
    if (!c.st.writable())
        return readOnlyReply(c);
    // P§8.5 rule 6: commit. The unit bytes come from the part file (ST§4.1).
    DbCommit cm = of.commit;
    for (auto &[idx, pu] : of.units) {
        DbUnitData u;
        u.index = idx;
        u.framed = pu.framed;
        u.attrs = pu.attrs;
        u.bytes.reserve(pu.size);
        for (const auto &[off, len] : pu.segments)
            u.bytes += of.part->read(off, len);
        if (u.bytes.size() != pu.size)
            return c.ex(QStringLiteral("CantCloseFile"), 1, 1, QStringLiteral("Cannot read the staged content"));
        cm.units.append(std::move(u));
    }
    cm.maxAttr = of.maxAttr;
    QString err;
    const auto t0 = QDateTime::currentMSecsSinceEpoch();
    if (!c.st.commit(cm, nullptr, &err)) {
        qCWarning(lcDbCorba) << "commit of" << file.toEngineString() << "failed:" << err;
        c.srv.journal('e', QByteArray("Commit failed: ") + journalName(c.st, file) + ": " + err.toUtf8(), file);
        if (!c.st.writable())
            return readOnlyReply(c);
        return c.ex(QStringLiteral("CantCloseFile"), 1, 1, QStringLiteral("Cannot store the file: %1").arg(err));
    }
    of.part.reset(); // the staged bytes are in the blob now
    qint64 bytes = 0;
    for (const DbUnitData &u : cm.units)
        bytes += u.bytes.size();
    qCInfo(lcDbCorba) << "commit" << file.toEngineString() << hubText(cm.create ? cm.name : of.node.name)
                      << (cm.create ? "created" : "overwritten") << bytes << "bytes in"
                      << (QDateTime::currentMSecsSinceEpoch() - t0) << "ms";
    if (cm.create) {
        c.srv.dbEvent(cm.folder, file, {}, 106);
        if (!cm.keywords.isEmpty())
            c.srv.dbEvent(file, {}, {}, 117); // P§6.2: OpenFileCreate with keywords
    } else {
        c.srv.dbEvent(file, {}, {}, 109);
    }
    c.srv.journal('c', QByteArray(cm.create ? "File created: " : "File overwritten: ") + journalName(c.st, file), file);
    return c.ok({U(file), U(file)});
}

// Field-mask record of GetSelectedFilePool (W§3.3, P§8.3, G§7.8).
void writeSelected(Call &c, BlobWriter &w, const GhUuid &id, quint32 mask, const QByteArray &unitName)
{
    const DbNode n = c.st.node(id);
    const int start = w.size();
    w.id(id);
    if (mask & 0x1) {
        // P§8.3: id, u32 links, u32 record length, links, then the name field's
        // bytes (uninitialised in GH: zeros).
        const QList<DbLink> links = c.st.linksOfFile(id);
        w.u32(quint32(links.size()));
        w.u32(0);
        for (const DbLink &l : links) {
            w.id(l.folder);
            w.u8(0);
            w.lstring(c.st.node(l.folder).name);
        }
        if (mask & 0x2)
            w.zeros(4 + int((links.isEmpty() ? n.name : links.first().name).size()));
        w.patchU32(start + 20, quint32(w.size() - start));
        return;
    }
    w.u32(0);
    const DbRevision rev = (mask & 0x20C0) ? c.st.revision(id) : DbRevision{};
    if (mask & 0x2)
        w.lstring(n.name);
    if (mask & 0x4)
        w.u16(quint16(n.type));
    if (mask & 0x8)
        w.u16(quint16(n.access));
    if (mask & 0x10)
        w.u16(quint16(n.owner));
    if (mask & 0x20)
        w.u16(0);
    if (mask & 0x40)
        w.u32(quint32(rev.size));
    if (mask & 0x80)
        w.u64(rev.checksum);
    if (mask & 0x200)
        w.u32(n.created);
    if (mask & 0x400)
        w.u32(n.modified);
    if (mask & 0x800)
        w.u16(1);
    if (mask & 0x1000)
        w.u16(0);
    if (mask & 0x2000) {
        // P§7.3: unit content needs read access; a refused file gets an empty unit.
        const DbUnit *u = c.st.mayRead(c.user(), n) ? rev.unitByName(unitName) : nullptr;
        const QByteArray payload = u ? c.st.readBlob(rev.blobId, u->offset, u->size) : QByteArray();
        w.u32(quint32(payload.size()));
        w.raw(payload);
    }
    if (mask & 0x4000)
        w.u32(quint32(c.st.revision(id).refs.size()));
    if (mask & 0x8000)
        w.u32(quint32(c.st.referencedBy(id).size()));
    if (mask & 0x10000)
        w.u32(1);
    w.patchU32(start + 16, quint32(w.size() - start));
}

QList<GhUuid> idList(const QByteArray &ids, int count)
{
    QList<GhUuid> out;
    for (int k = 0; k < count && (k + 1) * 16 <= ids.size(); ++k) {
        const GhUuid u = GhUuid::fromWire(ids.mid(k * 16, 16));
        if (!u.isNull())
            out.append(u);
    }
    return out;
}

// The access mask a Graphic Hub stores for a requested one (W§12a [V]): the
// read bit of owner, group and world is always set, bits above 0x0FFF go.
int storedAccess(int requested)
{
    return (requested & 0x0FFF) | 0x0111;
}

EncodedReply createContainer(Call &c, const GhUuid &requestedId, const GhUuid &parentIn, const QByteArray &name, int kind,
                             int accessArg = 0)
{
    const GhUuid parent = parentIn.isNull() ? c.st.rootId() : parentIn;
    const DbNode p = c.st.node(parent);
    // W§12 [V]: the answers of CreateSubProject (function 13 / 48) and CreateSubFolder (46).
    if (!p.isContainer())
        return kind == NodeProject ? c.ex(QStringLiteral("CantSetID"), 8, 41, QStringLiteral("FolderID not found"), 13) : c.noId();
    // A project lives in a project (the root is one), never in a folder.
    if (kind == NodeProject && p.kind != NodeProject)
        return c.ex(QStringLiteral("CantSetID"), 8, 42, QStringLiteral("Invalid FunctionCall"), 13);
    if (!c.st.mayCreateIn(c.user(), p)) // P§7.3
        return c.noRights();
    if (name.isEmpty() || name.size() > 255)
        return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Invalid name"));
    if (c.st.childByName(parent, name).valid())
        return c.ex(QStringLiteral("DatabaseError"), 1, 142, QStringLiteral("Project or Folder name already exist"),
                    kind == NodeProject ? 48 : 46);
    DbNode n;
    n.id = requestedId.isNull() ? GhUuid::createRandom() : requestedId; // P§13 CreateSubFolder [I]
    if (c.st.node(n.id).valid())
        return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("ID already in use"));
    n.kind = kind;
    n.name = name;
    n.parent = parent;
    n.owner = c.s->userId;
    const auto u = c.st.user(c.s->userId);
    const auto g = u ? c.st.group(u->group) : std::nullopt;
    n.access = g ? g->rights : 0x0FFF; // P§7.4: folders get the creator's group mask
    if (accessArg)                     // the first short after the name [V]: 0 = the default
        n.access = storedAccess(accessArg);
    n.created = nowSecs();
    QString err;
    if (!c.st.createContainer(n, &err))
        return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Cannot create folder: %1").arg(err));
    c.srv.dbEvent(parent, n.id, {}, 100);
    return EncodedReply{true, NoException, {}} /* filled by caller */;
}

// --- handler table ----------------------------------------------------------------------

const QHash<QString, Handler> &handlers()
{
    static const QHash<QString, Handler> h = [] {
        QHash<QString, Handler> t;

        // ---- server, users, groups (pre-login, P§5.1) ----
        t["GetServerName"] = [](Call &c) {
            return c.ok({c.i(0) == -2 ? QByteArray() : c.srv.config().serverName.toUtf8()});
        };
        t["GetServerVersion"] = [](Call &c) { return c.ok({0x03010001, 0x01000001}); };
        t["GetServerVersion_v2"] = [](Call &c) { return c.ok({0, 3, 1, 1, kServerBuild, 0, QByteArray()}); };
        t["GetCurrentClusterState"] = [](Call &c) {
            // Graphic Hub answers 0, -1, 1, "", -1 whatever the inouts hold
            // [V 2026-12-16] (stub forms differ, P§13: written as bytes).
            Q_UNUSED(c);
            return rawReply(QByteArray::fromHex("00000000ffff0100010000000000ffff"));
        };
        t["GetNextUserID"] = [](Call &c) {
            const int prev = c.i(1);
            int next = 0;
            for (const DbUser &u : c.st.users()) // ascending
                if (u.id > prev && (!c.srv.config().hideUserList || u.id == 1)) {
                    next = u.id;
                    break;
                }
            return c.ok({next});
        };
        auto userField = [](const char *exc, std::function<QVariant(const DbUser &)> f) {
            return [exc, f](Call &c) {
                const auto u = c.st.user(c.i(1));
                if (!u)
                    return c.ex(QString::fromLatin1(exc), 1, 1, QStringLiteral("UserID not found"));
                return c.ok({f(*u)});
            };
        };
        t["GetNickName"] = userField("CantGetUserNickName", [](const DbUser &u) { return QVariant(u.nick); });
        t["GetUserFullName"] = userField("CantGetUserFullName", [](const DbUser &u) { return QVariant(u.fullName); });
        t["GetUserStatus"] = userField("CantGetUserStatus", [](const DbUser &u) { return QVariant(u.active); });
        t["GetUserGroupID"] = userField("CantGetUserGroupID", [](const DbUser &u) { return QVariant(u.group); });
        t["GetUserRights"] = userField("CantGetUserRights", [](const DbUser &u) { return QVariant(u.rights); });
        t["GetNextGroupID"] = [](Call &c) {
            const int prev = c.i(1);
            int next = -1;
            for (const DbGroup &g : c.st.groups())
                if (g.id > prev) {
                    next = g.id;
                    break;
                }
            return c.ok({next});
        };
        auto groupField = [](const char *exc, std::function<QVariant(const DbGroup &)> f) {
            return [exc, f](Call &c) {
                const auto g = c.st.group(c.i(1));
                if (!g)
                    return c.ex(QString::fromLatin1(exc), 1, 1, QStringLiteral("GroupID not found"));
                return c.ok({f(*g)});
            };
        };
        t["GetGroupName"] = groupField("CantGetGroupName", [](const DbGroup &g) { return QVariant(g.name); });
        t["GetGroupStatus"] = groupField("CantGetGroupStatus", [](const DbGroup &g) { return QVariant(g.active); });
        t["GetGroupRights"] = groupField("CantGetGroupRights", [](const DbGroup &g) { return QVariant(g.rights); });
        t["GetUserID"] = [](Call &c) {
            const auto u = c.st.userByNick(c.b(1));
            if (!u)
                return c.ex(QStringLiteral("CantGetUserID"), 1, 1, QStringLiteral("UserID not found"));
            return c.ok({u->id});
        };
        t["GetGroupID"] = [](Call &c) {
            for (const DbGroup &g : c.st.groups())
                if (g.name == c.b(1))
                    return c.ok({g.id});
            return c.ex(QStringLiteral("CantGetGroupID"), 1, 1, QStringLiteral("GroupID not found"));
        };
        t["GetGroupMemberCount"] = [](Call &c) {
            int n = 0;
            for (const DbUser &u : c.st.users())
                n += u.group == c.i(1);
            return c.ok({n});
        };
        t["GetUserPassWord"] = [](Call &c) { return c.denied(QStringLiteral("Passwords are not readable")); };

        // ---- sessions (P§5) ----
        t["Login"] = [](Call &c) {
            const int uid = c.i(0);
            const QByteArray password = c.b(1);
            const Ior receiver = c.a.value(2).value<Ior>();
            const QByteArray module = c.b(3);
            const QByteArray host = c.b(4);
            const quint32 flags = quint32(c.a.value(7).toLongLong());
            const auto u = c.st.user(uid);
            const auto g = u ? c.st.group(u->group) : std::nullopt;
            const bool good = u && u->active && (!g || g->active)
                              && c.st.verifyPassword(uid, password, c.srv.config().allowEmptyPasswords);
            if (!good) {
                qCInfo(lcDbCorba) << "login failed for user" << uid << "from" << c.ctx.peer.toString();
                c.srv.journal('w', QByteArray("Login failed: user ") + (u ? u->nick : QByteArray::number(uid)) + " from "
                                       + c.ctx.peer.toString().toUtf8());
                return userException(QStringLiteral("CantLogin"), 1, 1, 1, QStringLiteral("Login failed"));
            }
            if (c.srv.config().maxSessions > 0 && c.srv.sessions().count() >= c.srv.config().maxSessions)
                return userException(QStringLiteral("CantLogin"), 1, 1, 1, QStringLiteral("Session limit reached"));
            // WEB§3.5 session limit (set in the web UI, not persisted).
            switch (c.srv.sessionLimitMode()) {
            case 1:
                if (c.srv.sessions().count() >= c.srv.sessionLimitN())
                    return userException(QStringLiteral("CantLogin"), 1, 1, 1, QStringLiteral("Session limit reached"));
                break;
            case 2:
                return userException(QStringLiteral("CantLogin"), 1, 1, 1, QStringLiteral("No new logins accepted"));
            case 3:
                if (u->group != 1)
                    return userException(QStringLiteral("CantLogin"), 1, 1, 1, QStringLiteral("No new logins accepted"));
                break;
            default:
                break;
            }
            QByteArray key;
            const QList<IiopProfile> profiles = receiver.iiopProfiles();
            if (!profiles.isEmpty())
                key = profiles.first().objectKey;
            bool callbacks = c.ctx.hadBiDir && !profiles.isEmpty();
            auto s = c.srv.sessions().add(uid, module, host, flags, c.ctx.connId, key, false);
            s->peer = c.ctx.peer;
            // P§5.2 step 3: probe the Receiver before replying.
            if (callbacks)
                callbacks = c.srv.probe(c.ctx.connId, key, 5000);
            c.srv.sessions().rebind(s->id, c.ctx.connId, key, callbacks);
            c.st.recordLogin(uid, c.ctx.peer.toString());
            qCInfo(lcDbCorba).nospace() << "session 0x" << Qt::hex << quint32(s->id) << Qt::dec << " login "
                                        << hubText(u->nick) << " from " << c.ctx.peer.toString() << " module "
                                        << hubText(module) << " flags 0x" << Qt::hex << flags << Qt::dec
                                        << (callbacks ? "" : " (no callbacks)");
            emit c.srv.sessionCountChanged(c.srv.sessions().count());
            return c.ok({s->id});
        };
        t["Logoff"] = [](Call &c) {
            auto s = c.srv.sessions().find(c.i(0));
            // From any connection of the host that logged in, like every other
            // call (Viz Artist's archive library logs off on its second connection).
            if (!s || (s->connId != c.ctx.connId && !sameHost(s->peer, c.ctx.peer)))
                return c.ex(QStringLiteral("AccessDenied"), 4, 54, QStringLiteral("Session not active"), 2);
            c.srv.sessions().remove(s->id);
            c.srv.endSession(s, false);
            qCInfo(lcDbCorba).nospace() << "session 0x" << Qt::hex << quint32(s->id) << Qt::dec << " logoff";
            return c.ok({0});
        };
        t["Reconnect"] = [](Call &c) {
            auto s = c.srv.sessions().find(c.i(0));
            if (!s || s->connId != 0)
                return c.ex(QStringLiteral("DatabaseError"), 1, 37, QStringLiteral("Session not found"));
            bool callbacks = c.ctx.hadBiDir && !s->receiverKey.isEmpty();
            c.srv.sessions().rebind(s->id, c.ctx.connId, s->receiverKey, false);
            if (callbacks)
                callbacks = c.srv.probe(c.ctx.connId, s->receiverKey, 5000);
            c.srv.sessions().rebind(s->id, c.ctx.connId, s->receiverKey, callbacks);
            return c.ok({s->id});
        };
        t["SetSessionCheckFrequency"] = [](Call &c) {
            c.s->checkFrequency = c.i(1);
            return c.ok({});
        };
        t["GetSessionCheckFrequency"] = [](Call &c) { return c.ok({c.s->checkFrequency}); };
        t["GetSessionTimeout"] = [](Call &c) { return c.notSupported(119); };
        t["GetTimeoutReminder"] = [](Call &c) { return c.notSupported(120); };
        t["GetAutoFileClose"] = [](Call &c) { return c.notSupported(156); };
        t["GetSessionLimit"] = [](Call &c) { return c.ok({c.srv.corbaSessionLimit.load()}); };
        t["GetActiveSessions"] = [](Call &c) { return c.ok({c.srv.sessions().countForUser(c.s->userId)}); };
        t["SetSendNotification"] = [](Call &c) {
            c.srv.sessions().setMask(c.s->id, quint32(c.a.value(1).toLongLong()));
            return c.ok({});
        };
        t["GetOnlineUserIDPool"] = [](Call &c) {
            // P§5.6: a 4-byte selector of -1 asks for the group pool, -2 for
            // the user pool; everything else for the session list.
            const QByteArray sel = c.b(2);
            const qint32 which = sel.size() >= 4 ? qFromLittleEndian<qint32>(sel.constData()) : 0; // the first four bytes
            if (which != -1 && which != -2) {
                int n = 0;
                const QByteArray b = onlineSessionsBlob(c, &n);
                return c.ok({n, int(b.size()), b});
            }
            // The second argument is the cursor: the id of the last record received, 0 first.
            const qint64 cursor = c.a.value(1).toLongLong();
            if (cursor > 0xFFFF)
                return c.ex(QStringLiteral("DatabaseError"), 1, 42, QStringLiteral("Invalid FunctionCall"), 150);
            BlobWriter w;
            int n = 0;
            if (which == -1) {
                const QList<DbGroup> groups = c.st.groups(); // ascending
                const QList<DbUser> users = c.st.users();
                bool known = cursor == 0;
                for (const DbGroup &g : groups)
                    known = known || g.id == cursor;
                if (!known)
                    return c.ex(QStringLiteral("CantGetGroupID"), 6, 13, QStringLiteral("GroupID not found"), 5);
                w.u32(quint32(groups.size()));
                for (const DbGroup &g : groups) {
                    if (g.id <= cursor)
                        continue;
                    BlobWriter one;
                    writeGroupRecord(one, g, int(std::count_if(users.cbegin(), users.cend(), [&g](const DbUser &u) { return u.group == g.id; })));
                    if (n > 0 && w.size() + one.size() > kFragmentSize)
                        break;
                    w.raw(one.data());
                    ++n;
                }
            } else {
                const QList<DbUser> users = c.st.users(); // ascending
                bool known = cursor == 0;
                for (const DbUser &u : users)
                    known = known || u.id == cursor;
                w.u32(quint32(users.size()));
                for (const DbUser &u : users) {
                    if (!known || u.id <= cursor) // an unknown cursor: no records, no error
                        continue;
                    BlobWriter one;
                    writeUserRecord(one, u);
                    if (n > 0 && w.size() + one.size() > kFragmentSize)
                        break;
                    w.raw(one.data());
                    ++n;
                }
            }
            return c.ok({n, w.size(), w.data()});
        };

        // ---- relays (P§6.4) ----
        t["SendUpdateInUserCollection"] = [](Call &c) {
            relay(c, Notify::Users, "UpdateInUserCollection", body("sl", {c.i(1), c.i(2)}));
            return c.ok({});
        };
        t["SendUpdateInGroupCollection"] = [](Call &c) {
            relay(c, Notify::Users, "UpdateInGroupCollection", body("sl", {c.i(1), c.i(2)}));
            return c.ok({});
        };
        t["SendUpdateInKeywordCollection"] = [](Call &c) {
            relay(c, Notify::Keywords, "UpdateInKeywordCollection", body("sl", {c.i(1), c.i(2)}));
            return c.ok({});
        };
        t["SendUpdateInObjectTypeCollection"] = [](Call &c) {
            relay(c, Notify::Keywords, "UpdateInObjectTypeCollection", body("sl", {c.i(1), c.i(2)}));
            return c.ok({});
        };
        t["SendUpdateInFolder"] = [](Call &c) {
            relay(c, Notify::Folder, "UpdateInFolder", body("Sl", {hexId(c.u(1)), c.i(2)}));
            return c.ok({U(c.u(1))});
        };
        t["SendUpdateInFile"] = [](Call &c) {
            relay(c, Notify::File, "UpdateInFile", body("Sl", {hexId(c.u(1)), c.i(2)}));
            return c.ok({U(c.u(1))});
        };
        t["SendUpdateFileInFolder"] = [](Call &c) {
            relay(c, Notify::Folder, "UpdateFileInFolder", body("SSl", {hexId(c.u(1)), hexId(c.u(2)), c.i(3)}));
            return c.ok({U(c.u(1)), U(c.u(2))});
        };
        t["SendUpdateInDBEngine"] = [](Call &c) {
            relay(c, Notify::DbEngine, "UpdateInDBEngine",
                  body("SSSl", {hexId(c.u(1)), hexId(c.u(2)), hexId(c.u(3)), c.i(4)}));
            return c.ok({U(c.u(1)), U(c.u(2)), U(c.u(3))});
        };

        // ---- tree and metadata (G§6.3) ----
        t["GetRootFolderID"] = [](Call &c) {
            if (c.b(1) != "data")
                return c.ex(QStringLiteral("CantGetID"), 1, 41, QStringLiteral("FolderID not found"));
            return c.ok({U(c.st.rootId())});
        };
        t["GetType"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid())
                return c.noTypeFound();
            return c.ok({n.isFile() ? n.type : n.kind == NodeProject ? 2 : 1, U(n.id)});
        };
        t["GetName"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid())
                return c.ex(QStringLiteral("CantGetName"), 8, 35, QStringLiteral("FileID or FolderID not found"), 21);
            return c.ok({n.name, U(n.id)});
        };
        t["GetLinkName"] = [](Call &c) {
            const auto l = c.st.link(c.u(1), c.u(2));
            if (!l)
                return c.ex(QStringLiteral("CantGetName"), 1, 37, QStringLiteral("FileID not found"), 142);
            return c.ok({l->name, U(c.u(1)), U(c.u(2))});
        };
        t["GetPathName"] = [](Call &c) {
            // G§6.3 [V 2026-12-16]: containers only. A null parent gives the
            // absolute path with the root's name ("/data/a/b"), an ancestor the
            // path below it ("/a/b"), the node itself "/"; anything else fails.
            auto missing = [&c] { return c.ex(QStringLiteral("CantGetName"), 8, 41, QStringLiteral("FolderID not found"), 44); };
            const GhUuid from = c.u(1);
            DbNode n = c.st.node(c.u(2));
            if (!n.valid() || !n.isContainer())
                return missing();
            QByteArray path;
            bool reached = false;
            for (int guard = 0; n.valid() && guard < 4096; ++guard) {
                if (n.id == from) {
                    reached = true;
                    break;
                }
                path.prepend('/' + n.name);
                if (n.id == c.st.rootId())
                    break;
                n = c.st.node(n.parent);
            }
            if (from.isNull())
                reached = true;
            if (!reached)
                return missing();
            if (path.isEmpty())
                path = "/";
            return c.ok({path, U(from), U(c.u(2))});
        };
        t["GetMainFolderID"] = [](Call &c) {
            // Containers only [V 2026-12-16]: the parent and 0; the root
            // answers itself and -1; a file id is "FolderID not found".
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid() || !n.isContainer())
                return c.ex(QStringLiteral("DatabaseError"), 12, 41, QStringLiteral("FolderID not found"), 7);
            if (n.id == c.st.rootId())
                return c.ok({U(n.id), U(n.id), -1});
            return c.ok({U(n.parent), U(n.id), 0});
        };
        t["GetSubFolderID"] = [](Call &c) {
            const DbNode n = c.st.childByName(c.u(1), c.b(2));
            if (!n.valid())
                return c.ex(QStringLiteral("CantGetID"), 8, 41, QStringLiteral("FolderID not found"), 33);
            return c.ok({U(n.id), U(c.u(1))});
        };
        t["GetFileID"] = [](Call &c) {
            const GhUuid id = c.st.fileByLinkName(c.u(1), c.b(2), c.i(3));
            if (id.isNull()) {
                if (c.st.fileCount(c.u(1)) == 0)
                    return c.ex(QStringLiteral("CantGetID"), 8, 88, QStringLiteral("Folder is empty"), 34);
                return c.ex(QStringLiteral("CantGetID"), 8, 37, QStringLiteral("FileID not found"), 34);
            }
            return c.ok({U(id), U(c.u(1))});
        };
        t["GetFileIDFromPath"] = [](Call &c) {
            const QList<QByteArray> parts = c.b(1).split('/');
            QList<QByteArray> p;
            for (const QByteArray &x : parts)
                if (!x.isEmpty())
                    p.append(x);
            auto missing = [&c] {
                return c.ex(QStringLiteral("CantGetID"), 1, 37, QStringLiteral("FileID not found"), 174);
            };
            if (p.size() < 2 || p.first() != c.st.node(c.st.rootId()).name)
                return missing();
            GhUuid cur = c.st.rootId();
            for (int k = 1; k + 1 < p.size(); ++k) {
                const DbNode n = c.st.childByName(cur, p[k]);
                if (!n.valid())
                    return missing();
                cur = n.id;
            }
            const GhUuid id = c.st.fileByLinkName(cur, p.last(), c.i(2));
            if (id.isNull())
                return missing();
            return c.ok({U(id)});
        };
        // The answer for an id that is not there differs per operation [V 2026-12-16]:
        // exception, class, function number, error number, text.
        struct Missing {
            const char *exc;
            int func, err;
            const char *text;
        };
        static const char *const kNoNode = "FileID or FolderID not found";
        auto nodeShort = [](Missing miss, std::function<int(Call &, const DbNode &)> f) {
            return [miss, f](Call &c) {
                const DbNode n = c.st.node(c.u(1));
                if (!n.valid())
                    return c.ex(QString::fromLatin1(miss.exc), 8, miss.err, QString::fromLatin1(miss.text), miss.func);
                return c.ok({f(c, n), U(n.id)});
            };
        };
        t["GetCheckedOutBy"] = nodeShort({"CantGetID", 17, 50, "FileID already checked out"},
                                         [](Call &, const DbNode &n) { return n.checkedOutBy; });
        t["GetLockingUserID"] = nodeShort({"CantGetType", 23, 35, kNoNode}, [](Call &c, const DbNode &n) { return lockingUser(c, n.id); });
        t["GetOwner"] = nodeShort({"CantGetID", 15, 35, kNoNode}, [](Call &, const DbNode &n) { return n.owner; });
        t["GetAccess"] = nodeShort({"CantGetAccess", 25, 35, kNoNode}, [](Call &, const DbNode &n) { return n.access; });
        t["GetModifiedUser"] = nodeShort({"CantGetID", 19, 35, kNoNode}, [](Call &, const DbNode &n) { return n.modifiedBy; });
        t["GetDate"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid())
                return c.ex(QStringLiteral("CantGetID"), 8, 35, QStringLiteral("FileID or FolderID not found"), 27);
            if (c.i(2) != 0 && c.i(2) != 1) // 0 created, 1 modified [V 2026-12-16]
                return c.ex(QStringLiteral("CantGetID"), 8, 31, QStringLiteral("Value not in range"), 27);
            return c.ok({qint32(c.i(2) == 0 ? n.created : n.modified), U(n.id)});
        };
        t["GetTreeCounter"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid())
                return c.noId();
            return c.ok({qint32(n.treeCounter), U(n.id)});
        };
        t["IsSystemFolder"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid())
                return c.noId();
            return c.ok({n.system, U(n.id)});
        };
        auto containerPool = [](int kind) {
            return [kind](Call &c) {
                // G§7.5 [V 2026-12-16]: records in ascending id (byte) order;
                // the cursor is the id of a child and the page starts after it.
                const GhUuid parent = c.u(1), cursor = c.u(2);
                const quint32 mask = quint32(c.a.value(3).toLongLong());
                if (mask & kFolderMaskInvalid)
                    return c.ex(QStringLiteral("DatabaseError"), 1, 70, QStringLiteral("Invalid Filter"), kind == NodeFolder ? 134 : 135);
                auto missing = [&c, kind] {
                    return c.ex(QStringLiteral("CantGetID"), 12, 41, QStringLiteral("FolderID not found"), kind == NodeFolder ? 3 : 2);
                };
                QList<DbNode> kids;
                if (parent.isNull()) {
                    // Above the root: no folders, and the root as the only project.
                    if (kind == NodeProject)
                        kids.append(c.st.node(c.st.rootId()));
                } else {
                    if (!c.st.node(parent).isContainer())
                        return missing();
                    kids = c.st.children(parent, kind);
                }
                std::sort(kids.begin(), kids.end(), [](const DbNode &x, const DbNode &y) { return x.id.wire() < y.id.wire(); });
                if (!cursor.isNull()) {
                    const DbNode cn = c.st.node(cursor);
                    const bool child = cn.valid() && cn.isContainer()
                                       && (parent.isNull() ? cn.id == c.st.rootId() : cn.parent == parent && cn.id != c.st.rootId());
                    if (!child)
                        return missing();
                    const QByteArray after = cursor.wire();
                    kids.erase(std::remove_if(kids.begin(), kids.end(), [&after](const DbNode &x) { return x.id.wire() <= after; }),
                               kids.end());
                }
                BlobWriter w;
                const int n = page(
                    kids, GhUuid(), [](const DbNode &x) { return x.id; },
                    [&c, mask](BlobWriter &bw, const DbNode &x) { writeFolderRecord(bw, x, c.st.childCount(x.id), mask); }, w);
                return c.ok({n, U(parent), U(cursor), w.size(), w.data()});
            };
        };
        t["GetNextFolderPool"] = containerPool(NodeFolder);
        t["GetNextProjectPool"] = containerPool(NodeProject);
        auto filePool = [](int typeArg) {
            return [typeArg](Call &c) {
                const GhUuid folder = c.u(1), cursor = c.u(2);
                if (!c.st.node(folder).isContainer())
                    return c.noId();
                // The cursor is the id of a file of the folder [V 2026-12-16].
                if (!cursor.isNull() && !c.st.link(folder, cursor))
                    return c.ex(QStringLiteral("CantGetID"), 1, 37, QStringLiteral("FileID not found"), 115);
                // At most 51 200 / 98 records fit a page: read only those after the cursor.
                const QList<DbFileEntry> files = c.st.filesInFolder(folder, c.i(typeArg), cursor, kFragmentSize / 98 + 1, kFragmentSize);
                BlobWriter w;
                const int n = page(
                    files, GhUuid(), [](const DbFileEntry &e) { return e.node.id; },
                    [&c](BlobWriter &bw, const DbFileEntry &e) { writeFileRecord(bw, e, c.srv.sessions().lockHolder(e.node.id) != 0); },
                    w);
                return c.ok({n, U(folder), U(cursor), w.size(), w.data()});
            };
        };
        t["GetNextFilePool"] = filePool(4);
        t["GetNextFilePool_v2"] = filePool(5);
        t["GetNextSubFileID"] = [](Call &c) {
            const GhUuid folder = c.u(1), cursor = c.u(2);
            if (!c.st.node(folder).isContainer())
                return c.noId();
            const QList<DbFileEntry> files = c.st.filesInFolder(folder);
            int start = 0;
            if (!cursor.isNull()) {
                start = int(files.size());
                for (int k = 0; k < files.size(); ++k)
                    if (files[k].node.id == cursor)
                        start = k + 1;
            }
            if (start >= files.size())
                return c.ok({U({}), U(folder), U(cursor), -1});
            return c.ok({U(files[start].node.id), U(folder), U(cursor), files[start].node.type});
        };
        auto childIter = [](int kind) {
            return [kind](Call &c) {
                const GhUuid parent = c.u(1), cursor = c.u(2);
                if (!c.st.node(parent).isContainer())
                    return c.noId();
                QList<QPair<GhUuid, int>> ids;
                for (const DbNode &n : c.st.children(parent, kind == NodeFile ? 0 : kind))
                    ids.append({n.id, n.kind == NodeProject ? 2 : 1});
                if (kind == NodeFile) // GetNextTreeNodeID: all children
                    for (const DbFileEntry &e : c.st.filesInFolder(parent))
                        ids.append({e.node.id, e.node.type});
                int start = 0;
                if (!cursor.isNull()) {
                    start = int(ids.size());
                    for (int k = 0; k < ids.size(); ++k)
                        if (ids[k].first == cursor)
                            start = k + 1;
                }
                if (start >= ids.size())
                    return c.ok({U({}), U(parent), U(cursor), -1});
                return c.ok({U(ids[start].first), U(parent), U(cursor), ids[start].second});
            };
        };
        t["GetNextSubFolderID"] = childIter(NodeFolder);
        t["GetNextSubProjectID"] = childIter(NodeProject);
        t["GetNextTreeNodeID"] = childIter(NodeFile);
        auto rootIter = [](int kind) {
            return [kind](Call &c) {
                const GhUuid cursor = c.u(1);
                const QList<DbNode> kids = c.st.children(c.st.rootId(), kind);
                int start = 0;
                if (!cursor.isNull()) {
                    start = int(kids.size());
                    for (int k = 0; k < kids.size(); ++k)
                        if (kids[k].id == cursor)
                            start = k + 1;
                }
                if (start >= kids.size())
                    return c.ok({U({}), U(cursor), -1});
                return c.ok({U(kids[start].id), U(cursor), kids[start].kind == NodeProject ? 2 : 1});
            };
        };
        t["GetNextRootFolderID"] = rootIter(0);
        t["GetNextProjectID"] = rootIter(NodeProject);
        t["GetSelectedFilePool"] = [](Call &c) {
            const int count = c.i(1);
            const qint32 size = c.i(2);
            const quint32 mask = quint32(c.a.value(3).toLongLong());
            const QList<GhUuid> ids = idList(c.b(6), count);
            BlobWriter w;
            int n = 0;
            for (const GhUuid &id : ids) {
                if (!c.st.node(id).isFile())
                    continue; // null and unknown ids are skipped (P§8.3)
                writeSelected(c, w, id, mask, c.b(4));
                ++n;
            }
            if (mask & 0x1) {
                // P§8.3: size echoed, a 51 200-byte buffer.
                QByteArray d = w.data();
                d.append(QByteArray(std::max<qsizetype>(0, kFragmentSize - d.size()), '\0'));
                return c.ok({n, size, d});
            }
            return c.ok({n, w.size(), w.data()});
        };
        t["GetSelectedFilePool_v2"] = [](Call &c) {
            const QList<GhUuid> ids = idList(c.b(8), c.i(1));
            // The mask chooses the record's fields: the GUI asks 0x04000000 (unit
            // lists of a folder) and 0x04011676 (one file before opening it) [V live 2026-11-02].
            const quint32 mask = quint32(c.a.value(3).toLongLong());
            BlobWriter w;
            int n = 0;
            for (const GhUuid &id : ids) {
                const DbRevision rev = c.st.revision(id);
                if (!rev.valid())
                    continue;
                DbFileEntry e;
                e.node = c.st.node(id);
                const QList<DbLink> links = c.st.linksOfFile(id);
                e.linkName = links.isEmpty() ? QByteArray() : links.first().name;
                e.linkCount = int(links.size());
                e.size = rev.size;
                e.checksum = rev.checksum;
                writeMaskedFileRecord(w, e, rev, mask);
                ++n;
            }
            return c.ok({n, w.size(), w.data()});
        };

        // ---- keywords and object types ----
        t["GetNextKeywordID"] = [](Call &c) {
            int next = -1;
            for (const DbKeyword &k : c.st.keywords())
                if (k.id > c.i(1)) {
                    next = k.id;
                    break;
                }
            return c.ok({next});
        };
        t["GetKeyword"] = [](Call &c) {
            const auto k = c.st.keyword(c.i(1));
            if (!k)
                return c.ex(QStringLiteral("CantGetKeyword"), 7, 26, QStringLiteral("KeywordID not found"), 6);
            return c.ok({k->text});
        };
        t["GetKeywordID"] = [](Call &c) {
            const auto k = c.st.keywordByText(c.b(1));
            if (!k)
                return c.ex(QStringLiteral("CantGetKeywordID"), 7, 26, QStringLiteral("Keyword not found"));
            return c.ok({k->id});
        };
        t["GetKeywords"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.valid())
                return c.ex(QStringLiteral("CantGetKeywordIDs"), 8, 35, QStringLiteral("FileID or FolderID not found"), 36);
            QVariantList k = c.a.value(2).toList();
            const QList<int> ids = c.st.fileKeywords(n.id);
            for (int x = 0; x < ids.size() && x < 20; ++x)
                k[x] = ids[x];
            return c.ok({int(ids.size()), U(n.id), QVariant(k)});
        };
        t["GetNextObjectTypeID"] = [](Call &c) {
            int next = -1;
            for (const DbObjectType &o : c.st.objectTypes())
                if (o.id > c.i(1)) {
                    next = o.id;
                    break;
                }
            return c.ok({next});
        };
        t["GetObjectTypeName"] = [](Call &c) {
            const auto o = c.st.objectType(c.i(1));
            if (!o)
                return c.ex(QStringLiteral("CantGetObjectType"), 1, 1, QStringLiteral("ObjectType not found"));
            return c.ok({o->name});
        };
        t["ExistObjectTypeID"] = [](Call &c) { return c.ok({c.st.objectType(c.i(1)).has_value()}); };
        t["ExistObjectTypeName"] = [](Call &c) {
            for (const DbObjectType &o : c.st.objectTypes())
                if (o.name.compare(c.b(1), Qt::CaseInsensitive) == 0)
                    return c.ok({o.id});
            return c.ok({0});
        };
        t["GetObjectDefaultFolder"] = [](Call &c) {
            const auto o = c.st.objectType(c.i(1));
            if (!o)
                return c.ex(QStringLiteral("CantGetObjectType"), 1, 1, QStringLiteral("ObjectType not found"));
            return c.ok({!o->defaultFolder.isNull()});
        };

        // ---- file reads (G§6.4, W§3, P§8) ----
        // Archive import admin calls (P§13; [V live 2026-11-02]: Viz Artist's .via
        // import registers the archive's object types and groups, restores owners
        // and access masks, and opens existing files with OpenFileWrite only to add
        // a folder link). Admin only.
        // A non-admin gets the P§7.3 refusal (AccessDenied "Insufficient access
        // rights"), like every other administration operation (DB3).
        auto adminOnly = [](Call &c, const char *) -> std::optional<EncodedReply> {
            if (c.st.isAdmin(c.s->userId))
                return std::nullopt;
            return c.noRights();
        };
        t["AddObjectType"] = [adminOnly](Call &c) {
            if (auto r = adminOnly(c, "CantGetObjectType"))
                return *r;
            if (!c.st.addObjectType(c.i(1), c.b(2), c.a.value(3).toBool() ? 1 : 0))
                return c.ex(QStringLiteral("CantGetObjectType"), 1, 1, QStringLiteral("ObjectType not added"));
            return c.ok({0});
        };
        t["AddGroup"] = [adminOnly](Call &c) {
            if (auto r = adminOnly(c, "CantAddGroup"))
                return *r;
            const int id = c.st.addGroup(c.i(1), c.b(2), c.i(3), c.a.value(4).toBool());
            if (!id)
                return c.ex(QStringLiteral("CantAddGroup"), 1, 1, QStringLiteral("Group not added"));
            c.srv.collectionChanged("UpdateInGroupCollection", id, 0);
            return c.ok({id});
        };
        // SetAccess, SetOwner (W§12a, measured on Graphic Hub 3.1.1): on a stored
        // node, and on a file the session is creating, where they set what the
        // commit stores (the hub answers the same way in both states).
        auto pendingCreate = [](Call &c, const GhUuid &id) -> DbCommit * {
            auto it = c.s->open.find(id);
            return it != c.s->open.end() && it->mode == OpenFile::Create ? &it->commit : nullptr;
        };
        t["SetAccess"] = [pendingCreate](Call &c) {
            const GhUuid id = c.u(1);
            const int access = storedAccess(c.i(2));
            {
                std::lock_guard g(c.s->lock);
                if (DbCommit *cm = pendingCreate(c, id)) {
                    cm->access = access;
                    return c.ok({0, U(id)});
                }
            }
            const DbNode n = c.st.node(id);
            if (!n.valid())
                return c.ex(QStringLiteral("DatabaseError"), 1, 35, QStringLiteral("FileID or FolderID not found"), 31);
            if (!c.st.ownerOrAdmin(c.user(), n)) // P§7.3
                return c.noRights();
            c.st.setAccess(id, access);
            if (n.isContainer())
                c.srv.dbEvent(id, n.parent, {}, 104);
            else
                c.srv.dbEvent(id, {}, {}, 118);
            return c.ok({0, U(id)});
        };
        // The new owner starts with the full mask: the hub puts the access back
        // to 0x0FFF, also when the owner stays the same [V].
        t["SetOwner"] = [pendingCreate](Call &c) {
            const GhUuid id = c.u(1);
            const auto noUser = [&c] { return c.ex(QStringLiteral("DatabaseError"), 1, 9, QStringLiteral("UserID not found"), 148); };
            {
                std::lock_guard g(c.s->lock);
                if (DbCommit *cm = pendingCreate(c, id)) {
                    if (!c.st.user(c.i(2)))
                        return noUser();
                    cm->owner = c.i(2);
                    cm->access = 0x0FFF;
                    return c.ok({U(id)});
                }
            }
            const DbNode n = c.st.node(id);
            if (!n.valid())
                return c.noTypeFound();
            if (!c.st.ownerOrAdmin(c.user(), n)) // P§7.3
                return c.noRights();
            if (!c.st.user(c.i(2)))
                return noUser();
            c.st.setOwner(id, c.i(2));
            c.st.setAccess(id, 0x0FFF);
            if (n.isContainer())
                c.srv.dbEvent(id, n.parent, {}, 125);
            else
                c.srv.dbEvent(id, {}, {}, 124);
            return c.ok({U(id)});
        };
        t["SetUserStatus"] = [adminOnly](Call &c) {
            if (auto r = adminOnly(c, "CantSetUserStatus"))
                return *r;
            if (!c.st.user(c.i(1)))
                return c.ex(QStringLiteral("CantGetUserID"), 1, 1, QStringLiteral("UserID not found"));
            if (!c.a.value(2).toBool() && c.st.isAdmin(c.i(1)) && (c.i(1) == 1 || c.st.activeAdminCount() <= 1))
                return c.ex(QStringLiteral("CantSetUserStatus"), 1, 1, QStringLiteral("The last administrator stays active"));
            c.st.setUserActive(c.i(1), c.a.value(2).toBool());
            c.srv.collectionChanged("UpdateInUserCollection", c.i(1), 0);
            return c.ok({0});
        };
        t["OpenFileWrite"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.valid())
                return c.noTypeFound();
            if (!n.isFile())
                return c.ex(QStringLiteral("CantOpenWrite"), 1, 1, QStringLiteral("Not a file"));
            if (!c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            std::lock_guard g(c.s->lock);
            if (c.s->open.contains(file))
                return c.ex(QStringLiteral("FileIDAlreadyOpen"), 4, 61, QStringLiteral("FileID already open"));
            // Content is not rewritten by this open [I]; links and references are
            // separate calls that need no open file.
            OpenFile of;
            of.mode = OpenFile::Read;
            of.node = n;
            of.rev = c.st.revision(file);
            c.s->open.insert(file, std::move(of));
            return c.ok({0, U(file)});
        };
        t["OpenFileRead"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.valid())
                return c.noTypeFound();
            if (!n.isFile())
                return c.ex(QStringLiteral("CantOpenRead"), 1, 1, QStringLiteral("Not a file"));
            if (!c.st.mayRead(c.user(), n)) // P§7.3
                return c.noRights();
            std::lock_guard g(c.s->lock);
            if (c.s->open.contains(file))
                return c.ex(QStringLiteral("FileIDAlreadyOpen"), 1, 36, QStringLiteral("FileID already open"), 19); // [V 2026-12-16]
            OpenFile of;
            of.mode = OpenFile::Read;
            of.node = n;
            of.rev = c.st.revision(file);
            c.s->open.insert(file, std::move(of));
            return c.ok({0, U(file)});
        };
        t["ReadFileData"] = readFileData;
        t["CloseFile"] = closeFile;
        auto withOpen = [](int cls, int func, std::function<EncodedReply(Call &, OpenFile &)> f) {
            return [cls, func, f](Call &c) {
                std::lock_guard g(c.s->lock);
                OpenFile *of = openHandle(c, c.u(1));
                if (!of)
                    return c.notOpen(cls, func);
                return f(c, *of);
            };
        };
        t["GetFileUnitCount"] = withOpen(4, 6, [](Call &c, OpenFile &of) {
            return c.ok({of.mode == OpenFile::Read ? int(of.rev.units.size()) : of.unitCount, U(c.u(1))});
        });
        auto unitOf = [](Call &c, OpenFile &of, const DbUnit **u) -> std::optional<EncodedReply> {
            *u = of.rev.unit(c.i(2));
            if (!*u)
                return c.ex(QStringLiteral("CantGetFileUnitID"), 10, 62, QStringLiteral("FileUnitID not found"), 10); // [V 2026-12-16]
            return std::nullopt;
        };
        t["GetAttributeCount"] = withOpen(4, 6, [unitOf](Call &c, OpenFile &of) {
            const DbUnit *u = nullptr;
            if (auto e = unitOf(c, of, &u))
                return *e;
            // Attribute indices are the keys written by WriteAttribute (W§5.1).
            int count = 0;
            for (const DbAttr &a : u->attrs)
                count = std::max(count, int(a.key) + 1);
            return c.ok({count, U(c.u(1))});
        });
        t["GetAttribute"] = withOpen(4, -1, [unitOf](Call &c, OpenFile &of) {
            const DbUnit *u = nullptr;
            if (auto e = unitOf(c, of, &u))
                return *e;
            const int k = c.i(3);
            for (const DbAttr &a : u->attrs)
                if (a.key == k)
                    return c.ok({a.value, U(c.u(1))});
            return c.ex(QStringLiteral("CantGetAttributeID"), 10, 63, QStringLiteral("AttributeID not found"), 6); // [V 2026-12-16]
        });
        t["GetByteCount"] = withOpen(4, -1, [unitOf](Call &c, OpenFile &of) {
            const DbUnit *u = nullptr;
            if (auto e = unitOf(c, of, &u))
                return *e;
            return c.ok({qint32(u->size), U(c.u(1))});
        });
        t["GetFragmentCount"] = withOpen(4, -1, [unitOf](Call &c, OpenFile &of) {
            const DbUnit *u = nullptr;
            if (auto e = unitOf(c, of, &u))
                return *e;
            return c.ok({u->fragments, U(c.u(1))});
        });
        t["GetTotalByteCount"] = [](Call &c) {
            // Answers for a file that is not open too [V 2026-12-16].
            const DbRevision r = c.st.revision(c.u(1));
            if (!r.valid())
                return c.ex(QStringLiteral("DatabaseError"), 8, 37, QStringLiteral("FileID not found"), 24);
            return c.ok({qint32(r.size), U(c.u(1))});
        };
        t["GetTotalFragmentCount"] = withOpen(4, -1, [](Call &c, OpenFile &of) {
            int n = 0;
            for (const DbUnit &u : of.rev.units)
                n += u.fragments;
            return c.ok({n, U(c.u(1))});
        });
        t["ReadNextReferenceID"] = withOpen(4, 6, [](Call &c, OpenFile &of) {
            const int idx = c.i(2);
            if (idx < 0 || idx >= of.rev.refs.size())
                return c.ok({U(c.u(1)), U(c.u(1)), -1});
            return c.ok({U(of.rev.refs[idx]), U(c.u(1)), 0});
        });
        t["ReadNextFolderLink"] = withOpen(4, 6, [](Call &c, OpenFile &) {
            // [V 2026-12-16] The host folders in ascending id order (as pools
            // are), whatever the order the links were made in.
            const GhUuid file = c.u(1), cursor = c.u(2);
            QList<DbLink> links = c.st.linksOfFile(file);
            std::sort(links.begin(), links.end(), [](const DbLink &a, const DbLink &b) { return a.folder.wire() < b.folder.wire(); });
            int start = 0;
            if (!cursor.isNull()) {
                start = -1;
                for (int k = 0; k < links.size(); ++k)
                    if (links[k].folder == cursor)
                        start = k + 1;
                if (start < 0)
                    return c.ex(QStringLiteral("DatabaseError"), 10, 85, QStringLiteral("FolderLinkID not found"), 19);
            }
            if (start >= links.size())
                return c.ok({U({}), U(file), U(cursor), -1});
            return c.ok({U(links[start].folder), U(file), U(cursor), 0});
        });
        t["ReadNextFileLink"] = withOpen(1, 34, [](Call &c, OpenFile &) {
            const GhUuid file = c.u(1), cursor = c.u(2);
            const QList<GhUuid> by = c.st.referencedBy(file);
            int start = 0;
            if (!cursor.isNull()) {
                start = int(by.size());
                for (int k = 0; k < by.size(); ++k)
                    if (by[k] == cursor)
                        start = k + 1;
            }
            if (start >= by.size())
                return c.ok({U(cursor), U(file), U(cursor), -1});
            return c.ok({U(by[start]), U(file), U(cursor), 0});
        });
        t["GetFileChecksum"] = [](Call &c) {
            const DbRevision r = c.st.revision(c.u(1));
            if (!r.valid())
                return c.ex(QStringLiteral("DatabaseError"), 8, 37, QStringLiteral("FileID not found"), 35);
            return c.ok({QVariant(Q(r.checksum)), U(c.u(1))});
        };
        t["GetFileOriginalChecksum"] = [](Call &c) {
            const DbRevision r = c.st.revision(c.u(1));
            if (!r.valid())
                return c.noId();
            return c.ok({true, r.originalChecksum});
        };
        t["GetNextCSumID"] = [](Call &c) {
            const QVariantList q = c.a.value(1).toList();
            const quint64 sum = quint64(quint32(q.value(0).toInt())) | quint64(quint32(q.value(1).toInt())) << 32;
            const GhUuid cursor = c.u(3);
            const QList<GhUuid> ids = c.st.filesWithChecksum(sum);
            for (const GhUuid &id : ids)
                if (cursor.isNull() || cursor < id)
                    return c.ok({U(id), QVariant(q), U(cursor), 0});
            return c.ok({U({}), QVariant(q), U(cursor), -1});
        };

        // ---- search (P§9) ----
        t["StartSearch_v4"] = [](Call &c) {
            const QByteArray query = c.b(19);
            QList<DbFileEntry> hits = runSearch(c.st, query);
            // The id names the folder or project searched (with its sub-folders);
            // a null id searches everything. Viz Artist searches the folder it
            // remembers at start-up: an unknown folder finds nothing [V live 2026-11-02].
            const GhUuid root = c.u(1);
            if (!root.isNull()) {
                if (!c.st.node(root).isContainer()) {
                    hits.clear();
                } else {
                    auto under = [&c, &root](GhUuid f) {
                        for (int depth = 0; !f.isNull() && depth < 256; ++depth) {
                            if (f == root)
                                return true;
                            f = c.st.node(f).parent;
                        }
                        return false;
                    };
                    hits.erase(std::remove_if(hits.begin(), hits.end(),
                                              [&](const DbFileEntry &e) {
                                                  for (const DbLink &l : c.st.linksOfFile(e.node.id))
                                                      if (under(l.folder))
                                                          return false;
                                                  return true;
                                              }),
                               hits.end());
                }
            }
            {
                std::lock_guard g(c.s->lock);
                c.s->search.hits = std::move(hits);
                c.s->search.done = true;
            }
            // Reply U, s, l (all zero in both stub forms, vector 059).
            return rawReply(QByteArray(24, '\0'));
        };
        t["GetSearchStatus"] = [](Call &c) {
            std::lock_guard g(c.s->lock);
            return c.ok({int(c.s->search.hits.size()), c.s->search.done ? -1 : 0});
        };
        t["GetNextSearchResult"] = [](Call &c) {
            const GhUuid cursor = c.u(1);
            QList<DbFileEntry> hits;
            {
                std::lock_guard g(c.s->lock);
                hits = c.s->search.hits;
            }
            BlobWriter w;
            const int n = page(
                hits, cursor, [](const DbFileEntry &e) { return e.node.id; },
                [&c](BlobWriter &bw, const DbFileEntry &e) { writeSearchHit(bw, e, c.st.revision(e.node.id)); }, w);
            return c.ok({n, U(cursor), w.size(), w.data()});
        };
        t["CancelSearch"] = [](Call &c) {
            std::lock_guard g(c.s->lock);
            c.s->search = {};
            return c.ok({});
        };

        // ---- HQL (P§10) ----
        auto execute = [](Call &c) {
            HqlContext hc;
            hc.userId = c.s->userId;
            hc.admin = c.st.isAdmin(c.s->userId);
            hc.module = hubText(c.s->module);
            auto r = std::make_unique<HqlResult>(executeHql(c.st, c.b(1), hc));
            for (const HqlEvent &e : r->events)
                c.srv.dbEvent(e.tableId, {}, e.rowId, e.event);
            if (r->status == HqlResult::Error && r->errorCode == 1) {
                const QString reason = r->reason;
                std::lock_guard g(c.s->lock);
                c.s->hql.reset();
                return c.ex(QStringLiteral("HQLEngineError"), 15, 1, reason, 1);
            }
            std::lock_guard g(c.s->lock);
            c.s->hql = std::move(r);
            return c.ok({0, false});
        };
        t["ExecuteHQLStatement"] = execute;
        t["ExecuteBlockingHQLStatement"] = execute;
        t["IsDBResultAvailable"] = [](Call &c) {
            std::lock_guard g(c.s->lock);
            const HqlResult *r = c.s->hql.get();
            if (!r)
                return c.ex(QStringLiteral("HQLEngineError"), 15, 100,
                            QStringLiteral("Row not found for fetch, update or delete, or the result of a query is an empty table"), 1);
            switch (r->status) {
            case HqlResult::Rows:
                return c.ok({1});
            case HqlResult::Deleted:
                return c.ex(QStringLiteral("HQLEngineError"), 15, 909, QStringLiteral("Object(s) has been successfully deleted"), 1);
            case HqlResult::Error:
                return c.ex(QStringLiteral("HQLEngineError"), 15, r->errorCode, r->reason, 1);
            case HqlResult::Empty:
            default:
                return c.ex(QStringLiteral("HQLEngineError"), 15, 100,
                            QStringLiteral("Row not found for fetch, update or delete, or the result of a query is an empty table"), 1);
            }
        };
        t["GetNextDBResult"] = [](Call &c) {
            std::lock_guard g(c.s->lock);
            HqlResult *r = c.s->hql.get();
            if (!r)
                return c.ok({0, 0, QByteArray()});
            if (c.i(1) == -1) {
                const QByteArray h = r->headerBlob();
                return c.ok({0, int(h.size()), h});
            }
            int n = 0;
            const QByteArray rows = r->takeRows(kFragmentSize, &n);
            return c.ok({n, int(rows.size()), rows});
        };
        t["GetNextDBTablePool"] = [](Call &c) {
            const GhUuid cursor = c.u(1);
            QList<DbHqlTable> tables = c.st.hqlTables();
            std::sort(tables.begin(), tables.end(), [](const DbHqlTable &a, const DbHqlTable &b) { return a.name < b.name; });
            BlobWriter w;
            const int n = page(
                tables, cursor, [](const DbHqlTable &x) { return x.id; },
                [](BlobWriter &bw, const DbHqlTable &x) {
                    bw.id(x.id);
                    bw.lstring(x.name);
                },
                w);
            return c.ok({n, U(cursor), c.i(2), w.size(), w.data()});
        };
        t["GetSelectedDBTablePool"] = [](Call &c) { return c.ok({0, 0, QByteArray()}); };
        t["GetSelectedDBFieldPool"] = [](Call &c) { return c.ok({0, 0, QByteArray()}); };
        t["GetDBFieldPoolFromTable"] = [](Call &c) { return c.ok({0, U(c.u(1)), U(c.u(2)), 0, 0, QByteArray()}); };
        t["GetLargeDBResult"] = [](Call &c) { return c.ok({0, U(c.u(1)), 0, QByteArray()}); };
        t["GetDBComment"] = [](Call &c) { return c.ok({QByteArray(), U(c.u(1))}); };

        // ---- locks and check-out (W§6, P§8.7) ----
        t["LockFileID"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.isFile())
                return c.noId();
            const qint32 holder = c.srv.sessions().lockHolder(file);
            if (holder != c.s->id && !c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            if (holder == c.s->id)
                return c.ok({0, U(file)});
            if (!c.srv.sessions().lock(file, c.s->id))
                return c.ex(QStringLiteral("AccessDenied"), 2, 48, QStringLiteral("FileID locked by another session"), 28);
            c.srv.dbEvent(file, {}, {}, 113);
            return c.ok({0, U(file)});
        };
        t["UnlockFileID"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const qint32 holder = c.srv.sessions().lockHolder(file);
            if (!holder)
                return c.ok({0, U(file)});
            if (holder != c.s->id) {
                const auto hs = c.srv.sessions().find(holder);
                const QString policy = c.srv.config().unlockPolicy;
                const bool sameUser = hs && hs->userId == c.s->userId;
                const bool allowed = policy == QLatin1String("gh") || c.st.isAdmin(c.s->userId)
                                     || (policy != QLatin1String("holder-only") && sameUser);
                if (!allowed) // R§7 D3
                    return c.denied(QStringLiteral("FileID locked by another user"), 2, 48);
            }
            c.srv.sessions().unlock(file);
            c.srv.dbEvent(file, {}, {}, 114);
            return c.ok({0, U(file)});
        };
        t["GetNextLockFileID"] = [](Call &c) {
            const GhUuid cursor = c.u(1);
            for (const GhUuid &f : c.srv.sessions().locksOf(c.s->id))
                if (cursor.isNull() || cursor < f)
                    return c.ok({U(f), U(cursor), 0});
            return c.ok({U({}), U(cursor), -1});
        };
        t["CheckOut"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.valid())
                return c.noId();
            if (!c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            if (n.checkedOutBy && n.checkedOutBy != c.s->userId)
                return c.ex(QStringLiteral("CantSetCheckedOutBy"), 1, 1, QStringLiteral("FileID checked out by another user"));
            c.st.setCheckedOut(file, c.s->userId);
            c.srv.dbEvent(file, {}, {}, 115);
            return c.ok({U(file)});
        };
        t["CheckIn"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.valid())
                return c.noId();
            if (n.checkedOutBy && n.checkedOutBy != c.s->userId && !c.st.isAdmin(c.s->userId))
                return c.ex(QStringLiteral("CantSetCheckedOutBy"), 1, 1, QStringLiteral("FileID checked out by another user"));
            c.st.setCheckedOut(file, 0);
            c.srv.dbEvent(file, {}, {}, 116);
            return c.ok({U(file)});
        };

        // ---- content writes (W§5, P§8.5) ----
        // OpenFileCreate_v2 (archive import, [V live 2026-11-02]): the same with the
        // checksum as an octet sequence (in) and a trailing l; reply U + U~ U~ K~.
        auto openFileCreate = [](Call &c, bool v2) {
            const GhUuid id = c.u(1), folder = c.u(2);
            const int type = c.i(3);
            const QByteArray name = c.b(4);
            const int rights = c.i(5), kwCount = c.i(6);
            const QVariantList kw = c.a.value(7).toList();
            const DbNode fn = c.st.node(folder);
            if (!fn.isContainer())
                return c.noId();
            if (!c.st.mayCreateIn(c.user(), fn)) // P§7.3
                return c.noRights();
            if (!c.st.objectType(type))
                return c.ex(QStringLiteral("CantGetObjectType"), 1, 1, QStringLiteral("ObjectType not found"));
            if (id.isNull() || c.st.node(id).valid())
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("ID already in use"));
            if (name.isEmpty() || name.size() > 255)
                return c.ex(QStringLiteral("CantOpenCreate"), 1, 1, QStringLiteral("Invalid name"));
            if (!c.st.fileByLinkName(folder, name, type).isNull())
                return c.ex(QStringLiteral("CantOpenCreate"), 1, 1, QStringLiteral("File already exists"));
            std::lock_guard g(c.s->lock);
            if (c.s->open.contains(id))
                return c.ex(QStringLiteral("FileIDAlreadyOpen"), 4, 61, QStringLiteral("FileID already open"));
            OpenFile of;
            of.mode = OpenFile::Create;
            of.unitCount = c.i(9);
            of.maxAttr = c.i(10);
            QString perr;
            of.part = PartFile::create(c.st.stagingPath(c.s->id, id), &perr); // ST§4.1 step 1
            if (!of.part)
                return c.ex(QStringLiteral("CantOpenCreate"), 1, 1, QStringLiteral("Cannot stage the file: %1").arg(perr));
            DbCommit &cm = of.commit;
            cm.create = true;
            cm.id = id;
            cm.folder = folder;
            cm.name = name;
            cm.type = type;
            cm.owner = c.s->userId;
            int access = rights ? storedAccess(rights) : 0x0FFF; // W§5.2 [V]: 0 = the full mask
            if (c.srv.config().applyGroupDefaults && !c.st.isAdmin(c.s->userId)) {
                const auto u = c.st.user(c.s->userId);
                const auto gr = u ? c.st.group(u->group) : std::nullopt;
                if (gr)
                    access &= gr->rights; // P§7.4 [I]
            }
            cm.access = access;
            cm.user = c.s->userId;
            cm.module = hubText(c.s->module);
            for (int k = 0; k < kwCount && k < 20 && k < kw.size(); ++k) // entries >= count are junk
                if (c.st.keyword(kw[k].toInt()))
                    cm.keywords.append(kw[k].toInt());
            c.s->open.insert(id, std::move(of));
            if (v2)
                return c.ok({U(id), U(id), U(folder), c.a.value(7)});
            return c.ok({U(id), U(id), U(folder), c.a.value(7), c.a.value(8)});
        };
        t["OpenFileCreate"] = [openFileCreate](Call &c) { return openFileCreate(c, false); };
        t["OpenFileCreate_v2"] = [openFileCreate](Call &c) { return openFileCreate(c, true); };
        // SetDate(sess, id, which, unix) (W§12a [V]): 0 = created, 1 = modified, on a
        // stored node and on an open file (the commit's dates). 2 and 3 are taken
        // and change nothing a client can read; a time that is not positive is
        // "now". Viz Artist's archive import sends 0 for folders, 0 and 1 for files.
        t["SetDate"] = [](Call &c) {
            const GhUuid id = c.u(1);
            const int which = c.i(2);
            const qint32 given = qint32(c.a.value(3).toLongLong());
            const quint32 value = given > 0 ? quint32(given) : quint32(nowSecs());
            if (which < 0 || which > 3)
                return c.ex(QStringLiteral("DatabaseError"), 8, 31, QStringLiteral("Value not in range"), 28);
            {
                std::lock_guard g(c.s->lock);
                auto it = c.s->open.find(id);
                if (it != c.s->open.end() && it->mode != OpenFile::Read) {
                    if (which < 2)
                        (which == 0 ? it->commit.created : it->commit.modified) = value;
                    return c.ok({0, U(id)});
                }
            }
            const DbNode dn = c.st.node(id);
            if (!dn.valid())
                return c.ex(QStringLiteral("DatabaseError"), 8, 35, QStringLiteral("FileID or FolderID not found"), 28);
            if (!c.st.ownerOrAdmin(c.user(), dn)) // P§7.3
                return c.noRights();
            if (which < 2)
                c.st.setNodeDate(id, which, value);
            return c.ok({0, U(id)}); // no broadcast [V]
        };
        // OpenFileTruncate_v2 (`.via` re-import over existing files, [V live
        // 2026-11-02]): the same with the checksum as an octet sequence (in) and
        // a trailing l; reply s + U~.
        auto openFileTruncate = [](Call &c, bool v2) {
            const GhUuid id = c.u(1);
            const DbNode n = c.st.node(id);
            if (!n.valid())
                return c.noTypeFound();
            if (!n.isFile())
                return c.ex(QStringLiteral("CantOpenTruncate"), 1, 1, QStringLiteral("Not a file"));
            if (!c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            const qint32 holder = c.srv.sessions().lockHolder(id);
            if (holder && holder != c.s->id)
                return c.ex(QStringLiteral("AccessDenied"), 4, 49, QStringLiteral("FileID locked"), 10);
            if (n.checkedOutBy && n.checkedOutBy != c.s->userId)
                return c.ex(QStringLiteral("AccessDenied"), 4, 49, QStringLiteral("FileID checked out"), 10);
            std::lock_guard g(c.s->lock);
            c.s->open.remove(id); // P§8.5 rule 7: a pending write of this session is discarded
            OpenFile of;
            of.mode = OpenFile::Truncate;
            of.node = n;
            of.unitCount = c.i(3);
            of.maxAttr = c.i(4);
            QString perr;
            of.part = PartFile::create(c.st.stagingPath(c.s->id, id), &perr); // ST§4.1 step 1
            if (!of.part)
                return c.ex(QStringLiteral("CantOpenTruncate"), 1, 1, QStringLiteral("Cannot stage the file: %1").arg(perr));
            of.commit.create = false;
            of.commit.id = id;
            of.commit.user = c.s->userId;
            of.commit.module = hubText(c.s->module);
            c.s->open.insert(id, std::move(of));
            if (v2)
                return c.ok({0, U(id)});
            return c.ok({0, U(id), c.a.value(2)});
        };
        t["OpenFileTruncate"] = [openFileTruncate](Call &c) { return openFileTruncate(c, false); };
        t["OpenFileTruncate_v2"] = [openFileTruncate](Call &c) { return openFileTruncate(c, true); };
        auto writeOpen = [](std::function<EncodedReply(Call &, OpenFile &)> f) {
            return [f](Call &c) {
                std::lock_guard g(c.s->lock);
                OpenFile *of = openHandle(c, c.u(1));
                if (!of || of->mode == OpenFile::Read)
                    return c.notOpen(4);
                return f(c, *of);
            };
        };
        t["WriteAttribute"] = writeOpen([](Call &c, OpenFile &of) {
            const int unit = c.i(2), attr = c.i(3);
            if (unit < 0 || (of.unitCount > 0 && unit >= of.unitCount))
                return c.ex(QStringLiteral("CantGetFileUnitID"), 1, 1, QStringLiteral("Unit out of range"));
            if (attr < 0 || (of.maxAttr > 0 && attr >= of.maxAttr))
                return c.ex(QStringLiteral("CantGetAttributeID"), 1, 1, QStringLiteral("Attribute out of range"));
            PendingUnit &u = of.units[unit];
            u.index = unit;
            bool replaced = false;
            for (DbAttr &a : u.attrs)
                if (a.key == attr) {
                    a.value = c.b(4);
                    replaced = true;
                }
            if (!replaced) {
                u.attrs.append({quint16(attr), c.b(4)});
                std::sort(u.attrs.begin(), u.attrs.end(), [](const DbAttr &x, const DbAttr &y) { return x.key < y.key; });
            }
            return c.ok({0, U(c.u(1))});
        });
        t["WriteFileData"] = writeOpen([](Call &c, OpenFile &of) {
            const int unit = c.i(2), frag = c.i(3), length = c.i(4);
            const bool framed = c.a.value(5).toBool();
            const QByteArray buf = c.b(6);
            if (unit < 0 || (of.unitCount > 0 && unit >= of.unitCount))
                return c.ex(QStringLiteral("CantGetFileUnitID"), 1, 1, QStringLiteral("Unit out of range"));
            if (length < 0 || length > kFragmentSize || length > buf.size())
                return c.ex(QStringLiteral("CantGetFragmentID"), 1, 1, QStringLiteral("Invalid fragment length"));
            PendingUnit &u = of.units[unit];
            u.index = unit;
            // Fragment 0 again rewrites the unit: the .via import writes VERSION
            // twice, the second a complete, longer document [V live 2026-11-02].
            if (frag == 0) {
                u.nextFragment = 0;
                u.segments.clear();
                u.size = 0;
                u.framed = framed;
            }
            if (frag != u.nextFragment)
                return c.ex(QStringLiteral("CantGetFragmentID"), 1, 1, QStringLiteral("Fragment out of order"));
            // ST§4.1 step 2: appended to the part file in arrival order.
            const qint64 at = of.part ? of.part->append(buf.constData(), length) : -1;
            if (at < 0)
                return c.ex(QStringLiteral("DatabaseError"), 1, 40, QStringLiteral("Cannot stage the fragment"));
            ++u.nextFragment;
            if (!u.segments.isEmpty() && u.segments.last().first + u.segments.last().second == at)
                u.segments.last().second += length; // contiguous: one read at commit
            else
                u.segments.append({at, qint64(length)});
            u.size += length;
            return c.ok({0, U(c.u(1)), QByteArray()});
        });
        // WriteFileChecksum(sess, file, Q) (W§12a [V]): taken on a file open for
        // writing and echoed; it does not last, CloseFile computes the checksum
        // from the units and the references (V§7) whatever was written here.
        t["WriteFileChecksum"] = [](Call &c) {
            std::lock_guard g(c.s->lock);
            OpenFile *of = openHandle(c, c.u(1));
            if (!of)
                return c.notOpen(4, 7);
            if (of->mode == OpenFile::Read)
                return c.ex(QStringLiteral("FileIDNotOpen"), 4, 43, QStringLiteral("File not open for WRITE"), 7);
            return c.ok({0, U(c.u(1)), c.a.value(2)});
        };
        t["WriteFileReference"] = writeOpen([](Call &c, OpenFile &of) {
            const GhUuid ref = c.u(2);
            if (of.refSet.contains(ref))
                return c.ex(QStringLiteral("DatabaseError"), 1, 67, QStringLiteral("ReferenceID already exist"), 25);
            of.refSet.insert(ref);
            of.commit.refs.append(ref);
            return c.ok({0, U(c.u(1)), U(ref)});
        });

        // ---- folders, links, deletes (G§6.7, W§4, W§7) ----
        auto subFolder = [](int kind, int parentArg, int nameArg) {
            return [kind, parentArg, nameArg](Call &c) {
                const GhUuid parent = parentArg < 0 ? c.st.rootId() : c.u(parentArg);
                const GhUuid requested = c.u(1);
                EncodedReply r = createContainer(c, requested, parent, c.b(nameArg), kind, c.i(nameArg + 1));
                if (r.status != NoException)
                    return r;
                const DbNode n = requested.isNull() ? c.st.childByName(parent, c.b(nameArg)) : c.st.node(requested);
                const QVariant kw = c.a.value(nameArg + 3);
                if (parentArg < 0)
                    return c.ok({U(n.id), U(requested), kw});
                return c.ok({U(n.id), U(requested), U(parent), kw});
            };
        };
        t["CreateSubFolder"] = subFolder(NodeFolder, 2, 3);
        t["CreateSubFolder_v2"] = subFolder(NodeFolder, 2, 3);
        t["CreateSubProject"] = subFolder(NodeProject, 2, 3);
        t["CreateSubProject_v2"] = subFolder(NodeProject, 2, 3);
        t["CreateFolder"] = subFolder(NodeFolder, -1, 2);
        t["CreateFolder_v2"] = subFolder(NodeFolder, -1, 2);
        t["CreateProject"] = subFolder(NodeProject, -1, 2);
        t["CreateProject_v2"] = subFolder(NodeProject, -1, 2);
        t["SetName"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            const QByteArray name = c.b(2);
            if (!n.valid() || n.id == c.st.rootId())
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("FileID or FolderID not found"));
            if (!c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            if (name.isEmpty() || name.size() > 255)
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("Invalid name"));
            if (n.isContainer()) {
                const DbNode other = c.st.childByName(n.parent, name);
                if (other.valid() && other.id != n.id)
                    return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("Folder already exists"));
            }
            if (!c.st.renameNode(n.id, name, c.s->userId))
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("Cannot rename"));
            if (n.isContainer())
                c.srv.dbEvent(n.id, n.parent, {}, 103);
            else
                c.srv.dbEvent(n.id, {}, {}, 104);
            return c.ok({U(n.id), U(n.id)});
        };
        t["DeleteFolder"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            if (!n.isContainer())
                return c.noId();
            if (!c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            if (n.system || c.st.childCount(n.id) > 0 || c.st.fileCount(n.id) > 0)
                return c.ex(QStringLiteral("CantDeleteFolder"), 1, 1, QStringLiteral("Folder is not empty"));
            if (!c.st.deleteFolder(n.id))
                return c.ex(QStringLiteral("CantDeleteFolder"), 1, 1, QStringLiteral("Cannot delete folder"));
            c.srv.dbEvent(n.parent, n.id, {}, 101);
            return c.ok({0, U(n.id)});
        };
        t["CopyFile"] = [](Call &c) {
            const GhUuid dst = c.u(2), src = c.u(3), srcFolder = c.u(4);
            const DbNode sn = c.st.node(src), dn = c.st.node(dst);
            if (!sn.isFile())
                return c.ex(QStringLiteral("FileIDNotFound"), 1, 37, QStringLiteral("FileID not found"));
            if (!dn.isContainer())
                return c.noId();
            // P§7.3: may_create_in(dst); reading the source is a read [I].
            if (!c.st.mayCreateIn(c.user(), dn) || !c.st.mayRead(c.user(), sn))
                return c.noRights();
            const GhUuid id = c.st.copyFile(src, srcFolder, dst, c.s->userId);
            if (id.isNull())
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Cannot copy the file"));
            c.srv.dbEvent(dst, id, {}, 106);
            return c.ok({U(id), U(c.u(1)), U(dst), U(src), U(srcFolder)});
        };
        t["SetLinkName"] = [](Call &c) {
            const GhUuid folder = c.u(1), file = c.u(2);
            const QByteArray name = c.b(3);
            const DbNode n = c.st.node(file);
            if (!c.st.link(folder, file))
                return c.ex(QStringLiteral("CantSetName"), 1, 37, QStringLiteral("FileID not found"));
            if (!c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            if (n.checkedOutBy && n.checkedOutBy != c.s->userId)
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("FileID checked out"));
            if (name.isEmpty() || name.size() > 255)
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("Invalid name"));
            const GhUuid other = c.st.fileByLinkName(folder, name, n.type);
            if (!other.isNull() && other != file)
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("File already exists"));
            if (!c.st.setLinkName(folder, file, name))
                return c.ex(QStringLiteral("CantSetName"), 1, 1, QStringLiteral("Cannot rename"));
            c.srv.dbEvent(folder, file, {}, 111);
            return c.ok({U(file), U(folder), U(file)});
        };
        t["MoveFile"] = [](Call &c) {
            const GhUuid src = c.u(1), file = c.u(2), dst = c.u(3);
            const auto l = c.st.link(src, file);
            if (!l)
                return c.ex(QStringLiteral("FileIDNotFound"), 1, 37, QStringLiteral("FileID not found"));
            const DbNode dn = c.st.node(dst);
            if (!dn.isContainer())
                return c.noId();
            // P§7.3: may_write(file) for the source side [I: the node is the file], may_create_in(dst).
            if (!c.st.mayWrite(c.user(), c.st.node(file)) || !c.st.mayCreateIn(c.user(), dn))
                return c.noRights();
            if (c.st.link(dst, file) || !c.st.fileByLinkName(dst, l->name, c.st.node(file).type).isNull())
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("File already exists in the destination"));
            if (!c.st.moveLink(src, file, dst))
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Cannot move"));
            c.srv.dbEvent(src, dst, file, 108);
            return c.ok({0, U(src), U(file), U(dst)});
        };
        t["RemoveFolderLink"] = [](Call &c) {
            const GhUuid file = c.u(1), folder = c.u(2);
            if (const DbNode fn = c.st.node(file); fn.isFile() && c.st.link(folder, file) && !c.st.mayWrite(c.user(), fn))
                return c.noRights(); // P§7.3 [I: the node is the file]
            const bool last = c.st.linksOfFile(file).size() == 1;
            const QByteArray what = last ? journalName(c.st, file) : QByteArray();
            const int r = c.st.removeLink(file, folder, c.user());
            if (r == -1)
                return c.ex(QStringLiteral("DatabaseError"), 1, 44, QStringLiteral("FileLink found"), 24);
            if (r < 0)
                return c.ex(QStringLiteral("FileIDNotFound"), 1, 37, QStringLiteral("FileID not found"));
            if (r == 1) {
                c.srv.sessions().unlock(file);
                c.srv.journal('c', QByteArray("File deleted (last link removed): ") + what, file);
            }
            c.srv.dbEvent(folder, file, r == 1 ? file : GhUuid(), 107);
            return c.ok({r, U(file), U(folder)});
        };
        t["WriteFolderLink"] = [](Call &c) {
            const GhUuid file = c.u(1), folder = c.u(2);
            const QByteArray name = c.b(3);
            const DbNode n = c.st.node(file);
            if (!n.isFile())
                return c.ex(QStringLiteral("FileIDNotFound"), 1, 37, QStringLiteral("FileID not found"));
            const DbNode fo = c.st.node(folder);
            if (!fo.isContainer())
                return c.noId();
            if (!c.st.mayCreateIn(c.user(), fo)) // P§7.3
                return c.noRights();
            if (c.st.link(folder, file) || !c.st.fileByLinkName(folder, name, n.type).isNull())
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("File already exists"));
            if (!c.st.addLink(folder, file, name))
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Cannot link"));
            c.srv.dbEvent(folder, file, {}, 110);
            return c.ok({0, U(file), U(folder)});
        };
        t["KillFile"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.isFile())
                return c.ex(QStringLiteral("FileIDNotFound"), 1, 37, QStringLiteral("FileID not found"));
            if (!c.st.ownerOrAdmin(c.user(), n) || !c.st.mayWrite(c.user(), n)) // P§7.3
                return c.noRights();
            const QByteArray what = journalName(c.st, file);
            c.st.killFile(file, c.user());
            c.srv.sessions().unlock(file);
            c.srv.dbEvent(file, {}, {}, 120);
            c.srv.journal('c', QByteArray("File killed: ") + what, file);
            return c.ok({0, U(file)});
        };
        t["AddKeyword"] = [](Call &c) {
            const QByteArray text = c.b(2);
            if (text.isEmpty() || c.st.keywordByText(text))
                return c.ex(QStringLiteral("CantAddKeyword"), 1, 1, QStringLiteral("Keyword already exists"));
            const int id = c.st.addKeyword(text);
            if (!id)
                return c.ex(QStringLiteral("CantAddKeyword"), 1, 1, QStringLiteral("Cannot add keyword"));
            return c.ok({id});
        };
        t["SetKeyword"] = [](Call &c) {
            if (!c.st.setKeyword(c.i(1), c.b(2)))
                return c.ex(QStringLiteral("CantSetKeyword"), 1, 1, QStringLiteral("Cannot rename keyword"));
            return c.ok({0});
        };
        t["DeleteKeyword"] = [](Call &c) {
            if (!c.st.deleteKeyword(c.i(1)))
                return c.ex(QStringLiteral("CantDeleteKeyword"), 1, 1, QStringLiteral("KeywordID not found"));
            return c.ok({0});
        };
        t["SetTreeNodeKeywords"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const int count = c.i(2);
            const QVariantList kw = c.a.value(3).toList();
            const DbNode kn = c.st.node(file);
            if (!kn.valid())
                return c.noId();
            if (!c.st.mayWrite(c.user(), kn)) // P§7.3
                return c.noRights();
            if (count < 0 || count > 20)
                return c.ex(QStringLiteral("CantSetKeywordIDs"), 1, 1, QStringLiteral("Too many keywords"));
            QList<int> ids;
            for (int k = 0; k < count; ++k) {
                if (!c.st.keyword(kw.value(k).toInt()))
                    return c.ex(QStringLiteral("CantGetKeyword"), 7, 26, QStringLiteral("KeywordID not found"));
                ids.append(kw.value(k).toInt());
            }
            c.st.setFileKeywords(file, ids);
            c.srv.dbEvent(file, {}, {}, 117);
            return c.ok({0, U(file), c.a.value(3)});
        };

        // RestoreFile (P§13 tier B, ST§6.1): the previous revision becomes a new
        // revision (an ordinary overwrite for clients: event 109).
        t["RestoreFile"] = [](Call &c) {
            const GhUuid file = c.u(1);
            const DbNode n = c.st.node(file);
            if (!n.isFile())
                return c.ex(QStringLiteral("FileIDNotFound"), 1, 37, QStringLiteral("FileID not found"));
            if (!c.st.mayWrite(c.user(), n)) // [I] an overwrite: as OpenFileTruncate
                return c.noRights();
            const qint32 holder = c.srv.sessions().lockHolder(file);
            if (holder && holder != c.s->id)
                return c.ex(QStringLiteral("AccessDenied"), 4, 49, QStringLiteral("FileID locked"));
            if (n.checkedOutBy && n.checkedOutBy != c.s->userId)
                return c.ex(QStringLiteral("AccessDenied"), 4, 49, QStringLiteral("FileID checked out"));
            {
                std::lock_guard g(c.s->lock);
                if (c.s->open.contains(file))
                    return c.ex(QStringLiteral("FileIDAlreadyOpen"), 4, 61, QStringLiteral("FileID already open"));
            }
            int previous = 0;
            for (const DbRevisionInfo &r : c.st.revisions(file))
                if (r.rev < n.rev) {
                    previous = r.rev;
                    break;
                }
            if (!previous)
                return c.ex(QStringLiteral("CantOpenWrite"), 1, 1, QStringLiteral("No previous revision"));
            QString err;
            if (!c.st.restoreRevision(file, previous, c.s->userId, hubText(c.s->module), &err))
                return c.ex(QStringLiteral("CantCloseFile"), 1, 1, QStringLiteral("Cannot restore: %1").arg(err));
            c.srv.dbEvent(file, {}, {}, 109);
            c.srv.journal('c', QByteArray("File restored to revision ") + QByteArray::number(previous) + ": "
                                   + journalName(c.st, file), file);
            return c.ok({0, U(file)});
        };
        // MoveFolder(sess, folder, newParent) (P§13 tier C, event 102).
        t["MoveFolder"] = [](Call &c) {
            const DbNode n = c.st.node(c.u(1));
            const DbNode p = c.st.node(c.u(2));
            if (!n.isContainer() || !p.isContainer() || n.id == c.st.rootId())
                return c.noId();
            if (n.system)
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("System folder"));
            if (!c.st.mayWrite(c.user(), n) || !c.st.mayCreateIn(c.user(), p)) // [I] as MoveFile
                return c.noRights();
            for (DbNode a = p; a.valid(); a = c.st.node(a.parent)) { // not into itself or below
                if (a.id == n.id)
                    return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Folder cannot move below itself"));
                if (a.id == c.st.rootId())
                    break;
            }
            const DbNode other = c.st.childByName(p.id, n.name);
            if (other.valid() && other.id != n.id)
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Folder already exists"));
            if (n.parent != p.id && !c.st.moveFolder(n.id, p.id))
                return c.ex(QStringLiteral("CantSetID"), 1, 1, QStringLiteral("Cannot move"));
            c.srv.dbEvent(n.parent, p.id, n.id, 102);
            return c.ok({0, U(n.id), U(p.id)});
        };
        // SendCommand(sess, s, s, S module, S a, S b, flag) -> DoCommand(a, b) to the
        // sessions of `module` ("" = all) [D/I: argument meanings ours].
        t["SendCommand"] = [](Call &c) {
            c.srv.sendCommand(c.b(3), c.b(4), c.b(5));
            return c.ok({});
        };

        // ---- server information (tier C subset) ----
        t["GetSerialNo"] = [](Call &c) { return c.ok({QByteArray("OBC-") + c.st.instanceId().toLatin1()}); };
        t["GetServerState"] = [](Call &c) { return c.ok({0, true, false}); };
        t["GetFreeDiskSpace"] = [](Call &c) {
            const QStorageInfo si(c.st.config().dataDir);
            // MB free, MB total, MB free again and 1000 [V 2026-12-16; the
            // meaning of the last two is inferred: usable space and a reserve].
            const qint32 freeMb = qint32(qMin<qint64>(si.bytesAvailable() / (1024 * 1024), 0x7FFFFFFF));
            return c.ok({true, freeMb, qint32(qMin<qint64>(si.bytesTotal() / (1024 * 1024), 0x7FFFFFFF)), freeMb, 1000});
        };
        t["GetMemoryStatus"] = [](Call &c) { return c.ok({true, 0, 0, 0}); };
        t["GetMonitorData"] = [](Call &c) { return c.ok({0, 0, QByteArray()}); };
        t["GetMonitorDataEx"] = [](Call &c) { return c.ok({0, 0, QByteArray()}); };

        // ---- administration (P§7.5, §13 tier C). Admin = group 1; every change
        // broadcasts the matching UpdateIn…Collection (what: 0 changed, 1 removed [I]).
        auto userAdmin = [](const char *exc, std::function<EncodedReply(Call &, DbUser &)> f, bool selfAllowed = false) {
            return [exc, f, selfAllowed](Call &c) {
                const int id = c.i(1);
                if (!c.admin() && !(selfAllowed && id == c.user()))
                    return c.noRights();
                auto u = c.st.user(id);
                if (!u)
                    return c.ex(QStringLiteral("CantGetUserID"), 1, 1, QStringLiteral("UserID not found"));
                DbUser copy = *u;
                EncodedReply r = f(c, copy);
                if (r.status != NoException)
                    return r;
                QString err;
                if (!c.st.updateUser(copy, &err))
                    return c.ex(QString::fromLatin1(exc), 1, 1, err);
                c.srv.collectionChanged("UpdateInUserCollection", id, 0);
                return c.ok({0});
            };
        };
        auto none = [](Call &c) { return c.ok({0}); };
        t["SetUserFullName"] = userAdmin("CantSetUserFullName", [none](Call &c, DbUser &u) {
            u.fullName = c.b(2);
            return none(c);
        }, true);
        t["SetUserNickName"] = userAdmin("CantSetUserNickName", [none](Call &c, DbUser &u) {
            u.nick = c.b(2);
            return none(c);
        });
        t["SetUserGroupID"] = userAdmin("CantSetUserGroupID", [none](Call &c, DbUser &u) {
            u.group = c.i(2);
            return none(c);
        });
        t["SetUserRights"] = userAdmin("CantSetUserRights", [none](Call &c, DbUser &u) {
            u.rights = c.i(2) & 0x0FFF;
            return none(c);
        });
        // SetUserPassWord(sess, user, old, new): self with the old password,
        // admin without it [D/I]. Bodies are never logged (daemon.md D§5).
        t["SetUserPassWord"] = [](Call &c) {
            const int id = c.i(1);
            const auto u = c.st.user(id);
            if (!u)
                return c.ex(QStringLiteral("CantGetUserID"), 1, 1, QStringLiteral("UserID not found"));
            if (!c.admin() && !(id == c.user() && c.st.verifyPassword(id, c.b(2), c.srv.config().allowEmptyPasswords)))
                return c.noRights();
            const QByteArray pw = c.b(3);
            if (pw.isEmpty() && !c.srv.config().allowEmptyPasswords)
                return c.ex(QStringLiteral("CantSetUserPassWord"), 1, 1, QStringLiteral("Empty passwords are not allowed"));
            if (!(pw.isEmpty() ? c.st.clearPassword(id, 2) : c.st.setPassword(id, pw)))
                return c.ex(QStringLiteral("CantSetUserPassWord"), 1, 1, QStringLiteral("Cannot store the password"));
            c.srv.journal('c', QByteArray("Password changed: user ") + u->nick);
            return c.ok({0});
        };
        t["AddUser"] = [](Call &c) {
            if (!c.admin())
                return c.noRights();
            DbUser u;
            u.id = c.i(1);
            u.group = c.i(2);
            u.nick = c.b(3);
            u.fullName = c.b(4);
            u.rights = c.i(6) & 0x0FFF;
            u.active = c.a.value(7).toBool();
            const QByteArray pw = c.b(5);
            if (pw.isEmpty() && !c.srv.config().allowEmptyPasswords)
                u.pwState = 1;
            QString err;
            const int id = c.st.addUser(u, pw, &err);
            if (!id)
                return c.ex(QStringLiteral("CantAddUser"), 1, 1, err);
            c.srv.collectionChanged("UpdateInUserCollection", id, 0);
            c.srv.journal('c', QByteArray("User added: ") + u.nick);
            return c.ok({id});
        };
        t["DeleteUser"] = [](Call &c) {
            if (!c.admin())
                return c.noRights();
            const auto u = c.st.user(c.i(1));
            if (!u)
                return c.ex(QStringLiteral("CantGetUserID"), 1, 1, QStringLiteral("UserID not found"));
            QString err;
            if (!c.st.deleteUser(u->id, 0, &err)) // files keep the numeric owner (P§13)
                return c.ex(QStringLiteral("CantDeleteUser"), 1, 1, err);
            c.srv.collectionChanged("UpdateInUserCollection", u->id, 1);
            c.srv.journal('c', QByteArray("User deleted: ") + u->nick);
            return c.ok({0});
        };
        auto groupAdmin = [](const char *exc, std::function<void(Call &, DbGroup &)> f) {
            return [exc, f](Call &c) {
                if (!c.admin())
                    return c.noRights();
                const auto g = c.st.group(c.i(1));
                if (!g)
                    return c.ex(QStringLiteral("CantGetGroupID"), 1, 1, QStringLiteral("GroupID not found"));
                DbGroup copy = *g;
                f(c, copy);
                QString err;
                if (!c.st.updateGroup(copy, &err))
                    return c.ex(QString::fromLatin1(exc), 1, 1, err);
                c.srv.collectionChanged("UpdateInGroupCollection", copy.id, 0);
                return c.ok({0});
            };
        };
        t["SetGroupName"] = groupAdmin("CantSetGroupName", [](Call &c, DbGroup &g) { g.name = c.b(2); });
        t["SetGroupID"] = t["SetGroupName"]; // P§13: alias of SetGroupName
        t["SetGroupRights"] = groupAdmin("CantSetGroupRights", [](Call &c, DbGroup &g) { g.rights = c.i(2) & 0x0FFF; });
        t["SetGroupStatus"] = groupAdmin("CantSetGroupStatus", [](Call &c, DbGroup &g) { g.active = c.a.value(2).toBool(); });
        t["DeleteGroup"] = [](Call &c) {
            if (!c.admin())
                return c.noRights();
            QString err;
            if (!c.st.deleteGroup(c.i(1), 9999, &err)) // members move to Guest [I]
                return c.ex(QStringLiteral("CantDeleteGroup"), 1, 1, err);
            c.srv.collectionChanged("UpdateInGroupCollection", c.i(1), 1);
            c.srv.collectionChanged("UpdateInUserCollection", 0, 0);
            return c.ok({0});
        };
        t["SetSessionLimit"] = [](Call &c) {
            if (!c.admin())
                return c.noRights();
            c.srv.corbaSessionLimit = c.i(1); // stored, not enforced (P§13)
            return c.ok({});
        };
        t["ServerShutdown"] = [](Call &c) {
            if (!c.admin() || !c.srv.config().allowRemoteShutdown)
                return c.noRights();
            if (!c.srv.shutdownHandler)
                return c.ex(QStringLiteral("DatabaseError"), 1, 1, QStringLiteral("Shutdown not available"));
            qCInfo(lcDbCorba) << "ServerShutdown requested by user" << c.user();
            auto handler = c.srv.shutdownHandler;
            QMetaObject::invokeMethod(&c.srv, [handler] { handler(false); }, Qt::QueuedConnection);
            return c.ok({0});
        };
        // One-way messages (P§6.1): ServerMessage(sender nick, text).
        auto sender = [](Call &c) {
            const auto u = c.st.user(c.user());
            return u ? u->nick : QByteArray("OBC Database");
        };
        t["SendAllMessage"] = [sender](Call &c) {
            c.srv.serverMessage(sender(c), c.b(1));
            return c.ok({});
        };
        t["SendUserMessage"] = [sender](Call &c) {
            c.srv.serverMessage(sender(c), c.b(1), {c.i(2)});
            return c.ok({});
        };
        t["SendGroupMessage"] = [sender](Call &c) {
            QSet<int> ids;
            for (const DbUser &u : c.st.users())
                if (u.group == c.i(2))
                    ids.insert(u.id);
            if (!ids.isEmpty())
                c.srv.serverMessage(sender(c), c.b(1), ids);
            return c.ok({});
        };
        return t;
    }();
    return h;
}

// Operations that change stored state: refused while the disk-space guard
// holds the server read-only (ST§12, P§11.3). Locks are in memory and stay
// allowed; CloseFile and HQL are checked in their handlers (reads pass).
const QSet<QString> &storedWriteOps()
{
    static const QSet<QString> s = {
        "OpenFileCreate", "OpenFileCreate_v2", "OpenFileTruncate", "OpenFileTruncate_v2", "WriteAttribute",
        "WriteFileData", "WriteFileReference", "WriteFileChecksum", "CreateSubFolder", "CreateSubFolder_v2", "CreateSubProject",
        "CreateSubProject_v2", "CreateFolder", "CreateFolder_v2", "CreateProject", "CreateProject_v2", "SetName",
        "DeleteFolder", "MoveFolder", "CopyFile", "SetLinkName", "MoveFile", "RemoveFolderLink", "WriteFolderLink",
        "KillFile", "RestoreFile", "AddKeyword", "SetKeyword", "DeleteKeyword", "SetTreeNodeKeywords", "CheckOut",
        "CheckIn", "SetAccess", "SetOwner", "SetDate", "AddObjectType", "AddGroup", "SetUserStatus", "AddUser",
        "DeleteUser", "DeleteGroup", "SetGroupID", "SetGroupName", "SetGroupRights", "SetGroupStatus", "SetUserFullName",
        "SetUserGroupID", "SetUserNickName", "SetUserPassWord", "SetUserRights"};
    return s;
}

// HQL statements that write (P§10.2): everything but SELECT / COUNT / HQL GET / HQL VIEW.
bool hqlWrites(const QByteArray &stmt)
{
    const QByteArray t = stmt.trimmed().toUpper();
    if (t.startsWith("SELECT") || t.startsWith("COUNT"))
        return false;
    if (t.startsWith("HQL")) {
        const QByteArray rest = t.mid(3).trimmed();
        return !(rest.startsWith("GET") || rest.startsWith("VIEW"));
    }
    return true;
}

const QSet<QString> &preLoginOps()
{
    static const QSet<QString> s = {"GetServerName", "GetServerVersion", "GetServerVersion_v2", "GetCurrentClusterState",
                                    "GetNextUserID", "GetNickName", "GetUserFullName", "GetUserStatus",
                                    "GetUserGroupID", "GetUserRights", "GetGroupName", "GetNextGroupID",
                                    "GetGroupStatus", "GetGroupRights", "GetUserID", "Login", "Logoff", "Reconnect",
                                    "GetGroupID", "GetGroupMemberCount"};
    return s;
}


// --- naming service (P§3) ---------------------------------------------------------------

EncodedReply handleNaming(DbServer &srv, const RequestContext &ctx, const GiopMessage &m, bool bootstrapKey)
{
    CdrReader r = m.body();
    if (m.operation == QLatin1String("resolve")) {
        bool ok = false;
        const QVariantList v = decodeValues(r, "N", &ok);
        if (!ok)
            return systemException("MARSHAL");
        const QVariantList name = v.value(0).toList();
        const QStringList c0 = name.value(0).toStringList();
        if (name.size() == 1 && c0.value(0) == srv.config().serverName && c0.value(1).isEmpty()) {
            CdrWriter w;
            srv.vizDbIor(ctx.local).encode(w);
            return rawReply(w.data());
        }
        // CosNaming NotFound: why = missing_node (0), rest_of_name = the name.
        CdrWriter w;
        w.writeString(QStringLiteral("IDL:omg.org/CosNaming/NamingContext/NotFound:1.0"));
        w.writeU32(0);
        encodeValues(w, "N", v);
        return {true, UserException, w.data()};
    }
    if (bootstrapKey) {
        // P§3.1: any other first request on NameService is forwarded.
        CdrWriter w;
        srv.namingIor(ctx.local).encode(w);
        return {true, LocationForward, w.data()};
    }
    if (m.operation == QLatin1String("_is_a")) {
        const QString repo = r.readString();
        return okReply("b", {repo == kNamingContext || repo == kNamingContextExt});
    }
    if (m.operation == QLatin1String("_non_existent"))
        return okReply("b", {false});
    if (m.operation == QLatin1String("_interface") || m.operation == QLatin1String("_get_interface"))
        return systemException("NO_IMPLEMENT");
    return systemException("NO_PERMISSION");
}

} // namespace

QList<DbFileEntry> searchFiles(DbStore &store, const QByteArray &query)
{
    return runSearch(store, query);
}

namespace {
EncodedReply dispatchRequest(DbServer &srv, const RequestContext &ctx, const GiopMessage &m);

// D§5 `trace`: bodies of the operations that carry a password are never logged.
bool traceSecret(const QString &op)
{
    return op == QLatin1String("Login") || op == QLatin1String("AddUser") || op.contains(QLatin1String("PassWord"), Qt::CaseInsensitive);
}

QByteArray traceHex(const QByteArray &b)
{
    constexpr int kMax = 2048;
    return b.size() <= kMax ? b.toHex() : b.left(kMax).toHex() + "...";
}
} // namespace

bool traceEnabled()
{
    return lcDbTrace().isDebugEnabled();
}

void traceCallback(quint64 connId, const QString &op, const QByteArray &body)
{
    qCDebug(lcDbTrace).noquote() << "callback" << op << "conn" << connId << "len" << body.size() << traceHex(body);
}

EncodedReply handleRequest(DbServer &srv, const RequestContext &ctx, const GiopMessage &m)
{
    if (!lcDbTrace().isDebugEnabled())
        return dispatchRequest(srv, ctx, m);
    const bool secret = traceSecret(m.operation);
    const QByteArray in = m.bytes.mid(m.bodyOffset);
    qCDebug(lcDbTrace).noquote() << ">>" << m.operation << "conn" << ctx.connId << "id" << m.requestId
                                 << (m.responseExpected() ? "" : "oneway") << "len" << in.size()
                                 << (secret ? QByteArray("<not logged>") : traceHex(in));
    const EncodedReply r = dispatchRequest(srv, ctx, m);
    qCDebug(lcDbTrace).noquote() << "<<" << m.operation << "conn" << ctx.connId << "id" << m.requestId << "status" << r.status
                                 << "len" << r.body.size() << (secret && m.operation != QLatin1String("Login") ? QByteArray("<not logged>") : traceHex(r.body));
    return r;
}

namespace {
EncodedReply dispatchRequest(DbServer &srv, const RequestContext &ctx, const GiopMessage &m)
{
    const QString &op = m.operation;
    if (m.objectKey == kNameServiceKey)
        return handleNaming(srv, ctx, m, true);
    if (m.objectKey == srv.namingContextKey())
        return handleNaming(srv, ctx, m, false);
    if (m.objectKey != srv.dbKey()) {
        // Unknown key, or a VizDb key of an earlier server start (P§4.2).
        return systemException("OBJECT_NOT_EXIST");
    }
    // Standard operations (P§2 rule 10).
    if (op == QLatin1String("_is_a")) {
        CdrReader r = m.body();
        return okReply("b", {r.readString() == QLatin1String("IDL:VizDb:1.0")});
    }
    if (op == QLatin1String("_non_existent"))
        return okReply("b", {false});
    if (op == QLatin1String("_interface") || op == QLatin1String("_get_interface"))
        return systemException("NO_IMPLEMENT");

    const int fid = functionId(op);
    const auto &table = handlers();
    const auto hit = table.constFind(op);
    if (hit == table.cend()) {
        if (opTier(op) == 'Z')
            return userException(QStringLiteral("DatabaseError"), 1, fid, -999, QStringLiteral("Function is no longer supported"));
        qCDebug(lcDbCorba) << "BAD_OPERATION" << op;
        return systemException("BAD_OPERATION");
    }
    const OpSignature *sig = signatureFor(op);
    if (!sig)
        return systemException("BAD_OPERATION");
    CdrReader r = m.body();
    bool ok = false;
    QVariantList args = decodeValues(r, sig->request, &ok, true);
    const int sigLen = int(qstrlen(sig->request));
    if (!ok && sigLen > 0 && sig->request[sigLen - 1] == 'O') {
        // A request without its trailing inout octet sequence (vector 202 of
        // specs/db/vectors is encoded that way): treat it as empty.
        const QByteArray shorter(sig->request, sigLen - 1);
        CdrReader r2 = m.body();
        args = decodeValues(r2, shorter.constData(), &ok, true);
        if (ok && r2.atEnd())
            args.append(QByteArray());
        else
            ok = false;
    }
    if (!ok)
        return systemException("MARSHAL");
    Call c{srv, *srv.store(), ctx, m, op, args, sig->reply, nullptr, fid};
    // [V 2026-12-16] The user and group getters answer without a session only
    // for the session value 0; -1, -2 and unknown ids are refused. The server
    // name, version and cluster state answer for any value.
    static const QSet<QString> anySession = {"GetServerName", "GetServerVersion", "GetServerVersion_v2", "GetCurrentClusterState",
                                             "Login", "Logoff", "Reconnect"};
    if (preLoginOps().contains(op) && !anySession.contains(op) && c.i(0) != 0 && !srv.sessions().find(c.i(0)))
        return userException(QStringLiteral("AccessDenied"), 4, 2, 54, QStringLiteral("Session not active"));
    if (!preLoginOps().contains(op)) {
        c.s = srv.sessions().find(c.i(0));
        // A client may use its session on any of its connections (Viz Artist's
        // save and archive dialogs do) [V live 2026-11-02]; only from the host
        // that logged in (P§5, deviation from GH, which accepts any).
        if (!c.s || (c.s->connId != ctx.connId && !sameHost(c.s->peer, ctx.peer)))
        {
            // [V 2026-12-16] AccessDenied {71, 4, 2, 54} for every operation
            // but the session list, which has its own form.
            if (op == QLatin1String("GetOnlineUserIDPool"))
                return userException(QStringLiteral("DatabaseError"), 1, 150, 54, QStringLiteral("Session not active"));
            return userException(QStringLiteral("AccessDenied"), 4, 2, 54, QStringLiteral("Session not active"));
        }
        c.s->lastActivity = nowSecs();
        if (!srv.store()->writable() && (storedWriteOps().contains(op)
                                         || ((op == QLatin1String("ExecuteHQLStatement")
                                              || op == QLatin1String("ExecuteBlockingHQLStatement"))
                                             && hqlWrites(c.b(1)))))
            return readOnlyReply(c);
    }
    qCDebug(lcDbCorba) << "request" << op << "conn" << ctx.connId;
    return (*hit)(c);
}
} // namespace

} // namespace obc::db
