#include "DbHubImport.h"

#include "DbImport.h"
#include "DbStore.h"

#include "codec/BlockFraming.h"
#include "gh/AssetServerClient.h"
#include "gh/GhOperations.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <memory>

Q_LOGGING_CATEGORY(lcDbImport, "obc.db.import")

namespace obc::db {

using gh::AssetServerClient;
using gh::GhError;

const QSet<QString> &hubReadOperations()
{
    // P§13 tier A/B reads only: naming bootstrap, pre-login queries, Login /
    // Logoff, getters, pools, file reads, keyword/type/user/group iteration,
    // HQL (SELECT only, checked by importHub). Never Lock*, CheckOut/In,
    // Open*Create/Truncate/Write, Write*, Set*, Send*, Kill*, Delete*, Add*.
    static const QSet<QString> ops = {
        "_is_a", "_non_existent", "resolve",
        "GetServerName", "GetServerVersion", "GetServerVersion_v2",
        "GetNextUserID", "GetNickName", "GetUserFullName", "GetUserStatus", "GetUserGroupID", "GetUserRights", "GetUserID",
        "GetNextGroupID", "GetGroupName", "GetGroupStatus", "GetGroupRights",
        "Login", "Logoff", "GetSessionCheckFrequency", "GetSessionTimeout",
        "GetRootFolderID", "GetType", "GetName", "GetLinkName", "GetPathName", "GetMainFolderID", "GetSubFolderID", "GetFileID",
        "GetFileIDFromPath", "GetCheckedOutBy", "GetLockingUserID", "GetOwner", "GetAccess", "GetDate", "GetModifiedUser",
        "GetNextFolderPool", "GetNextProjectPool", "GetNextFilePool", "GetNextSubFileID", "GetSelectedFilePool",
        "GetSelectedFilePool_v2", "GetNextKeywordID", "GetKeyword", "GetKeywords", "GetNextObjectTypeID", "GetObjectTypeName",
        "ExistObjectTypeID", "GetFileChecksum", "GetFileOriginalChecksum", "GetFileUnitCount",
        "OpenFileRead", "ReadFileData", "CloseFile", "GetAttributeCount", "GetAttribute", "GetByteCount", "GetFragmentCount",
        "GetTotalByteCount", "GetTotalFragmentCount", "ReadNextReferenceID", "ReadNextFolderLink", "ReadNextFileLink",
        "ExecuteHQLStatement", "IsDBResultAvailable", "GetNextDBResult",
    };
    return ops;
}

namespace {

bool spin(const std::function<bool()> &done, int ms)
{
    QDeadlineTimer dl(ms);
    QTimer tick;
    tick.start(50); // wakes the loop so the deadline is seen
    while (!done()) {
        if (dl.hasExpired())
            return false;
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    }
    return true;
}

bool ascii(const QString &s)
{
    for (QChar c : s)
        if (c.unicode() > 0x7F)
            return false;
    return true;
}

// The client and blocking wrappers around its asynchronous calls.
class Hub
{
public:
    explicit Hub(const HubImportOptions &o) : m_opt(o)
    {
        m_client.setModuleName(QStringLiteral("obc_db_import"));
        m_client.setDiskCacheEnabled(false);
        m_client.setRequestGuard([this](const QString &op) {
            if (hubReadOperations().contains(op))
                return true;
            ++refused;
            qCWarning(lcDbImport) << "read-only guard refused" << op;
            return false;
        });
        m_client.setRequestTrace([this](const QString &op) {
            if (m_opt.trace)
                m_opt.trace(op);
        });
    }

    bool login(QString *error)
    {
        bool done = false, ok = false;
        QString why;
        QObject::connect(&m_client, &AssetServerClient::loggedIn, &m_client, [&] { done = ok = true; });
        QObject::connect(&m_client, &AssetServerClient::loginFailed, &m_client, [&](const QString &w) { done = true; why = w; });
        QObject::connect(&m_client, &AssetServerClient::connectionFailed, &m_client, [&](const QString &w) { done = true; why = w; });
        gh::GhServerConfig cfg;
        cfg.namingHost = m_opt.host;
        cfg.namingPort = m_opt.port;
        cfg.serverName = m_opt.server;
        m_client.connectToServer(cfg);
        m_client.login(m_opt.user, QString::fromUtf8(m_opt.password));
        if (!spin([&] { return done; }, m_opt.timeoutMs))
            why = QStringLiteral("no answer from %1:%2 within %3 s").arg(m_opt.host).arg(m_opt.port).arg(m_opt.timeoutMs / 1000);
        QObject::disconnect(&m_client, nullptr, &m_client, nullptr);
        if (!ok)
            *error = QStringLiteral("cannot log in to %1 on %2:%3: %4").arg(m_opt.server, m_opt.host).arg(m_opt.port).arg(why);
        return ok;
    }

    void logoff() { m_client.logoffAndWait(3000); }
    AssetServerClient &client() { return m_client; }
    qint32 session() const { return m_client.sessionId(); }

    // One request; strings as bytes with `raw`.
    QVariantList call(const QString &op, const QVariantList &args, GhError *err, bool raw = false)
    {
        auto st = std::make_shared<std::pair<bool, std::pair<GhError, QVariantList>>>();
        auto cb = [st](const GhError &e, const QVariantList &v) {
            st->first = true;
            st->second = {e, v};
        };
        if (raw)
            m_client.invokeRaw(op, args, nullptr, cb);
        else
            m_client.invoke(op, args, nullptr, cb);
        if (!spin([&] { return st->first; }, m_opt.timeoutMs)) {
            *err = GhError::transport(QStringLiteral("%1 timed out").arg(op));
            return {};
        }
        *err = st->second.first;
        return st->second.second;
    }

    template<typename T, typename Start> std::pair<GhError, T> await(Start start)
    {
        auto st = std::make_shared<std::tuple<bool, GhError, T>>();
        start([st](const GhError &e, T v) {
            std::get<0>(*st) = true;
            std::get<1>(*st) = e;
            std::get<2>(*st) = std::move(v);
        });
        if (!spin([&] { return std::get<0>(*st); }, m_opt.timeoutMs * 4))
            return {GhError::transport(QStringLiteral("timed out")), T()};
        return {std::get<1>(*st), std::get<2>(*st)};
    }

    QByteArray bytesOf(const QString &decoded, const QString &op, const QVariantList &args)
    {
        if (ascii(decoded))
            return decoded.toLatin1();
        GhError e;
        const QVariantList v = call(op, args, &e, true);
        return e ? decoded.toUtf8() : v.value(0).toByteArray();
    }

    int refused = 0;

private:
    HubImportOptions m_opt;
    AssetServerClient m_client;
};

quint64 v7(const QList<gh::GhUnit> &unitsIn)
{
    QList<const gh::GhUnit *> units;
    for (const gh::GhUnit &u : unitsIn)
        units.append(&u);
    std::stable_sort(units.begin(), units.end(), [](const gh::GhUnit *a, const gh::GhUnit *b) { return a->index < b->index; });
    codec::CheckValue cv;
    for (const gh::GhUnit *u : std::as_const(units))
        if (!u->isVersion())
            cv.stepPieces(u->bytes, codec::BlockFraming::FragmentSize);
    return quint64(cv.lo()) | quint64(cv.hi()) << 32;
}

QString stateName(const HubImportOptions &o)
{
    QString s = QStringLiteral("hub-%1-%2-%3").arg(o.host).arg(o.port).arg(o.server);
    for (QChar &c : s)
        if (!c.isLetterOrNumber() && c != u'-' && c != u'.')
            c = u'_';
    return s + QStringLiteral(".state");
}

} // namespace

bool importHub(DbStore &st, const HubImportOptions &o, HubImportResult *res, QString *error, DbProgress *progress)
{
    const quint32 now = quint32(QDateTime::currentSecsSinceEpoch());
    auto step = [&](const QString &phase, qint64 done, qint64 total) {
        if (progress)
            progress->progress(phase, done, total);
        return !(progress && progress->cancelled());
    };
    auto note = [&](const QString &m) {
        res->messages << m;
        if (progress)
            progress->message(m);
    };
    if (!o.dryRun && !st.writable()) {
        *error = QStringLiteral("Server is read-only (free disk space below storage.min_free_mb)");
        return false;
    }
    Hub hub(o);
    struct Finish {
        Hub &h;
        HubImportResult *r;
        ~Finish()
        {
            h.logoff();
            r->refused = h.refused;
        }
    } finish{hub, res};
    step(QStringLiteral("login"), 0, 0);
    if (!hub.login(error))
        return false;
    const qint32 s = hub.session();
    GhError e;

    // 1. Object types (P§8.9: an imported database brings its own ids).
    step(QStringLiteral("types"), 0, 0);
    for (int prev = 0, guard = 0; guard < 65536; ++guard) {
        const int id = hub.call(QStringLiteral("GetNextObjectTypeID"), {s, prev}, &e).value(0).toInt();
        if (e || id <= prev)
            break;
        prev = id;
        const QByteArray name = hub.call(QStringLiteral("GetObjectTypeName"), {s, id}, &e, true).value(0).toByteArray();
        if (e)
            continue;
        if (const auto local = st.objectType(id)) {
            if (local->name != name)
                note(QStringLiteral("object type %1 is \"%2\" here and \"%3\" in the source; kept ours")
                         .arg(id)
                         .arg(QString::fromUtf8(local->name), QString::fromUtf8(name)));
            continue;
        }
        if (!o.dryRun && !st.addObjectType(id, name, 0)) {
            note(QStringLiteral("object type %1 \"%2\" could not be added").arg(id).arg(QString::fromUtf8(name)));
            continue;
        }
        ++res->types;
    }

    // 2. Groups and users (passwords are never read: pw_state 1).
    if (o.users) {
        step(QStringLiteral("users"), 0, 0);
        for (int prev = 0, guard = 0; guard < 65536; ++guard) {
            const int id = hub.call(QStringLiteral("GetNextGroupID"), {s, prev}, &e).value(0).toInt();
            if (e || id <= prev)
                break;
            prev = id;
            const QByteArray name = hub.call(QStringLiteral("GetGroupName"), {s, id}, &e, true).value(0).toByteArray();
            const bool active = hub.call(QStringLiteral("GetGroupStatus"), {s, id}, &e).value(0).toBool();
            const int rights = hub.call(QStringLiteral("GetGroupRights"), {s, id}, &e).value(0).toInt() & 0x0FFF;
            if (const auto g = st.group(id)) {
                if (g->name != name)
                    note(QStringLiteral("group %1 is \"%2\" here and \"%3\" in the source; kept ours").arg(id).arg(
                        QString::fromUtf8(g->name), QString::fromUtf8(name)));
                continue;
            }
            bool nameTaken = false;
            for (const DbGroup &g : st.groups())
                nameTaken |= g.name == name;
            if (nameTaken) {
                note(QStringLiteral("group \"%1\" (id %2) exists here with another id; not imported").arg(QString::fromUtf8(name)).arg(id));
                continue;
            }
            if (!o.dryRun && st.addGroup(id, name, rights, active) != id) {
                note(QStringLiteral("group %1 \"%2\" could not be added").arg(id).arg(QString::fromUtf8(name)));
                continue;
            }
            ++res->groups;
        }
        for (int prev = 0, guard = 0; guard < 65536; ++guard) {
            const int id = hub.call(QStringLiteral("GetNextUserID"), {s, prev}, &e).value(0).toInt();
            if (e || id <= prev)
                break;
            prev = id;
            DbUser u;
            u.id = id;
            u.nick = hub.call(QStringLiteral("GetNickName"), {s, id}, &e, true).value(0).toByteArray();
            u.fullName = hub.call(QStringLiteral("GetUserFullName"), {s, id}, &e, true).value(0).toByteArray();
            u.active = hub.call(QStringLiteral("GetUserStatus"), {s, id}, &e).value(0).toBool();
            u.group = hub.call(QStringLiteral("GetUserGroupID"), {s, id}, &e).value(0).toInt();
            u.rights = hub.call(QStringLiteral("GetUserRights"), {s, id}, &e).value(0).toInt() & 0x0FFF;
            u.pwState = 1; // ST§8.1: must be set before the first login
            if (const auto here = st.user(id)) {
                if (here->nick.compare(u.nick, Qt::CaseInsensitive) != 0)
                    note(QStringLiteral("user %1 is \"%2\" here and \"%3\" in the source; kept ours").arg(id).arg(
                        QString::fromUtf8(here->nick), QString::fromUtf8(u.nick)));
                continue;
            }
            if (st.userByNick(u.nick)) {
                note(QStringLiteral("user \"%1\" (id %2) exists here with another id; not imported").arg(QString::fromUtf8(u.nick)).arg(id));
                continue;
            }
            if (!o.dryRun && !st.group(u.group))
                u.group = 9999;
            QString ue;
            if (!o.dryRun && !st.addUser(u, {}, &ue)) {
                note(QStringLiteral("user %1 \"%2\" could not be added: %3").arg(id).arg(QString::fromUtf8(u.nick), ue));
                continue;
            }
            ++res->users;
        }
        if (res->users && !o.dryRun)
            note(QStringLiteral("%1 user(s) imported without passwords: set them in the web interface (Users & Groups) or with obc-db user passwd").arg(res->users));
    }

    // 3. Keywords (same ids); files keep only keywords imported this way.
    QSet<int> keywordOk;
    if (o.keywords) {
        step(QStringLiteral("keywords"), 0, 0);
        for (int prev = 0, guard = 0; guard < 65536; ++guard) {
            const int id = hub.call(QStringLiteral("GetNextKeywordID"), {s, prev}, &e).value(0).toInt();
            if (e || id <= prev)
                break;
            prev = id;
            const QByteArray text = hub.call(QStringLiteral("GetKeyword"), {s, id}, &e, true).value(0).toByteArray();
            if (e)
                continue;
            if (const auto k = st.keyword(id)) {
                if (k->text == text)
                    keywordOk.insert(id);
                else
                    note(QStringLiteral("keyword %1 is \"%2\" here and \"%3\" in the source; files keep it off").arg(id).arg(
                        QString::fromUtf8(k->text), QString::fromUtf8(text)));
                continue;
            }
            if (st.keywordByText(text)) {
                note(QStringLiteral("keyword \"%1\" exists here with another id; files keep it off").arg(QString::fromUtf8(text)));
                continue;
            }
            if (!o.dryRun && !st.addKeywordWithId(id, text)) {
                note(QStringLiteral("keyword %1 could not be added").arg(id));
                continue;
            }
            keywordOk.insert(id);
            ++res->keywords;
        }
    }

    // 4. Folders and projects, depth first; the source root maps to --to.
    const GhUuid srcRoot = hub.client().rootId();
    GhUuid from = srcRoot;
    if (!o.from.isEmpty() && o.from != "/") {
        auto r = hub.await<GhUuid>([&](auto cb) { hub.client().resolveFolderPath(QString::fromUtf8(o.from), nullptr, cb); });
        if (r.first || r.second.isNull()) {
            *error = QStringLiteral("the source has no folder %1").arg(QString::fromUtf8(o.from));
            return false;
        }
        from = r.second;
    }
    GhUuid base = st.rootId();
    if (!o.to.isEmpty() && o.to != "/") {
        if (o.dryRun) {
            base = GhUuid::createRandom();
        } else {
            base = ensureFolderPath(st, o.to, error);
            if (base.isNull())
                return false;
        }
    }
    QHash<GhUuid, GhUuid> folderMap; // source id -> id here
    QList<GhUuid> order;             // source folders in depth-first order
    auto makeFolder = [&](const GhUuid &src, const GhUuid &parentHere, const QByteArray &name, int kind, int owner,
                          quint32 created, quint32 modified) -> GhUuid {
        const int access = hub.call(QStringLiteral("GetAccess"), {s, gh::uuidValue(src)}, &e).value(0).toInt() & 0x0FFF;
        const DbNode same = st.node(src);
        if (same.isContainer())
            return src; // a previous run, or the same instance
        const DbNode byName = o.dryRun ? DbNode() : st.childByName(parentHere, name);
        if (byName.isContainer()) {
            note(QStringLiteral("folder %1 merged with the existing %2 (other id)").arg(QString::fromUtf8(name), byName.id.toEngineString()));
            return byName.id;
        }
        DbNode n;
        n.id = same.valid() || st.inTrash(src) ? GhUuid::createRandom() : src;
        if (n.id != src)
            note(QStringLiteral("folder %1: id %2 is used here; created with a new id").arg(QString::fromUtf8(name), src.toEngineString()));
        n.kind = kind == 2 ? NodeProject : NodeFolder;
        n.type = n.kind;
        n.name = name;
        n.parent = parentHere;
        n.owner = st.user(owner) ? owner : 1;
        n.access = access ? access : 0x0FFF;
        n.created = created ? created : now;
        n.modified = modified;
        ++res->folders;
        if (o.dryRun)
            return n.id;
        QString ce;
        if (!st.createContainer(n, &ce)) {
            note(QStringLiteral("cannot create folder %1: %2").arg(QString::fromUtf8(name), ce));
            return {};
        }
        if (modified)
            st.setNodeDate(n.id, 1, modified);
        return n.id;
    };
    if (from == srcRoot) {
        folderMap.insert(from, base);
    } else {
        const QByteArray name = hub.call(QStringLiteral("GetName"), {s, gh::uuidValue(from)}, &e, true).value(0).toByteArray();
        const int kind = hub.call(QStringLiteral("GetType"), {s, gh::uuidValue(from)}, &e).value(0).toInt();
        const int owner = hub.call(QStringLiteral("GetOwner"), {s, gh::uuidValue(from)}, &e).value(0).toInt();
        const quint32 created = quint32(hub.call(QStringLiteral("GetDate"), {s, gh::uuidValue(from), 0}, &e).value(0).toLongLong());
        const quint32 modified = quint32(hub.call(QStringLiteral("GetDate"), {s, gh::uuidValue(from), 1}, &e).value(0).toLongLong());
        const GhUuid here = makeFolder(from, base, name, kind, owner, created, modified);
        if (here.isNull()) {
            *error = QStringLiteral("cannot create the target folder");
            return false;
        }
        folderMap.insert(from, here);
    }
    std::function<bool(const GhUuid &, int)> walk = [&](const GhUuid &src, int depth) -> bool {
        order.append(src);
        if (depth > 256)
            return true;
        auto r = hub.await<QList<gh::FolderRecord>>([&](auto cb) { hub.client().listChildren(src, nullptr, cb); });
        if (r.first) {
            note(QStringLiteral("cannot list the folders of %1: %2").arg(src.toEngineString(), r.first.message()));
            return true;
        }
        for (const gh::FolderRecord &f : std::as_const(r.second)) {
            if (!step(QStringLiteral("folders"), res->folders, 0))
                return false;
            const QByteArray name = hub.bytesOf(f.name, QStringLiteral("GetName"), {s, gh::uuidValue(f.id)});
            const GhUuid here = makeFolder(f.id, folderMap.value(src), name, f.kind, f.owner, f.created, f.modified);
            if (here.isNull())
                continue;
            folderMap.insert(f.id, here);
            if (!walk(f.id, depth + 1))
                return false;
        }
        return true;
    };
    if (!walk(from, 0)) {
        *error = QStringLiteral("cancelled");
        return false;
    }

    // 5. Files: each once (into its first source link that is part of the
    // import), then its further links in the source's order.
    const QString stateDir = o.stateDir.isEmpty() ? st.config().dataDir + QStringLiteral("/imports") : o.stateDir;
    const QString statePath = stateDir + u'/' + stateName(o);
    QSet<QString> completed;
    if (o.resume) {
        QFile f(statePath);
        if (f.open(QIODevice::ReadOnly))
            for (const QJsonValue v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("completed_folders")).toArray())
                completed.insert(v.toString());
    }
    auto saveState = [&] {
        if (o.dryRun)
            return;
        QDir().mkpath(stateDir);
        QSaveFile f(statePath);
        QJsonArray done;
        for (const QString &c : std::as_const(completed))
            done.append(c);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(QJsonDocument(QJsonObject{{QStringLiteral("source"), QStringLiteral("%1@%2:%3").arg(o.server, o.host).arg(o.port)},
                                              {QStringLiteral("updated"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                                              {QStringLiteral("completed_folders"), done}})
                        .toJson());
            f.commit();
        }
    };
    QSet<GhUuid> handled;
    QElapsedTimer pace;
    pace.start();
    QSet<int> unknownOwners;
    for (const GhUuid &src : std::as_const(order)) {
        const GhUuid folderHere = folderMap.value(src);
        if (folderHere.isNull())
            continue;
        if (completed.contains(src.toEngineString(false)))
            continue;
        auto r = hub.await<QList<gh::FileRecord>>([&](auto cb) { hub.client().listFiles(src, nullptr, cb); });
        if (r.first) {
            note(QStringLiteral("cannot list the files of %1: %2").arg(src.toEngineString(), r.first.message()));
            continue;
        }
        for (const gh::FileRecord &rec : std::as_const(r.second)) {
            if (!step(QStringLiteral("files"), res->files + res->present, 0)) {
                saveState();
                *error = QStringLiteral("cancelled");
                return false;
            }
            const QByteArray linkName = hub.bytesOf(rec.name, QStringLiteral("GetLinkName"), {s, gh::uuidValue(src), gh::uuidValue(rec.id)});
            const DbNode here = o.dryRun ? DbNode() : st.node(rec.id);
            if (handled.contains(rec.id) || here.isFile()) {
                // Already imported (this run or before): the link of this folder only.
                if (!handled.contains(rec.id))
                    ++res->present;
                handled.insert(rec.id);
                if (!o.dryRun && !st.link(folderHere, rec.id) && st.fileByLinkName(folderHere, linkName, rec.type).isNull()
                    && st.node(rec.id).isFile() && st.addLink(folderHere, rec.id, linkName))
                    ++res->links;
                continue;
            }
            if (here.valid()) {
                note(QStringLiteral("skipped %1: its id is a folder here").arg(QString::fromUtf8(linkName)));
                ++res->skipped;
                continue;
            }
            handled.insert(rec.id);
            if (o.dryRun) {
                ++res->files;
                res->bytes += rec.size;
                continue;
            }
            gh::GhReadOptions ro;
            ro.links = true;
            auto fr = hub.await<gh::GhFileContent>([&](auto cb) { hub.client().readFile(rec.id, nullptr, cb, ro); });
            if (fr.first) {
                note(QStringLiteral("skipped %1 (%2): %3").arg(QString::fromUtf8(linkName), rec.id.toEngineString(), fr.first.message()));
                ++res->skipped;
                continue;
            }
            const gh::GhFileContent &content = fr.second;
            // V§7 verification against the source's stored checksum.
            const quint64 sum = v7(content.units);
            if (sum != rec.checksum) {
                ++res->mismatches;
                res->messages << QStringLiteral("%1: source checksum %2, recomputed %3%4")
                                     .arg(QString::fromUtf8(linkName))
                                     .arg(rec.checksum, 16, 16, QLatin1Char('0'))
                                     .arg(sum, 16, 16, QLatin1Char('0'))
                                     .arg(content.references.isEmpty() ? QString() : QStringLiteral(" (has references, V§7)"));
            }
            // Links in the source's order; the first one that is part of the import is the primary.
            QList<QPair<GhUuid, QByteArray>> links;
            for (const gh::GhFolderLink &l : content.links.folders) {
                const GhUuid f = folderMap.value(l.folder);
                if (f.isNull())
                    continue;
                const QByteArray ln = l.folder == src ? linkName
                                                      : hub.bytesOf(l.linkName, QStringLiteral("GetLinkName"),
                                                                    {s, gh::uuidValue(l.folder), gh::uuidValue(rec.id)});
                links.append({f, ln});
            }
            if (links.isEmpty())
                links.append({folderHere, linkName});
            if (st.fileByLinkName(links.first().first, links.first().second, rec.type).isNull() == false) {
                note(QStringLiteral("skipped %1: a file of that name and type exists in the target folder").arg(QString::fromUtf8(links.first().second)));
                ++res->skipped;
                continue;
            }
            DbCommit c;
            c.create = true;
            c.id = rec.id;
            c.folder = links.first().first;
            c.name = links.first().second;
            c.type = rec.type;
            c.owner = st.user(rec.owner) ? rec.owner : 1;
            if (!st.user(rec.owner) && !unknownOwners.contains(rec.owner)) {
                unknownOwners.insert(rec.owner);
                note(QStringLiteral("owner %1 does not exist here (import users with --users); files get owner 1").arg(rec.owner));
            }
            c.access = rec.access ? rec.access & 0x0FFF : 0x0FFF;
            const int modifiedBy = hub.call(QStringLiteral("GetModifiedUser"), {s, gh::uuidValue(rec.id)}, &e).value(0).toInt();
            c.user = !e && st.user(modifiedBy) ? modifiedBy : c.owner;
            c.module = QStringLiteral("obc-db import-hub");
            c.created = rec.created ? rec.created : now;
            c.modified = rec.modified ? rec.modified : c.created;
            {
                const QVariantList oc = hub.call(QStringLiteral("GetFileOriginalChecksum"), {s, gh::uuidValue(rec.id), QByteArray()}, &e);
                if (!e && oc.value(0).toBool() && oc.value(1).toByteArray().size() == 16)
                    c.originalChecksum = oc.value(1).toByteArray();
            }
            for (const gh::GhUnit &u : content.units) {
                DbUnitData d;
                d.index = u.index;
                d.framed = u.framed;
                for (int k = 0; k < u.attributes.size(); ++k)
                    d.attrs.append({quint16(k), u.attributes[k]});
                d.bytes = u.bytes;
                c.units.append(d);
                res->bytes += u.bytes.size();
            }
            c.refs = content.references;
            if (o.keywords)
                for (int k : rec.keywords)
                    if (keywordOk.contains(k) && c.keywords.size() < 20)
                        c.keywords.append(k);
            QString ce;
            if (!st.commit(c, nullptr, &ce)) {
                note(QStringLiteral("skipped %1: %2").arg(QString::fromUtf8(c.name), ce));
                ++res->skipped;
                continue;
            }
            ++res->files;
            for (int i = 1; i < links.size(); ++i) {
                if (st.link(links[i].first, c.id) || !st.fileByLinkName(links[i].first, links[i].second, rec.type).isNull())
                    continue;
                if (st.addLink(links[i].first, c.id, links[i].second))
                    ++res->links;
            }
            if (o.rate > 0) {
                const qint64 want = qint64(1000.0 * double(res->files) / o.rate);
                if (pace.elapsed() < want)
                    QThread::msleep(quint32(want - pace.elapsed()));
            }
        }
        completed.insert(src.toEngineString(false));
        saveState();
        step(QStringLiteral("files"), res->files + res->present, 0);
    }

    // 6. User settings and add-ons (HQL SELECT only).
    auto copyTable = [&](const QByteArray &table, int *count) {
        const QString stmt = QStringLiteral("SELECT * FROM [%1]").arg(QString::fromLatin1(table));
        if (!stmt.startsWith(QLatin1String("SELECT ")))
            return; // read-only importer: SELECT statements only
        const auto local = st.hqlTable(table);
        if (!local)
            return;
        auto r = hub.await<gh::HqlResult>([&](auto cb) { hub.client().hql(stmt, nullptr, cb); });
        if (r.first) {
            note(QStringLiteral("%1 not copied: %2").arg(QString::fromLatin1(table), r.first.message()));
            return;
        }
        QList<int> srcIndex;
        for (const DbHqlColumn &col : local->columns) {
            int idx = -1;
            for (int i = 0; i < r.second.header.columns.size(); ++i)
                if (r.second.header.columns[i].name.compare(QString::fromLatin1(col.name), Qt::CaseInsensitive) == 0)
                    idx = i;
            srcIndex.append(idx);
        }
        for (const QList<gh::HqlCell> &row : std::as_const(r.second.rows)) {
            if (row.isEmpty())
                continue;
            DbHqlRow out;
            out.tableId = local->id;
            out.rowId = row.first().rowId;
            out.created = now;
            if (st.hqlRow(out.rowId))
                continue;
            for (int idx : srcIndex) {
                DbCell cell;
                if (idx >= 0 && idx < row.size() && !row[idx].isNull) {
                    cell.isNull = false;
                    cell.bytes = row[idx].raw;
                }
                out.cells.append(cell);
            }
            if (o.dryRun || st.insertHqlRow(out))
                ++*count;
        }
    };
    if (o.settings) {
        step(QStringLiteral("settings"), 0, 0);
        copyTable("viz_UserSettings", &res->settings);
    }
    if (o.addons) {
        step(QStringLiteral("add-ons"), 0, 0);
        for (const char *t : {"sys_AddOn", "sys_AddOn_Template", "sys_AddOn_Template_GroupInfo"})
            copyTable(t, &res->addons);
    }
    step(QStringLiteral("done"), res->files + res->present, res->files + res->present);
    if (!o.dryRun) {
        st.journal(0, QStringLiteral("Imported from %1@%2:%3: %4 folders, %5 files, %6 links, %7 users")
                          .arg(o.server, o.host)
                          .arg(o.port)
                          .arg(res->folders)
                          .arg(res->files)
                          .arg(res->links)
                          .arg(res->users)
                          .toUtf8(),
                   {}, 0, DbStore::serverApplicationId());
    }
    return true;
}

} // namespace obc::db
