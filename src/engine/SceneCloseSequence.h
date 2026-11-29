// Closing scenes and quitting without crashing the engine
// (specs/protocol/engine-command-link.md, "Closing a scene and quitting:
// engine crash hazard"). Every step carries a request id and the next one is
// only sent after its reply:
//   1. EDITOR*N*MAIN_LAYER SET_OBJECT "NULL" USE_CONFIG_VALUE  (each editor showing the scene)
//   2. SCENE CLOSE "#n" DEFAULT, then DATABASE UNLOCK <uuid>, then @UNDOREDO*INSTANCE POP #n
//   3. MAIN VERSION (round-trip barrier)
//   4. -1 EDITOR*N WINDOW_CLOSE, then EDITOR*N GET_WINDOW_INFO
// Never EDITOR*N CLOSE, never anything for the RENDERER. A step whose reply
// does not arrive within `slowMs` is reported as slow (the caller shows a
// "Closing…" state) and waited for up to `giveUpMs`; only then the sequence
// ends with Timeout (the caller then keeps its host windows alive). Nothing is
// ever re-sent: a second SCENE CLOSE for the same scene is not safe.
#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace obc {

class CommandBackend;

class SceneCloseSequence : public QObject
{
    Q_OBJECT
public:
    struct Scene {
        QString handle;       // "#4535"
        QString unlockUuid;   // DATABASE UNLOCK after the close (empty = none)
        QString undoInstance; // @UNDOREDO*INSTANCE POP after the close (empty = none)
    };
    struct Plan {
        QStringList nullLayersOf;   // editors whose MAIN_LAYER shows a scene to close
        QList<Scene> scenes;
        QStringList popInstances;   // undo instances to pop that belong to no closed scene
        bool barrier = true;        // MAIN VERSION round trip before the window teardown
        QString closeWindowOf;      // our scene editor ("EDITOR*3"); empty = keep windows
    };
    enum class Result { Done, Timeout, Disconnected };
    struct Waiting {
        int slowMs = 8000;     // a step not answered by now is slow: onSlow (repeated every slowMs)
        int giveUpMs = 60000;  // a step not answered by now ends the sequence (Timeout)
        // The command being waited for and how long it has been waiting.
        std::function<void(const QString &command, int waitedMs)> onSlow;
    };
    // The quit / close default: slow after 8 s (engine-command-link.md),
    // give up after 60 s (a large scene can take that long to close).
    static Waiting defaultWaiting() { return {}; }

    // Builds the plan. `scenes`: the scenes we own that are to be closed
    // (handle + uuid to unlock). The pushed undo instance is popped right after
    // its scene's SCENE CLOSE, or at the end of step 2 if its scene stays.
    // quitting: also NULL `editor`'s MAIN_LAYER first and, if `windowOpen`,
    // tear down its window last.
    static Plan makePlan(const QList<Scene> &scenes, const QString &pushedInstance, const QString &editor,
                         bool windowOpen, bool quitting);

    // The command lines of a plan, in order (without ids; "-1 " marks
    // fire-and-forget). For logging and tests.
    static QStringList commands(const Plan &plan);

    // Asynchronous run; `done` is called once.
    static void run(CommandBackend *link, const Plan &plan, QObject *context, std::function<void(Result)> done,
                    const Waiting &waiting);
    // A fixed per-step timeout (slow == give up).
    static void run(CommandBackend *link, const Plan &plan, QObject *context, std::function<void(Result)> done,
                    int stepTimeoutMs = 8000);
    // Runs a local event loop until the sequence ends (used on quit). Replies
    // reach it also when it is started from inside a reply handler (EngineLink
    // handles replies from a queued call, not inside readyRead()).
    static Result runBlocking(CommandBackend *link, const Plan &plan, const Waiting &waiting);
    static Result runBlocking(CommandBackend *link, const Plan &plan, int stepTimeoutMs = 8000);

private:
    SceneCloseSequence(CommandBackend *link, const Plan &plan, const Waiting &waiting,
                       std::function<void(Result)> done, QObject *parent);
    void next();
    void tick();
    void finish(Result r);

    QPointer<CommandBackend> m_link;
    QStringList m_steps;
    int m_index = 0;
    Waiting m_waiting;
    QString m_current;    // the step being waited for
    QElapsedTimer m_clock; // since it was sent
    QTimer *m_tick = nullptr;
    int m_generation = 0;
    bool m_finished = false;
    std::function<void(Result)> m_done;
};

} // namespace obc
