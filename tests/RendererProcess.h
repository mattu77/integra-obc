// A spawned obc-renderer for the split tests (specs/native/split/migration.md
// SM§4.1): `--mode edit --headless --no-console` on free ports with
// `--ready-fd 3`, its scenes in a mirror directory that the test shares
// (MemoryAssetStore::setMirrorDirectory: the S1 stand-in for the FakeHub,
// QUESTIONS "Implementation notes S1"), the READY line parsed, SIGTERM at the
// end. Linux only (dup2 in the child-process modifier).
#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <unistd.h>

namespace obc {

class RendererProcess
{
public:
    RendererProcess() = default;
    RendererProcess(const RendererProcess &) = delete;
    RendererProcess &operator=(const RendererProcess &) = delete;
    ~RendererProcess() { stop(); }

    // The shared store: a folder the renderer mirrors (seed it before start()).
    QString assetDir() const { return m_dir.filePath(QStringLiteral("assets")); }
    QString configDir() const { return m_dir.filePath(QStringLiteral("config")); }
    // $XDG_STATE_HOME of the spawned renderer: its log file, recovery files, crash logs (SC§7, SL§5.3).
    QString stateDir() const { return m_dir.filePath(QStringLiteral("state")); }
    // The view channel's socket of this renderer (SV§3.1), private to the test.
    QString viewSocket() const { return m_dir.filePath(QStringLiteral("view.sock")); }
    // Windowed runs: keep the configured outputs (S4 on-air tests open a window output).
    void setKeepOutputs(bool keep) { m_keepOutputs = keep; }

    bool start(const QStringList &extraArgs = {}, int timeoutMs = 30000)
    {
        QDir().mkpath(assetDir());
        QDir().mkpath(configDir());
        QDir().mkpath(stateDir());
#ifndef Q_OS_WIN
        int ready[2] = {-1, -1};
        if (::pipe(ready) != 0) {
            m_error = QStringLiteral("pipe failed");
            return false;
        }
#endif
        m_process = new QProcess;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), configDir());
        env.insert(QStringLiteral("XDG_STATE_HOME"), stateDir());
        // OBC_TEST_RENDERER_PLATFORM: a windowed test (virtual KWin) gives its renderer the
        // compositor too, so the renderer has Vulkan (the offscreen platform has none).
        const QString platform = qEnvironmentVariable("OBC_TEST_RENDERER_PLATFORM", QStringLiteral("offscreen"));
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), platform);
        m_process->setProcessEnvironment(env);
#ifndef Q_OS_WIN
        const int fd = ready[1];
        m_process->setChildProcessModifier([fd] {
            if (fd != 3) {
                ::dup2(fd, 3);
                ::close(fd);
            }
        });
#endif
        m_process->setProcessChannelMode(QProcess::MergedChannels);
        QStringList args{QStringLiteral("--mode"), QStringLiteral("edit"), QStringLiteral("--no-console"),
                         QStringLiteral("--gui-port"), QStringLiteral("0"), QStringLiteral("--gui-binary-port"), QStringLiteral("0"),
                         QStringLiteral("--port"), QStringLiteral("0"), QStringLiteral("--asset-dir"), assetDir(),
#ifndef Q_OS_WIN // there READY comes on stdout
                         QStringLiteral("--ready-fd"), QStringLiteral("3"),
#endif
                         QStringLiteral("--log-level"), QStringLiteral("info"),
                         QStringLiteral("--set"), QStringLiteral("view.socket=") + viewSocket(),
                         // O5: no MUX / preview ports and a free feedback port (never the user's 5000x / 7476).
                         QStringLiteral("--no-mux"), QStringLiteral("--feedback-port"), QStringLiteral("0")};
        if (platform == QLatin1String("offscreen"))
            args << QStringLiteral("--headless");
        else if (!m_keepOutputs)
            args << QStringLiteral("--no-outputs");
        args << extraArgs;
        m_process->start(QStringLiteral(OBC_RENDERER_EXE), args);
#ifndef Q_OS_WIN
        ::close(ready[1]);
#endif
        if (!m_process->waitForStarted(5000)) {
#ifndef Q_OS_WIN
            ::close(ready[0]);
#endif
            m_error = QStringLiteral("cannot start obc-renderer: ") + m_process->errorString();
            return false;
        }
        QByteArray line;
        QElapsedTimer t;
        t.start();
#ifdef Q_OS_WIN
        static const QRegularExpression readyLine(QStringLiteral("READY gui=[^\\r\\n]*"));
        while (line.isEmpty() && t.elapsed() < timeoutMs && m_process->state() == QProcess::Running) {
            m_process->waitForReadyRead(50);
            m_output += QString::fromUtf8(m_process->readAllStandardOutput());
            const auto got = readyLine.match(m_output);
            if (got.hasMatch())
                line = got.captured(0).toUtf8();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
#else
        while (!line.contains('\n') && t.elapsed() < timeoutMs && m_process->state() == QProcess::Running) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(ready[0], &set);
            timeval tv{0, 50000};
            if (::select(ready[0] + 1, &set, nullptr, nullptr, &tv) <= 0) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
                continue;
            }
            char buf[256];
            const ssize_t n = ::read(ready[0], buf, sizeof buf);
            if (n <= 0)
                break;
            line.append(buf, n);
        }
        ::close(ready[0]);
#endif
        m_ready = QString::fromUtf8(line).trimmed();
        static const QRegularExpression re(QStringLiteral("READY gui=(\\d+) binary=(\\d+) view=(\\S+) pid=(\\d+)"));
        const auto m = re.match(m_ready);
        if (!m.hasMatch()) {
            m_error = QStringLiteral("no READY line (%1): %2").arg(m_ready, output().right(2000));
            stop();
            return false;
        }
        m_guiPort = quint16(m.captured(1).toUInt());
        m_binaryPort = quint16(m.captured(2).toUInt());
        m_pid = m.captured(4).toLongLong();
        // The 6100 port: printed on stdout before READY (OO§6).
        t.restart();
        while (m_externalPort == 0 && t.elapsed() < 3000) {
            m_process->waitForReadyRead(50);
            m_output += QString::fromUtf8(m_process->readAllStandardOutput());
            static const QRegularExpression ext(QStringLiteral("listening on port (\\d+)"));
            const auto e = ext.match(m_output);
            if (e.hasMatch())
                m_externalPort = quint16(e.captured(1).toUInt());
        }
        return true;
    }

    // SIGTERM (a clean shutdown, OO§6.3), then SIGKILL after 5 s.
    void stop()
    {
        if (!m_process)
            return;
        if (m_process->state() == QProcess::Running) {
            m_process->terminate();
            if (!m_process->waitForFinished(5000)) {
                m_process->kill();
                m_process->waitForFinished(2000);
            }
        }
        m_output += QString::fromUtf8(m_process->readAllStandardOutput());
        m_exitCode = m_process->exitCode();
        m_exitStatus = m_process->exitStatus();
        delete m_process;
        m_process = nullptr;
    }
    // SIGKILL (a renderer crash, SL§6); the exit status is a crash.
    void kill()
    {
        if (m_process && m_process->state() == QProcess::Running) {
            m_process->kill();
            m_process->waitForFinished(5000);
            m_exitCode = m_process->exitCode();
            m_exitStatus = m_process->exitStatus();
        }
    }
    // Waits for the process to end by itself (MAIN EXIT); false on timeout.
    bool waitForExit(int ms)
    {
        if (!m_process)
            return true;
        const bool done = m_process->waitForFinished(ms);
        if (done) {
            m_output += QString::fromUtf8(m_process->readAllStandardOutput());
            m_exitCode = m_process->exitCode();
            m_exitStatus = m_process->exitStatus();
        }
        return done;
    }
    bool running() const { return m_process && m_process->state() == QProcess::Running; }

    quint16 guiPort() const { return m_guiPort; }
    quint16 binaryPort() const { return m_binaryPort; }
    quint16 externalPort() const { return m_externalPort; }
    qint64 pid() const { return m_pid; }
    QString readyLine() const { return m_ready; }
    QString error() const { return m_error; }
    int exitCode() const { return m_exitCode; }
    QProcess::ExitStatus exitStatus() const { return m_exitStatus; }
    QString output()
    {
        if (m_process)
            m_output += QString::fromUtf8(m_process->readAllStandardOutput());
        return m_output;
    }

private:
    QTemporaryDir m_dir;
    QProcess *m_process = nullptr;
    quint16 m_guiPort = 0, m_binaryPort = 0, m_externalPort = 0;
    qint64 m_pid = 0;
    QString m_ready, m_error, m_output;
    int m_exitCode = -1;
    bool m_keepOutputs = false;
    QProcess::ExitStatus m_exitStatus = QProcess::NormalExit;
};

} // namespace obc
