// Spawning and watching a local obc-renderer (specs/native/split/lifecycle.md
// SL§3.3, SL§5.1, SL§6.1): the binary next to the editor's executable or in
// PATH (`engine/renderer`, OBC_RENDERER), `--mode edit --instance <n>
// --owner-pid <our pid> --ready-fd 3 [--hub … --hub-password-fd 4 | --offline]
// --hub-login-fd 4 <engine/args>` (fd 4 stays open for later logins,
// sendHubLogin()), a child-process modifier with setsid() (the renderer must
// survive the editor's terminal and an editor crash), stdin from /dev/null,
// stdout and stderr not connected to the editor, the READY line read from an
// anonymous pipe without blocking the GUI thread, the exit status watched for
// the crash bar, and the end of the child after the editor's `-1 MAIN EXIT`
// (wait, SIGTERM, SIGKILL, each step logged).
#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

class QSocketNotifier;
class QTimer;

namespace obc {

class ProcessLauncher : public QObject
{
    Q_OBJECT
public:
    struct Hub {
        QString user, host, server;
        quint16 port = 0;
        QString password; // written into the pipe, then forgotten
    };
    struct Spawn {
        QString renderer;        // "" = findRenderer()
        int instance = 1;
        QStringList extraArgs;   // engine/args
        bool headless = false;   // --headless --no-console (private renderers of tests / --engine spawn)
        bool freePorts = false;  // --gui-port 0 --gui-binary-port 0 --port 0 (SL§3.3 port clash, tests)
        Hub hub;                 // empty user = --offline
        int readyTimeoutMs = 30000;
    };

    explicit ProcessLauncher(QObject *parent = nullptr);
    ~ProcessLauncher() override;

    // The obc-renderer executable: `configured`, OBC_RENDERER, next to the editor, PATH.
    static QString findRenderer(const QString &configured = {});
    // The renderer's default log file (SC§7), read for error dialogs.
    static QString defaultLogFile(int instance);
    // The newest `$XDG_STATE_HOME/obc/renderer-<n>-crash-<time>.log` written after `sinceMs` ("" = none, SL§6.1).
    static QString latestCrashLog(int instance, qint64 sinceMs);

    // Spawns and returns at once; ready() or failed() follows on the event loop.
    bool start(const Spawn &spawn, QString *error = nullptr);
    // Spawns and waits for READY (pumping events); false with `error`.
    bool startBlocking(const Spawn &spawn, QString *error = nullptr);
    const Spawn &lastSpawn() const { return m_spawn; }
    // SL§8: the user logged in after the spawn: the login goes to the running renderer
    // through the pipe (`LOGIN\t<user>\t<host>\t<port>\t<server>\t<password>\n`; no
    // field may hold a tab or line break). True when sent, or when this renderer has
    // that login already (from its spawn or an earlier call).
    bool sendHubLogin(const Hub &hub, QString *error = nullptr);

    quint16 guiPort() const { return m_guiPort; }
    quint16 binaryPort() const { return m_binaryPort; }
    qint64 pid() const { return m_process ? m_process->processId() : m_pid; }
    bool running() const;
    bool isReady() const { return m_ready; }
    // After `-1 MAIN EXIT` was sent: waits up to waitMs, then SIGTERM, then SIGKILL (SL§5.1 step 3).
    void finish(int waitMs = 10000);
    // Leaves a running renderer alone (SL§5.2 "keep on air"): it is re-parented to init.
    void detach();
    int exitCode() const { return m_exitCode; }
    QProcess::ExitStatus exitStatus() const { return m_exitStatus; }
    // "exit code 3" / "signal 11 (SIGSEGV)" of the last exit.
    QString exitDescription() const { return m_exitDescription; }
    // The last lines of the renderer's log file (error dialogs, SL§3.2 step 3).
    QString lastOutput() const;

signals:
    void ready(quint16 guiPort, quint16 binaryPort);
    void failed(const QString &error);
    // The renderer ended by itself (crash or exit) while we did not finish() it.
    void exited(int exitCode, QProcess::ExitStatus status, const QString &description);

private:
    void closeReadyPipe();
    void closeLoginPipe();
    bool loginPipeOpen() const;
    bool writeLoginPipe(QByteArray bytes);
    static bool validLoginFields(const Hub &hub);
    static QByteArray loginKey(const Hub &hub);
    void onReadyReadable();
    void onFinished(int code, QProcess::ExitStatus status);
    bool parseReady();
    static QString describeExit(int code, QProcess::ExitStatus status, int signal);

    QProcess *m_process = nullptr;
    Spawn m_spawn;
    int m_readyFd = -1;
    void *m_readyHandle = nullptr; // Windows: the read end of the READY pipe
    QTimer *m_readyPoll = nullptr;  // Windows: looks at that pipe
    QSocketNotifier *m_readyNotifier = nullptr;
    QTimer *m_readyTimer = nullptr;
    QByteArray m_readyLine;
    int m_loginFd = -1;             // our write end of the password / login pipe
    void *m_loginHandle = nullptr;  // Windows: the same
    QByteArray m_loginKey;          // the login the renderer has (loginKey()); "" = none
    bool m_ready = false;
    bool m_finishing = false;
    bool m_detached = false;
    quint16 m_guiPort = 0;
    quint16 m_binaryPort = 0;
    qint64 m_pid = 0;
    int m_exitCode = -1;
    QProcess::ExitStatus m_exitStatus = QProcess::NormalExit;
    QString m_exitDescription;
};

} // namespace obc
