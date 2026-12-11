#include "ControlExecutor.h"

#include "ActionCommands.h"

#include <QTimer>

#include <memory>

namespace obc::control {

// --- EnginePool --------------------------------------------------------------------------------

EnginePool::EnginePool(QObject *parent)
    : QObject(parent)
{
}

QList<EngineConnection *> EnginePool::connections() const
{
    QList<EngineConnection *> out;
    for (const EngineDef &e : m_setup.engines)
        if (EngineConnection *c = m_connections.value(e.id))
            out << c;
    return out;
}

void EnginePool::setTimings(int reconnectMs, int replyTimeoutMs)
{
    m_reconnectMs = reconnectMs;
    m_replyTimeoutMs = replyTimeoutMs;
    for (EngineConnection *c : std::as_const(m_connections)) {
        c->setReconnectInterval(reconnectMs);
        c->setReplyTimeout(replyTimeoutMs);
    }
}

void EnginePool::apply(const EngineSetup &setup)
{
    EngineSetup s = setup;
    s.normalise();
    QHash<QString, EngineConnection *> keep;
    for (const EngineDef &e : s.engines) {
        EngineConnection *c = m_connections.take(e.id);
        if (c && !(c->def() == e)) {
            c->stop();
            c->deleteLater();
            c = nullptr;
        }
        if (!c) {
            c = new EngineConnection(e, this);
            c->setReconnectInterval(m_reconnectMs);
            c->setReplyTimeout(m_replyTimeoutMs);
            const QString id = e.id;
            connect(c, &EngineConnection::stateChanged, this, [this, id] { emit engineStateChanged(id); });
            c->start();
        }
        keep.insert(e.id, c);
    }
    for (EngineConnection *gone : std::as_const(m_connections)) {
        gone->stop();
        gone->deleteLater();
    }
    m_connections = keep;
    m_setup = s;
    emit setupChanged();
}

// --- ControlExecutor ---------------------------------------------------------------------------

struct ControlExecutor::Run
{
    QString rootId;
    Verb verb = Verb::Execute;
    bool preview = false;
    QString previewChannel;
};

namespace {
struct GroupRun
{
    QList<Action> kids;
    Verb verb = Verb::Execute;
    QString channel;
    int pending = 0;
    QStringList errors;
    ControlExecutor::DoneFn done;
};
} // namespace

ControlExecutor::ControlExecutor(EnginePool *pool, QObject *parent)
    : QObject(parent)
    , m_pool(pool)
{
}

QString ControlExecutor::programName() const
{
    const ChannelDef *p = m_pool ? m_pool->setup().program() : nullptr;
    return p ? p->name : QString();
}

void ControlExecutor::reset()
{
    const QStringList ids = m_states.keys();
    m_states.clear();
    m_layerOwner.clear();
    for (const QString &id : ids)
        emit stateChanged(id);
}

ActionState ControlExecutor::state(const QString &actionId, const QString &channel) const
{
    const QString ch = channel.isEmpty() ? programName() : channel;
    ActionState s = m_states.value(actionId).value(ch);
    if (s.busy > 0)
        s.kind = StateKind::Sending;
    else if (!s.error.isEmpty())
        s.kind = StateKind::Error;
    else if (ownsLayer(actionId, ch))
        s.kind = StateKind::OnAir;
    else
        s.kind = StateKind::Idle;
    return s;
}

bool ControlExecutor::templateOnAir(const Project &p, const QString &id) const
{
    const Action *a = p.find(id);
    if (!a || a->kind() != ActionType::Template)
        return false;
    const Action *top = p.topLevelOf(id);
    return state(id, a->channel).kind == StateKind::OnAir || (top && state(top->id, top->channel).kind == StateKind::OnAir);
}

bool ControlExecutor::ownsLayer(const QString &actionId, const QString &channel) const
{
    const auto layers = m_layerOwner.value(channel);
    for (auto it = layers.begin(); it != layers.end(); ++it)
        if (it.value() == actionId)
            return true;
    return false;
}

void ControlExecutor::setLayerOwner(const QString &channel, const QString &layer, const QString &owner)
{
    QString &slot = m_layerOwner[channel][layer];
    const QString prev = slot;
    slot = owner;
    if (!prev.isEmpty() && prev != owner)
        emit stateChanged(prev);
    if (!owner.isEmpty())
        emit stateChanged(owner);
}

void ControlExecutor::updateState(const QString &actionId, const QString &channel, std::function<void(ActionState &)> fn)
{
    fn(m_states[actionId][channel]);
    emit stateChanged(actionId);
}

void ControlExecutor::log(const QString &action, const QString &engine, const QString &command, const QString &reply, bool error)
{
    emit logged(LogEntry{QDateTime::currentDateTime(), action, engine, command, reply, error, {}});
}

bool ControlExecutor::trigger(const Action &a, Verb v, DoneFn done)
{
    const auto refuse = [&](const QString &why) {
        log(a.name, {}, verbName(v), why, true);
        if (done)
            QTimer::singleShot(0, this, [done, why] { done(false, why); });
        return false;
    };
    if (!m_pool)
        return refuse(QStringLiteral("no renderers"));
    if (!supports(a, v))
        return refuse(QStringLiteral("%1 has no %2").arg(typeTitle(a.kind()), verbName(v)));
    const EngineSetup &setup = m_pool->setup();
    QString channel;
    auto run = std::make_shared<Run>();
    run->rootId = a.id;
    run->verb = v;
    if (v == Verb::Preview) {
        const ChannelDef *p = setup.preview();
        if (!p)
            return refuse(QStringLiteral("no Preview channel configured"));
        channel = p->name;
        run->preview = true;
        run->previewChannel = p->name;
    } else if (!a.channel.isEmpty()) {
        if (!setup.channel(a.channel))
            return refuse(QStringLiteral("no channel %1").arg(a.channel));
        channel = a.channel;
    } else {
        channel = programName();
    }
    updateState(a.id, channel, [](ActionState &s) {
        ++s.busy;
        s.error.clear();
    });
    const QString id = a.id;
    runAction(run, a, v, channel, true, [this, id, channel, v, done](bool ok, const QString &error) {
        updateState(id, channel, [&](ActionState &s) {
            s.busy = qMax(0, s.busy - 1);
            s.error = ok ? QString() : (error.isEmpty() ? QStringLiteral("failed") : error);
        });
        emit finished(id, v, ok, error);
        if (done)
            done(ok, error);
    });
    return true;
}

bool ControlExecutor::cleanUpAllChannels(DoneFn done)
{
    const QList<ChannelDef> channels = m_pool ? m_pool->setup().channels : QList<ChannelDef>{};
    if (channels.isEmpty()) {
        if (done)
            QTimer::singleShot(0, this, [done] { done(false, QStringLiteral("no channel")); });
        return false;
    }
    struct Agg {
        int pending = 0;
        QStringList errors;
    };
    auto agg = std::make_shared<Agg>();
    agg->pending = int(channels.size());
    for (const ChannelDef &c : channels) {
        Action a = Action::create(ActionType::Cleanup, QStringLiteral("Clean up %1").arg(c.name));
        a.channel = c.name;
        const QString name = c.name;
        trigger(a, Verb::Execute, [agg, done, name](bool ok, const QString &error) {
            if (!ok)
                agg->errors << QStringLiteral("%1: %2").arg(name, error);
            if (--agg->pending == 0 && done)
                done(agg->errors.isEmpty(), agg->errors.join(QStringLiteral("; ")));
        });
    }
    return true;
}

void ControlExecutor::runAction(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, bool waitDelay, DoneFn done)
{
    const bool timed = v == Verb::Execute || v == Verb::Preview;
    auto go = [this, run, a, v, channel, done] {
        if (a.kind() == ActionType::Group)
            runGroup(run, a, v, channel, done);
        else
            runLeaf(run, a, v, channel, done);
    };
    if (waitDelay && timed && a.delayMs > 0)
        QTimer::singleShot(a.delayMs, this, go);
    else
        go();
}

void ControlExecutor::runGroup(const std::shared_ptr<Run> &run, const Action &g, Verb v, const QString &channel, DoneFn done)
{
    auto gr = std::make_shared<GroupRun>();
    for (const Action &c : g.children)
        if (supports(c, v))
            gr->kids << c;
    gr->verb = v;
    gr->channel = channel;
    gr->done = std::move(done);
    gr->pending = int(gr->kids.size());
    if (gr->kids.isEmpty()) {
        log(g.name, {}, verbName(v), QStringLiteral("no child to run"), true);
        gr->done(false, QStringLiteral("no child to run"));
        return;
    }
    const bool timed = v == Verb::Execute || v == Verb::Preview;
    // CT§2: children in order; a child's delay counts from the previous child's start.
    auto startChild = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> weakStart = startChild;
    *startChild = [this, run, gr, timed, weakStart](int i) {
        if (i >= gr->kids.size())
            return;
        const Action &c = gr->kids.at(i);
        const QString ch = run->preview ? run->previewChannel : (c.channel.isEmpty() ? gr->channel : c.channel);
        auto childDone = [gr](bool ok, const QString &error) {
            if (!ok)
                gr->errors << error;
            if (--gr->pending == 0)
                gr->done(gr->errors.isEmpty(), gr->errors.join(QStringLiteral("; ")));
        };
        auto next = weakStart.lock();
        auto go = [this, run, c, gr, ch, childDone, next, i] {
            if (!c.channel.isEmpty() && !run->preview && m_pool && !m_pool->setup().channel(c.channel)) {
                log(c.name, {}, verbName(gr->verb), QStringLiteral("no channel %1").arg(c.channel), true);
                childDone(false, QStringLiteral("no channel %1").arg(c.channel));
            } else {
                runAction(run, c, gr->verb, ch, false, childDone);
            }
            if (next)
                (*next)(i + 1);
        };
        if (timed && c.delayMs > 0)
            QTimer::singleShot(c.delayMs, this, go);
        else
            go();
    };
    // The chain keeps itself alive through the captured `next` of each pending step.
    (*startChild)(0);
}

void ControlExecutor::runLeaf(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, DoneFn done)
{
    QString why;
    const QStringList commands = commandsFor(a, v, &why);
    if (commands.isEmpty()) {
        log(a.name, {}, verbName(v), why, true);
        done(false, why);
        return;
    }
    const ChannelDef *ch = m_pool ? m_pool->setup().channel(channel) : nullptr;
    QList<EngineConnection *> targets;
    if (ch)
        for (const QString &id : ch->engines) {
            const EngineDef *e = m_pool->setup().engine(id);
            if (e && e->enabled)
                if (EngineConnection *c = m_pool->connection(id))
                    targets << c;
        }
    if (targets.isEmpty()) {
        why = QStringLiteral("channel %1 has no enabled renderer").arg(channel);
        log(a.name, {}, verbName(v), why, true);
        done(false, why);
        return;
    }
    struct Agg {
        int pending = 0;
        QStringList errors;
    };
    auto agg = std::make_shared<Agg>();
    agg->pending = int(targets.size());
    const QString name = a.name;
    const bool takes = takesLayer(a, v);
    const QStringList clears = clearedLayers(a, v);
    const QString layer = layerOf(a);
    const QString rootId = run->rootId;
    const QPointer<ControlExecutor> self(this);
    for (EngineConnection *c : targets) {
        const QString engine = c->def().name;
        c->enqueue(
            commands,
            [self, name, engine](const QString &command, const QString &reply, bool error) {
                if (self)
                    self->log(name, engine, command, reply, error);
            },
            [self, agg, done, takes, clears, layer, rootId, channel, engine, name](bool ok, const QString &error) {
                if (!self)
                    return;
                if (!ok) {
                    agg->errors << (error.startsWith(QLatin1String("ERROR")) ? QStringLiteral("%1: %2").arg(engine, error) : error);
                    if (!error.startsWith(QLatin1String("ERROR")) && !error.startsWith(QLatin1String("no reply")))
                        self->log(name, engine, {}, error, true); // a transport failure (an ERROR reply is logged already)
                }
                if (--agg->pending > 0)
                    return;
                const bool all = agg->errors.isEmpty();
                // CT§3 on air: the layer belongs to the action whose take succeeded (on every engine).
                if (all && takes)
                    self->setLayerOwner(channel, layer, rootId);
                else if (all)
                    for (const QString &l : clears)
                        self->setLayerOwner(channel, l, {});
                done(all, agg->errors.join(QStringLiteral("; ")));
            },
            // Commands that depend on a reply (CT§4 TOGGLE, Text; §5 the ControlObject's error).
            [a, v](const QString &command, const QString &reply, QStringList *next, QString *error) {
                const FollowUp f = followUp(a, v, command, reply);
                *next = f.commands;
                *error = f.error;
            });
    }
}

} // namespace obc::control
