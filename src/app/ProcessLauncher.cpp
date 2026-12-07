#include "ProcessLauncher.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTimer>

#include <csignal>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <fcntl.h>
#endif

namespace obc {

Q_LOGGING_CATEGORY(lcLaunch, "obc.launch")

namespace {
// JOURNAL_STREAM = "<device>:<inode>" of the journal's stream when stderr is it
// (systemd.exec(5)); a terminal started from such a session inherits the variable
// but has another stderr.
bool stderrIsJournal()
{
    const QByteArray js = qgetenv("JOURNAL_STREAM");
    if (!js.contains(':'))
        return false;
    struct stat st {};
    if (::fstat(2, &st) != 0)
        return false;
    return js == QByteArray::number(quint64(st.st_dev)) + ':' + QByteArray::number(quint64(st.st_ino));
}
} // namespace

ProcessLauncher::ProcessLauncher(QObject *parent) : QObject(parent) {}

ProcessLauncher::~ProcessLauncher()
{
    closeReadyPipe();
    closeLoginPipe();
    if (m_detached) {
        if (m_process) {
            // Not ours to end: forget the QProcess without touching the child.
            m_process->disconnect(this);
            m_process->setParent(nullptr);
            // QProcess kills its child in the destructor; detaching means leaking the object on purpose.
            m_process = nullptr;
        }
        return;
    }
    finish(2000);
}

QString ProcessLauncher::findRenderer(const QString &configured)
{
    if (!configured.isEmpty() && QFileInfo(configured).isExecutable())
        return configured;
    const QString env = qEnvironmentVariable("OBC_RENDERER");
    if (!env.isEmpty() && QFileInfo(env).isExecutable())
        return env;
#ifdef Q_OS_WIN
    const QString next = QCoreApplication::applicationDirPath() + QStringLiteral("/obc-renderer.exe");
#else
    const QString next = QCoreApplication::applicationDirPath() + QStringLiteral("/obc-renderer");
#endif
    if (QFileInfo(next).isExecutable())
        return next;
    return QStandardPaths::findExecutable(QStringLiteral("obc-renderer"));
}

QString ProcessLauncher::defaultLogFile(int instance)
{
    QString s = qEnvironmentVariable("XDG_STATE_HOME");
    if (s.isEmpty())
        s = QDir::homePath() + QStringLiteral("/.local/state");
    return s + (instance <= 1 ? QStringLiteral("/obc/logs/obc-renderer.log") : QStringLiteral("/obc/logs/obc-renderer-%1.log").arg(instance));
}

QString ProcessLauncher::latestCrashLog(int instance, qint64 sinceMs)
{
    QString s = qEnvironmentVariable("XDG_STATE_HOME");
    if (s.isEmpty())
        s = QDir::homePath() + QStringLiteral("/.local/state");
    const QDir dir(s + QStringLiteral("/obc"));
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("renderer-%1-crash-*.log").arg(instance)}, QDir::Files, QDir::Time);
    if (files.isEmpty() || files.first().lastModified().toMSecsSinceEpoch() + 1000 < sinceMs)
        return {};
    return files.first().filePath();
}

bool ProcessLauncher::running() const
{
    return m_process && m_process->state() == QProcess::Running;
}

void ProcessLauncher::closeReadyPipe()
{
    if (m_readyNotifier) {
        delete m_readyNotifier;
        m_readyNotifier = nullptr;
    }
    if (m_readyTimer) {
        delete m_readyTimer;
        m_readyTimer = nullptr;
    }
#ifdef Q_OS_WIN
    if (m_readyPoll) {
        delete m_readyPoll;
        m_readyPoll = nullptr;
    }
    if (m_readyHandle) {
        ::CloseHandle(m_readyHandle);
        m_readyHandle = nullptr;
    }
    m_readyFd = -1;
#else
    if (m_readyFd >= 0) {
        ::close(m_readyFd);
        m_readyFd = -1;
    }
#endif
}

bool ProcessLauncher::validLoginFields(const Hub &hub)
{
    // One line of tab-separated fields: no field may hold a tab or a line break.
    for (const QString *f : {&hub.user, &hub.host, &hub.server, &hub.password})
        if (f->contains(u'\t') || f->contains(u'\n') || f->contains(u'\r'))
            return false;
    return true;
}

QByteArray ProcessLauncher::loginKey(const Hub &hub)
{
    // Who is logged in where; the password only as a hash (a changed password is a new login).
    return (hub.user + u'\t' + hub.host + u'\t' + QString::number(hub.port) + u'\t' + hub.server).toUtf8() + '\t'
         + QCryptographicHash::hash(hub.password.toUtf8(), QCryptographicHash::Sha256).toHex();
}

void ProcessLauncher::closeLoginPipe()
{
#ifdef Q_OS_WIN
    if (m_loginHandle) {
        ::CloseHandle(m_loginHandle);
        m_loginHandle = nullptr;
    }
#else
    if (m_loginFd >= 0) {
        ::close(m_loginFd);
        m_loginFd = -1;
    }
#endif
    m_loginKey.clear();
}

bool ProcessLauncher::loginPipeOpen() const
{
#ifdef Q_OS_WIN
    return m_loginHandle != nullptr;
#else
    return m_loginFd >= 0;
#endif
}

bool ProcessLauncher::writeLoginPipe(QByteArray bytes)
{
    bool ok = true;
#ifdef Q_OS_WIN
    DWORD written = 0;
    ok = m_loginHandle && ::WriteFile(m_loginHandle, bytes.constData(), DWORD(bytes.size()), &written, nullptr) && written == DWORD(bytes.size());
#else
    // A renderer that ended makes the write fail with EPIPE: no SIGPIPE for the editor.
    void (*previous)(int) = std::signal(SIGPIPE, SIG_IGN);
    qsizetype off = 0;
    while (m_loginFd >= 0 && off < bytes.size()) {
        const ssize_t n = ::write(m_loginFd, bytes.constData() + off, size_t(bytes.size() - off));
        if (n <= 0)
            break; // EPIPE, or a full pipe (non-blocking): the renderer does not read
        off += n;
    }
    std::signal(SIGPIPE, previous == SIG_ERR ? SIG_DFL : previous);
    ok = m_loginFd >= 0 && off == bytes.size();
#endif
    bytes.fill('\0'); // the password does not stay in this buffer
    return ok;
}

bool ProcessLauncher::sendHubLogin(const Hub &hub, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    if (hub.user.isEmpty() || hub.host.isEmpty() || hub.password.isEmpty())
        return fail(QStringLiteral("incomplete login"));
    if (!validLoginFields(hub))
        return fail(QStringLiteral("a login field holds a tab or a line break"));
    if (!running() || !loginPipeOpen())
        return fail(QStringLiteral("no spawned renderer to log in"));
    const QByteArray key = loginKey(hub);
    if (key == m_loginKey)
        return true; // that renderer has this login already
    QByteArray line = "LOGIN\t" + hub.user.toUtf8() + '\t' + hub.host.toUtf8() + '\t' + QByteArray::number(hub.port) + '\t' + hub.server.toUtf8() + '\t'
                    + hub.password.toUtf8() + '\n';
    if (!writeLoginPipe(std::move(line)))
        return fail(QStringLiteral("cannot write to the renderer's login pipe"));
    m_loginKey = key;
    qCInfo(lcLaunch).noquote() << "hub login of" << hub.user << "sent to renderer pid" << m_pid;
    return true;
}

bool ProcessLauncher::start(const Spawn &spawn, QString *error)
{
    if (m_process) {
        finish(1000);
    }
    m_spawn = spawn;
    m_ready = false;
    m_finishing = false;
    m_detached = false;
    m_readyLine.clear();
    m_guiPort = m_binaryPort = 0;
    m_exitCode = -1;
    m_exitDescription.clear();
    const QString exe = findRenderer(spawn.renderer);
    if (exe.isEmpty()) {
        if (error)
            *error = QStringLiteral("obc-renderer not found (next to the editor, in PATH, or OBC_RENDERER)");
        return false;
    }
    closeLoginPipe();
    const Hub &hub = spawn.hub;
    const bool withHub = !hub.user.isEmpty() && !hub.host.isEmpty() && !hub.password.isEmpty() && validLoginFields(hub);
#ifdef Q_OS_WIN
    // Windows has no fd 3 and 4 to arrange in the child: both pipes are anonymous,
    // only the child's ends are inheritable, and their handle values go on the
    // command line (the renderer turns them into descriptors).
    HANDLE readyRead = nullptr, readyWrite = nullptr, pwRead = nullptr, pwWrite = nullptr;
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    if (!::CreatePipe(&readyRead, &readyWrite, &inherit, 0)) {
        if (error)
            *error = QStringLiteral("cannot create the READY pipe");
        return false;
    }
    ::SetHandleInformation(readyRead, HANDLE_FLAG_INHERIT, 0);
    // The password / login pipe always exists: the editor keeps its write end for a later login.
    if (!::CreatePipe(&pwRead, &pwWrite, &inherit, 0)) {
        ::CloseHandle(readyRead);
        ::CloseHandle(readyWrite);
        if (error)
            *error = QStringLiteral("cannot create the password pipe");
        return false;
    }
    ::SetHandleInformation(pwWrite, HANDLE_FLAG_INHERIT, 0);
    const QString readyArg = QString::number(quintptr(readyWrite)), pwArg = QString::number(quintptr(pwRead));
#else
    int ready[2] = {-1, -1}, pw[2] = {-1, -1};
    if (::pipe(ready) != 0) {
        if (error)
            *error = QStringLiteral("cannot create the READY pipe");
        return false;
    }
    // The password / login pipe always exists: the editor keeps its write end for a later login.
    if (::pipe(pw) != 0) {
        ::close(ready[0]);
        ::close(ready[1]);
        if (error)
            *error = QStringLiteral("cannot create the password pipe");
        return false;
    }
    // Our ends stay out of every child (this renderer and the ones spawned later): a
    // renderer holding a write end would never see EOF.
    ::fcntl(ready[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(pw[1], F_SETFD, FD_CLOEXEC);
    ::fcntl(pw[1], F_SETFL, ::fcntl(pw[1], F_GETFL) | O_NONBLOCK);
    const QString readyArg = QStringLiteral("3"), pwArg = QStringLiteral("4");
#endif
    // SL§3.3: the argument list; the hub password only through the pipe.
    QStringList args{QStringLiteral("--mode"), QStringLiteral("edit"), QStringLiteral("--instance"), QString::number(spawn.instance),
                     QStringLiteral("--owner-pid"), QString::number(QCoreApplication::applicationPid()), QStringLiteral("--ready-fd"), readyArg};
    if (spawn.headless)
        args << QStringLiteral("--headless") << QStringLiteral("--no-console");
    if (spawn.freePorts)
        args << QStringLiteral("--gui-port") << QStringLiteral("0") << QStringLiteral("--gui-binary-port") << QStringLiteral("0") << QStringLiteral("--port")
             << QStringLiteral("0")
             // A renderer on free ports (private, tests) leaves the MUX / preview ports and 7476 to the main one (O5§7.1 [I]).
             << QStringLiteral("--no-mux") << QStringLiteral("--feedback-port") << QStringLiteral("0");
    if (withHub) {
        args << QStringLiteral("--hub")
             << QStringLiteral("%1@%2%3%4").arg(hub.user, hub.host, hub.port ? QStringLiteral(":%1").arg(hub.port) : QString(),
                                                hub.server.isEmpty() ? QString() : u'/' + hub.server)
             << QStringLiteral("--hub-password-fd") << pwArg;
    } else {
        args << QStringLiteral("--offline");
    }
    // SL§8: later logins (sendHubLogin) on the same pipe, after the password line if any.
    args << QStringLiteral("--hub-login-fd") << pwArg;
    args << spawn.extraArgs;
    m_process = new QProcess(this);
#ifdef Q_OS_WIN
    // SL§3.3: its own process group, so a console signal to the editor does not reach it.
    m_process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        a->inheritHandles = TRUE;
        a->flags |= CREATE_NEW_PROCESS_GROUP;
    });
#else
    const int readyWrite = ready[1], pwRead = pw[0];
    m_process->setChildProcessModifier([readyWrite, pwRead] {
        // SL§3.3: the child must not die with the editor's terminal or group; no PR_SET_PDEATHSIG.
        ::setsid();
        if (readyWrite != 3) {
            ::dup2(readyWrite, 3);
            ::close(readyWrite);
        }
        if (pwRead != 4) {
            ::dup2(pwRead, 4);
            ::close(pwRead);
        }
    });
#endif
    m_process->setStandardInputFile(QProcess::nullDevice());
    // SL§3.3: stdout / stderr are not connected to the editor (an editor crash must
    // not SIGPIPE the renderer): stdout is discarded (READY comes through fd 3);
    // stderr goes to the journal when the editor's own stderr is the journal stream
    // of a systemd user session (JOURNAL_STREAM), else nowhere: the renderer's log
    // file ($XDG_STATE_HOME/obc/logs, SC§7) keeps everything. OBC_RENDERER_STDERR=1
    // keeps the editor's stderr (debugging).
    m_process->setStandardOutputFile(QProcess::nullDevice());
    if (stderrIsJournal() || qEnvironmentVariableIntValue("OBC_RENDERER_STDERR") > 0)
        m_process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    else
        m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process, &QProcess::finished, this, &ProcessLauncher::onFinished);
    m_process->start(exe, args);
#ifdef Q_OS_WIN
    ::CloseHandle(readyWrite);
    ::CloseHandle(pwRead);
    if (!m_process->waitForStarted(5000)) {
        ::CloseHandle(readyRead);
        ::CloseHandle(pwWrite);
        if (error)
            *error = QStringLiteral("cannot start %1: %2").arg(exe, m_process->errorString());
        m_process->deleteLater();
        m_process = nullptr;
        return false;
    }
    m_pid = m_process->processId();
    m_loginHandle = pwWrite;
    if (withHub) {
        writeLoginPipe(hub.password.toUtf8() + '\n');
        m_loginKey = loginKey(hub);
    }
    m_spawn.hub.password.clear(); // written into the pipe, then forgotten (a restart takes the current login)
    // An anonymous pipe cannot be waited on by the event loop: looked at every 50 ms.
    m_readyHandle = readyRead;
    m_readyFd = 0; // "the pipe is open", as on Unix
    m_readyPoll = new QTimer(this);
    connect(m_readyPoll, &QTimer::timeout, this, [this] { onReadyReadable(); });
    m_readyPoll->start(50);
#else
    ::close(ready[1]);
    ::close(pw[0]);
    if (!m_process->waitForStarted(5000)) {
        ::close(ready[0]);
        ::close(pw[1]);
        if (error)
            *error = QStringLiteral("cannot start %1: %2").arg(exe, m_process->errorString());
        m_process->deleteLater();
        m_process = nullptr;
        return false;
    }
    m_pid = m_process->processId();
    m_loginFd = pw[1];
    if (withHub) {
        writeLoginPipe(hub.password.toUtf8() + '\n');
        m_loginKey = loginKey(hub);
    }
    m_spawn.hub.password.clear(); // written into the pipe, then forgotten (a restart takes the current login)
    m_readyFd = ready[0];
    m_readyNotifier = new QSocketNotifier(m_readyFd, QSocketNotifier::Read, this);
    connect(m_readyNotifier, &QSocketNotifier::activated, this, [this] { onReadyReadable(); });
#endif
    m_readyTimer = new QTimer(this);
    m_readyTimer->setSingleShot(true);
    connect(m_readyTimer, &QTimer::timeout, this, [this, exe] {
        if (m_ready)
            return;
        closeReadyPipe();
        const QString e = QStringLiteral("%1 did not report READY within %2 s").arg(exe).arg(m_spawn.readyTimeoutMs / 1000);
        qCWarning(lcLaunch).noquote() << e;
        finish(1000);
        emit failed(e);
    });
    m_readyTimer->start(spawn.readyTimeoutMs);
    qCInfo(lcLaunch).noquote() << "spawned" << exe << args.join(u' ') << "pid" << m_pid;
    return true;
}

void ProcessLauncher::onReadyReadable()
{
    char buf[256];
#ifdef Q_OS_WIN
    DWORD available = 0, got = 0;
    if (::PeekNamedPipe(m_readyHandle, nullptr, 0, nullptr, &available, nullptr) && available == 0)
        return; // nothing yet; a broken pipe (the writer ended) fails the peek and reads as EOF
    const qint64 n = available && ::ReadFile(m_readyHandle, buf, sizeof buf, &got, nullptr) ? qint64(got) : 0;
#else
    const ssize_t n = ::read(m_readyFd, buf, sizeof buf);
#endif
    if (n > 0)
        m_readyLine.append(buf, n);
    if (n > 0 && !m_readyLine.contains('\n'))
        return;
    if (parseReady()) {
        closeReadyPipe();
        qCInfo(lcLaunch).noquote() << "renderer pid" << m_pid << "ready: gui" << m_guiPort << "binary" << m_binaryPort;
        emit ready(m_guiPort, m_binaryPort);
        return;
    }
    if (n <= 0) {
        // EOF without READY: the renderer ended (its finished() tells why) or closed fd 3.
        closeReadyPipe();
        if (!running()) {
            m_process->waitForFinished(2000);
            const QString e = QStringLiteral("obc-renderer exited with %1 before READY: %2").arg(m_exitDescription.isEmpty() ? QStringLiteral("an error") : m_exitDescription,
                                                                                                 lastOutput().trimmed().right(400));
            emit failed(e);
        }
    }
}

bool ProcessLauncher::parseReady()
{
    // READY gui=<port> binary=<port> view=<…> pid=<pid> (SG§1).
    static const QRegularExpression re(QStringLiteral("READY gui=(\\d+) binary=(\\d+)(?: view=(\\S+))?(?: pid=(\\d+))?"));
    const auto m = re.match(QString::fromUtf8(m_readyLine));
    if (!m.hasMatch())
        return false;
    m_guiPort = quint16(m.captured(1).toUInt());
    m_binaryPort = quint16(m.captured(2).toUInt());
    if (!m.captured(4).isEmpty())
        m_pid = m.captured(4).toLongLong();
    m_ready = true;
    return true;
}

bool ProcessLauncher::startBlocking(const Spawn &spawn, QString *error)
{
    if (!start(spawn, error))
        return false;
    QEventLoop loop;
    QString err;
    bool ok = false;
    const auto c1 = connect(this, &ProcessLauncher::ready, &loop, [&] {
        ok = true;
        loop.quit();
    });
    const auto c2 = connect(this, &ProcessLauncher::failed, &loop, [&](const QString &e) {
        err = e;
        loop.quit();
    });
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    disconnect(c1);
    disconnect(c2);
    if (!ok && error)
        *error = err.isEmpty() ? QStringLiteral("obc-renderer did not start") : err;
    return ok;
}

QString ProcessLauncher::describeExit(int code, QProcess::ExitStatus status, int signal)
{
    if (status == QProcess::CrashExit) {
#ifdef Q_OS_WIN
        const char *name = nullptr; // no strsignal(); a crash exit has no signal here anyway
#else
        const char *name = signal > 0 ? strsignal(signal) : nullptr;
#endif
        return signal > 0 ? QStringLiteral("signal %1 (%2)").arg(signal).arg(QLatin1String(name ? name : "")) : QStringLiteral("crashed");
    }
    return QStringLiteral("exit code %1").arg(code);
}

void ProcessLauncher::onFinished(int code, QProcess::ExitStatus status)
{
    m_exitCode = code;
    m_exitStatus = status;
    // Qt reports no signal number: with a CrashExit, exitCode() holds it on Unix.
    m_exitDescription = describeExit(code, status, status == QProcess::CrashExit ? code : 0);
    if (m_finishing || m_detached)
        return;
    qCWarning(lcLaunch).noquote() << "obc-renderer pid" << m_pid << "ended:" << m_exitDescription;
    if (m_ready)
        emit exited(code, status, m_exitDescription);
    else if (m_readyFd < 0)
        emit failed(QStringLiteral("obc-renderer exited with %1 before READY: %2").arg(m_exitDescription, lastOutput().trimmed().right(400)));
    // (with the READY pipe still open, onReadyReadable() reports the failure at EOF)
}

void ProcessLauncher::finish(int waitMs)
{
    if (!m_process)
        return;
    m_finishing = true;
    closeReadyPipe();
    closeLoginPipe();
    if (running() && !m_process->waitForFinished(waitMs)) {
        qCWarning(lcLaunch) << "obc-renderer did not exit after MAIN EXIT: SIGTERM";
        m_process->terminate();
        if (!m_process->waitForFinished(5000)) {
            qCWarning(lcLaunch) << "obc-renderer ignored SIGTERM: SIGKILL";
            m_process->kill();
            m_process->waitForFinished(2000);
            m_exitDescription = QStringLiteral("killed (SIGKILL after SIGTERM)");
        } else {
            m_exitDescription = QStringLiteral("ended by SIGTERM");
        }
    } else if (m_process->state() != QProcess::Running) {
        m_exitCode = m_process->exitCode();
        m_exitStatus = m_process->exitStatus();
        if (m_exitDescription.isEmpty())
            m_exitDescription = describeExit(m_exitCode, m_exitStatus, 0);
        qCInfo(lcLaunch).noquote() << "obc-renderer ended:" << m_exitDescription;
    }
    m_process->deleteLater();
    m_process = nullptr;
}

void ProcessLauncher::detach()
{
    m_detached = true;
    closeReadyPipe();
    closeLoginPipe(); // the renderer reads EOF: no more logins from us
}

QString ProcessLauncher::lastOutput() const
{
    QFile f(defaultLogFile(m_spawn.instance));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    if (f.size() > 8000)
        f.seek(f.size() - 8000);
    return QString::fromUtf8(f.readAll()).right(4000);
}

} // namespace obc
