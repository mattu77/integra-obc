#include "SceneCloseSequence.h"

#include "CommandBackend.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

namespace obc {

SceneCloseSequence::Plan SceneCloseSequence::makePlan(const QList<Scene> &scenes, const QString &pushedInstance,
                                                      const QString &editor, bool windowOpen, bool quitting)
{
    Plan plan;
    plan.barrier = true;
    bool covered = false;
    for (Scene s : scenes) {
        if (!pushedInstance.isEmpty() && s.handle == pushedInstance) {
            s.undoInstance = pushedInstance;
            covered = true;
        }
        plan.scenes.append(s);
    }
    if (quitting) {
        if (!editor.isEmpty())
            plan.nullLayersOf << editor;
        if (!covered && !pushedInstance.isEmpty())
            plan.popInstances << pushedInstance;
        if (!editor.isEmpty() && windowOpen)
            plan.closeWindowOf = editor;
    }
    return plan;
}

QStringList SceneCloseSequence::commands(const Plan &plan)
{
    QStringList out;
    for (const QString &e : plan.nullLayersOf)
        out << e + QStringLiteral("*MAIN_LAYER SET_OBJECT \"NULL\" USE_CONFIG_VALUE");
    for (const Scene &s : plan.scenes) {
        out << QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(s.handle);
        if (!s.unlockUuid.isEmpty())
            out << QStringLiteral("DATABASE UNLOCK ") + s.unlockUuid;
        if (!s.undoInstance.isEmpty())
            out << QStringLiteral("@UNDOREDO*INSTANCE POP ") + s.undoInstance;
    }
    for (const QString &i : plan.popInstances)
        out << QStringLiteral("@UNDOREDO*INSTANCE POP ") + i;
    if (plan.barrier)
        out << QStringLiteral("MAIN VERSION");
    if (!plan.closeWindowOf.isEmpty()) {
        out << QStringLiteral("-1 ") + plan.closeWindowOf + QStringLiteral(" WINDOW_CLOSE");
        out << plan.closeWindowOf + QStringLiteral(" GET_WINDOW_INFO");
    }
    return out;
}

SceneCloseSequence::SceneCloseSequence(CommandBackend *link, const Plan &plan, const Waiting &waiting,
                                       std::function<void(Result)> done, QObject *parent)
    : QObject(parent)
    , m_link(link)
    , m_steps(commands(plan))
    , m_waiting(waiting)
    , m_tick(new QTimer(this))
    , m_done(std::move(done))
{
    m_waiting.slowMs = qMax(1, m_waiting.slowMs);
    m_waiting.giveUpMs = qMax(m_waiting.slowMs, m_waiting.giveUpMs);
    // Ticks at the next "slow" mark or the give-up point, whichever is first.
    m_tick->setSingleShot(true);
    connect(m_tick, &QTimer::timeout, this, &SceneCloseSequence::tick);
}

void SceneCloseSequence::run(CommandBackend *link, const Plan &plan, QObject *context, std::function<void(Result)> done,
                             const Waiting &waiting)
{
    auto *seq = new SceneCloseSequence(link, plan, waiting, std::move(done), context);
    seq->next();
}

void SceneCloseSequence::run(CommandBackend *link, const Plan &plan, QObject *context, std::function<void(Result)> done,
                             int stepTimeoutMs)
{
    run(link, plan, context, std::move(done), Waiting{stepTimeoutMs, stepTimeoutMs, {}});
}

SceneCloseSequence::Result SceneCloseSequence::runBlocking(CommandBackend *link, const Plan &plan, const Waiting &waiting)
{
    bool finished = false;
    Result result = Result::Timeout;
    QObject context;
    run(
        link, plan, &context,
        [&](Result r) {
            finished = true;
            result = r;
        },
        waiting);
    // Not QEventLoop::exec(): when the last window closed, the application is
    // already quitting and a nested exec() returns at once (the sequence would
    // report a timeout after 2 ms). processEvents() keeps running the socket
    // and the sequence's timers until the engine answered or gave up.
    while (!finished)
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::WaitForMoreEvents, 50);
    return result;
}

SceneCloseSequence::Result SceneCloseSequence::runBlocking(CommandBackend *link, const Plan &plan, int stepTimeoutMs)
{
    return runBlocking(link, plan, Waiting{stepTimeoutMs, stepTimeoutMs, {}});
}

void SceneCloseSequence::finish(Result r)
{
    if (m_finished)
        return;
    m_finished = true;
    m_tick->stop();
    if (m_done)
        m_done(r);
    deleteLater();
}

void SceneCloseSequence::tick()
{
    if (m_finished)
        return;
    const qint64 waited = m_clock.elapsed();
    if (waited >= m_waiting.giveUpMs) {
        finish(Result::Timeout);
        return;
    }
    if (!m_link || !m_link->isConnected()) {
        finish(Result::Disconnected);
        return;
    }
    if (m_waiting.onSlow)
        m_waiting.onSlow(m_current, int(waited));
    if (m_finished)
        return;
    // Next slow mark (a multiple of slowMs) or the give-up point.
    const qint64 nextMark = (waited / m_waiting.slowMs + 1) * m_waiting.slowMs;
    m_tick->start(int(qMin<qint64>(nextMark, m_waiting.giveUpMs) - waited));
}

void SceneCloseSequence::next()
{
    if (m_finished)
        return;
    m_tick->stop();
    if (!m_link || !m_link->isConnected()) {
        finish(Result::Disconnected);
        return;
    }
    // Fire-and-forget steps (only WINDOW_CLOSE) go out directly.
    while (m_index < m_steps.size() && m_steps[m_index].startsWith(QLatin1String("-1 "))) {
        m_link->post(m_steps[m_index].mid(3));
        ++m_index;
    }
    if (m_index >= m_steps.size()) {
        finish(Result::Done);
        return;
    }
    m_current = m_steps[m_index++];
    const int gen = ++m_generation;
    m_clock.start();
    // Any reply (also ERROR, e.g. "Window is not initialized") ends the step.
    m_link->send(m_current, this, [this, gen](const EngineReply &r) {
        if (gen != m_generation || m_finished)
            return;
        ++m_generation;
        if (r.transportError) {
            finish(Result::Disconnected);
            return;
        }
        next();
    });
    m_tick->start(m_waiting.slowMs);
}

} // namespace obc
