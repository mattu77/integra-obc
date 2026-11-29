// The /api/v1 routes of web.md WEB§5. Every change goes through the DbStore
// rights checks of protocol.md P§7.3 (the same functions the CORBA handlers
// use), emits the UpdateInDBEngine event of P§6.2 and the relay a GUI would
// have sent (README D10), and journals like the CORBA path.
#include "DbWebPrivate.h"

#include "DbBackup.h"
#include "DbExport.h"
#include "DbHubImport.h"
#include "DbImport.h"
#include "DbJobs.h"
#include "DbServer.h"
#include "DbStore.h"

#include "codec/AssetData.h"
#include "codec/BlockFraming.h"
#include "codec/ElementStream.h"
#include "gh/Cdr.h"

#include <functional>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>

#include <algorithm>

Q_DECLARE_LOGGING_CATEGORY(lcDbHttp)

namespace obc::db {

using namespace web;

namespace {

enum RouteFlag { Public = 1, AdminOnly = 2, Mutates = 4, RawBody = 8 }; // RawBody: application/octet-stream uploads

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

quint32 nowSecs()
{
    return quint32(QDateTime::currentSecsSinceEpoch());
}

QByteArray utf8(const QJsonValue &v)
{
    return v.toString().toUtf8();
}

bool validName(const QByteArray &n)
{
    return !n.isEmpty() && n.size() <= 255;
}

QString moduleKind(const Session &s)
{
    const QString mod = QString::fromUtf8(s.module);
    if (s.flags == 0 || s.flags == 0x100)
        return QStringLiteral("engine");
    if (s.flags == 0x400)
        return QStringLiteral("terminal");
    if (mod.startsWith(QLatin1String("obc")))
        return QStringLiteral("obc");
    if (mod == QLatin1String("viz_gui") || (s.flags & 0x80000000u))
        return QStringLiteral("gui");
    return QStringLiteral("other");
}

quint32 parseTime(const QString &t)
{
    if (t.isEmpty())
        return 0;
    bool ok = false;
    const qint64 n = t.toLongLong(&ok);
    if (ok)
        return quint32(n);
    QDateTime d = QDateTime::fromString(t, Qt::ISODate);
    if (!d.isValid())
        d = QDateTime::fromString(t, QStringLiteral("yyyy-MM-dd"));
    if (!d.isValid())
        return 0;
    if (d.timeSpec() == Qt::LocalTime && !t.contains(u'Z') && !t.contains(u'+'))
        d.setTimeZone(QTimeZone::UTC);
    return quint32(d.toSecsSinceEpoch());
}

const char *levelName(int l)
{
    return l == 2 ? "error" : l == 1 ? "warning" : "info";
}

} // namespace

struct WebApi {
    using Fn = std::function<HttpResponse(DbWeb &, DbWeb::Ctx &)>;
    struct Route {
        QByteArray method;
        QStringList pattern; // "{}" = capture
        int flags;
        Fn fn;
    };

    // --- shared helpers -----------------------------------------------------------------

    static QJsonValue userRef(DbWeb &w, int id)
    {
        if (!id)
            return QJsonValue::Null;
        QJsonObject o{{QStringLiteral("id"), id}};
        if (const auto u = w.m_store->user(id))
            putName(o, QStringLiteral("nick"), u->nick);
        else
            o.insert(QStringLiteral("nick"), QStringLiteral("#%1").arg(id));
        return o;
    }

    static QJsonValue lockRef(DbWeb &w, const GhUuid &file)
    {
        const qint32 h = w.m_server->sessions().lockHolder(file);
        if (!h)
            return QJsonValue::Null;
        const auto s = w.m_server->sessions().find(h);
        QJsonObject o{{QStringLiteral("session"), QStringLiteral("0x%1").arg(quint32(h), 8, 16, QLatin1Char('0'))}};
        if (s) {
            o.insert(QStringLiteral("user"), userRef(w, s->userId));
            o.insert(QStringLiteral("module"), text(s->module));
            o.insert(QStringLiteral("host"), text(s->host));
            o.insert(QStringLiteral("same_user"), false);
        }
        return o;
    }

    static QString typeName(DbWeb &w, const DbNode &n)
    {
        if (n.kind == NodeFolder)
            return QStringLiteral("Folder");
        if (n.kind == NodeProject)
            return QStringLiteral("Project");
        const auto t = w.m_store->objectType(n.type);
        return t ? QString::fromLatin1(t->name) : QString::number(n.type);
    }

    static QJsonObject rightsOf(DbWeb &w, int user, const DbNode &n)
    {
        DbStore &st = *w.m_store;
        QJsonObject r{{QStringLiteral("read"), st.mayRead(user, n)},
                      {QStringLiteral("write"), st.mayWrite(user, n)},
                      {QStringLiteral("owner_or_admin"), st.ownerOrAdmin(user, n)}};
        if (n.isContainer())
            r.insert(QStringLiteral("create"), st.mayCreateIn(user, n));
        return r;
    }

    static QJsonObject nodeJson(DbWeb &w, int user, const DbNode &n, const DbFileEntry *entry = nullptr, bool detail = false)
    {
        DbStore &st = *w.m_store;
        QJsonObject o;
        o.insert(QStringLiteral("id"), idText(n.id));
        o.insert(QStringLiteral("kind"), n.kind == NodeFolder ? QStringLiteral("folder")
                                         : n.kind == NodeProject ? QStringLiteral("project")
                                                                 : QStringLiteral("file"));
        o.insert(QStringLiteral("type"), n.isFile() ? n.type : n.kind);
        o.insert(QStringLiteral("type_name"), typeName(w, n));
        putName(o, QStringLiteral("name"), n.name);
        o.insert(QStringLiteral("owner"), userRef(w, n.owner));
        o.insert(QStringLiteral("access"), maskText(n.access));
        o.insert(QStringLiteral("created"), iso(n.created));
        o.insert(QStringLiteral("modified"), iso(n.modified));
        o.insert(QStringLiteral("modified_by"), userRef(w, n.modifiedBy));
        o.insert(QStringLiteral("my"), rightsOf(w, user, n));
        if (n.isContainer()) {
            o.insert(QStringLiteral("parent"), idText(n.parent));
            o.insert(QStringLiteral("folders"), st.childCount(n.id));
            o.insert(QStringLiteral("files"), st.fileCount(n.id));
            o.insert(QStringLiteral("system"), n.system);
            o.insert(QStringLiteral("root"), n.id == st.rootId());
        } else {
            DbFileEntry e;
            if (entry) {
                e = *entry;
            } else if (const auto fe = st.fileEntry(n.id)) {
                e = *fe;
            }
            if (!e.linkName.isEmpty() || entry)
                putName(o, QStringLiteral("link_name"), e.linkName.isEmpty() ? n.name : e.linkName);
            o.insert(QStringLiteral("links"), e.linkCount ? e.linkCount : int(st.linksOfFile(n.id).size()));
            const DbRevision rev = entry ? DbRevision{} : st.revision(n.id);
            o.insert(QStringLiteral("size"), entry ? e.size : rev.size);
            o.insert(QStringLiteral("checksum"), QStringLiteral("0x%1").arg(entry ? e.checksum : rev.checksum, 16, 16, QLatin1Char('0')));
            o.insert(QStringLiteral("checked_out_by"), userRef(w, n.checkedOutBy));
            o.insert(QStringLiteral("locked_by"), lockRef(w, n.id));
            o.insert(QStringLiteral("rev"), n.rev);
            QJsonArray kw;
            for (int k : (entry ? e.keywords : st.fileKeywords(n.id)))
                kw.append(k);
            o.insert(QStringLiteral("keywords"), kw);
            if (!entry) {
                o.insert(QStringLiteral("refs"), int(rev.refs.size()));
                o.insert(QStringLiteral("referenced_by"), int(st.referencedBy(n.id).size()));
            }
            if (detail) {
                QJsonArray links;
                for (const DbLink &l : st.linksOfFile(n.id)) {
                    QJsonObject lo{{QStringLiteral("folder"), idText(l.folder)},
                                   {QStringLiteral("path"), text(st.pathName(l.folder).value_or(QByteArray()))}};
                    putName(lo, QStringLiteral("name"), l.name);
                    links.append(lo);
                }
                o.insert(QStringLiteral("link_list"), links);
                QJsonArray refs;
                for (const GhUuid &r : rev.refs) {
                    const DbNode rn = st.node(r);
                    QJsonObject ro{{QStringLiteral("id"), idText(r)}, {QStringLiteral("exists"), rn.valid()}};
                    if (rn.valid()) {
                        putName(ro, QStringLiteral("name"), rn.name);
                        ro.insert(QStringLiteral("type_name"), typeName(w, rn));
                        ro.insert(QStringLiteral("path"), text(st.pathName(r).value_or(QByteArray())));
                    }
                    refs.append(ro);
                }
                o.insert(QStringLiteral("ref_list"), refs);
                QJsonArray by;
                for (const GhUuid &r : st.referencedBy(n.id)) {
                    const DbNode rn = st.node(r);
                    QJsonObject ro{{QStringLiteral("id"), idText(r)}};
                    putName(ro, QStringLiteral("name"), rn.name);
                    ro.insert(QStringLiteral("path"), text(st.pathName(r).value_or(QByteArray())));
                    by.append(ro);
                }
                o.insert(QStringLiteral("referenced_by_list"), by);
                QJsonArray kwl;
                for (int k : st.fileKeywords(n.id))
                    if (const auto kk = st.keyword(k)) {
                        QJsonObject ko{{QStringLiteral("id"), k}};
                        putName(ko, QStringLiteral("text"), kk->text);
                        kwl.append(ko);
                    }
                o.insert(QStringLiteral("keyword_list"), kwl);
                o.insert(QStringLiteral("original_checksum"), QString::fromLatin1(rev.originalChecksum.toHex()));
                o.insert(QStringLiteral("units"), int(rev.units.size()));
            }
        }
        if (detail) {
            o.insert(QStringLiteral("path"), text(st.pathName(n.id).value_or(QByteArray())));
            o.insert(QStringLiteral("expires"), iso(st.nodeExpires(n.id)));
        }
        return o;
    }

    static void relayFolder(DbWeb &w, const GhUuid &folder, int what)
    {
        gh::CdrWriter c;
        c.writeStringBytes(folder.toCallbackHex().toLatin1());
        c.writeI32(what);
        w.m_server->broadcast(Notify::Folder, QStringLiteral("UpdateInFolder"), c.data());
    }

    static void relayFile(DbWeb &w, const GhUuid &file, int what)
    {
        gh::CdrWriter c;
        c.writeStringBytes(file.toCallbackHex().toLatin1());
        c.writeI32(what);
        w.m_server->broadcast(Notify::File, QStringLiteral("UpdateInFile"), c.data());
    }

    static QByteArray journalName(DbWeb &w, const GhUuid &id)
    {
        return w.m_store->pathName(id).value_or(QByteArray()) + " (" + id.toEngineString().toLatin1() + ')';
    }

    static QByteArray nick(DbWeb &w, int user)
    {
        const auto u = w.m_store->user(user);
        return u ? u->nick : QByteArray::number(user);
    }

    // The node of the first route parameter (404 when unknown).
    static std::optional<DbNode> nodeParam(DbWeb &w, DbWeb::Ctx &c, HttpResponse *err, int index = 0)
    {
        bool ok = false;
        const GhUuid id = parseId(c.params.value(index), &ok);
        const DbNode n = ok ? w.m_store->node(id) : DbNode{};
        if (!n.valid()) {
            *err = error(404, "not_found", QStringLiteral("no such node"), "CantGetID");
            return std::nullopt;
        }
        return n;
    }

    static int intParam(const QString &s, int def)
    {
        bool ok = false;
        const int v = s.toInt(&ok);
        return ok ? v : def;
    }

    static bool admin(DbWeb &w, const DbWeb::Ctx &c)
    {
        return w.m_store->isAdmin(c.user);
    }

    // --- session (WEB§4.1) --------------------------------------------------------------

    static QJsonObject sessionJson(DbWeb &w, int user, const QByteArray &csrf)
    {
        const auto u = w.m_store->user(user);
        QJsonObject uo{{QStringLiteral("id"), user}, {QStringLiteral("admin"), w.m_store->isAdmin(user)}};
        if (u) {
            putName(uo, QStringLiteral("nick"), u->nick);
            putName(uo, QStringLiteral("full_name"), u->fullName);
            uo.insert(QStringLiteral("group"), u->group);
            uo.insert(QStringLiteral("rights"), maskText(u->rights));
        }
        // D§4.2: a non-loopback web interface without TLS shows a banner.
        bool loopbackOnly = true;
        for (const QString &l : w.m_config.httpListen)
            loopbackOnly &= l == QLatin1String("localhost") || QHostAddress(l).isLoopback();
        QJsonObject o{{QStringLiteral("user"), uo}, {QStringLiteral("server_name"), w.m_config.serverName},
                      {QStringLiteral("version"), QStringLiteral(OBC_DB_VERSION)},
                      {QStringLiteral("insecure"), !loopbackOnly && !w.tls()}};
        if (!csrf.isEmpty())
            o.insert(QStringLiteral("csrf"), QString::fromLatin1(csrf));
        return o;
    }

    static HttpResponse login(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        const QJsonValue who = b.value(QStringLiteral("user"));
        const QByteArray password = utf8(b.value(QStringLiteral("password")));
        std::optional<DbUser> u;
        QString nickText;
        if (who.isDouble()) {
            u = w.m_store->user(who.toInt());
            nickText = QString::number(who.toInt());
        } else {
            nickText = who.toString();
            u = w.m_store->userByNick(nickText.toUtf8());
        }
        if (nickText.isEmpty())
            return error(400, "bad_request", QStringLiteral("user and password are required"));
        const QString key = nickText.toCaseFolded() + u'|' + c.req.peer.toString();
        const qint64 now = nowMs();
        {
            std::lock_guard g(w.m_lock);
            DbWeb::Attempts &a = w.m_attempts[key];
            if (a.blockedUntil > now) {
                HttpResponse r = error(429, "rate_limited", QStringLiteral("Too many failed logins, try again later"));
                r.addHeader("Retry-After", QByteArray::number((a.blockedUntil - now + 999) / 1000));
                return r;
            }
        }
        const auto g = u ? w.m_store->group(u->group) : std::nullopt;
        const bool good = u && u->active && (!g || g->active)
                          && w.m_store->verifyPassword(u->id, password, w.m_config.allowEmptyPasswords);
        if (!good) {
            bool blocked = false;
            {
                std::lock_guard lk(w.m_lock);
                DbWeb::Attempts &a = w.m_attempts[key];
                a.failures.append(now);
                while (!a.failures.isEmpty() && a.failures.first() < now - qint64(w.rateWindowSec) * 1000)
                    a.failures.removeFirst();
                if (a.failures.size() >= w.rateFailures) {
                    a.blockedUntil = now + qint64(w.rateBackoffSec) * 1000;
                    a.failures.clear();
                    blocked = true;
                }
            }
            qCInfo(lcDbHttp).noquote() << "web login failed for" << nickText << "from" << c.req.peer.toString();
            w.m_server->journal('w', QByteArray("Web login failed: user ") + nickText.toUtf8() + " from "
                                         + c.req.peer.toString().toUtf8());
            if (blocked)
                w.m_server->journal('w', QByteArray("Web login blocked for ") + QByteArray::number(w.rateBackoffSec)
                                             + " s: user " + nickText.toUtf8() + " from " + c.req.peer.toString().toUtf8());
            return error(401, "login_failed", QStringLiteral("Login failed"), "CantLogin");
        }
        {
            std::lock_guard lk(w.m_lock);
            w.m_attempts.remove(key);
        }
        DbWeb::WebSession ws;
        const QByteArray cookie = w.newSessionCookie(u->id, &ws);
        w.m_store->recordLogin(u->id, c.req.peer.toString());
        qCInfo(lcDbHttp).noquote() << "web login" << text(u->nick) << "from" << c.req.peer.toString();
        HttpResponse r = json(200, sessionJson(w, u->id, ws.csrf));
        r.addHeader("Set-Cookie", cookie);
        return r;
    }

    static HttpResponse logout(DbWeb &w, DbWeb::Ctx &c)
    {
        if (c.viaCookie) {
            std::lock_guard g(w.m_lock);
            w.m_sessions.remove(c.token);
        }
        const QByteArray tok = c.token;
        w.m_http->closeStreams([tok](const QByteArray &k) { return k == tok; });
        HttpResponse r = json(200, QJsonObject{{QStringLiteral("ok"), true}});
        r.addHeader("Set-Cookie", "obcdb_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
        return r;
    }

    // --- tree -----------------------------------------------------------------------------

    static HttpResponse getNode(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        return json(200, nodeJson(w, c.user, *n, nullptr, true));
    }

    static HttpResponse children(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        if (!n->isContainer())
            return error(400, "bad_request", QStringLiteral("not a folder"));
        DbStore &st = *w.m_store;
        const int type = intParam(c.req.queryValue("type"), 0);
        const int limit = std::clamp(intParam(c.req.queryValue("limit"), 1000), 1, 10000);
        const int cursor = std::max(0, intParam(c.req.queryValue("cursor"), 0));
        QString sort = c.req.queryValue("sort");
        const bool desc = sort.startsWith(u'-');
        if (desc)
            sort = sort.mid(1);
        QJsonArray items;
        QList<QJsonObject> files;
        if (type == 0 || type == 1 || type == 2)
            for (const DbNode &k : st.children(n->id, type == 2 ? NodeProject : type == 1 ? NodeFolder : 0))
                items.append(nodeJson(w, c.user, k));
        if (type != 1 && type != 2)
            for (const DbFileEntry &fe : st.filesInFolder(n->id, type))
                files.append(nodeJson(w, c.user, fe.node, &fe));
        auto key = [&](const QJsonObject &o) -> QVariant {
            if (sort == QLatin1String("size"))
                return o.value(QStringLiteral("size")).toDouble();
            if (sort == QLatin1String("modified"))
                return o.value(QStringLiteral("modified")).toString();
            if (sort == QLatin1String("type"))
                return o.value(QStringLiteral("type_name")).toString();
            return o.value(QStringLiteral("link_name")).toString(o.value(QStringLiteral("name")).toString()).toCaseFolded();
        };
        std::stable_sort(files.begin(), files.end(), [&](const QJsonObject &a, const QJsonObject &b) {
            const QVariant x = key(a), y = key(b);
            const bool less = QVariant::compare(x, y) == QPartialOrdering::Less;
            const bool more = QVariant::compare(x, y) == QPartialOrdering::Greater;
            return desc ? more : less;
        });
        for (const QJsonObject &f : files)
            items.append(f);
        QJsonArray page;
        for (int i = cursor; i < items.size() && page.size() < limit; ++i)
            page.append(items[i]);
        QJsonObject o{{QStringLiteral("node"), nodeJson(w, c.user, *n)},
                      {QStringLiteral("items"), page},
                      {QStringLiteral("total"), int(items.size())}};
        o.insert(QStringLiteral("next"), cursor + page.size() < items.size() ? QJsonValue(cursor + int(page.size())) : QJsonValue::Null);
        return json(200, o);
    }

    static HttpResponse tree(DbWeb &w, DbWeb::Ctx &c)
    {
        DbStore &st = *w.m_store;
        const QString path = c.req.queryValue("path");
        GhUuid cur = st.rootId();
        const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
        for (int i = 0; i < parts.size(); ++i) {
            const DbNode k = st.childByName(cur, parts[i].toUtf8());
            if (k.valid()) {
                cur = k.id;
                continue;
            }
            if (i == parts.size() - 1) {
                for (const DbFileEntry &fe : st.filesInFolder(cur))
                    if (fe.linkName == parts[i].toUtf8())
                        return json(200, nodeJson(w, c.user, fe.node, &fe));
            }
            return error(404, "not_found", QStringLiteral("no such path"), "CantGetID");
        }
        return json(200, nodeJson(w, c.user, st.node(cur)));
    }

    static HttpResponse createFolder(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto p = nodeParam(w, c, &e);
        if (!p)
            return e;
        DbStore &st = *w.m_store;
        if (!p->isContainer())
            return error(400, "bad_request", QStringLiteral("not a folder"));
        const QJsonObject b = c.body.toObject();
        const QByteArray name = utf8(b.value(QStringLiteral("name")));
        const bool project = b.value(QStringLiteral("kind")).toString() == QLatin1String("project");
        if (!st.mayCreateIn(c.user, *p))
            return denied();
        if (!validName(name))
            return error(400, "bad_request", QStringLiteral("invalid name"), "CantSetID");
        if (project && p->id != st.rootId())
            return error(400, "bad_request", QStringLiteral("projects are created at the top level only"));
        if (st.childByName(p->id, name).valid())
            return error(409, "conflict", QStringLiteral("a folder with this name exists"), "CantSetID");
        DbNode n;
        n.id = GhUuid::createRandom();
        n.kind = project ? NodeProject : NodeFolder;
        n.name = name;
        n.parent = p->id;
        n.owner = c.user;
        const auto u = st.user(c.user);
        const auto g = u ? st.group(u->group) : std::nullopt;
        n.access = g ? g->rights : 0x0FFF; // P§7.4
        n.created = nowSecs();
        QString err;
        if (!st.createContainer(n, &err))
            return error(500, "internal", QStringLiteral("cannot create the folder: %1").arg(err));
        w.m_server->dbEvent(p->id, n.id, {}, 100);
        relayFolder(w, p->id, 1024);
        return json(201, nodeJson(w, c.user, st.node(n.id), nullptr, true));
    }

    // Owner / access on one node, optionally on everything below (WEB§3.2).
    static void applyBelow(DbWeb &w, const DbNode &n, const std::function<bool(const DbNode &)> &fn, QJsonArray *skipped,
                           QSet<GhUuid> &seen)
    {
        if (seen.contains(n.id))
            return;
        seen.insert(n.id);
        if (!fn(n))
            skipped->append(idText(n.id));
        if (!n.isContainer())
            return;
        for (const DbNode &k : w.m_store->children(n.id, 0))
            applyBelow(w, k, fn, skipped, seen);
        for (const DbFileEntry &fe : w.m_store->filesInFolder(n.id))
            applyBelow(w, fe.node, fn, skipped, seen);
    }

    static HttpResponse setAccessOwner(DbWeb &w, DbWeb::Ctx &c, std::optional<int> access, std::optional<int> owner, bool recursive,
                                       const DbNode &n)
    {
        DbStore &st = *w.m_store;
        if (!st.ownerOrAdmin(c.user, n))
            return denied();
        if (owner && !st.user(*owner))
            return error(400, "bad_request", QStringLiteral("no such user"), "CantSetOwner");
        QJsonArray skipped;
        int changed = 0;
        auto fn = [&](const DbNode &x) {
            if (!st.ownerOrAdmin(c.user, x))
                return false;
            if (access)
                st.setAccess(x.id, *access);
            if (owner)
                st.setOwner(x.id, *owner);
            w.m_server->dbEvent(x.id, {}, {}, 112);
            if (x.isFile())
                relayFile(w, x.id, 1);
            ++changed;
            return true;
        };
        if (recursive) {
            QSet<GhUuid> seen;
            applyBelow(w, n, fn, &skipped, seen);
        } else {
            fn(n);
        }
        w.m_server->journal('c', QByteArray(access ? "Access changed: " : "Owner changed: ") + journalName(w, n.id)
                                     + (recursive ? " and below" : ""),
                            n.id);
        QJsonObject o = nodeJson(w, c.user, st.node(n.id), nullptr, true);
        o.insert(QStringLiteral("changed"), changed);
        o.insert(QStringLiteral("skipped"), skipped);
        return json(200, o);
    }

    static HttpResponse putAccess(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        int m = 0;
        if (!parseMask(c.body.toObject().value(QStringLiteral("access")), &m))
            return error(400, "bad_request", QStringLiteral("access must be a mask 0x0000-0x0FFF"));
        return setAccessOwner(w, c, m, std::nullopt, c.body.toObject().value(QStringLiteral("recursive")).toBool(), *n);
    }

    static HttpResponse putOwner(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        const QJsonValue o = c.body.toObject().value(QStringLiteral("owner"));
        if (!o.isDouble())
            return error(400, "bad_request", QStringLiteral("owner must be a user id"));
        return setAccessOwner(w, c, std::nullopt, o.toInt(), c.body.toObject().value(QStringLiteral("recursive")).toBool(), *n);
    }

    static HttpResponse patchNode(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        const QJsonObject b = c.body.toObject();
        if (b.contains(QStringLiteral("name"))) {
            const QByteArray name = utf8(b.value(QStringLiteral("name")));
            if (!st.mayWrite(c.user, *n))
                return denied();
            if (!validName(name))
                return error(400, "bad_request", QStringLiteral("invalid name"), "CantSetName");
            if (n->isContainer()) {
                if (n->id == st.rootId() || n->system)
                    return error(400, "bad_request", QStringLiteral("this folder cannot be renamed"), "CantSetName");
                const DbNode other = st.childByName(n->parent, name);
                if (other.valid() && other.id != n->id)
                    return error(409, "conflict", QStringLiteral("a folder with this name exists"), "CantSetName");
                if (!st.renameNode(n->id, name, c.user))
                    return error(500, "internal", QStringLiteral("cannot rename"));
                w.m_server->dbEvent(n->id, n->parent, {}, 103);
                relayFile(w, n->id, 2);
            } else {
                // the link name in `folder` (default: the first link)
                GhUuid folder = parseId(b.value(QStringLiteral("folder")).toString());
                if (folder.isNull()) {
                    const auto links = st.linksOfFile(n->id);
                    if (!links.isEmpty())
                        folder = links.first().folder;
                }
                if (!st.link(folder, n->id))
                    return error(404, "not_found", QStringLiteral("the file is not linked in that folder"));
                if (n->checkedOutBy && n->checkedOutBy != c.user)
                    return error(423, "locked", QStringLiteral("checked out by another user"), "CantSetName");
                const GhUuid other = st.fileByLinkName(folder, name, n->type);
                if (!other.isNull() && other != n->id)
                    return error(409, "conflict", QStringLiteral("a file with this name exists"), "CantSetName");
                if (!st.setLinkName(folder, n->id, name))
                    return error(500, "internal", QStringLiteral("cannot rename"));
                w.m_server->dbEvent(folder, n->id, {}, 111);
                relayFile(w, n->id, 4);
            }
        }
        if (b.contains(QStringLiteral("expires"))) {
            if (!st.mayWrite(c.user, *n))
                return denied();
            const QJsonValue v = b.value(QStringLiteral("expires"));
            st.setNodeExpires(n->id, v.isNull() ? 0 : parseTime(v.toString()));
        }
        if (b.contains(QStringLiteral("access")) || b.contains(QStringLiteral("owner"))) {
            std::optional<int> access, owner;
            if (b.contains(QStringLiteral("access"))) {
                int m = 0;
                if (!parseMask(b.value(QStringLiteral("access")), &m))
                    return error(400, "bad_request", QStringLiteral("access must be a mask 0x0000-0x0FFF"));
                access = m;
            }
            if (b.contains(QStringLiteral("owner")))
                owner = b.value(QStringLiteral("owner")).toInt();
            return setAccessOwner(w, c, access, owner, b.value(QStringLiteral("recursive")).toBool(), st.node(n->id));
        }
        return json(200, nodeJson(w, c.user, st.node(n->id), nullptr, true));
    }

    static HttpResponse move(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        const QJsonObject b = c.body.toObject();
        const DbNode dst = st.node(parseId(b.value(QStringLiteral("to_folder")).toString()));
        if (!dst.isContainer())
            return error(400, "bad_request", QStringLiteral("to_folder must be a folder"));
        if (n->isContainer()) {
            if (n->id == st.rootId() || n->system)
                return error(400, "bad_request", QStringLiteral("this folder cannot be moved"), "CantSetID");
            if (!st.mayWrite(c.user, *n) || !st.mayCreateIn(c.user, dst))
                return denied();
            for (DbNode a = dst; a.valid(); a = st.node(a.parent)) {
                if (a.id == n->id)
                    return error(400, "bad_request", QStringLiteral("a folder cannot move below itself"), "CantSetID");
                if (a.id == st.rootId())
                    break;
            }
            const DbNode other = st.childByName(dst.id, n->name);
            if (other.valid() && other.id != n->id)
                return error(409, "conflict", QStringLiteral("a folder with this name exists there"), "CantSetID");
            if (n->parent != dst.id && !st.moveFolder(n->id, dst.id))
                return error(500, "internal", QStringLiteral("cannot move"));
            w.m_server->dbEvent(n->parent, dst.id, n->id, 102);
            relayFolder(w, n->parent, 2048);
            relayFolder(w, dst.id, 1024);
            return json(200, nodeJson(w, c.user, st.node(n->id), nullptr, true));
        }
        const GhUuid src = parseId(b.value(QStringLiteral("from_folder")).toString());
        const auto l = st.link(src, n->id);
        if (!l)
            return error(404, "not_found", QStringLiteral("the file is not linked in from_folder"), "FileIDNotFound");
        if (!st.mayWrite(c.user, *n) || !st.mayCreateIn(c.user, dst))
            return denied();
        if (st.link(dst.id, n->id) || !st.fileByLinkName(dst.id, l->name, n->type).isNull())
            return error(409, "conflict", QStringLiteral("a file with this name exists there"), "CantSetID");
        if (!st.moveLink(src, n->id, dst.id))
            return error(500, "internal", QStringLiteral("cannot move"));
        w.m_server->dbEvent(src, dst.id, n->id, 108);
        relayFolder(w, src, 512);
        relayFolder(w, dst.id, 256);
        return json(200, nodeJson(w, c.user, st.node(n->id), nullptr, true));
    }

    static HttpResponse addLink(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        if (!n->isFile())
            return error(400, "bad_request", QStringLiteral("not a file"));
        const QJsonObject b = c.body.toObject();
        const DbNode folder = st.node(parseId(b.value(QStringLiteral("folder")).toString()));
        QByteArray name = utf8(b.value(QStringLiteral("name")));
        if (name.isEmpty())
            name = st.fileEntry(n->id) ? st.fileEntry(n->id)->linkName : n->name;
        if (!folder.isContainer())
            return error(400, "bad_request", QStringLiteral("folder must be a folder"));
        if (!st.mayCreateIn(c.user, folder))
            return denied();
        if (!validName(name))
            return error(400, "bad_request", QStringLiteral("invalid name"));
        if (st.link(folder.id, n->id) || !st.fileByLinkName(folder.id, name, n->type).isNull())
            return error(409, "conflict", QStringLiteral("a file with this name exists there"), "CantSetID");
        if (!st.addLink(folder.id, n->id, name))
            return error(500, "internal", QStringLiteral("cannot link"));
        w.m_server->dbEvent(folder.id, n->id, {}, 110);
        relayFolder(w, folder.id, 256);
        return json(201, nodeJson(w, c.user, st.node(n->id), nullptr, true));
    }

    // Removes one link; returns 0 removed, 1 file deleted (last link), <0 error response set.
    static int removeOneLink(DbWeb &w, int user, const GhUuid &file, const GhUuid &folder, HttpResponse *err)
    {
        DbStore &st = *w.m_store;
        const DbNode n = st.node(file);
        if (!st.mayWrite(user, n)) {
            *err = denied();
            return -1;
        }
        const bool last = st.linksOfFile(file).size() == 1;
        const QByteArray what = last ? journalName(w, file) : QByteArray();
        const int r = st.removeLink(file, folder, user);
        if (r == -1) {
            *err = error(409, "conflict", QStringLiteral("the file is referenced by other files"), "DatabaseError");
            return -1;
        }
        if (r < 0) {
            *err = error(404, "not_found", QStringLiteral("no such link"), "FileIDNotFound");
            return -1;
        }
        if (r == 1) {
            w.m_server->sessions().unlock(file);
            w.m_server->journal('c', QByteArray("File deleted (last link removed): ") + what, file);
        }
        w.m_server->dbEvent(folder, file, r == 1 ? file : GhUuid(), 107);
        relayFolder(w, folder, 512);
        if (r == 1)
            relayFile(w, file, 2048);
        return r;
    }

    static HttpResponse removeLink(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        const GhUuid folder = parseId(c.params.value(1));
        const int r = removeOneLink(w, c.user, n->id, folder, &e);
        if (r < 0)
            return e;
        return json(200, QJsonObject{{QStringLiteral("removed"), true}, {QStringLiteral("file_deleted"), r == 1}});
    }

    static HttpResponse duplicate(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        if (!n->isFile())
            return error(400, "bad_request", QStringLiteral("not a file"));
        const QJsonObject b = c.body.toObject();
        const auto first = st.fileEntry(n->id);
        GhUuid srcFolder = parseId(b.value(QStringLiteral("from_folder")).toString());
        if (srcFolder.isNull() && first)
            srcFolder = st.linksOfFile(n->id).value(0).folder;
        const DbNode dst = st.node(parseId(b.value(QStringLiteral("folder")).toString()));
        if (!dst.isContainer())
            return error(400, "bad_request", QStringLiteral("folder must be a folder"));
        if (!st.mayCreateIn(c.user, dst) || !st.mayRead(c.user, *n))
            return denied();
        QByteArray name = utf8(b.value(QStringLiteral("name")));
        const QByteArray srcName = st.link(srcFolder, n->id) ? st.link(srcFolder, n->id)->name : n->name;
        if (name.isEmpty())
            name = srcName;
        if (!st.fileByLinkName(dst.id, name, n->type).isNull()) {
            if (!b.value(QStringLiteral("name")).toString().isEmpty())
                return error(409, "conflict", QStringLiteral("a file with this name exists there"), "CantSetID");
            for (int k = 1; k < 1000 && !st.fileByLinkName(dst.id, name, n->type).isNull(); ++k)
                name = srcName + "_copy" + (k > 1 ? QByteArray::number(k) : QByteArray());
        }
        if (!validName(name))
            return error(400, "bad_request", QStringLiteral("invalid name"));
        // copyFile keeps the source link name: give the copy its own name first
        // when it would clash in the destination.
        const GhUuid id = st.copyFile(n->id, srcFolder, dst.id, c.user);
        if (id.isNull())
            return error(500, "internal", QStringLiteral("cannot copy the file"), "CantSetID");
        if (st.link(dst.id, id) && st.link(dst.id, id)->name != name)
            st.setLinkName(dst.id, id, name);
        w.m_server->dbEvent(dst.id, id, {}, 106);
        relayFolder(w, dst.id, 256);
        w.m_server->journal('c', QByteArray("File duplicated: ") + journalName(w, n->id) + " -> " + journalName(w, id), id);
        return json(201, nodeJson(w, c.user, st.node(id), nullptr, true));
    }

    // DELETE /nodes/{folder}?recursive=1[&dry_run=1] (OBC extension, user 2026-11-03):
    // the folder with everything below it. Files linked only inside the subtree
    // are deleted, files linked elsewhere too only lose their links here. The
    // whole delete is refused (409 + problems) when a file to delete is referenced
    // from outside the subtree, is locked or checked out, or the user lacks write
    // access to any folder or file of it. Folders go deepest first.
    static HttpResponse deleteSubtree(DbWeb &w, DbWeb::Ctx &c, const DbNode &top, bool dry)
    {
        DbStore &st = *w.m_store;
        if (top.id == st.rootId() || top.system)
            return error(409, "conflict", QStringLiteral("the root and system folders cannot be deleted"), "CantDeleteFolder");
        QList<DbNode> folders; // post-order: children before their parent
        QSet<GhUuid> inTree;
        std::function<void(const DbNode &, int)> walk = [&](const DbNode &f, int depth) {
            if (depth > 256)
                return;
            for (const DbNode &ch : st.children(f.id, 0))
                walk(ch, depth + 1);
            folders.append(f);
            inTree.insert(f.id);
        };
        walk(top, 0);
        QList<QPair<GhUuid, GhUuid>> steps; // (file, folder) links to remove
        QSet<GhUuid> files;
        for (const DbNode &f : folders)
            for (const DbFileEntry &e : st.filesInFolder(f.id)) {
                steps.append({e.node.id, f.id});
                files.insert(e.node.id);
            }
        QSet<GhUuid> deleting; // files that lose their last link
        for (const GhUuid &f : files) {
            bool outside = false;
            for (const DbLink &l : st.linksOfFile(f))
                outside |= !inTree.contains(l.folder);
            if (!outside)
                deleting.insert(f);
        }
        QJsonArray problems, plan;
        for (const GhUuid &f : deleting) {
            for (const GhUuid &by : st.referencedBy(f))
                if (!deleting.contains(by))
                    problems.append(QStringLiteral("%1 is used by %2").arg(text(journalName(w, f)), text(journalName(w, by))));
            const DbNode fn = st.node(f);
            if (w.m_server->sessions().lockHolder(f))
                problems.append(QStringLiteral("%1 is locked").arg(text(journalName(w, f))));
            if (fn.checkedOutBy)
                problems.append(QStringLiteral("%1 is checked out").arg(text(journalName(w, f))));
        }
        for (const GhUuid &f : files)
            if (!st.mayWrite(c.user, st.node(f)))
                problems.append(QStringLiteral("no write access to %1").arg(text(journalName(w, f))));
        for (const DbNode &f : folders)
            if (!st.mayWrite(c.user, f))
                problems.append(QStringLiteral("no write access to %1").arg(text(journalName(w, f.id))));
        for (const auto &[file, folder] : steps)
            plan.append(QJsonObject{{QStringLiteral("action"), deleting.contains(file) ? QStringLiteral("delete_file") : QStringLiteral("remove_link")},
                                    {QStringLiteral("file"), idText(file)},
                                    {QStringLiteral("folder"), idText(folder)},
                                    {QStringLiteral("path"), text(journalName(w, file))}});
        for (const DbNode &f : folders)
            plan.append(QJsonObject{{QStringLiteral("action"), QStringLiteral("delete_folder")},
                                    {QStringLiteral("id"), idText(f.id)},
                                    {QStringLiteral("path"), text(journalName(w, f.id))}});
        const QJsonObject summary{{QStringLiteral("folders"), int(folders.size())},
                                  {QStringLiteral("files_deleted"), int(deleting.size())},
                                  {QStringLiteral("links_removed"), int(steps.size())}};
        if (dry || !problems.isEmpty()) {
            QJsonObject o{{QStringLiteral("dry_run"), dry}, {QStringLiteral("plan"), plan}, {QStringLiteral("problems"), problems},
                          {QStringLiteral("summary"), summary}};
            if (!dry) {
                o.insert(QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), QStringLiteral("conflict")},
                                                              {QStringLiteral("message"), problems.first().toString()}});
                return json(409, o);
            }
            return json(200, o);
        }
        // Remove links; a file referenced by another file of the subtree goes after
        // its users, so repeat passes until nothing changes.
        QList<QPair<GhUuid, GhUuid>> pending = steps;
        for (int pass = 0; pass < 64 && !pending.isEmpty(); ++pass) {
            QList<QPair<GhUuid, GhUuid>> again;
            for (const auto &[file, folder] : pending) {
                HttpResponse err;
                if (removeOneLink(w, c.user, file, folder, &err) < 0)
                    again.append({file, folder});
            }
            if (again.size() == pending.size())
                break;
            pending = again;
        }
        if (!pending.isEmpty())
            return error(409, "conflict", QStringLiteral("%1 file link(s) could not be removed").arg(pending.size()), "CantDeleteFolder");
        for (const DbNode &f : folders) {
            if (!st.deleteFolder(f.id))
                return error(500, "internal", QStringLiteral("cannot delete %1").arg(text(journalName(w, f.id))));
            w.m_server->dbEvent(f.parent, f.id, {}, 101);
            relayFolder(w, f.parent, 2048);
        }
        w.m_server->journal('c', QByteArray("Folder deleted with its contents: ") + journalName(w, top.parent) + "/" + top.name, top.parent);
        return json(200, QJsonObject{{QStringLiteral("dry_run"), false}, {QStringLiteral("plan"), plan}, {QStringLiteral("summary"), summary}});
    }

    // DELETE /nodes/{id}?mode=link|all-links|with-references|kill&folder=&dry_run= (W§7.2 plan).
    static HttpResponse deleteNode(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        const bool dry = c.req.queryValue("dry_run") == QLatin1String("1") || c.req.queryValue("dry_run") == QLatin1String("true");
        if (n->isContainer() && (c.req.queryValue("recursive") == QLatin1String("1") || c.req.queryValue("recursive") == QLatin1String("true")))
            return deleteSubtree(w, c, *n, dry);
        if (n->isContainer()) {
            QJsonArray plan{QJsonObject{{QStringLiteral("action"), QStringLiteral("delete_folder")},
                                        {QStringLiteral("id"), idText(n->id)}}};
            if (!st.mayWrite(c.user, *n))
                return denied();
            if (n->id == st.rootId() || n->system || st.childCount(n->id) > 0 || st.fileCount(n->id) > 0)
                return error(409, "conflict", QStringLiteral("only empty folders can be deleted"), "CantDeleteFolder");
            if (dry)
                return json(200, QJsonObject{{QStringLiteral("dry_run"), true}, {QStringLiteral("plan"), plan}});
            if (!st.deleteFolder(n->id))
                return error(500, "internal", QStringLiteral("cannot delete the folder"));
            w.m_server->dbEvent(n->parent, n->id, {}, 101);
            relayFolder(w, n->parent, 2048);
            return json(200, QJsonObject{{QStringLiteral("dry_run"), false}, {QStringLiteral("plan"), plan}});
        }
        const QString mode = c.req.queryValue("mode").isEmpty() ? QStringLiteral("link") : c.req.queryValue("mode");
        if (mode == QLatin1String("kill")) {
            if (!admin(w, c))
                return error(403, "admin_required", QStringLiteral("only administrators can force a delete"));
            const QJsonArray plan{QJsonObject{{QStringLiteral("action"), QStringLiteral("kill")}, {QStringLiteral("id"), idText(n->id)}}};
            if (dry)
                return json(200, QJsonObject{{QStringLiteral("dry_run"), true}, {QStringLiteral("plan"), plan}});
            const QByteArray what = journalName(w, n->id);
            const QList<DbLink> links = st.linksOfFile(n->id);
            st.killFile(n->id, c.user);
            w.m_server->sessions().unlock(n->id);
            w.m_server->dbEvent(n->id, {}, {}, 120);
            for (const DbLink &l : links)
                relayFolder(w, l.folder, 512);
            relayFile(w, n->id, 2048);
            w.m_server->journal('c', QByteArray("File killed: ") + what, n->id);
            return json(200, QJsonObject{{QStringLiteral("dry_run"), false}, {QStringLiteral("plan"), plan}});
        }
        // plan: (file, folder) link removals in order
        QList<QPair<GhUuid, GhUuid>> steps;
        QJsonArray plan, problems;
        auto addFile = [&](const GhUuid &file, const QSet<GhUuid> &deleting) {
            for (const DbLink &l : st.linksOfFile(file))
                steps.append({file, l.folder});
            for (const GhUuid &by : st.referencedBy(file))
                if (!deleting.contains(by))
                    problems.append(QStringLiteral("%1 is referenced by %2").arg(idText(file), idText(by)));
        };
        if (mode == QLatin1String("link")) {
            GhUuid folder = parseId(c.req.queryValue("folder"));
            if (folder.isNull() && st.linksOfFile(n->id).size() == 1)
                folder = st.linksOfFile(n->id).first().folder;
            if (!st.link(folder, n->id))
                return error(400, "bad_request", QStringLiteral("folder: the link to remove"));
            steps.append({n->id, folder});
            if (st.linksOfFile(n->id).size() == 1 && !st.referencedBy(n->id).isEmpty())
                problems.append(QStringLiteral("the last link of a file that other files reference"));
        } else if (mode == QLatin1String("all-links") || mode == QLatin1String("with-references")) {
            QSet<GhUuid> deleting{n->id};
            if (mode == QLatin1String("with-references")) {
                // references that only files being deleted use go too (W§7.2)
                QList<GhUuid> queue{n->id};
                while (!queue.isEmpty()) {
                    const GhUuid f = queue.takeFirst();
                    for (const GhUuid &r : st.revision(f).refs) {
                        if (deleting.contains(r) || !st.node(r).isFile())
                            continue;
                        bool onlyOurs = true;
                        for (const GhUuid &by : st.referencedBy(r))
                            onlyOurs &= deleting.contains(by);
                        if (onlyOurs) {
                            deleting.insert(r);
                            queue.append(r);
                        }
                    }
                }
            }
            // referencing files first, so that a referenced file is unreferenced when it goes
            QList<GhUuid> order{n->id};
            for (const GhUuid &d : deleting)
                if (d != n->id)
                    order.append(d);
            for (const GhUuid &f : order)
                addFile(f, deleting);
        } else {
            return error(400, "bad_request", QStringLiteral("mode: link | all-links | with-references | kill"));
        }
        for (const auto &[file, folder] : steps) {
            QJsonObject s{{QStringLiteral("action"), QStringLiteral("remove_link")},
                          {QStringLiteral("file"), idText(file)},
                          {QStringLiteral("folder"), idText(folder)},
                          {QStringLiteral("path"), text(journalName(w, file))},
                          {QStringLiteral("allowed"), st.mayWrite(c.user, st.node(file))}};
            plan.append(s);
            if (!st.mayWrite(c.user, st.node(file)))
                problems.append(QStringLiteral("no write access to %1").arg(idText(file)));
        }
        if (dry || !problems.isEmpty()) {
            QJsonObject o{{QStringLiteral("dry_run"), dry}, {QStringLiteral("plan"), plan}, {QStringLiteral("problems"), problems}};
            if (!dry) {
                QJsonObject err{{QStringLiteral("code"), QStringLiteral("conflict")},
                                {QStringLiteral("message"), problems.first().toString()}};
                o.insert(QStringLiteral("error"), err);
                return json(409, o);
            }
            return json(200, o);
        }
        QJsonArray results;
        for (const auto &[file, folder] : steps) {
            HttpResponse err;
            const int r = removeOneLink(w, c.user, file, folder, &err);
            results.append(QJsonObject{{QStringLiteral("file"), idText(file)},
                                       {QStringLiteral("folder"), idText(folder)},
                                       {QStringLiteral("result"), r < 0 ? QStringLiteral("failed")
                                                                  : r == 1 ? QStringLiteral("deleted")
                                                                           : QStringLiteral("unlinked")}});
        }
        return json(200, QJsonObject{{QStringLiteral("dry_run"), false}, {QStringLiteral("plan"), plan}, {QStringLiteral("results"), results}});
    }

    static HttpResponse checkout(DbWeb &w, DbWeb::Ctx &c, bool out)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        if (!n->isFile())
            return error(400, "bad_request", QStringLiteral("not a file"));
        if (out) {
            if (!st.mayWrite(c.user, *n))
                return denied();
            if (n->checkedOutBy && n->checkedOutBy != c.user)
                return error(423, "locked", QStringLiteral("checked out by another user"), "CantSetCheckedOutBy");
            st.setCheckedOut(n->id, c.user);
            w.m_server->dbEvent(n->id, {}, {}, 115);
        } else {
            if (n->checkedOutBy && n->checkedOutBy != c.user && !admin(w, c))
                return error(423, "locked", QStringLiteral("checked out by another user"), "CantSetCheckedOutBy");
            st.setCheckedOut(n->id, 0);
            w.m_server->dbEvent(n->id, {}, {}, 116);
        }
        relayFile(w, n->id, 1);
        return json(200, nodeJson(w, c.user, st.node(n->id), nullptr, true));
    }

    static HttpResponse unlock(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        const qint32 holder = w.m_server->sessions().lockHolder(n->id);
        if (!holder)
            return json(200, nodeJson(w, c.user, *n, nullptr, true));
        const auto hs = w.m_server->sessions().find(holder);
        const QString policy = w.m_config.unlockPolicy;
        // README D3: holder, the same user, or an administrator (gh: anyone).
        const bool allowed = policy == QLatin1String("gh") || admin(w, c)
                             || (policy != QLatin1String("holder-only") && hs && hs->userId == c.user);
        if (!allowed)
            return error(403, "admin_required", QStringLiteral("the file is locked by another user's session"), "AccessDenied");
        w.m_server->sessions().unlock(n->id);
        w.m_server->dbEvent(n->id, {}, {}, 114);
        relayFile(w, n->id, 1);
        w.m_server->journal('w', QByteArray("Lock removed in the web interface by ") + nick(w, c.user) + ": "
                                     + journalName(w, n->id),
                            n->id);
        return json(200, nodeJson(w, c.user, w.m_store->node(n->id), nullptr, true));
    }

    static HttpResponse putKeywords(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        if (!c.body.isArray())
            return error(400, "bad_request", QStringLiteral("a JSON array of keyword ids"));
        const QJsonArray a = c.body.toArray();
        if (a.size() > 20)
            return error(400, "bad_request", QStringLiteral("at most 20 keywords"), "CantSetKeywordIDs");
        if (!st.mayWrite(c.user, *n))
            return denied();
        QList<int> ids;
        for (const QJsonValue &v : a) {
            if (!st.keyword(v.toInt()))
                return error(400, "bad_request", QStringLiteral("unknown keyword %1").arg(v.toInt()), "CantGetKeyword");
            if (!ids.contains(v.toInt()))
                ids.append(v.toInt());
        }
        st.setFileKeywords(n->id, ids);
        w.m_server->dbEvent(n->id, {}, {}, 117);
        return json(200, nodeJson(w, c.user, st.node(n->id), nullptr, true));
    }

    // --- content -----------------------------------------------------------------------------

    static std::optional<DbNode> readableFile(DbWeb &w, DbWeb::Ctx &c, HttpResponse *err)
    {
        auto n = nodeParam(w, c, err);
        if (!n)
            return std::nullopt;
        if (!n->isFile()) {
            *err = error(400, "bad_request", QStringLiteral("not a file"));
            return std::nullopt;
        }
        if (!w.m_store->mayRead(c.user, *n)) {
            *err = denied();
            return std::nullopt;
        }
        return n;
    }

    static QByteArray unitBytes(DbWeb &w, const DbRevision &rev, const DbUnit &u)
    {
        return w.m_store->readBlob(rev.blobId, u.offset, u.size);
    }

    static HttpResponse units(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = readableFile(w, c, &e);
        if (!n)
            return e;
        const DbRevision rev = w.m_store->revision(n->id);
        QJsonArray list;
        QString version;
        for (const DbUnit &u : rev.units) {
            QJsonArray attrs;
            for (const DbAttr &a : u.attrs) {
                QJsonObject ao{{QStringLiteral("key"), int(a.key)}};
                putName(ao, QStringLiteral("value"), a.value);
                attrs.append(ao);
            }
            QJsonObject uo{{QStringLiteral("index"), u.index},
                           {QStringLiteral("framed"), u.framed},
                           {QStringLiteral("size"), u.size},
                           {QStringLiteral("fragments"), u.fragments},
                           {QStringLiteral("attributes"), attrs}};
            putName(uo, QStringLiteral("name"), u.name());
            list.append(uo);
            if (u.name() == "VERSION" && u.size > 0 && u.size < 1024 * 1024) {
                QByteArray raw = unitBytes(w, rev, u);
                if (u.framed) {
                    const codec::UnframeResult ur = codec::BlockFraming::unframe(raw);
                    raw = ur.ok ? ur.raw : QByteArray();
                }
                QByteArray printable;
                for (char ch : raw)
                    printable += (ch == '\n' || ch == '\t' || (uchar(ch) >= 0x20 && uchar(ch) != 0x7F)) ? ch : ' ';
                version = text(printable.left(65536)).simplified().isEmpty() ? QString() : text(printable.left(65536));
            }
        }
        QJsonObject o{{QStringLiteral("id"), idText(n->id)}, {QStringLiteral("rev"), rev.rev}, {QStringLiteral("units"), list}};
        o.insert(QStringLiteral("version_text"), version.isEmpty() ? QJsonValue::Null : QJsonValue(version));
        return json(200, o);
    }

    static HttpResponse unitRaw(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = readableFile(w, c, &e);
        if (!n)
            return e;
        const DbRevision rev = w.m_store->revision(n->id);
        const DbUnit *u = rev.unit(intParam(c.params.value(1), -1));
        if (!u)
            return error(404, "not_found", QStringLiteral("no such unit"), "CantGetFileUnitID");
        HttpResponse r = HttpResponse::text(200, unitBytes(w, rev, *u), "application/octet-stream");
        r.addHeader("X-OBCDB-Framed", u->framed ? "1" : "0");
        return r;
    }

    static HttpResponse thumbnail(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = readableFile(w, c, &e);
        if (!n)
            return e;
        const QString unitName = c.req.queryValue("unit").isEmpty() ? QStringLiteral("Icon") : c.req.queryValue("unit");
        const DbRevision rev = w.m_store->revision(n->id);
        const DbUnit *u = rev.unitByName(unitName.toUtf8());
        if (!u || u->size <= 0)
            return error(404, "not_found", QStringLiteral("no icon"));
        QByteArray raw = unitBytes(w, rev, *u);
        if (u->framed) {
            const codec::UnframeResult ur = codec::BlockFraming::unframe(raw);
            if (!ur.ok)
                return error(404, "not_found", QStringLiteral("icon not decodable"));
            raw = ur.raw;
        }
        const codec::ParseResult pr = codec::ElementStream::parse(raw);
        const auto icon = pr.ok ? codec::IconImage::decode(pr.root) : std::nullopt;
        if (!icon || icon->data.isEmpty())
            return error(404, "not_found", QStringLiteral("icon not decodable"));
        HttpResponse r = HttpResponse::text(200, icon->data, "image/jpeg");
        r.addHeader("Cache-Control", "private, max-age=60");
        return r;
    }

    static HttpResponse blob(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = readableFile(w, c, &e);
        if (!n)
            return e;
        // ST§8.3 export form: current header fields and full link lists.
        QString why;
        const QByteArray bytes = exportBlob(*w.m_store, n->id, &why);
        if (bytes.isEmpty())
            return error(500, "internal", QStringLiteral("cannot read the stored content: %1").arg(why));
        HttpResponse r = HttpResponse::text(200, bytes, "application/octet-stream");
        QByteArray fname = n->name;
        for (char &ch : fname)
            if (!(QChar::fromLatin1(ch).isLetterOrNumber() || ch == '_' || ch == '-' || ch == '.'))
                ch = '_';
        r.addHeader("Content-Disposition", "attachment; filename=\"" + fname + ".vdb\"");
        return r;
    }

    static HttpResponse revisions(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = readableFile(w, c, &e);
        if (!n)
            return e;
        QJsonArray a;
        for (const DbRevisionInfo &r : w.m_store->revisions(n->id))
            a.append(QJsonObject{{QStringLiteral("rev"), r.rev},
                                 {QStringLiteral("current"), r.current},
                                 {QStringLiteral("size"), r.size},
                                 {QStringLiteral("checksum"), QStringLiteral("0x%1").arg(r.checksum, 16, 16, QLatin1Char('0'))},
                                 {QStringLiteral("written"), iso(r.written)},
                                 {QStringLiteral("written_by"), userRef(w, r.writtenBy)},
                                 {QStringLiteral("module"), r.module}});
        return json(200, QJsonObject{{QStringLiteral("id"), idText(n->id)}, {QStringLiteral("revisions"), a}});
    }

    static HttpResponse restoreRevision(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        if (!n->isFile())
            return error(400, "bad_request", QStringLiteral("not a file"));
        if (!st.mayWrite(c.user, *n))
            return denied();
        const qint32 holder = w.m_server->sessions().lockHolder(n->id);
        if (holder)
            return error(423, "locked", QStringLiteral("the file is locked"), "AccessDenied");
        if (n->checkedOutBy && n->checkedOutBy != c.user)
            return error(423, "locked", QStringLiteral("checked out by another user"), "AccessDenied");
        const int rev = intParam(c.params.value(1), 0);
        bool found = false;
        for (const DbRevisionInfo &r : st.revisions(n->id))
            found |= r.rev == rev && !r.current;
        if (!found)
            return error(404, "not_found", QStringLiteral("no such earlier revision"));
        QString err;
        if (!st.restoreRevision(n->id, rev, c.user, QStringLiteral("obc-db-web"), &err))
            return error(500, "internal", QStringLiteral("cannot restore: %1").arg(err));
        w.m_server->dbEvent(n->id, {}, {}, 109);
        relayFile(w, n->id, 512);
        w.m_server->journal('c', QByteArray("File restored to revision ") + QByteArray::number(rev) + ": " + journalName(w, n->id),
                            n->id);
        return revisions(w, c);
    }

    static HttpResponse addons(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto n = nodeParam(w, c, &e);
        if (!n)
            return e;
        DbStore &st = *w.m_store;
        const auto t = st.hqlTable("sys_AddOn");
        if (!t)
            return error(404, "not_found", QStringLiteral("no add-on table"));
        const int dataCol = t->columnIndex("Data");
        if (c.req.method == "PUT") {
            if (!admin(w, c))
                return error(403, "admin_required", QStringLiteral("only administrators edit add-ons"));
            const QString xml = c.body.toObject().value(QStringLiteral("xml")).toString();
            for (const DbHqlRow &r : st.addOnRows(n->id)) {
                st.deleteHqlRow(t->id, r.rowId);
                w.m_server->dbEvent(t->id, {}, r.rowId, 15);
            }
            if (!xml.isEmpty()) {
                DbHqlRow row;
                row.tableId = t->id;
                row.rowId = GhUuid::createRandom();
                row.cells.resize(t->columns.size());
                DbCell sys;
                sys.isNull = false;
                sys.bytes = n->id.wire();
                row.cells[t->columnIndex("SystemID")] = sys;
                DbCell data;
                data.isNull = false;
                data.bytes = xml.toUtf8();
                row.cells[dataCol] = data;
                if (!st.insertHqlRow(row))
                    return error(500, "internal", QStringLiteral("cannot store the add-on"));
                w.m_server->dbEvent(t->id, {}, row.rowId, 13);
            }
        }
        QJsonArray rows;
        for (const DbHqlRow &r : st.addOnRows(n->id))
            rows.append(QJsonObject{{QStringLiteral("row"), idText(r.rowId)},
                                    {QStringLiteral("xml"), r.cells.value(dataCol).isNull ? QString() : text(r.cells.value(dataCol).bytes)}});
        return json(200, QJsonObject{{QStringLiteral("id"), idText(n->id)}, {QStringLiteral("addons"), rows}});
    }

    // --- search (WEB§3.4) ----------------------------------------------------------------------

    static HttpResponse search(DbWeb &w, DbWeb::Ctx &c)
    {
        DbStore &st = *w.m_store;
        const QString q = c.req.queryValue("q");
        QSet<int> types;
        for (const QString &t : c.req.queryValue("type").split(u',', Qt::SkipEmptyParts))
            types.insert(t.toInt());
        const GhUuid scope = parseId(c.req.queryValue("scope"));
        const bool sub = c.req.queryValue("sub") != QLatin1String("0");
        const int owner = intParam(c.req.queryValue("owner"), 0);
        const quint32 from = parseTime(c.req.queryValue("modified_from")), to = parseTime(c.req.queryValue("modified_to"));
        const qint64 minSize = c.req.queryValue("min_size").toLongLong(), maxSize = c.req.queryValue("max_size").toLongLong();
        const int keyword = intParam(c.req.queryValue("keyword"), 0);
        const int limit = std::clamp(intParam(c.req.queryValue("limit"), 200), 1, 5000);
        const int cursor = std::max(0, intParam(c.req.queryValue("cursor"), 0));
        QList<DbFileEntry> hits;
        if (!q.trimmed().isEmpty()) {
            hits = searchFiles(st, q.toUtf8());
        } else if (!types.isEmpty() || owner || keyword || from || to || minSize || maxSize || !scope.isNull()) {
            for (const DbSearchEntry &e : *st.searchIndex())
                hits.append(e.entry);
        }
        QSet<GhUuid> scopeSet;
        if (!scope.isNull()) {
            QList<GhUuid> queue{scope};
            while (!queue.isEmpty()) {
                const GhUuid f = queue.takeFirst();
                scopeSet.insert(f);
                if (sub)
                    for (const DbNode &k : st.children(f, 0))
                        queue.append(k.id);
            }
        }
        QJsonArray items;
        int total = 0;
        for (const DbFileEntry &fe : hits) {
            if (!types.isEmpty() && !types.contains(fe.node.type))
                continue;
            if (owner && fe.node.owner != owner)
                continue;
            if (from && fe.node.modified < from)
                continue;
            if (to && fe.node.modified > to)
                continue;
            if (minSize && fe.size < minSize)
                continue;
            if (maxSize && fe.size > maxSize)
                continue;
            if (keyword && !st.fileKeywords(fe.node.id).contains(keyword))
                continue;
            if (!scopeSet.isEmpty()) {
                bool in = false;
                for (const DbLink &l : st.linksOfFile(fe.node.id))
                    in |= scopeSet.contains(l.folder);
                if (!in)
                    continue;
            }
            if (total >= cursor && items.size() < limit) {
                QJsonObject o = nodeJson(w, c.user, st.node(fe.node.id), &fe);
                o.insert(QStringLiteral("folder"), text(st.pathName(st.linksOfFile(fe.node.id).value(0).folder).value_or(QByteArray())));
                items.append(o);
            }
            ++total;
        }
        QJsonObject o{{QStringLiteral("items"), items}, {QStringLiteral("total"), total}};
        o.insert(QStringLiteral("next"), cursor + items.size() < total ? QJsonValue(cursor + int(items.size())) : QJsonValue::Null);
        return json(200, o);
    }

    // --- users and groups (WEB§3.7, P§7) ------------------------------------------------------

    static QJsonObject userJson(DbWeb &w, const DbUser &u, const QHash<int, DbStore::LoginInfo> &logins)
    {
        QJsonObject o{{QStringLiteral("id"), u.id}};
        putName(o, QStringLiteral("nick"), u.nick);
        putName(o, QStringLiteral("full_name"), u.fullName);
        o.insert(QStringLiteral("group"), u.group);
        if (const auto g = w.m_store->group(u.group))
            putName(o, QStringLiteral("group_name"), g->name);
        o.insert(QStringLiteral("active"), u.active);
        o.insert(QStringLiteral("admin"), u.group == 1);
        o.insert(QStringLiteral("password"), u.pwState == 1 ? QStringLiteral("must_set")
                                             : u.pwHash.isEmpty() ? QStringLiteral("empty")
                                                                  : QStringLiteral("set"));
        o.insert(QStringLiteral("rights"), maskText(u.rights));
        const DbStore::LoginInfo li = logins.value(u.id);
        o.insert(QStringLiteral("last_login"), iso(li.lastLogin));
        o.insert(QStringLiteral("last_host"), li.lastHost.isEmpty() ? QJsonValue::Null : QJsonValue(li.lastHost));
        o.insert(QStringLiteral("sessions"), w.m_server->sessions().countForUser(u.id));
        return o;
    }

    static HttpResponse users(DbWeb &w, DbWeb::Ctx &)
    {
        const auto logins = w.m_store->loginInfo();
        QJsonArray a;
        for (const DbUser &u : w.m_store->users())
            a.append(userJson(w, u, logins));
        return json(200, QJsonObject{{QStringLiteral("users"), a}});
    }

    static std::optional<DbUser> userParam(DbWeb &w, DbWeb::Ctx &c, HttpResponse *err)
    {
        const auto u = w.m_store->user(intParam(c.params.value(0), -1));
        if (!u)
            *err = error(404, "not_found", QStringLiteral("no such user"), "CantGetUserID");
        return u;
    }

    static bool readUserFields(DbWeb &w, const QJsonObject &b, DbUser &u, HttpResponse *err)
    {
        if (b.contains(QStringLiteral("nick")))
            u.nick = utf8(b.value(QStringLiteral("nick")));
        if (b.contains(QStringLiteral("full_name")))
            u.fullName = utf8(b.value(QStringLiteral("full_name")));
        if (b.contains(QStringLiteral("group")))
            u.group = b.value(QStringLiteral("group")).toInt();
        if (b.contains(QStringLiteral("active")))
            u.active = b.value(QStringLiteral("active")).toBool();
        if (b.contains(QStringLiteral("rights"))) {
            int m = 0;
            if (!parseMask(b.value(QStringLiteral("rights")), &m)) {
                *err = error(400, "bad_request", QStringLiteral("rights must be a mask 0x0000-0x0FFF"));
                return false;
            }
            u.rights = m;
        } else if (b.value(QStringLiteral("inherit_group")).toBool()) {
            if (const auto g = w.m_store->group(u.group))
                u.rights = g->rights;
        }
        if (b.value(QStringLiteral("must_set_password")).toBool())
            u.pwState = 1;
        return true;
    }

    static HttpResponse addUser(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        DbUser u;
        u.id = b.value(QStringLiteral("id")).toInt(0);
        u.group = 0;
        u.rights = -1;
        HttpResponse err;
        if (!readUserFields(w, b, u, &err))
            return err;
        if (!w.m_store->group(u.group))
            return error(400, "bad_request", QStringLiteral("group: an existing group id"), "CantAddUser");
        if (u.rights < 0)
            u.rights = w.m_store->group(u.group)->rights; // the group's default for new members [Doc]
        const QByteArray pw = utf8(b.value(QStringLiteral("password")));
        if (pw.isEmpty() && !w.m_config.allowEmptyPasswords)
            u.pwState = 1;
        QString why;
        const int id = w.m_store->addUser(u, pw, &why, w.pbkdf2Iterations);
        if (!id)
            return error(409, "conflict", why, "CantAddUser");
        w.m_server->collectionChanged("UpdateInUserCollection", id, 0);
        w.m_server->journal('c', QByteArray("User added: ") + u.nick);
        return json(201, userJson(w, *w.m_store->user(id), w.m_store->loginInfo()));
    }

    static HttpResponse patchUser(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse err;
        auto u = userParam(w, c, &err);
        if (!u)
            return err;
        const QJsonObject b = c.body.toObject();
        const bool isAdmin = admin(w, c);
        if (!isAdmin) {
            // users may change their own full name only (P§13 SetUserFullName)
            if (u->id != c.user)
                return error(403, "admin_required", QStringLiteral("administrators only"));
            for (const QString &k : b.keys())
                if (k != QLatin1String("full_name"))
                    return error(403, "admin_required", QStringLiteral("only the full name can be changed"));
        }
        DbUser v = *u;
        if (!readUserFields(w, b, v, &err))
            return err;
        QString why;
        if (!w.m_store->updateUser(v, &why))
            return error(409, "conflict", why);
        w.m_server->collectionChanged("UpdateInUserCollection", v.id, 0);
        w.m_server->journal('c', QByteArray("User changed: ") + v.nick);
        return json(200, userJson(w, *w.m_store->user(v.id), w.m_store->loginInfo()));
    }

    static HttpResponse setPassword(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse err;
        auto u = userParam(w, c, &err);
        if (!u)
            return err;
        const QJsonObject b = c.body.toObject();
        const bool isAdmin = admin(w, c);
        if (!isAdmin) {
            if (u->id != c.user)
                return error(403, "admin_required", QStringLiteral("administrators only"));
            if (!w.m_store->verifyPassword(u->id, utf8(b.value(QStringLiteral("old_password"))), w.m_config.allowEmptyPasswords))
                return error(403, "access_denied", QStringLiteral("the current password is wrong"), "CantSetUserPassWord");
        }
        const QString mode = b.value(QStringLiteral("clear")).toString();
        if (isAdmin && (mode == QLatin1String("must_set") || mode == QLatin1String("empty"))) {
            if (mode == QLatin1String("empty") && !w.m_config.allowEmptyPasswords)
                return error(400, "bad_request", QStringLiteral("empty passwords are not allowed (server.allow_empty_passwords)"));
            w.m_store->clearPassword(u->id, mode == QLatin1String("empty") ? 2 : 1);
        } else {
            const QByteArray pw = utf8(b.value(QStringLiteral("password")));
            if (pw.size() < 1)
                return error(400, "bad_request", QStringLiteral("password must not be empty"), "CantSetUserPassWord");
            if (!w.m_store->setPassword(u->id, pw, w.pbkdf2Iterations))
                return error(500, "internal", QStringLiteral("cannot store the password"));
        }
        w.m_server->journal('c', QByteArray("Password changed: user ") + u->nick);
        return json(200, userJson(w, *w.m_store->user(u->id), w.m_store->loginInfo()));
    }

    static HttpResponse deleteUser(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse err;
        auto u = userParam(w, c, &err);
        if (!u)
            return err;
        const int newOwner = intParam(c.req.queryValue("new_owner"), 0);
        const int owned = w.m_store->nodesOwnedBy(u->id);
        if (owned && !newOwner && c.req.queryValue("keep_owner") != QLatin1String("1"))
            return json(409, QJsonObject{{QStringLiteral("error"),
                                          QJsonObject{{QStringLiteral("code"), QStringLiteral("conflict")},
                                                      {QStringLiteral("message"),
                                                       QStringLiteral("the user owns %1 node(s): give new_owner (or keep_owner=1)").arg(owned)}}},
                                         {QStringLiteral("owned"), owned}});
        QString why;
        if (!w.m_store->deleteUser(u->id, newOwner, &why))
            return error(409, "conflict", why, "CantDeleteUser");
        w.m_server->collectionChanged("UpdateInUserCollection", u->id, 1);
        w.m_server->journal('c', QByteArray("User deleted: ") + u->nick);
        return json(200, QJsonObject{{QStringLiteral("deleted"), u->id}, {QStringLiteral("reassigned"), newOwner ? owned : 0}});
    }

    static HttpResponse deleteUserSettings(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse err;
        auto u = userParam(w, c, &err);
        if (!u)
            return err;
        const int n = w.m_store->deleteUserSettings(u->id);
        if (n)
            if (const auto t = w.m_store->hqlTable("viz_UserSettings"))
                w.m_server->dbEvent(t->id, {}, {}, 15);
        return json(200, QJsonObject{{QStringLiteral("deleted"), n}});
    }

    static QJsonObject groupJson(DbWeb &w, const DbGroup &g)
    {
        int members = 0;
        QJsonArray ids;
        for (const DbUser &u : w.m_store->users())
            if (u.group == g.id) {
                ++members;
                ids.append(u.id);
            }
        QJsonObject o{{QStringLiteral("id"), g.id}};
        putName(o, QStringLiteral("name"), g.name);
        o.insert(QStringLiteral("active"), g.active);
        o.insert(QStringLiteral("rights"), maskText(g.rights));
        o.insert(QStringLiteral("members"), members);
        o.insert(QStringLiteral("member_ids"), ids);
        o.insert(QStringLiteral("builtin"), g.id == 1 || g.id == 9999);
        return o;
    }

    static HttpResponse groups(DbWeb &w, DbWeb::Ctx &)
    {
        QJsonArray a;
        for (const DbGroup &g : w.m_store->groups())
            a.append(groupJson(w, g));
        return json(200, QJsonObject{{QStringLiteral("groups"), a}});
    }

    static HttpResponse addGroup(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        const QByteArray name = utf8(b.value(QStringLiteral("name")));
        if (!validName(name))
            return error(400, "bad_request", QStringLiteral("invalid group name"), "CantAddGroup");
        for (const DbGroup &g : w.m_store->groups())
            if (text(g.name).toCaseFolded() == text(name).toCaseFolded())
                return error(409, "conflict", QStringLiteral("group name already in use"), "CantAddGroup");
        const int req = b.value(QStringLiteral("id")).toInt(0);
        if (req && w.m_store->group(req))
            return error(409, "conflict", QStringLiteral("group id already in use"), "CantAddGroup");
        if (req < 0 || req > 32767)
            return error(400, "bad_request", QStringLiteral("group id out of range"), "CantAddGroup");
        int rights = 0x0133;
        if (b.contains(QStringLiteral("rights")) && !parseMask(b.value(QStringLiteral("rights")), &rights))
            return error(400, "bad_request", QStringLiteral("rights must be a mask 0x0000-0x0FFF"));
        const int id = w.m_store->addGroup(req, name, rights, b.value(QStringLiteral("active")).toBool(true));
        if (!id)
            return error(500, "internal", QStringLiteral("cannot store the group"), "CantAddGroup");
        w.m_server->collectionChanged("UpdateInGroupCollection", id, 0);
        w.m_server->journal('c', QByteArray("Group added: ") + name);
        return json(201, groupJson(w, *w.m_store->group(id)));
    }

    static HttpResponse patchGroup(DbWeb &w, DbWeb::Ctx &c)
    {
        auto g = w.m_store->group(intParam(c.params.value(0), -1));
        if (!g)
            return error(404, "not_found", QStringLiteral("no such group"), "CantGetGroupID");
        const QJsonObject b = c.body.toObject();
        DbGroup v = *g;
        if (b.contains(QStringLiteral("name")))
            v.name = utf8(b.value(QStringLiteral("name")));
        if (b.contains(QStringLiteral("active")))
            v.active = b.value(QStringLiteral("active")).toBool();
        if (b.contains(QStringLiteral("rights")) && !parseMask(b.value(QStringLiteral("rights")), &v.rights))
            return error(400, "bad_request", QStringLiteral("rights must be a mask 0x0000-0x0FFF"));
        QString why;
        if (!w.m_store->updateGroup(v, &why))
            return error(409, "conflict", why);
        // members: the users that should be in this group (moving others in)
        if (b.contains(QStringLiteral("add_members")))
            for (const QJsonValue &m : b.value(QStringLiteral("add_members")).toArray())
                if (auto u = w.m_store->user(m.toInt()); u && u->group != v.id) {
                    DbUser x = *u;
                    x.group = v.id;
                    if (!w.m_store->updateUser(x, &why))
                        return error(409, "conflict", why);
                    w.m_server->collectionChanged("UpdateInUserCollection", x.id, 0);
                }
        w.m_server->collectionChanged("UpdateInGroupCollection", v.id, 0);
        w.m_server->journal('c', QByteArray("Group changed: ") + v.name);
        return json(200, groupJson(w, *w.m_store->group(v.id)));
    }

    static HttpResponse deleteGroup(DbWeb &w, DbWeb::Ctx &c)
    {
        auto g = w.m_store->group(intParam(c.params.value(0), -1));
        if (!g)
            return error(404, "not_found", QStringLiteral("no such group"), "CantGetGroupID");
        QString why;
        if (!w.m_store->deleteGroup(g->id, 0, &why)) // WEB§3.7: only when empty
            return error(409, "conflict", why, "CantDeleteGroup");
        w.m_server->collectionChanged("UpdateInGroupCollection", g->id, 1);
        w.m_server->journal('c', QByteArray("Group deleted: ") + g->name);
        return json(200, QJsonObject{{QStringLiteral("deleted"), g->id}});
    }

    // GET /rights/effective?user=&node= (WEB§3.7 calculator, P§7.3)
    static HttpResponse effective(DbWeb &w, DbWeb::Ctx &c)
    {
        DbStore &st = *w.m_store;
        const int uid = intParam(c.req.queryValue("user"), c.user);
        if (uid != c.user && !admin(w, c))
            return error(403, "admin_required", QStringLiteral("only administrators can ask for other users"));
        const auto u = st.user(uid);
        if (!u)
            return error(404, "not_found", QStringLiteral("no such user"));
        const DbNode n = st.node(parseId(c.req.queryValue("node")));
        if (!n.valid())
            return error(404, "not_found", QStringLiteral("no such node"));
        const int cls = st.accessClass(uid, n);
        const char *cn[] = {"U", "G", "W"};
        const bool isAdmin = st.isAdmin(uid);
        QJsonArray why;
        const QString who = text(u->nick);
        if (isAdmin)
            why.append(QStringLiteral("%1 is an administrator (group 1): every check passes.").arg(who));
        why.append(cls == 0 ? QStringLiteral("%1 owns the node: the U (owner) bits apply.").arg(who)
                   : cls == 1 ? QStringLiteral("The owner is in %1's group: the G (group) bits apply.").arg(who)
                              : QStringLiteral("%1 is neither the owner nor in the owner's group: the W (world) bits apply.").arg(who));
        const bool ar = (n.access >> (4 * cls)) & 1, aw = (n.access >> (4 * cls)) & 2, rw = (u->rights >> (4 * cls)) & 2;
        why.append(QStringLiteral("Node access %1: %2 read %3, write %4.")
                       .arg(maskText(n.access), QLatin1String(cn[cls]), ar ? QStringLiteral("yes") : QStringLiteral("no"),
                            aw ? QStringLiteral("yes") : QStringLiteral("no")));
        why.append(QStringLiteral("User rights %1: %2 write %3.")
                       .arg(maskText(u->rights), QLatin1String(cn[cls]), rw ? QStringLiteral("yes") : QStringLiteral("no")));
        if (n.isContainer())
            why.append(QStringLiteral("Creating inside needs user rights U write (%1) and write access to the folder.")
                           .arg((u->rights & 2) ? QStringLiteral("yes") : QStringLiteral("no")));
        QJsonObject o{{QStringLiteral("user"), uid},
                      {QStringLiteral("node"), idText(n.id)},
                      {QStringLiteral("class"), QLatin1String(cn[cls])},
                      {QStringLiteral("admin"), isAdmin},
                      {QStringLiteral("read"), st.mayRead(uid, n)},
                      {QStringLiteral("write"), st.mayWrite(uid, n)},
                      {QStringLiteral("owner_or_admin"), st.ownerOrAdmin(uid, n)},
                      {QStringLiteral("access"), maskText(n.access)},
                      {QStringLiteral("rights"), maskText(u->rights)},
                      {QStringLiteral("explanation"), why}};
        if (n.isContainer())
            o.insert(QStringLiteral("create"), st.mayCreateIn(uid, n));
        return json(200, o);
    }

    // --- keywords and types (WEB§3.8) ----------------------------------------------------------

    static HttpResponse keywords(DbWeb &w, DbWeb::Ctx &)
    {
        const auto usage = w.m_store->keywordUsage();
        QJsonArray a;
        for (const DbKeyword &k : w.m_store->keywords()) {
            QJsonObject o{{QStringLiteral("id"), k.id}, {QStringLiteral("files"), usage.value(k.id)}};
            putName(o, QStringLiteral("text"), k.text);
            a.append(o);
        }
        return json(200, QJsonObject{{QStringLiteral("keywords"), a}});
    }

    static HttpResponse keywordFiles(DbWeb &w, DbWeb::Ctx &c)
    {
        const int id = intParam(c.params.value(0), -1);
        if (!w.m_store->keyword(id))
            return error(404, "not_found", QStringLiteral("no such keyword"), "CantGetKeyword");
        QJsonArray a;
        for (const GhUuid &f : w.m_store->filesWithKeyword(id)) {
            const DbNode n = w.m_store->node(f);
            if (n.valid())
                a.append(nodeJson(w, c.user, n));
        }
        return json(200, QJsonObject{{QStringLiteral("items"), a}});
    }

    static HttpResponse addKeyword(DbWeb &w, DbWeb::Ctx &c)
    {
        const QByteArray t = utf8(c.body.toObject().value(QStringLiteral("text")));
        if (t.isEmpty() || t.size() > 255)
            return error(400, "bad_request", QStringLiteral("invalid keyword"), "CantAddKeyword");
        if (w.m_store->keywordByText(t))
            return error(409, "conflict", QStringLiteral("keyword already exists"), "CantAddKeyword");
        const int id = w.m_store->addKeyword(t);
        if (!id)
            return error(500, "internal", QStringLiteral("cannot add the keyword"), "CantAddKeyword");
        w.m_server->collectionChanged("UpdateInKeywordCollection", id, 0);
        QJsonObject o{{QStringLiteral("id"), id}, {QStringLiteral("files"), 0}};
        putName(o, QStringLiteral("text"), t);
        return json(201, o);
    }

    static HttpResponse patchKeyword(DbWeb &w, DbWeb::Ctx &c)
    {
        const int id = intParam(c.params.value(0), -1);
        if (!w.m_store->keyword(id))
            return error(404, "not_found", QStringLiteral("no such keyword"), "CantGetKeyword");
        const QByteArray t = utf8(c.body.toObject().value(QStringLiteral("text")));
        if (t.isEmpty() || t.size() > 255)
            return error(400, "bad_request", QStringLiteral("invalid keyword"), "CantSetKeyword");
        if (const auto other = w.m_store->keywordByText(t); other && other->id != id)
            return error(409, "conflict", QStringLiteral("keyword already exists"), "CantSetKeyword");
        if (!w.m_store->setKeyword(id, t))
            return error(500, "internal", QStringLiteral("cannot rename"), "CantSetKeyword");
        w.m_server->collectionChanged("UpdateInKeywordCollection", id, 0);
        QJsonObject o{{QStringLiteral("id"), id}};
        putName(o, QStringLiteral("text"), t);
        return json(200, o);
    }

    static HttpResponse deleteKeyword(DbWeb &w, DbWeb::Ctx &c)
    {
        const int id = intParam(c.params.value(0), -1);
        if (!w.m_store->keyword(id))
            return error(404, "not_found", QStringLiteral("no such keyword"), "CantGetKeyword");
        const int used = w.m_store->keywordUsage().value(id);
        const bool force = c.req.queryValue("force") == QLatin1String("1");
        if (used && !force)
            return error(409, "conflict", QStringLiteral("the keyword is used by %1 file(s)").arg(used), "CantDeleteKeyword");
        const QList<GhUuid> files = w.m_store->filesWithKeyword(id);
        if (!w.m_store->deleteKeyword(id))
            return error(500, "internal", QStringLiteral("cannot delete"), "CantDeleteKeyword");
        for (const GhUuid &f : files)
            w.m_server->dbEvent(f, {}, {}, 117);
        w.m_server->collectionChanged("UpdateInKeywordCollection", id, 1);
        return json(200, QJsonObject{{QStringLiteral("deleted"), id}, {QStringLiteral("removed_from"), used}});
    }

    static HttpResponse types(DbWeb &w, DbWeb::Ctx &)
    {
        const DbStats s = w.m_store->stats();
        QJsonArray a;
        for (const DbObjectType &t : w.m_store->objectTypes())
            a.append(QJsonObject{{QStringLiteral("id"), t.id},
                                 {QStringLiteral("name"), QString::fromLatin1(t.name)},
                                 {QStringLiteral("files"), s.perType.value(t.id).first},
                                 {QStringLiteral("bytes"), s.perType.value(t.id).second},
                                 {QStringLiteral("default_folder"), idText(t.defaultFolder)}});
        return json(200, QJsonObject{{QStringLiteral("types"), a}});
    }

    static HttpResponse addType(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        const int id = b.value(QStringLiteral("id")).toInt(0);
        const QByteArray name = b.value(QStringLiteral("name")).toString().toLatin1();
        static const QRegularExpression ok(QStringLiteral("^[A-Z0-9_]{1,64}$"));
        if (id < 3 || id > 32767 || !ok.match(QString::fromLatin1(name)).hasMatch())
            return error(400, "bad_request", QStringLiteral("id 3-32767 and an upper-case name (A-Z 0-9 _)"));
        if (w.m_store->objectType(id))
            return error(409, "conflict", QStringLiteral("type id already in use"));
        for (const DbObjectType &t : w.m_store->objectTypes())
            if (t.name == name)
                return error(409, "conflict", QStringLiteral("type name already in use"));
        if (!w.m_store->addObjectType(id, name, 0))
            return error(500, "internal", QStringLiteral("cannot add the type"));
        w.m_server->collectionChanged("UpdateInObjectTypeCollection", id, 0);
        return json(201, QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("name"), QString::fromLatin1(name)}});
    }

    // --- sessions (WEB§3.5) -----------------------------------------------------------------------

    static HttpResponse sessions(DbWeb &w, DbWeb::Ctx &)
    {
        const qint64 now = nowMs();
        QJsonArray a;
        for (const auto &s : w.m_server->sessions().all()) {
            QJsonArray locks;
            for (const GhUuid &f : w.m_server->sessions().locksOf(s->id)) {
                QJsonObject lo{{QStringLiteral("id"), idText(f)}, {QStringLiteral("path"), text(w.m_store->pathName(f).value_or(QByteArray()))}};
                locks.append(lo);
            }
            int open = 0;
            {
                std::lock_guard g(s->lock);
                open = int(s->open.size());
            }
            const bool orphaned = s->connId == 0;
            QJsonObject o{{QStringLiteral("id"), QStringLiteral("0x%1").arg(quint32(s->id), 8, 16, QLatin1Char('0'))},
                          {QStringLiteral("user"), userRef(w, s->userId)},
                          {QStringLiteral("host"), text(s->host)},
                          {QStringLiteral("peer"), s->peer.toString()},
                          {QStringLiteral("module"), text(s->module)},
                          {QStringLiteral("kind"), moduleKind(*s)},
                          {QStringLiteral("flags"), QStringLiteral("0x%1").arg(s->flags, 0, 16)},
                          {QStringLiteral("login_time"), iso(s->loginTime)},
                          {QStringLiteral("last_activity"), iso(s->lastActivity.load())},
                          {QStringLiteral("open_files"), open},
                          {QStringLiteral("locks"), locks},
                          {QStringLiteral("state"), orphaned ? QStringLiteral("orphaned") : QStringLiteral("connected")},
                          {QStringLiteral("callbacks"), s->callbacks},
                          {QStringLiteral("mask"), QStringLiteral("0x%1").arg(s->mask, 2, 16, QLatin1Char('0'))}};
            if (orphaned)
                o.insert(QStringLiteral("expires_in_s"),
                         std::max<qint64>(0, (s->orphanedAt + qint64(w.m_config.orphanTimeout) * 1000 - now) / 1000));
            a.append(o);
        }
        static const char *modes[] = {"none", "max", "no_new", "admins_only"};
        return json(200, QJsonObject{{QStringLiteral("sessions"), a},
                                     {QStringLiteral("limit"), QJsonObject{{QStringLiteral("mode"), QLatin1String(modes[std::clamp(w.m_server->sessionLimitMode(), 0, 3)])},
                                                                           {QStringLiteral("max"), w.m_server->sessionLimitN()}}}});
    }

    static qint32 sessionParam(const QString &t)
    {
        bool ok = false;
        const qint64 v = t.startsWith(QLatin1String("0x")) ? t.mid(2).toLongLong(&ok, 16) : t.toLongLong(&ok);
        return ok ? qint32(quint32(v)) : 0;
    }

    static HttpResponse disconnectSession(DbWeb &w, DbWeb::Ctx &c)
    {
        const qint32 id = sessionParam(c.params.value(0));
        if (!w.m_server->disconnectSession(id))
            return error(404, "not_found", QStringLiteral("no such session"));
        w.m_server->journal('w', QByteArray("Session disconnected in the web interface by ") + nick(w, c.user));
        return json(200, QJsonObject{{QStringLiteral("disconnected"), c.params.value(0)}});
    }

    static HttpResponse endSession(DbWeb &w, DbWeb::Ctx &c)
    {
        const qint32 id = sessionParam(c.params.value(0));
        const QList<GhUuid> locks = w.m_server->sessions().locksOf(id);
        if (!w.m_server->endSessionNow(id))
            return error(404, "not_found", QStringLiteral("no such session"));
        QJsonArray released;
        for (const GhUuid &f : locks) {
            released.append(idText(f));
            relayFile(w, f, 1);
        }
        w.m_server->journal('w', QByteArray("Session ended in the web interface by ") + nick(w, c.user) + " ("
                                     + QByteArray::number(locks.size()) + " lock(s) released)");
        return json(200, QJsonObject{{QStringLiteral("ended"), c.params.value(0)}, {QStringLiteral("released_locks"), released}});
    }

    static HttpResponse messages(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        const QByteArray msg = utf8(b.value(QStringLiteral("text")));
        const QString to = b.value(QStringLiteral("to")).toString(QStringLiteral("all"));
        if (msg.isEmpty())
            return error(400, "bad_request", QStringLiteral("text is required"));
        QSet<int> users;
        if (to.startsWith(QLatin1String("user:"))) {
            users.insert(to.mid(5).toInt());
        } else if (to.startsWith(QLatin1String("group:"))) {
            for (const DbUser &u : w.m_store->users())
                if (u.group == to.mid(6).toInt())
                    users.insert(u.id);
            if (users.isEmpty())
                return json(200, QJsonObject{{QStringLiteral("sent"), 0}});
        } else if (to != QLatin1String("all")) {
            return error(400, "bad_request", QStringLiteral("to: all | user:N | group:N"));
        }
        const int n = w.m_server->serverMessage(nick(w, c.user), msg, users);
        return json(200, QJsonObject{{QStringLiteral("sent"), n}});
    }

    static HttpResponse putLimit(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        const QString mode = b.value(QStringLiteral("mode")).toString();
        const int max = b.value(QStringLiteral("max")).toInt(0);
        const int m = mode == QLatin1String("none") ? 0 : mode == QLatin1String("max") ? 1 : mode == QLatin1String("no_new") ? 2
                      : mode == QLatin1String("admins_only") ? 3 : -1;
        if (m < 0 || (m == 1 && max < 1))
            return error(400, "bad_request", QStringLiteral("mode: none | max (with max >= 1) | no_new | admins_only"));
        w.m_server->setSessionLimit(m, max);
        w.m_server->journal('c', QByteArray("Session limit set to ") + mode.toUtf8() + (m == 1 ? " " + QByteArray::number(max) : QByteArray()));
        return sessions(w, c);
    }

    // --- journal (WEB§3.6, ST§7) ---------------------------------------------------------------

    static DbJournalFilter journalFilter(const HttpRequest &r)
    {
        DbJournalFilter f;
        f.from = parseTime(r.queryValue("from"));
        f.to = parseTime(r.queryValue("to"));
        const QString lv = r.queryValue("level");
        f.level = lv == QLatin1String("error") ? 2 : lv == QLatin1String("warning") ? 1 : lv == QLatin1String("info") ? 0
                  : lv.isEmpty() ? -1 : intParam(lv, -1);
        f.application = parseId(r.queryValue("app"));
        f.object = parseId(r.queryValue("object"));
        f.contains = r.queryValue("q");
        f.notContains = r.queryValue("not");
        f.before = r.queryValue("cursor").toLongLong();
        f.limit = std::clamp(intParam(r.queryValue("limit"), 200), 1, 5000);
        return f;
    }

    static QHash<GhUuid, QString> applicationNames(DbWeb &w)
    {
        QHash<GhUuid, QString> names{{DbStore::serverApplicationId(), QStringLiteral("OBC Database")}};
        if (const auto t = w.m_store->hqlTable("sys_Application")) {
            const int ic = t->columnIndex("ApplicationID"), nc = t->columnIndex("Name");
            for (const DbHqlRow &r : w.m_store->hqlRows(t->id))
                if (!r.cells.value(ic).isNull)
                    names.insert(GhUuid::fromWire(r.cells.value(ic).bytes), text(r.cells.value(nc).bytes));
        }
        return names;
    }

    static QJsonObject journalJson(DbWeb &w, const DbJournalEntry &e, const QHash<GhUuid, QString> &apps)
    {
        QJsonObject o{{QStringLiteral("seq"), e.seq},
                      {QStringLiteral("row_id"), idText(e.rowId)},
                      {QStringLiteral("date"), iso(e.date)},
                      {QStringLiteral("level"), e.level},
                      {QStringLiteral("level_name"), QLatin1String(levelName(e.level))},
                      {QStringLiteral("application"), idText(e.application)},
                      {QStringLiteral("application_name"), apps.value(e.application, idText(e.application))},
                      {QStringLiteral("object"), idText(e.systemId)},
                      {QStringLiteral("text"), text(e.data)}};
        if (!e.systemId.isNull() && w.m_store->node(e.systemId).valid())
            o.insert(QStringLiteral("object_path"), text(w.m_store->pathName(e.systemId).value_or(QByteArray())));
        return o;
    }

    static HttpResponse journal(DbWeb &w, DbWeb::Ctx &c)
    {
        const DbJournalFilter f = journalFilter(c.req);
        const auto apps = applicationNames(w);
        QJsonArray a;
        const QList<DbJournalEntry> rows = w.m_store->journalEntries(f);
        for (const DbJournalEntry &e : rows)
            a.append(journalJson(w, e, apps));
        QJsonObject o{{QStringLiteral("rows"), a}};
        o.insert(QStringLiteral("next"), rows.size() >= f.limit && !rows.isEmpty() ? QJsonValue(QString::number(rows.last().seq)) : QJsonValue::Null);
        return json(200, o);
    }

    static HttpResponse deleteJournal(DbWeb &w, DbWeb::Ctx &c)
    {
        DbJournalFilter f = journalFilter(c.req);
        const bool any = f.from || f.to || f.level >= 0 || !f.application.isNull() || !f.object.isNull() || !f.contains.isEmpty()
                         || !f.notContains.isEmpty();
        if (!any && c.req.queryValue("all") != QLatin1String("1"))
            return error(400, "bad_request", QStringLiteral("give a filter, or all=1 to delete every row"));
        f.before = 0;
        const int n = w.m_store->deleteJournal(f);
        w.m_server->journal('w', QByteArray("Journal rows deleted by ") + nick(w, c.user) + ": " + QByteArray::number(n));
        return json(200, QJsonObject{{QStringLiteral("deleted"), n}});
    }

    static HttpResponse exportJournal(DbWeb &w, DbWeb::Ctx &c)
    {
        DbJournalFilter f = journalFilter(c.req);
        f.limit = std::clamp(intParam(c.req.queryValue("limit"), 100000), 1, 1000000);
        const auto apps = applicationNames(w);
        const bool csv = c.req.queryValue("format") == QLatin1String("csv");
        QByteArray out;
        if (csv)
            out = "date,level,application,object,text\r\n";
        auto q = [](QString s) { return u'"' + s.replace(u'"', QStringLiteral("\"\"")) + u'"'; };
        for (const DbJournalEntry &e : w.m_store->journalEntries(f)) {
            const QJsonObject o = journalJson(w, e, apps);
            if (csv)
                out += (q(o.value(QStringLiteral("date")).toString()) + u',' + q(o.value(QStringLiteral("level_name")).toString()) + u','
                        + q(o.value(QStringLiteral("application_name")).toString()) + u',' + q(o.value(QStringLiteral("object")).toString())
                        + u',' + q(o.value(QStringLiteral("text")).toString()))
                           .toUtf8()
                       + "\r\n";
            else
                out += QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
        }
        HttpResponse r = HttpResponse::text(200, out, csv ? "text/csv; charset=utf-8" : "application/x-ndjson; charset=utf-8");
        r.addHeader("Content-Disposition", csv ? "attachment; filename=\"journal.csv\"" : "attachment; filename=\"journal.jsonl\"");
        return r;
    }

    // --- log (WEB§3.6, D§5) ------------------------------------------------------------------------

    static QString logDir(DbWeb &w)
    {
        const QString f = w.m_config.absoluteLogFile();
        return f == QLatin1String("-") || f == QLatin1String("journal") ? QString() : QFileInfo(f).absolutePath();
    }

    static HttpResponse log(DbWeb &w, DbWeb::Ctx &c)
    {
        const QString path = w.m_config.absoluteLogFile();
        const int lines = std::clamp(intParam(c.req.queryValue("lines"), 500), 1, 20000);
        const QString level = c.req.queryValue("level").toUpper();
        static const QStringList order = {"ERROR", "WARN", "INFO", "DEBUG"};
        const int minRank = level.isEmpty() ? 3 : int(order.indexOf(level.startsWith(QLatin1String("WARN")) ? QStringLiteral("WARN") : level));
        QFile f(path);
        QJsonArray a;
        if (f.open(QIODevice::ReadOnly)) {
            const qint64 tail = 4 * 1024 * 1024;
            if (f.size() > tail)
                f.seek(f.size() - tail);
            QList<QByteArray> all = f.readAll().split('\n');
            QStringList picked;
            for (int i = int(all.size()) - 1; i >= 0 && picked.size() < lines; --i) {
                const QString l = text(all[i]);
                if (l.isEmpty())
                    continue;
                const QString lv = l.section(u' ', 1, 1).trimmed();
                const int rank = int(order.indexOf(lv));
                if (minRank >= 0 && rank > minRank)
                    continue;
                picked.prepend(l);
            }
            for (const QString &l : picked)
                a.append(l);
        }
        return json(200, QJsonObject{{QStringLiteral("file"), QFileInfo(path).fileName()}, {QStringLiteral("lines"), a}});
    }

    static HttpResponse logFiles(DbWeb &w, DbWeb::Ctx &)
    {
        QJsonArray a;
        const QString dir = logDir(w);
        if (!dir.isEmpty()) {
            const QString base = QFileInfo(w.m_config.absoluteLogFile()).fileName();
            for (const QFileInfo &fi : QDir(dir).entryInfoList({base + QStringLiteral("*")}, QDir::Files, QDir::Name))
                a.append(QJsonObject{{QStringLiteral("name"), fi.fileName()},
                                     {QStringLiteral("size"), fi.size()},
                                     {QStringLiteral("modified"), iso(quint32(fi.lastModified().toSecsSinceEpoch()))}});
        }
        return json(200, QJsonObject{{QStringLiteral("files"), a}});
    }

    static HttpResponse logFile(DbWeb &w, DbWeb::Ctx &c)
    {
        const QString name = c.params.value(0);
        const QString base = QFileInfo(w.m_config.absoluteLogFile()).fileName();
        static const QRegularExpression rotated(QStringLiteral("^\\.[0-9]{1,3}$"));
        if (logDir(w).isEmpty() || !(name == base || (name.startsWith(base) && rotated.match(name.mid(base.size())).hasMatch())))
            return error(404, "not_found", QStringLiteral("no such log file"));
        QFile f(logDir(w) + u'/' + name);
        if (!f.open(QIODevice::ReadOnly))
            return error(404, "not_found", QStringLiteral("no such log file"));
        HttpResponse r = HttpResponse::text(200, f.readAll(), "text/plain; charset=utf-8");
        r.addHeader("Content-Disposition", "attachment; filename=\"" + name.toUtf8() + '"');
        return r;
    }

    // --- settings and control (WEB§3.10) --------------------------------------------------------------

    static HttpResponse getConfig(DbWeb &w, DbWeb::Ctx &)
    {
        const auto raw = DbConfig::rawValues(w.m_config.dataDir);
        QJsonArray keys;
        for (const DbConfig::Key &k : DbConfig::keys()) {
            const QString key = QString::fromLatin1(k.key);
            keys.append(QJsonObject{{QStringLiteral("key"), key},
                                    {QStringLiteral("value"), raw.value(key)},
                                    {QStringLiteral("default"), QString::fromLatin1(k.def)},
                                    {QStringLiteral("restart"), k.restart},
                                    {QStringLiteral("kind"), QString::fromLatin1(k.kind)},
                                    {QStringLiteral("help"), QString::fromLatin1(k.help)}});
        }
        QJsonArray unknown;
        for (auto it = raw.cbegin(); it != raw.cend(); ++it)
            if (!DbConfig::findKey(it.key()))
                unknown.append(it.key());
        return json(200, QJsonObject{{QStringLiteral("keys"), keys},
                                     {QStringLiteral("unknown"), unknown},
                                     {QStringLiteral("file"), w.m_config.dataDir + QStringLiteral("/obc-db.conf")}});
    }

    static HttpResponse patchConfig(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        QMap<QString, QString> values;
        for (auto it = b.begin(); it != b.end(); ++it) {
            QString key = it.key();
            key.replace(u'.', u'/');
            const QJsonValue v = it.value();
            values.insert(key, v.isBool() ? (v.toBool() ? QStringLiteral("true") : QStringLiteral("false"))
                               : v.isDouble() ? QString::number(v.toInteger())
                                              : v.toString());
        }
        if (values.isEmpty())
            return error(400, "bad_request", QStringLiteral("no keys"));
        const auto before = DbConfig::rawValues(w.m_config.dataDir);
        QString why;
        if (!DbConfig::writeValues(w.m_config.dataDir, values, &why))
            return error(400, "bad_request", why);
        QJsonArray changed, restart;
        QStringList journalKeys;
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            if (before.value(it.key()) == it.value())
                continue;
            changed.append(it.key());
            journalKeys << it.key();
            if (DbConfig::findKey(it.key())->restart)
                restart.append(it.key());
            // live keys (D§3)
            if (it.key() == QLatin1String("storage/min_free_mb"))
                w.m_store->setMinFreeMb(it.value().toInt());
        }
        if (!journalKeys.isEmpty())
            w.m_server->journal('c', QByteArray("Configuration changed by ") + nick(w, c.user) + ": " + journalKeys.join(u',').toUtf8());
        qCInfo(lcDbHttp).noquote() << "configuration changed:" << journalKeys.join(u',');
        return json(200, QJsonObject{{QStringLiteral("changed"), changed}, {QStringLiteral("restart_required"), restart}});
    }

    static HttpResponse control(DbWeb &w, DbWeb::Ctx &c, bool restart)
    {
        if (!w.controlHandler)
            return error(501, "not_implemented", QStringLiteral("this server cannot be controlled from the web"));
        qCInfo(lcDbHttp).noquote() << (restart ? "restart" : "stop") << "requested in the web interface by" << text(nick(w, c.user));
        w.m_server->journal('w', QByteArray(restart ? "Restart" : "Stop") + " requested in the web interface by " + nick(w, c.user));
        auto h = w.controlHandler;
        QMetaObject::invokeMethod(&w, [h, restart] { h(restart); }, Qt::QueuedConnection);
        return json(202, QJsonObject{{QStringLiteral("accepted"), true}, {QStringLiteral("restart"), restart}});
    }

    static HttpResponse about(DbWeb &w, DbWeb::Ctx &)
    {
        return json(200, QJsonObject{
            {QStringLiteral("product"), QStringLiteral("OBC Database")},
            {QStringLiteral("suite"), QStringLiteral("Integra OBC")},
            {QStringLiteral("version"), QStringLiteral(OBC_DB_VERSION)},
            {QStringLiteral("protocol"), QStringLiteral("Graphic Hub 3.1.1 compatible (CORBA/GIOP 1.2)")},
            {QStringLiteral("build"), QStringLiteral(__DATE__ " " __TIME__)},
            {QStringLiteral("compiler"),
#if defined(__clang__)
             QStringLiteral("clang " __clang_version__)
#elif defined(__GNUC__)
             QStringLiteral("gcc " __VERSION__)
#else
             QStringLiteral("unknown")
#endif
            },
            {QStringLiteral("qt"), QString::fromLatin1(qVersion())},
            {QStringLiteral("sqlite"), w.m_store->sqliteVersion()},
            {QStringLiteral("os"), QSysInfo::prettyProductName()},
            {QStringLiteral("third_party"), QJsonArray{
                QStringLiteral("Qt 6 (LGPL-3.0): Core, Network, Sql"),
                QStringLiteral("SQLite (public domain)"),
                QStringLiteral("Integra OBC: own code; specifications in specs/db"),
            }},
        });
    }

    // --- API tokens (WEB§4.1) -----------------------------------------------------------------------

    static QJsonObject tokenJson(DbWeb &w, const DbToken &t)
    {
        return QJsonObject{{QStringLiteral("id"), t.id},
                           {QStringLiteral("user"), userRef(w, t.user)},
                           {QStringLiteral("label"), t.label},
                           {QStringLiteral("created"), iso(t.created)},
                           {QStringLiteral("expires"), iso(t.expires)}};
    }

    static HttpResponse tokens(DbWeb &w, DbWeb::Ctx &c)
    {
        const bool all = c.req.queryValue("all") == QLatin1String("1") && admin(w, c);
        QJsonArray a;
        for (const DbToken &t : w.m_store->tokens(all ? 0 : c.user))
            a.append(tokenJson(w, t));
        return json(200, QJsonObject{{QStringLiteral("tokens"), a}});
    }

    static HttpResponse addToken(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        const int days = b.value(QStringLiteral("expires_days")).toInt(0);
        DbToken t;
        const QString secret = w.m_store->createToken(c.user, b.value(QStringLiteral("label")).toString(),
                                                      days > 0 ? nowSecs() + quint32(days) * 86400u : 0, &t);
        if (secret.isEmpty())
            return error(500, "internal", QStringLiteral("cannot create the token"));
        QJsonObject o = tokenJson(w, t);
        o.insert(QStringLiteral("token"), secret); // shown once
        return json(201, o);
    }

    static HttpResponse deleteToken(DbWeb &w, DbWeb::Ctx &c)
    {
        if (!w.m_store->deleteToken(c.params.value(0), admin(w, c) ? 0 : c.user))
            return error(404, "not_found", QStringLiteral("no such token"));
        w.m_http->closeStreams([id = QByteArray("bearer:") + c.params.value(0).toLatin1()](const QByteArray &k) { return k == id; });
        return json(200, QJsonObject{{QStringLiteral("deleted"), c.params.value(0)}});
    }

    // --- events (WEB§2) ---------------------------------------------------------------------------

    static HttpResponse events(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse r;
        r.contentType = "text/event-stream; charset=utf-8";
        r.stream = true;
        r.streamKey = c.token;
        r.addHeader("X-Accel-Buffering", "no");
        int hs = 200;
        r.body = "retry: 3000\nevent: hello\ndata: " + QJsonDocument(w.healthJson(&hs)).toJson(QJsonDocument::Compact) + "\n\n";
        return r;
    }


    // --- jobs (WEB§5): import, export, backup, restore, check ------------------------------------------

    static HttpResponse startJob(DbWeb &w, DbWeb::Ctx &c, const QString &kind, const QString &title, DbJobs::Work work)
    {
        const QString id = w.m_server->jobs().start(kind, c.user, title, std::move(work));
        qCInfo(lcDbHttp).noquote() << "job" << id << kind << "started by" << text(nick(w, c.user));
        return json(202, QJsonObject{{QStringLiteral("job"), id}, {QStringLiteral("url"), QStringLiteral("/api/v1/jobs/") + id}});
    }

    static std::shared_ptr<DbJob> jobParam(DbWeb &w, DbWeb::Ctx &c, HttpResponse *err)
    {
        const auto j = w.m_server->jobs().job(c.params.value(0));
        if (!j || (j->user != c.user && !admin(w, c))) {
            *err = error(404, "not_found", QStringLiteral("no such job"));
            return {};
        }
        return j;
    }

    static HttpResponse getJob(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto j = jobParam(w, c, &e);
        return j ? json(200, j->json()) : e;
    }

    static HttpResponse listJobs(DbWeb &w, DbWeb::Ctx &c)
    {
        QJsonArray a;
        for (const auto &j : w.m_server->jobs().all())
            if (j->user == c.user || admin(w, c))
                a.append(j->json());
        return json(200, QJsonObject{{QStringLiteral("jobs"), a}});
    }

    static HttpResponse cancelJob(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto j = jobParam(w, c, &e);
        if (!j)
            return e;
        if (!w.m_server->jobs().cancel(j->id))
            return error(409, "conflict", QStringLiteral("the job has finished"));
        return json(200, j->json());
    }

    static HttpResponse jobDownload(DbWeb &w, DbWeb::Ctx &c)
    {
        HttpResponse e;
        const auto j = jobParam(w, c, &e);
        if (!j)
            return e;
        if (j->state() != QLatin1String("done") || j->downloadPath().isEmpty())
            return error(404, "not_found", QStringLiteral("this job has nothing to download"));
        QFile f(j->downloadPath());
        if (!f.open(QIODevice::ReadOnly))
            return error(410, "gone", QStringLiteral("the file is gone"));
        HttpResponse r = HttpResponse::text(200, f.readAll(), j->downloadType());
        QByteArray fname = j->downloadName().toUtf8();
        for (char &ch : fname)
            if (!(QChar::fromLatin1(ch).isLetterOrNumber() || ch == '_' || ch == '-' || ch == '.'))
                ch = '_';
        r.addHeader("Content-Disposition", "attachment; filename=\"" + fname + '"');
        return r;
    }

    // Viz sessions refresh what an import or restore changed (README D10 relays).
    static void announceFiles(DbServer *srv, DbStore *st, const QList<GhUuid> &files, const GhUuid &extraFolder = {})
    {
        QSet<GhUuid> folders;
        if (!extraFolder.isNull())
            folders.insert(extraFolder);
        for (const GhUuid &f : files)
            for (const DbLink &l : st->linksOfFile(f)) {
                srv->dbEvent(l.folder, f, {}, 106);
                folders.insert(l.folder);
            }
        for (const GhUuid &folder : std::as_const(folders)) {
            gh::CdrWriter c;
            c.writeStringBytes(folder.toCallbackHex().toLatin1());
            c.writeI32(256 | 1024);
            srv->broadcast(Notify::Folder, QStringLiteral("UpdateInFolder"), c.data());
        }
    }

    static QJsonObject checkJson(const DbCheckReport &r)
    {
        auto kindOf = [](const QString &t) {
            if (t.contains(QLatin1String("blob")))
                return QStringLiteral("blobs");
            if (t.contains(QLatin1String("unit")))
                return QStringLiteral("units");
            if (t.contains(QLatin1String("checksum")))
                return QStringLiteral("checksums");
            if (t.contains(QLatin1String("link")))
                return QStringLiteral("links");
            if (t.contains(QLatin1String("revision")))
                return QStringLiteral("revisions");
            if (t.contains(QLatin1String("keyword")))
                return QStringLiteral("keywords");
            if (t.contains(QLatin1String("reference")))
                return QStringLiteral("references");
            if (t.contains(QLatin1String("owned")))
                return QStringLiteral("owners");
            if (t.contains(QLatin1String("trash")))
                return QStringLiteral("trash");
            return QStringLiteral("tree");
        };
        auto list = [&](const QStringList &l) {
            QJsonArray a;
            for (const QString &t : l)
                a.append(QJsonObject{{QStringLiteral("kind"), kindOf(t)}, {QStringLiteral("text"), t}});
            return a;
        };
        return {{QStringLiteral("clean"), r.clean()},
                {QStringLiteral("files"), r.files},
                {QStringLiteral("revisions"), r.revisions},
                {QStringLiteral("blobs"), r.blobs},
                {QStringLiteral("problems"), list(r.problems)},
                {QStringLiteral("warnings"), list(r.warnings)},
                {QStringLiteral("fixed"), QJsonArray::fromStringList(r.fixed)}};
    }

    // --- backup (WEB§3.9, ST§6.2/§6.3) -------------------------------------------------------------------

    static QJsonObject pointJson(const DbRestorePoint &p)
    {
        return {{QStringLiteral("id"), p.id},
                {QStringLiteral("path"), p.path},
                {QStringLiteral("time"), p.time ? QDateTime::fromMSecsSinceEpoch(p.time, QTimeZone::UTC).toString(Qt::ISODate) : QString()},
                {QStringLiteral("files"), p.files},
                {QStringLiteral("blobs"), p.blobs},
                {QStringLiteral("bytes"), p.bytes},
                {QStringLiteral("result"), p.result}};
    }

    static QJsonObject scheduleJson(DbWeb &w)
    {
        const DbConfig cfg = DbConfig::load(w.m_config.dataDir);
        const QDateTime next = nextScheduledBackup(cfg.backupSchedule, QDateTime::currentDateTime());
        return {{QStringLiteral("schedule"), cfg.backupSchedule},
                {QStringLiteral("keep"), cfg.backupKeep},
                {QStringLiteral("dir"), cfg.backupDir},
                {QStringLiteral("dir_absolute"), cfg.absoluteBackupDir()},
                {QStringLiteral("command"), cfg.backupCommand},
                {QStringLiteral("on_shutdown"), cfg.backupOnShutdown},
                {QStringLiteral("next"), next.isValid() ? next.toUTC().toString(Qt::ISODate) : QString()}};
    }

    static HttpResponse listBackups(DbWeb &w, DbWeb::Ctx &)
    {
        const DbConfig cfg = DbConfig::load(w.m_config.dataDir);
        QJsonArray a;
        for (const DbRestorePoint &p : listRestorePoints(cfg.absoluteBackupDir()))
            a.append(pointJson(p));
        QJsonObject running;
        for (const auto &j : w.m_server->jobs().all())
            if (j->kind == QLatin1String("backup") && !j->finished())
                running = j->json();
        return json(200, QJsonObject{{QStringLiteral("points"), a},
                                     {QStringLiteral("schedule"), scheduleJson(w)},
                                     {QStringLiteral("running"), running.isEmpty() ? QJsonValue() : QJsonValue(running)}});
    }

    static HttpResponse startBackup(DbWeb &w, DbWeb::Ctx &c)
    {
        DbStore *st = w.m_store;
        return startJob(w, c, QStringLiteral("backup"), QStringLiteral("Backup"), [st](DbJob &job, QString *err) {
            DbBackupResult r;
            if (!backupNow(*st, {}, &r, err, &job))
                return false;
            for (const QString &m : r.warnings)
                job.message(m);
            job.setResult({{QStringLiteral("id"), r.id},
                           {QStringLiteral("path"), r.path},
                           {QStringLiteral("files"), r.files},
                           {QStringLiteral("blobs"), r.blobs},
                           {QStringLiteral("copied"), r.copied},
                           {QStringLiteral("linked"), r.linked},
                           {QStringLiteral("reused"), r.reused},
                           {QStringLiteral("bytes"), r.bytes},
                           {QStringLiteral("ms"), r.ms},
                           {QStringLiteral("pruned"), r.pruned}});
            return true;
        });
    }

    static HttpResponse getSchedule(DbWeb &w, DbWeb::Ctx &)
    {
        return json(200, scheduleJson(w));
    }

    static HttpResponse putSchedule(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        QMap<QString, QString> values;
        if (b.contains(QStringLiteral("schedule"))) {
            const QString sch = b.value(QStringLiteral("schedule")).toString().trimmed();
            if (!validBackupSchedule(sch))
                return error(400, "bad_request", QStringLiteral("schedule must be off, hourly, daily HH:MM or weekly <day> HH:MM"));
            values.insert(QStringLiteral("backup/schedule"), sch.isEmpty() ? QStringLiteral("off") : sch);
        }
        if (b.contains(QStringLiteral("keep"))) {
            const int k = b.value(QStringLiteral("keep")).toInt(-1);
            if (k < 1 || k > 1000)
                return error(400, "bad_request", QStringLiteral("keep must be 1–1000"));
            values.insert(QStringLiteral("backup/keep"), QString::number(k));
        }
        if (b.contains(QStringLiteral("dir")))
            values.insert(QStringLiteral("backup/dir"), b.value(QStringLiteral("dir")).toString().trimmed());
        if (b.contains(QStringLiteral("command")))
            values.insert(QStringLiteral("backup/command"), b.value(QStringLiteral("command")).toString().trimmed());
        if (b.contains(QStringLiteral("on_shutdown")))
            values.insert(QStringLiteral("backup/on_shutdown"), b.value(QStringLiteral("on_shutdown")).toBool() ? QStringLiteral("true") : QStringLiteral("false"));
        if (values.isEmpty())
            return error(400, "bad_request", QStringLiteral("nothing to change"));
        QString why;
        if (!DbConfig::writeValues(w.m_config.dataDir, values, &why))
            return error(400, "bad_request", why);
        w.m_server->journal('c', QByteArray("Backup settings changed by ") + nick(w, c.user) + ": " + values.keys().join(u',').toUtf8());
        return json(200, scheduleJson(w));
    }

    static HttpResponse restoreBackup(DbWeb &w, DbWeb::Ctx &c)
    {
        const DbConfig cfg = DbConfig::load(w.m_config.dataDir);
        const QString id = c.params.value(0);
        QString point;
        for (const DbRestorePoint &p : listRestorePoints(cfg.absoluteBackupDir()))
            if (p.id == id)
                point = p.path;
        if (point.isEmpty())
            return error(404, "not_found", QStringLiteral("no such restore point"));
        const QString to = c.body.toObject().value(QStringLiteral("to")).toString().trimmed();
        if (to.isEmpty() || !QDir::isAbsolutePath(to))
            return error(400, "bad_request", QStringLiteral("\"to\" must be an absolute path of a new, empty directory"));
        if (QDir::cleanPath(to) == QDir::cleanPath(w.m_config.dataDir) || QDir::cleanPath(to).startsWith(QDir::cleanPath(w.m_config.dataDir) + u'/'))
            return error(400, "bad_request", QStringLiteral("restore builds a new data directory, never inside the running one"));
        if (QFileInfo::exists(to) && !QDir(to).isEmpty())
            return error(409, "conflict", QStringLiteral("%1 exists and is not empty").arg(to));
        DbServer *srv = w.m_server;
        return startJob(w, c, QStringLiteral("restore"), QStringLiteral("Restore %1").arg(id), [point, to, srv](DbJob &job, QString *err) {
            DbCheckReport rep;
            if (!restoreToNewDir(point, to, &rep, err, &job))
                return false;
            QJsonObject r = checkJson(rep);
            r.insert(QStringLiteral("data_dir"), to);
            r.insert(QStringLiteral("start"), QStringLiteral("obc-db serve --data-dir %1 --naming-port <port> --server-port <port> --http-port <port>").arg(to));
            job.setResult(r);
            srv->journal('c', QStringLiteral("Restore point %1 restored to %2").arg(QFileInfo(point).fileName(), to).toUtf8());
            return true;
        });
    }

    // --- import and export (WEB§3.9, ST§8) ----------------------------------------------------------------

    // The body of an upload, or the server-side file named by {"path"} (admins only).
    static QString uploadOrPath(DbWeb &w, DbWeb::Ctx &c, const QString &suffix, HttpResponse *err, bool *temporary)
    {
        *temporary = false;
        if (c.body.isObject()) {
            const QString path = c.body.toObject().value(QStringLiteral("path")).toString();
            if (path.isEmpty() || !QDir::isAbsolutePath(path) || !QFileInfo::exists(path)) {
                *err = error(400, "bad_request", QStringLiteral("\"path\" must name an existing file or directory on the server"));
                return {};
            }
            return path;
        }
        if (c.req.body.isEmpty()) {
            *err = error(400, "bad_request", QStringLiteral("upload the file as the request body (application/octet-stream)"));
            return {};
        }
        const QString dir = w.m_store->stagingDir() + QStringLiteral("/uploads");
        QDir().mkpath(dir);
        const QString path = QStringLiteral("%1/%2%3").arg(dir, QString::fromLatin1(DbStore::newBlobId().toHex()), suffix);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(c.req.body) != c.req.body.size()) {
            *err = error(500, "internal", QStringLiteral("cannot store the upload"));
            return {};
        }
        *temporary = true;
        return path;
    }

    static QString param(DbWeb::Ctx &c, const char *key)
    {
        if (c.body.isObject() && c.body.toObject().contains(QString::fromLatin1(key)))
            return c.body.toObject().value(QString::fromLatin1(key)).toVariant().toString();
        return c.req.queryValue(key);
    }

    static QJsonObject importJson(const ImportResult &r)
    {
        return {{QStringLiteral("files"), r.files},
                {QStringLiteral("overwritten"), r.overwritten},
                {QStringLiteral("folders"), r.folders},
                {QStringLiteral("links"), r.links},
                {QStringLiteral("skipped"), r.skipped},
                {QStringLiteral("users"), r.users},
                {QStringLiteral("groups"), r.groups},
                {QStringLiteral("types"), r.types},
                {QStringLiteral("mismatches"), r.mismatches},
                {QStringLiteral("bytes"), r.bytes}};
    }

    static HttpResponse importVia(DbWeb &w, DbWeb::Ctx &c)
    {
        bool okMode = false, okOver = false;
        ImportViaOptions opt;
        opt.mode = importModeFromText(param(c, "mode"), &okMode);
        opt.overwrite = overwriteFromText(param(c, "overwrite"), &okOver);
        if (!okMode || !okOver)
            return error(400, "bad_request", QStringLiteral("mode: rebuild | under-target | target-only; overwrite: overwrite | skip | duplicate"));
        opt.toPath = param(c, "to").toUtf8();
        for (const char *k : {"keep_owner", "keep_dates", "keep_access"}) {
            const QString v = param(c, k);
            const bool on = v.isEmpty() || v == QLatin1String("1") || v == QLatin1String("true");
            (QByteArray(k) == "keep_owner" ? opt.keepOwner : QByteArray(k) == "keep_dates" ? opt.keepDates : opt.keepAccess) = on;
        }
        opt.user = c.user;
        opt.module = QStringLiteral("obc-db-web import");
        HttpResponse e;
        bool temp = false;
        opt.file = uploadOrPath(w, c, QStringLiteral(".via"), &e, &temp);
        if (opt.file.isEmpty())
            return e;
        DbStore *st = w.m_store;
        DbServer *srv = w.m_server;
        const QString title = QStringLiteral("Import %1").arg(temp ? QStringLiteral("archive") : QFileInfo(opt.file).fileName());
        return startJob(w, c, QStringLiteral("import-via"), title, [st, srv, opt, temp](DbJob &job, QString *err) {
            ImportResult r;
            const bool ok = obc::db::importVia(*st, opt, &r, err, &job);
            if (temp)
                QFile::remove(opt.file);
            for (const QString &m : r.messages)
                job.message(m);
            job.setResult(importJson(r));
            announceFiles(srv, st, r.ids);
            if (ok)
                srv->journal('c', QStringLiteral("Archive imported: %1 file(s), %2 overwritten, %3 folder(s)")
                                      .arg(r.files).arg(r.overwritten).arg(r.folders).toUtf8());
            return ok;
        });
    }

    static HttpResponse importVdbRoute(DbWeb &w, DbWeb::Ctx &c)
    {
        ImportOptions opt;
        opt.toPath = param(c, "to").toUtf8();
        if (opt.toPath.isEmpty())
            opt.toPath = "/";
        HttpResponse e;
        bool temp = false;
        opt.source = uploadOrPath(w, c, QStringLiteral(".vdb"), &e, &temp);
        if (opt.source.isEmpty())
            return e;
        DbStore *st = w.m_store;
        DbServer *srv = w.m_server;
        return startJob(w, c, QStringLiteral("import-vdb"), QStringLiteral("Import .vdb"), [st, srv, opt, temp](DbJob &job, QString *err) {
            ImportResult r;
            const bool ok = importVdb(*st, opt, &r, err);
            if (temp)
                QFile::remove(opt.source);
            for (const QString &m : r.messages)
                job.message(m);
            job.setResult(importJson(r));
            announceFiles(srv, st, r.ids);
            return ok;
        });
    }

    static HttpResponse importHubRoute(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        HubImportOptions o;
        o.host = b.value(QStringLiteral("host")).toString().trimmed();
        o.port = quint16(b.value(QStringLiteral("port")).toInt(19396));
        o.server = b.value(QStringLiteral("server")).toString(QStringLiteral("VizDbServer"));
        o.user = b.value(QStringLiteral("user")).toString(QStringLiteral("Admin"));
        o.password = b.value(QStringLiteral("password")).toString().toUtf8(); // used once, never echoed or stored
        o.from = b.value(QStringLiteral("from")).toString(QStringLiteral("/")).toUtf8();
        o.to = b.value(QStringLiteral("to")).toString(QStringLiteral("/")).toUtf8();
        o.users = b.value(QStringLiteral("users")).toBool();
        o.keywords = b.value(QStringLiteral("keywords")).toBool();
        o.settings = b.value(QStringLiteral("settings")).toBool();
        o.addons = b.value(QStringLiteral("addons")).toBool();
        o.dryRun = b.value(QStringLiteral("dry_run")).toBool();
        o.resume = b.value(QStringLiteral("resume")).toBool();
        o.rate = b.value(QStringLiteral("rate")).toDouble(0);
        if (o.host.isEmpty() || !o.port)
            return error(400, "bad_request", QStringLiteral("host and port are required"));
        if (!o.dryRun && !w.m_store->writable())
            return error(503, "read_only", QStringLiteral("Server is read-only (low disk space)"), "DatabaseError");
        DbStore *st = w.m_store;
        DbServer *srv = w.m_server;
        const QString title = QStringLiteral("%1 from %2@%3:%4").arg(o.dryRun ? QStringLiteral("Dry run") : QStringLiteral("Import"), o.server, o.host).arg(o.port);
        return startJob(w, c, QStringLiteral("import-hub"), title, [st, srv, o](DbJob &job, QString *err) {
            HubImportResult r;
            const bool ok = importHub(*st, o, &r, err, &job);
            for (const QString &m : r.messages)
                job.message(m);
            job.setResult({{QStringLiteral("dry_run"), o.dryRun},
                           {QStringLiteral("folders"), r.folders},
                           {QStringLiteral("files"), r.files},
                           {QStringLiteral("present"), r.present},
                           {QStringLiteral("links"), r.links},
                           {QStringLiteral("users"), r.users},
                           {QStringLiteral("groups"), r.groups},
                           {QStringLiteral("keywords"), r.keywords},
                           {QStringLiteral("types"), r.types},
                           {QStringLiteral("settings"), r.settings},
                           {QStringLiteral("addons"), r.addons},
                           {QStringLiteral("skipped"), r.skipped},
                           {QStringLiteral("mismatches"), r.mismatches},
                           {QStringLiteral("refused"), r.refused},
                           {QStringLiteral("bytes"), r.bytes}});
            if (!o.dryRun)
                announceFiles(srv, st, {}, st->rootId());
            return ok;
        });
    }

    static HttpResponse exportRoute(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        QList<GhUuid> nodes;
        for (const QJsonValue v : b.value(QStringLiteral("nodes")).toArray()) {
            bool ok = false;
            const GhUuid id = parseId(v.toString(), &ok);
            if (!ok || !w.m_store->node(id).valid())
                return error(400, "bad_request", QStringLiteral("unknown node %1").arg(v.toString()));
            nodes.append(id);
        }
        if (nodes.isEmpty())
            return error(400, "bad_request", QStringLiteral("\"nodes\" lists the folders and files to export"));
        const QString format = b.value(QStringLiteral("format")).toString(QStringLiteral("via"));
        if (format != QLatin1String("via") && format != QLatin1String("vdb"))
            return error(400, "bad_request", QStringLiteral("format: via | vdb"));
        DbStore *st = w.m_store;
        const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        QByteArray base = w.m_store->node(nodes.first()).name;
        if (nodes.first() == w.m_store->rootId() || base.isEmpty())
            base = "data";
        QString name = QString::fromUtf8(base);
        for (QChar &ch : name)
            if (!ch.isLetterOrNumber() && ch != u'_' && ch != u'-')
                ch = u'_';
        const QString exports = w.m_config.dataDir + QStringLiteral("/exports");
        ExportViaOptions vo;
        vo.nodes = nodes;
        vo.withReferences = b.value(QStringLiteral("with_references")).toBool();
        vo.allLinks = b.value(QStringLiteral("all_links")).toBool();
        vo.userId = c.user;
        return startJob(w, c, QStringLiteral("export"), QStringLiteral("Export %1 (.%2)").arg(name, format),
                        [st, vo, format, exports, stamp, name](DbJob &job, QString *err) {
                            ExportResult r;
                            if (format == QLatin1String("via")) {
                                const QString out = QStringLiteral("%1/%2-%3.via").arg(exports, stamp, name);
                                if (!exportVia(*st, vo, out, &r, err, &job))
                                    return false;
                                job.setDownload(out, name + QStringLiteral(".via"), "application/octet-stream");
                            } else {
                                const QString dir = QStringLiteral("%1/%2-%3").arg(exports, stamp, name);
                                if (!exportVdb(*st, vo.nodes, dir, &r, err, &job))
                                    return false;
                                const QString tar = dir + QStringLiteral(".tar");
                                if (!writeTar(dir, tar, err))
                                    return false;
                                job.setDownload(tar, name + QStringLiteral(".tar"), "application/x-tar");
                            }
                            for (const QString &m : r.messages)
                                job.message(m);
                            job.setResult({{QStringLiteral("files"), r.files},
                                           {QStringLiteral("folders"), r.folders},
                                           {QStringLiteral("links"), r.links},
                                           {QStringLiteral("users"), r.users},
                                           {QStringLiteral("bytes"), r.bytes},
                                           {QStringLiteral("path"), job.downloadPath()}});
                            return true;
                        });
    }

    // --- maintenance (WEB§3.9) -----------------------------------------------------------------------------

    static HttpResponse checkRoute(DbWeb &w, DbWeb::Ctx &c)
    {
        const bool fix = c.body.toObject().value(QStringLiteral("fix")).toBool();
        DbStore *st = w.m_store;
        DbServer *srv = w.m_server;
        return startJob(w, c, QStringLiteral("check"), fix ? QStringLiteral("Integrity check with fixes") : QStringLiteral("Integrity check"),
                        [st, srv, fix](DbJob &job, QString *) {
                            job.progress(QStringLiteral("check"), 0, 0);
                            const DbCheckReport r = st->check(fix, true);
                            // after fixes the verdict is that of a second pass
                            const DbCheckReport v = r.fixed.isEmpty() ? r : st->check(false, true);
                            QJsonObject o = checkJson(v);
                            o.insert(QStringLiteral("fixed"), QJsonArray::fromStringList(r.fixed));
                            if (!r.fixed.isEmpty())
                                o.insert(QStringLiteral("found"), checkJson(r).value(QStringLiteral("problems")));
                            job.setResult(o);
                            srv->journal(v.clean() ? 'i' : 'w', QStringLiteral("Integrity check: %1%2")
                                                                     .arg(v.clean() ? QStringLiteral("clean") : QStringLiteral("%1 problem(s)").arg(v.problems.size()))
                                                                     .arg(r.fixed.isEmpty() ? QString() : QStringLiteral(", %1 fix(es)").arg(r.fixed.size()))
                                                                     .toUtf8());
                            return true;
                        });
    }

    static HttpResponse duplicates(DbWeb &w, DbWeb::Ctx &c)
    {
        QJsonArray groups;
        for (const QList<GhUuid> &g : w.m_store->duplicateGroups()) {
            QJsonArray files;
            for (const GhUuid &id : g) {
                const DbNode n = w.m_store->node(id);
                if (!w.m_store->mayRead(c.user, n))
                    continue;
                const auto e = w.m_store->fileEntry(id);
                files.append(nodeJson(w, c.user, n, e ? &*e : nullptr));
            }
            if (files.size() < 2)
                continue;
            const DbRevision r = w.m_store->revision(g.first());
            groups.append(QJsonObject{{QStringLiteral("checksum"), QStringLiteral("0x%1").arg(r.checksum, 16, 16, QLatin1Char('0'))},
                                      {QStringLiteral("size"), r.size},
                                      {QStringLiteral("files"), files}});
        }
        return json(200, QJsonObject{{QStringLiteral("groups"), groups}});
    }

    static HttpResponse expired(DbWeb &w, DbWeb::Ctx &c)
    {
        QJsonArray a;
        for (const GhUuid &id : w.m_store->expiredFiles(nowSecs())) {
            const DbNode n = w.m_store->node(id);
            if (!w.m_store->mayRead(c.user, n))
                continue;
            QJsonObject o = nodeJson(w, c.user, n);
            o.insert(QStringLiteral("expires"), iso(w.m_store->nodeExpires(id)));
            a.append(o);
        }
        return json(200, QJsonObject{{QStringLiteral("files"), a}});
    }

    static HttpResponse replaceReferences(DbWeb &w, DbWeb::Ctx &c)
    {
        const QJsonObject b = c.body.toObject();
        bool ok1 = false, ok2 = false;
        const GhUuid oldId = parseId(b.value(QStringLiteral("old")).toString(), &ok1);
        const GhUuid newId = parseId(b.value(QStringLiteral("new")).toString(), &ok2);
        DbStore &st = *w.m_store;
        const DbNode o = st.node(oldId), n = st.node(newId);
        if (!ok1 || !ok2 || !o.isFile() || !n.isFile())
            return error(400, "bad_request", QStringLiteral("\"old\" and \"new\" must be files"));
        if (o.type != n.type)
            return error(400, "bad_request", QStringLiteral("the replacement must have the same type"));
        if (oldId == newId)
            return error(400, "bad_request", QStringLiteral("the same file"));
        const bool dry = b.value(QStringLiteral("dry_run")).toBool();
        QJsonArray items;
        int done = 0;
        for (const GhUuid &f : st.referencedBy(oldId)) {
            const DbNode fn = st.node(f);
            QJsonObject it = nodeJson(w, c.user, fn);
            QString result = QStringLiteral("planned");
            if (w.m_server->sessions().lockHolder(f) || (fn.checkedOutBy && fn.checkedOutBy != c.user))
                result = QStringLiteral("skipped: locked or checked out");
            else if (!dry) {
                QString err;
                if (st.replaceReference(f, oldId, newId, c.user, &err)) {
                    result = QStringLiteral("done");
                    ++done;
                    w.m_server->dbEvent(f, {}, {}, 109);
                    relayFile(w, f, 512);
                } else {
                    result = QStringLiteral("failed: %1").arg(err.isEmpty() ? QStringLiteral("no reference") : err);
                }
            }
            it.insert(QStringLiteral("result"), result);
            items.append(it);
        }
        if (!dry && done)
            w.m_server->journal('c', QStringLiteral("References replaced in %1 file(s): %2 -> %3")
                                         .arg(done)
                                         .arg(oldId.toEngineString(), newId.toEngineString())
                                         .toUtf8());
        return json(200, QJsonObject{{QStringLiteral("dry_run"), dry}, {QStringLiteral("items"), items}, {QStringLiteral("replaced"), done}});
    }

    static HttpResponse pruneRevisionsNow(DbWeb &w, DbWeb::Ctx &)
    {
        const int n = w.m_store->pruneAllRevisions();
        return json(200, QJsonObject{{QStringLiteral("pruned"), n}});
    }

    // --- trash (ST§4.3) --------------------------------------------------------------------------------------

    static QString trashTypeName(DbWeb &w, int type)
    {
        const auto t = w.m_store->objectType(type);
        return t ? QString::fromLatin1(t->name) : QString::number(type);
    }

    static HttpResponse listTrash(DbWeb &w, DbWeb::Ctx &)
    {
        QJsonArray a;
        const quint32 keep = quint32(std::max(0, w.m_config.keepDeletedDays));
        for (const DbTrashEntry &t : w.m_store->trash()) {
            QJsonObject o{{QStringLiteral("id"), idText(t.id)},
                          {QStringLiteral("type"), t.type},
                          {QStringLiteral("type_name"), trashTypeName(w, t.type)},
                          {QStringLiteral("owner"), userRef(w, t.owner)},
                          {QStringLiteral("deleted"), iso(t.deleted)},
                          {QStringLiteral("deleted_by"), userRef(w, t.deletedBy)},
                          {QStringLiteral("purge_after"), keep ? iso(t.deleted + keep * 86400u) : QJsonValue()},
                          {QStringLiteral("modified"), iso(t.modified)},
                          {QStringLiteral("size"), t.size}};
            putName(o, QStringLiteral("name"), t.name);
            QJsonArray links;
            for (const DbLink &l : t.links) {
                QJsonObject lo{{QStringLiteral("folder"), idText(l.folder)},
                               {QStringLiteral("exists"), w.m_store->node(l.folder).isContainer()}};
                putName(lo, QStringLiteral("name"), l.name);
                if (const auto p = w.m_store->pathName(l.folder))
                    putName(lo, QStringLiteral("path"), p->isEmpty() ? QByteArray("/") : *p);
                links.append(lo);
            }
            o.insert(QStringLiteral("links"), links);
            a.append(o);
        }
        return json(200, QJsonObject{{QStringLiteral("files"), a}, {QStringLiteral("keep_days"), w.m_config.keepDeletedDays}});
    }

    static HttpResponse purgeTrash(DbWeb &w, DbWeb::Ctx &c)
    {
        int n = 0;
        const QString id = c.req.queryValue("id");
        if (!id.isEmpty()) {
            bool ok = false;
            const GhUuid f = parseId(id, &ok);
            if (!ok || !w.m_store->inTrash(f))
                return error(404, "not_found", QStringLiteral("not in the trash"));
            n = w.m_store->purgeTrash(f);
        } else if (!c.req.queryValue("older_than_days").isEmpty()) {
            const int days = intParam(c.req.queryValue("older_than_days"), -1);
            if (days < 0)
                return error(400, "bad_request", QStringLiteral("older_than_days must be a number"));
            n = w.m_store->purgeTrash({}, nowSecs() - quint32(days) * 86400u);
        } else {
            n = w.m_store->purgeTrash();
        }
        if (n)
            w.m_server->journal('c', QStringLiteral("Trash: %1 file(s) purged by %2").arg(n).arg(text(nick(w, c.user))).toUtf8());
        return json(200, QJsonObject{{QStringLiteral("purged"), n}});
    }

    static HttpResponse restoreTrash(DbWeb &w, DbWeb::Ctx &c)
    {
        bool ok = false;
        const GhUuid id = parseId(c.params.value(0), &ok);
        if (!ok || !w.m_store->inTrash(id))
            return error(404, "not_found", QStringLiteral("not in the trash"));
        GhUuid fallback;
        const QString folder = c.body.toObject().value(QStringLiteral("folder")).toString();
        if (!folder.isEmpty()) {
            fallback = parseId(folder, &ok);
            const DbNode f = w.m_store->node(fallback);
            if (!ok || !f.isContainer())
                return error(400, "bad_request", QStringLiteral("no such folder"));
            if (!w.m_store->mayCreateIn(c.user, f))
                return denied();
        }
        QString why;
        if (!w.m_store->restoreFromTrash(id, fallback, &why))
            return error(409, "conflict", why);
        announceFiles(w.m_server, w.m_store, {id});
        w.m_server->journal('c', QByteArray("File restored from the trash: ") + journalName(w, id), id);
        const DbNode n = w.m_store->node(id);
        const auto e = w.m_store->fileEntry(id);
        return json(200, nodeJson(w, c.user, n, e ? &*e : nullptr, true));
    }

    static const QList<Route> &routes()
    {
        static const QList<Route> r = [] {
            QList<Route> t;
            auto add = [&t](const char *m, const char *pattern, int flags, Fn fn) {
                t.append({QByteArray(m), QString::fromLatin1(pattern).split(u'/', Qt::SkipEmptyParts), flags, std::move(fn)});
            };
            add("POST", "session", Public, login);
            add("DELETE", "session", 0, logout);
            add("GET", "session", 0, [](DbWeb &w, DbWeb::Ctx &c) { return json(200, sessionJson(w, c.user, c.csrf)); });
            add("GET", "status", 0, [](DbWeb &w, DbWeb::Ctx &) { return json(200, w.statusJson()); });
            add("GET", "about", 0, about);
            add("GET", "events", 0, events);
            add("GET", "tree", 0, tree);
            add("GET", "nodes/{}", 0, getNode);
            add("GET", "nodes/{}/children", 0, children);
            add("POST", "nodes/{}/folders", Mutates, createFolder);
            add("PATCH", "nodes/{}", Mutates, patchNode);
            add("PUT", "nodes/{}/access", Mutates, putAccess);
            add("PUT", "nodes/{}/owner", Mutates, putOwner);
            add("POST", "nodes/{}/move", Mutates, move);
            add("POST", "nodes/{}/links", Mutates, addLink);
            add("DELETE", "nodes/{}/links/{}", Mutates, removeLink);
            add("POST", "nodes/{}/duplicate", Mutates, duplicate);
            add("DELETE", "nodes/{}", Mutates, deleteNode);
            add("POST", "nodes/{}/checkout", Mutates, [](DbWeb &w, DbWeb::Ctx &c) { return checkout(w, c, true); });
            add("POST", "nodes/{}/checkin", Mutates, [](DbWeb &w, DbWeb::Ctx &c) { return checkout(w, c, false); });
            add("POST", "nodes/{}/unlock", 0, unlock);
            add("PUT", "nodes/{}/keywords", Mutates, putKeywords);
            add("GET", "nodes/{}/units", 0, units);
            add("GET", "nodes/{}/units/{}/raw", 0, unitRaw);
            add("GET", "nodes/{}/thumbnail", 0, thumbnail);
            add("GET", "nodes/{}/blob", 0, blob);
            add("GET", "nodes/{}/revisions", 0, revisions);
            add("POST", "nodes/{}/revisions/{}/restore", Mutates, restoreRevision);
            add("GET", "nodes/{}/addons", 0, addons);
            add("PUT", "nodes/{}/addons", Mutates | AdminOnly, addons);
            add("GET", "search", 0, search);
            add("GET", "users", 0, users);
            add("POST", "users", Mutates | AdminOnly, addUser);
            add("PATCH", "users/{}", Mutates, patchUser);
            add("PUT", "users/{}/password", Mutates, setPassword);
            add("DELETE", "users/{}", Mutates | AdminOnly, deleteUser);
            add("DELETE", "users/{}/settings", Mutates | AdminOnly, deleteUserSettings);
            add("GET", "groups", 0, groups);
            add("POST", "groups", Mutates | AdminOnly, addGroup);
            add("PATCH", "groups/{}", Mutates | AdminOnly, patchGroup);
            add("DELETE", "groups/{}", Mutates | AdminOnly, deleteGroup);
            add("GET", "rights/effective", 0, effective);
            add("GET", "keywords", 0, keywords);
            add("GET", "keywords/{}/files", 0, keywordFiles);
            add("POST", "keywords", Mutates, addKeyword);
            add("PATCH", "keywords/{}", Mutates | AdminOnly, patchKeyword);
            add("DELETE", "keywords/{}", Mutates | AdminOnly, deleteKeyword);
            add("GET", "types", 0, types);
            add("POST", "types", Mutates | AdminOnly, addType);
            add("GET", "sessions", 0, sessions);
            add("POST", "sessions/{}/disconnect", AdminOnly, disconnectSession);
            add("DELETE", "sessions/{}", AdminOnly, endSession);
            add("POST", "messages", AdminOnly, messages);
            add("PUT", "sessions/limit", AdminOnly, putLimit);
            add("GET", "journal", 0, journal);
            add("GET", "journal/export", 0, exportJournal);
            add("DELETE", "journal", AdminOnly, deleteJournal);
            add("GET", "log", AdminOnly, log);
            add("GET", "log/files", AdminOnly, logFiles);
            add("GET", "log/files/{}", AdminOnly, logFile);
            add("GET", "config", AdminOnly, getConfig);
            add("PATCH", "config", AdminOnly, patchConfig);
            add("POST", "server/restart", AdminOnly, [](DbWeb &w, DbWeb::Ctx &c) { return control(w, c, true); });
            add("POST", "server/stop", AdminOnly, [](DbWeb &w, DbWeb::Ctx &c) { return control(w, c, false); });
            add("GET", "tokens", 0, tokens);
            add("POST", "tokens", Mutates, addToken);
            add("DELETE", "tokens/{}", Mutates, deleteToken);
            // DB4: backup, import, export, maintenance, trash; long operations are jobs.
            add("GET", "jobs", 0, listJobs);
            add("GET", "jobs/{}", 0, getJob);
            add("DELETE", "jobs/{}", 0, cancelJob);
            add("GET", "jobs/{}/download", 0, jobDownload);
            add("GET", "backups", AdminOnly, listBackups);
            add("POST", "backups", AdminOnly, startBackup);
            add("GET", "backups/schedule", AdminOnly, getSchedule);
            add("PUT", "backups/schedule", AdminOnly, putSchedule);
            add("POST", "backups/{}/restore", AdminOnly, restoreBackup);
            add("POST", "import/via", Mutates | AdminOnly | RawBody, importVia);
            add("POST", "import/vdb", Mutates | AdminOnly | RawBody, importVdbRoute);
            add("POST", "import/hub", AdminOnly, importHubRoute);
            add("POST", "export", AdminOnly, exportRoute);
            add("POST", "maintenance/check", AdminOnly, checkRoute);
            add("GET", "maintenance/duplicates", 0, duplicates);
            add("GET", "maintenance/expired", 0, expired);
            add("POST", "maintenance/replace-references", Mutates | AdminOnly, replaceReferences);
            add("POST", "maintenance/prune-revisions", Mutates | AdminOnly, pruneRevisionsNow);
            add("GET", "trash", AdminOnly, listTrash); // names of deleted files of any folder
            add("DELETE", "trash", AdminOnly, purgeTrash);
            add("POST", "trash/{}/restore", Mutates | AdminOnly, restoreTrash);
            return t;
        }();
        return r;
    }
};

// --- dispatch (WEB§4, §5) ---------------------------------------------------------------------------

HttpResponse DbWeb::api(const HttpRequest &r)
{
    const QStringList seg = r.path.mid(8).split(u'/', Qt::SkipEmptyParts); // after "/api/v1/"
    const QByteArray method = r.method == "HEAD" ? QByteArray("GET") : r.method;
    const QByteArray origin = r.header("origin");
    const bool corsOk = !origin.isEmpty() && m_config.corsOrigins.contains(QString::fromLatin1(origin));
    auto finish = [&](HttpResponse resp) {
        if (corsOk) {
            resp.addHeader("Access-Control-Allow-Origin", origin);
            resp.addHeader("Access-Control-Allow-Credentials", "true");
            resp.addHeader("Vary", "Origin");
        }
        return resp;
    };
    if (method == "OPTIONS") {
        if (!corsOk)
            return error(403, "origin", QStringLiteral("cross-origin requests are not allowed"));
        HttpResponse resp = HttpResponse::text(204, "", "");
        resp.addHeader("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE");
        resp.addHeader("Access-Control-Allow-Headers", "Content-Type, X-OBCDB-CSRF, Authorization");
        return finish(resp);
    }
    const WebApi::Route *hit = nullptr;
    QStringList params;
    bool pathKnown = false;
    for (const WebApi::Route &rt : WebApi::routes()) {
        if (rt.pattern.size() != seg.size())
            continue;
        QStringList caps;
        bool match = true;
        for (int i = 0; i < seg.size() && match; ++i) {
            if (rt.pattern[i] == QLatin1String("{}"))
                caps << seg[i];
            else
                match = rt.pattern[i] == seg[i];
        }
        if (!match)
            continue;
        // literal routes win over captures ("sessions/limit" vs "sessions/{}")
        pathKnown = true;
        if (rt.method != method)
            continue;
        if (!hit || (hit->pattern.count(QStringLiteral("{}")) > rt.pattern.count(QStringLiteral("{}")))) {
            hit = &rt;
            params = caps;
        }
    }
    if (!hit)
        return finish(pathKnown ? error(405, "method_not_allowed", QStringLiteral("method not allowed"))
                                : error(404, "not_found", QStringLiteral("no such endpoint")));
    Ctx c{r, params, 0, false, {}, {}, {}};
    const bool mutating = method != "GET";
    // Cross-site protection: a foreign Origin is refused for state changes
    // (unless listed in http.cors_origins) ...
    if (mutating && !origin.isEmpty() && !corsOk) {
        const QByteArray host = r.header("host");
        const QByteArray o = origin.mid(origin.indexOf("://") + 3);
        if (o != host)
            return error(403, "origin", QStringLiteral("cross-origin requests are not allowed"));
    }
    // ... bodies must be JSON (no form posts from other sites) ...
    const bool rawUpload = (hit->flags & RawBody) && r.header("content-type").toLower().startsWith("application/octet-stream");
    if (!r.body.isEmpty() && !rawUpload) {
        if (!r.header("content-type").toLower().startsWith("application/json"))
            return finish(error(415, "unsupported_media_type", QStringLiteral("Content-Type must be application/json")));
        QJsonParseError pe;
        const QJsonDocument d = QJsonDocument::fromJson(r.body, &pe);
        if (pe.error != QJsonParseError::NoError)
            return finish(error(400, "bad_request", QStringLiteral("invalid JSON: %1").arg(pe.errorString())));
        c.body = d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object());
    }
    if (!(hit->flags & Public)) {
        if (!authenticate(c))
            return finish(error(401, "unauthorized", QStringLiteral("login required")));
        // ... and cookie-authenticated changes carry the CSRF token (WEB§4.1).
        if (mutating && c.viaCookie && !constantTimeEqual(r.header("x-obcdb-csrf"), c.csrf))
            return finish(error(403, "csrf", QStringLiteral("missing or wrong X-OBCDB-CSRF header")));
        if ((hit->flags & AdminOnly) && !m_store->isAdmin(c.user))
            return finish(error(403, "admin_required", QStringLiteral("administrators only")));
    }
    if ((hit->flags & Mutates) && !m_store->writable())
        return finish(error(503, "read_only", QStringLiteral("Server is read-only (low disk space)"), "DatabaseError"));
    HttpResponse resp = hit->fn(*this, c);
    if (r.method == "HEAD")
        resp.stream = false;
    return finish(resp);
}

} // namespace obc::db
