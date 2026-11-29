#include "SceneLifecycle.h"

#include "TreeCommands.h"
#include "engine/CommandBackend.h"

#include <QRegularExpression>

namespace obc {

bool isNullUuid(const QString &uuid)
{
    QString u = uuid;
    u.remove(u'<').remove(u'>').remove(u'-').remove(u'0');
    return u.trimmed().isEmpty();
}

bool SceneInfoEntry::saved() const
{
    return !uuid.isEmpty() && !isNullUuid(uuid);
}

QList<SceneInfoEntry> parseSceneInfoEntries(const QString &payload)
{
    QList<SceneInfoEntry> out;
    static const QRegularExpression head(QStringLiteral(R"(^\s*(#\d+)\s*,\s*(<[0-9A-Fa-f-]+>))"));
    static const QRegularExpression field(QStringLiteral(R"(([#\w]+)\s*=\s*(\d+))"));
    for (const QString &line : payload.split(u'\n', Qt::SkipEmptyParts)) {
        const auto m = head.match(line);
        if (!m.hasMatch())
            continue;
        SceneInfoEntry e;
        e.handle = m.captured(1);
        e.uuid = m.captured(2).toUpper();
        auto it = field.globalMatch(line.mid(m.capturedEnd()));
        while (it.hasNext()) {
            const auto f = it.next();
            const QString k = f.captured(1);
            const int v = f.captured(2).toInt();
            if (k == QLatin1String("#ref"))
                e.ref = v;
            else if (k == QLatin1String("channel"))
                e.channel = v;
            else if (k == QLatin1String("session"))
                e.session = v != 0;
        }
        out.append(e);
    }
    return out;
}

QString scenePathFromLocation(const QString &locationPath)
{
    QString p = locationPath.trimmed();
    if (p.startsWith(QLatin1String("SCENE*")))
        p = p.mid(6);
    if (p.isEmpty() || p.startsWith(u'#'))
        return {};
    return u'/' + p;
}

namespace scmd {

QString sceneInfo()
{
    return QStringLiteral("SCENE INFO");
}

QString isChanged(const QString &scene)
{
    return QStringLiteral("SCENE IS_CHANGED ") + scene;
}

QString markUnchanged(const QString &scene)
{
    return QStringLiteral("SCENE MARK_UNCHANGED \"%1\"").arg(scene);
}

QString reload(const QString &scene)
{
    return QStringLiteral("SCENE RELOAD \"%1\"").arg(scene);
}

QString save(const QString &scene)
{
    return QStringLiteral("SCENE SAVE \"%1\"").arg(scene);
}

QString saveAs(const QString &scene, const QString &path)
{
    return QStringLiteral("SCENE SAVE_AS \"%1\" \"%2\"").arg(scene, path);
}

QString newScene()
{
    return QStringLiteral("SCENE NEW \"\" \"\"");
}

QString close(const QString &scene)
{
    return QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(scene);
}

QString nameGet(const QString &scene)
{
    return scene + QStringLiteral("*NAME GET");
}

QString uuidGet(const QString &scene)
{
    return scene + QStringLiteral("*UUID GET");
}

QString locationPathGet(const QString &scene)
{
    return scene + QStringLiteral("*LOCATION_PATH GET");
}

QString isLocked(const QString &uuid)
{
    return QStringLiteral("DATABASE ISLOCKED ") + uuid;
}

QString lock(const QString &uuid)
{
    return QStringLiteral("DATABASE LOCK ") + uuid;
}

QString unlock(const QString &uuid)
{
    return QStringLiteral("DATABASE UNLOCK ") + uuid;
}

QString showOnEditor(const QString &editor, const QString &scene)
{
    return QStringLiteral("%1*MAIN_LAYER SET_OBJECT \"%2\" USE_CONFIG_VALUE").arg(editor, scene);
}

} // namespace scmd

LockDecision LockDecision::decide(int lockingUser, int checkedOutBy, int me)
{
    LockDecision d;
    const int by = lockingUser > 0 ? lockingUser : checkedOutBy;
    d.checkedOut = lockingUser <= 0 && checkedOutBy > 0;
    d.byUser = by;
    if (by <= 0)
        d.kind = Kind::Free;
    else if (by == me)
        d.kind = Kind::OwnUser;
    else
        d.kind = Kind::OtherUser;
    // A lock by one user and a check-out by another: the other one wins.
    if (lockingUser > 0 && checkedOutBy > 0 && lockingUser == me && checkedOutBy != me) {
        d.kind = Kind::OtherUser;
        d.byUser = checkedOutBy;
        d.checkedOut = true;
    }
    return d;
}

QList<RecentScene> addRecent(QList<RecentScene> list, const RecentScene &entry, int max)
{
    if (entry.uuid.isEmpty())
        return list;
    for (qsizetype i = list.size() - 1; i >= 0; --i)
        if (list[i].uuid == entry.uuid)
            list.removeAt(i);
    list.prepend(entry);
    while (list.size() > max)
        list.removeLast();
    return list;
}

SceneLifecycle::SceneLifecycle(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
}

void SceneLifecycle::queryChanged(const QString &scene, QObject *ctx, std::function<void(bool, bool)> cb)
{
    if (!m_link || !reply::isHandle(scene)) {
        cb(false, false);
        return;
    }
    m_link->send(scmd::isChanged(scene), ctx, [cb](const EngineReply &r) {
        const auto v = reply::toInt(r);
        cb(v.value_or(0) != 0, v.has_value());
    });
}

void SceneLifecycle::revert(const QString &scene, bool resetInstance, QObject *ctx,
                            std::function<void(bool, const QString &)> done)
{
    if (!m_link || !reply::isHandle(scene)) {
        done(false, QStringLiteral("no scene"));
        return;
    }
    QPointer<CommandBackend> link = m_link;
    link->send(scmd::reload(scene), ctx, [link, scene, resetInstance, ctx, done](const EngineReply &r) {
        if (!r.ok()) {
            done(false, r.errorReason.isEmpty() ? r.payload : r.errorReason);
            return;
        }
        if (!link)
            return done(false, QStringLiteral("disconnected"));
        // The reload leaves the dirty flag set (E§3.3).
        link->send(scmd::markUnchanged(scene), ctx, [link, scene, resetInstance, ctx, done](const EngineReply &m) {
            if (!m.ok() || !link) {
                done(false, m.errorReason);
                return;
            }
            if (resetInstance) {
                link->send(cmd::instancePop(scene), ctx, [](const EngineReply &) {});
                link->send(cmd::instancePush(scene), ctx, [](const EngineReply &) {});
            }
            link->send(scmd::isChanged(scene), ctx, [done](const EngineReply &c) {
                const auto v = reply::toInt(c);
                if (v && *v != 0)
                    done(false, QStringLiteral("the scene is still marked as changed after the reload"));
                else
                    done(true, QString());
            });
        });
    });
}

void SceneLifecycle::showScene(const QString &editor, const QString &scene, bool pushInstance, QObject *ctx,
                               std::function<void(bool, const QString &)> done)
{
    if (!m_link || editor.isEmpty() || !reply::isHandle(scene)) {
        done(false, QStringLiteral("no editor or scene"));
        return;
    }
    QPointer<CommandBackend> link = m_link;
    link->send(scmd::showOnEditor(editor, scene), ctx, [link, scene, pushInstance, ctx, done](const EngineReply &r) {
        if (!r.ok()) {
            done(false, r.errorReason);
            return;
        }
        if (pushInstance && link) {
            link->send(cmd::instancePush(scene), ctx, [done](const EngineReply &p) { done(p.ok(), p.errorReason); });
            return;
        }
        done(true, QString());
    });
}

void SceneLifecycle::createSceneAsset(const QString &path, QObject *ctx,
                                      std::function<void(const QString &, const QString &)> done)
{
    if (!m_link || !path.startsWith(u'/')) {
        done(QString(), QStringLiteral("invalid path"));
        return;
    }
    // SCENE NEW "/folder/name" "" fails (E§3.2): new scratch scene + SAVE_AS.
    // The temporary scene is closed on every path, also when `ctx` goes away
    // or the save fails (G2): the replies are bound to the backend, and only
    // `done` depends on the caller.
    QPointer<CommandBackend> link = m_link;
    QPointer<QObject> caller = ctx;
    auto finish = [caller, hasCaller = ctx != nullptr, done](const QString &uuid, const QString &error) {
        if (!hasCaller || caller)
            done(uuid, error);
    };
    link->send(scmd::newScene(), link, [link, path, finish](const EngineReply &r) {
        const auto h = reply::toHandle(r);
        if (!h || !link) {
            finish(QString(), r.errorReason.isEmpty() ? r.payload : r.errorReason);
            return;
        }
        const QString scene = *h;
        link->send(scmd::saveAs(scene, path), link, [link, scene, finish](const EngineReply &s) {
            const auto uuid = reply::toUuid(s);
            if (!link)
                return finish(QString(), QStringLiteral("disconnected"));
            // The scratch scene is on no editor: close it with an id (E§3.5).
            link->send(scmd::close(scene), link, [uuid, s, finish](const EngineReply &) {
                if (!uuid)
                    finish(QString(), s.errorReason.isEmpty() ? s.payload : s.errorReason);
                else
                    finish(*uuid, QString());
            });
        });
    });
}

void SceneLifecycle::save(const QString &scene, QObject *ctx, std::function<void(bool, const QString &)> done)
{
    if (!m_link || !reply::isHandle(scene)) {
        done(false, QStringLiteral("no scene"));
        return;
    }
    m_link->send(scmd::save(scene), ctx, [done](const EngineReply &r) { done(r.ok(), r.errorReason); });
}

} // namespace obc
