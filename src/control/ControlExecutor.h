// Action execution of OBC Control (specs/control/README.md CT§2, §3): the engine
// pool (one EngineConnection per engine of the setup) and the executor that
// turns a verb on an action into command jobs on the engines of a channel,
// with delays, Action Group order, per-channel tile states and a log.
#pragma once

#include "ControlProject.h"
#include "EngineConnection.h"
#include "EngineSetup.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>

namespace obc::control {

class EnginePool : public QObject
{
    Q_OBJECT
public:
    explicit EnginePool(QObject *parent = nullptr);

    // Rebuilds the connections: one per engine; an engine whose definition did not
    // change keeps its connection (and its queue).
    void apply(const EngineSetup &setup);
    const EngineSetup &setup() const { return m_setup; }
    EngineConnection *connection(const QString &engineId) const { return m_connections.value(engineId); }
    QList<EngineConnection *> connections() const;

    // For tests: shorter reconnect / reply timeouts for every connection.
    void setTimings(int reconnectMs, int replyTimeoutMs);

signals:
    void engineStateChanged(const QString &engineId);
    void setupChanged();

private:
    EngineSetup m_setup;
    QHash<QString, EngineConnection *> m_connections;
    int m_reconnectMs = 3000;
    int m_replyTimeoutMs = 30000;
};

// A tile's state on one channel (CT§3).
enum class StateKind { Idle, Sending, OnAir, Error };

struct ActionState
{
    StateKind kind = StateKind::Idle;
    QString error; // the engine's reply or the local reason (Error)
    int busy = 0;  // verbs in flight
};

struct LogEntry
{
    QDateTime time;
    QString action;
    QString engine;  // "" for a local message
    QString command;
    QString reply;
    bool error = false;
    QString source;  // who asked: "" = the window, "REST" = the REST API (shown in the renderer column)
};

class ControlExecutor : public QObject
{
    Q_OBJECT
public:
    using DoneFn = std::function<void(bool ok, const QString &error)>;

    explicit ControlExecutor(EnginePool *pool, QObject *parent = nullptr);

    // Runs `v` on `a` (a copy is taken): Preview runs Execute on the Preview channel;
    // the other verbs on the action's channel (default: Program). Execute and Preview
    // wait the action's delay first. `done` (optional) after every reply.
    // Returns false (and logs why) when nothing can be sent at all.
    bool trigger(const Action &a, Verb v, DoneFn done = {});
    // Clean Up All Channels (notes C2.1): Cleanup Renderer's commands on every channel
    // (no confirmation here; the window asks first). `done` once every channel answered;
    // false when there is no channel.
    bool cleanUpAllChannels(DoneFn done = {});

    // The state of the action on a channel ("" = Program).
    ActionState state(const QString &actionId, const QString &channel = {}) const;
    // Channels on which the action is not idle.
    QHash<QString, ActionState> states(const QString &actionId) const { return m_states.value(actionId); }
    // Forgets every state (a new project).
    void reset();
    // Notes C2.1: Enter in a tile field sends Update only while the template `id` is on
    // air: it, or its top-level group, owns a layer of its channel. False for anything
    // that is not a template.
    bool templateOnAir(const Project &p, const QString &id) const;

    // CT§12.2, §13.4: Transition Logic per renderer. The master OBC Control loaded on a renderer's
    // MAIN_LAYER and the state it keeps per TL layer (S₀; `O` when unknown).
    QString tlMaster(const QString &engineId) const { return m_tl.value(engineId).master; }
    QString tlState(const QString &engineId, const QString &layer) const;
    // The TL layers of a channel that hold a taken object: layer → the action (or page) that took
    // it; the state as the channel's first renderer has it.
    struct TlLayerOnAir {
        QString layer;
        QString state;
        QString owner;
    };
    QList<TlLayerOnAir> tlLayersOnAir(const QString &channel = {}) const;
    // The owner of a TL layer on a channel ("" = none).
    QString tlOwner(const QString &channel, const QString &layer) const { return m_tlOwner.value(channel).owners.value(layer); }
    // CT§12.2: the object on air on a TL layer of a channel was taken from a template whose
    // ControlObject has `cancel_continues` (Filter Continues): Continue is not sent to that layer.
    bool tlContinuesFiltered(const QString &channel, const QString &layer) const
    {
        return m_tlOwner.value(channel).filtered.contains(layer);
    }
    // The reason a Continue of `a` on its channel is refused for Filter Continues ("" = it is not).
    QString tlContinueRefusal(const Action &a, const QString &channel) const;
    // The renderers (connections) of a channel that are enabled.
    QList<EngineConnection *> channelTargets(const QString &channel) const;
    QString channelName(const QString &channel) const { return channel.isEmpty() ? programName() : channel; }

signals:
    void stateChanged(const QString &actionId);
    // A TL layer state, a master or an owner changed (CT§12.2).
    void tlChanged();
    void logged(const obc::control::LogEntry &entry);
    void finished(const QString &actionId, obc::control::Verb verb, bool ok, const QString &error);

private:
    struct Run; // one top-level trigger
    void runAction(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, bool waitDelay, DoneFn done);
    void runGroup(const std::shared_ptr<Run> &run, const Action &g, Verb v, const QString &channel, DoneFn done);
    void runLeaf(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, DoneFn done);
    void runTl(const std::shared_ptr<Run> &run, const Action &a, Verb v, const QString &channel, DoneFn done);
    // Something else took or emptied MAIN_LAYER of the channel: its TL masters are gone.
    void tlInvalidate(const QString &channel);
    void setTlOwner(const QString &channel, const QString &master, const QString &layer, const QString &owner, bool filtered = false);
    void log(const QString &action, const QString &engine, const QString &command, const QString &reply, bool error);
    void setLayerOwner(const QString &channel, const QString &layer, const QString &owner);
    bool ownsLayer(const QString &actionId, const QString &channel) const;
    void updateState(const QString &actionId, const QString &channel, std::function<void(ActionState &)> fn);
    QString programName() const;

    QPointer<EnginePool> m_pool;
    QHash<QString, QHash<QString, ActionState>> m_states;            // action → channel → state
    QHash<QString, QHash<QString, QString>> m_layerOwner;            // channel → layer → top-level action
    struct TlEngine {
        QString master;                 // scene path of the master on MAIN_LAYER
        QHash<QString, QString> states; // TL layer → state
    };
    QHash<QString, TlEngine> m_tl; // engine id → its TL state
    struct TlChannel {
        QString master;
        QHash<QString, QString> owners; // TL layer → top-level action / page
        QSet<QString> filtered;         // TL layers whose object filters continues
    };
    QHash<QString, TlChannel> m_tlOwner; // channel → owners
};

} // namespace obc::control
