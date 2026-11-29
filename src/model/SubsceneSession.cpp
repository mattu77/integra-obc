#include "SubsceneSession.h"

#include "SceneSession.h"
#include "TreeCommands.h"
#include "engine/CommandBackend.h"
#include "engine/ReplyParser.h"

#include <QRegularExpression>

namespace obc {

namespace subscene {

namespace {
QString base(int host)
{
    return cmd::loc(host) + QStringLiteral("*SUBSCENE");
}
} // namespace

QString placeholderMutation(int host)
{
    return base(host) + QStringLiteral(" SET SUBSCENE*SUBSCENE");
}

QString assignMutation(int host, const QString &uuid)
{
    return base(host) + QStringLiteral(" SET ") + uuid;
}

QString deleteMutation(int host)
{
    return base(host) + QStringLiteral(" DELETE");
}

QString requestedFormatSet(int host, const QString &format)
{
    return base(host) + QStringLiteral("*REQUESTED_FORMAT SET ") + format;
}

QString get(int host)
{
    return base(host) + QStringLiteral(" GET");
}

QString isGrouped(int host)
{
    return base(host) + QStringLiteral(" IS_GROUPED");
}

QString group(int host)
{
    return base(host) + QStringLiteral(" GROUP");
}

QString ungroup(int host)
{
    return base(host) + QStringLiteral(" UNGROUP");
}

QString saveToDatabase(int host)
{
    return base(host) + QStringLiteral(" SAVE_TO_DATABASE");
}

QString reEstablish(int host)
{
    return base(host) + QStringLiteral(" RE_ESTABLISH");
}

QString treeGetEx(int host)
{
    return base(host) + QStringLiteral("*TREE GET_EX 1 1 0 1");
}

QList<SceneTreeRow> parseSubsceneTree(const QString &payload)
{
    // "{2/g/1 56241 …}" -> "{1 56241 …}" (E§4.2).
    QString p = payload;
    static const QRegularExpression prefix(QStringLiteral(R"(\{(\s*)(?:\d+/)*g/)"));
    p.replace(prefix, QStringLiteral("{\\1"));
    return parseTreeGetEx(p);
}

bool State::anyLocked() const
{
    for (const SceneTreeRow &r : rows)
        if (r.locked)
            return true;
    return false;
}

} // namespace subscene

QList<OverviewEntry> parseOverview(const QString &payload)
{
    QList<OverviewEntry> out;
    for (const QString &line : payload.split(u'\n', Qt::SkipEmptyParts)) {
        const QList<ReplyValue> v = ReplyParser::parse(line);
        if (v.isEmpty() || !v[0].isList() || v[0].items.size() < 4)
            continue;
        const ReplyValue &g = v[0];
        OverviewEntry e;
        e.path = g.at(0).toString();
        e.depth = int(e.path.count(u'/')) + 1;
        e.kind = g.at(1).toString();
        e.name = g.at(2).toString();
        e.object = g.at(3).toString();
        const QString h = g.at(6).toString();
        if (!g.at(6).isList() && reply::isHandle(h))
            e.handle = h;
        out.append(e);
    }
    return out;
}

QString overviewGet(const QString &scene)
{
    return scene + QStringLiteral("*MEDIA_ASSETS*OVERVIEW*H_DATA GET");
}

// ---------------------------------------------------------------------------

SubsceneSession::SubsceneSession(CommandBackend *link, SceneSession *session, QObject *parent)
    : QObject(parent)
    , m_link(link)
    , m_session(session)
{
}

void SubsceneSession::setHost(int host)
{
    ++m_gen;
    m_state = {};
    m_state.host = host;
    m_busy = 0;
    if (host)
        read();
    else
        emit changed();
}

void SubsceneSession::refresh()
{
    if (m_state.host)
        read();
}

void SubsceneSession::read(std::function<void()> after)
{
    if (!m_link || !m_state.host) {
        if (after)
            after();
        return;
    }
    const int gen = m_gen;
    const int h = m_state.host;
    ++m_busy;
    auto st = std::make_shared<subscene::State>();
    st->host = h;
    auto finish = [this, gen, st, after] {
        if (gen != m_gen)
            return;
        st->valid = true;
        m_state = *st;
        if (m_busy > 0)
            --m_busy;
        emit changed();
        if (after)
            after();
    };
    m_link->send(subscene::get(h), this, [this, gen, h, st, finish](const EngineReply &r) {
        if (gen != m_gen)
            return;
        st->wrapper = reply::toHandle(r).value_or(QString());
        st->assigned = !st->wrapper.isEmpty();
        // Most properties on the wrapper answer "Command map is malformed":
        // only the verified reads are sent (E§4.2).
        m_link->send(cmd::loc(h) + QStringLiteral("*SUBSCENE*REQUESTED_FORMAT GET"), this, [st](const EngineReply &f) {
            st->requestedFormat = f.ok() ? f.trimmed() : QString();
        });
        if (!st->assigned) {
            m_link->send(QStringLiteral("MAIN VERSION"), this, [finish](const EngineReply &) { finish(); });
            return;
        }
        m_link->send(cmd::loc(h) + QStringLiteral("*SUBSCENE*ACTIVE_FORMAT GET"), this, [st](const EngineReply &f) {
            st->activeFormat = f.ok() ? f.trimmed() : QString();
        });
        m_link->send(cmd::loc(h) + QStringLiteral("*SUBSCENE*NAME GET"), this,
                     [st](const EngineReply &n) { st->name = n.ok() ? n.trimmed() : QString(); });
        m_link->send(cmd::loc(h) + QStringLiteral("*SUBSCENE*UUID GET"), this,
                     [st](const EngineReply &u) { st->uuid = reply::toUuid(u).value_or(QString()); });
        m_link->send(subscene::isGrouped(h), this, [st](const EngineReply &g) { st->grouped = reply::toInt(g).value_or(1) != 0; });
        m_link->send(subscene::treeGetEx(h), this, [st, finish](const EngineReply &t) {
            st->rows = t.ok() ? subscene::parseSubsceneTree(t.payload) : QList<SceneTreeRow>{};
            finish();
        });
    });
}

void SubsceneSession::addPlaceholder(int host, std::function<void()> after)
{
    if (!m_session || !host)
        return;
    m_session->containerEdit({host}, QStringLiteral("Add Subscene"), {subscene::placeholderMutation(host)}, true,
                             [this, host, after] {
                                 ++m_gen;
                                 m_state = {};
                                 m_state.host = host;
                                 m_busy = 0;
                                 read(after);
                             });
}

void SubsceneSession::assign(const QString &uuid, std::function<void()> after)
{
    const int h = m_state.host;
    if (!m_session || !h || uuid.isEmpty())
        return;
    // An ordinary REMEMBER bracket on the container; the engine loads a
    // template copy of the scene (E§4.1, §4.3).
    m_session->containerEdit({h}, QStringLiteral("Add Scene"), {subscene::assignMutation(h, uuid)}, true,
                             [this, after] { read(after); });
}

void SubsceneSession::setRequestedFormat(const QString &format)
{
    if (!m_link || !m_state.host)
        return;
    m_link->send(subscene::requestedFormatSet(m_state.host, format.trimmed()));
}

void SubsceneSession::group(std::function<void()> after)
{
    const int h = m_state.host;
    if (!m_session || !h)
        return;
    // No step is recorded; the bracket triggers the tree re-read (E§4.4).
    m_session->treeBracket(QStringLiteral("Group"), {subscene::group(h)}, [this, after] { read(after); });
}

void SubsceneSession::ungroup(std::function<void()> after)
{
    const int h = m_state.host;
    if (!m_session || !h)
        return;
    m_session->treeBracket(QStringLiteral("Ungroup"), {subscene::ungroup(h)}, [this, after] { read(after); });
}

void SubsceneSession::remove(std::function<void()> after)
{
    const int h = m_state.host;
    if (!m_session || !h)
        return;
    m_session->containerEdit({h}, QStringLiteral("Delete SUBSCENE"), {subscene::deleteMutation(h)}, true,
                             [this, after] { read(after); });
}

void SubsceneSession::reEstablish(std::function<void(bool, const QString &)> after)
{
    const int h = m_state.host;
    if (!m_session || !m_link || !h)
        return;
    m_session->runQueued([this, h, after](std::function<void()> done) {
        m_link->send(subscene::reEstablish(h), this, [this, after, done](const EngineReply &r) {
            // Host-side edits are dropped and every subscene handle changes.
            m_session->refresh();
            read([after, r] {
                if (after)
                    after(r.ok(), r.ok() ? r.trimmed() : r.errorReason);
            });
            done();
        });
    });
}

void SubsceneSession::saveToDatabase(bool unlockFirst, std::function<void(bool, const QString &)> after)
{
    const int h = m_state.host;
    if (!m_session || !m_link || !h || !m_state.assigned)
        return;
    const bool wasGrouped = m_state.grouped;
    // SAVE_TO_DATABASE in the session queue; `then` runs after the re-read.
    auto save = [this, h, after, wasGrouped, unlockFirst] {
        m_session->runQueued([this, h, after, wasGrouped, unlockFirst](std::function<void()> done) {
            m_link->send(subscene::saveToDatabase(h), this, [this, h, after, done, wasGrouped, unlockFirst](const EngineReply &r) {
                const bool ok = r.ok() && r.trimmed().contains(QLatin1String("Saved"), Qt::CaseInsensitive);
                const QString text = r.ok() ? r.trimmed() : r.errorReason;
                auto report = [after, ok, text] {
                    if (after)
                        after(ok, text);
                };
                if (unlockFirst && !wasGrouped)
                    m_session->treeBracket(QStringLiteral("Ungroup"), {subscene::ungroup(h)}, [this, report] { read(report); });
                else
                    read(report);
                done();
            });
        });
    };
    if (!unlockFirst) {
        save();
        return;
    }
    // The saved scene would keep the `lock = 1` flags of an ungroup (E§4.4):
    // unlock the subscene containers while they are real rows, group (saved
    // grouped, as verified), save; an ungrouped subscene is ungrouped again.
    QList<int> known;
    for (const SceneTreeRow &r : std::as_const(m_state.rows))
        known << r.handle;
    auto unlockGroupSave = [this, h, save, known] {
        // The ungroup keeps the handles (E§4.2/§4.4); use the fresh rows when there are any.
        QList<int> handles = known;
        for (const SceneTreeRow &r : std::as_const(m_state.rows))
            if (!handles.contains(r.handle))
                handles << r.handle;
        QStringList unlocks;
        for (int c : std::as_const(handles))
            unlocks << cmd::lockSet(c, false);
        m_session->runQueued([this, unlocks](std::function<void()> done) {
            for (const QString &u : unlocks)
                m_link->send(u);
            m_link->send(QStringLiteral("MAIN VERSION"), this, [done](const EngineReply &) { done(); });
        });
        m_session->treeBracket(QStringLiteral("Group"), {subscene::group(h)}, [this, save] { read(save); });
    };
    if (wasGrouped)
        ungroup(unlockGroupSave);
    else
        unlockGroupSave();
}

} // namespace obc
