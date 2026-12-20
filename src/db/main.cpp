// obc-db: the OBC Database server and its command-line tool
// (specs/db/daemon.md D§2).
//
//   obc-db serve      [--data-dir D] [--foreground] [--log-level L] [--ready-fd N]
//                     [--naming-port P] [--server-port P] [--listen A] [--http-port P] [--http-listen A] [--no-http]
//   obc-db init       [--data-dir D] [--admin-password-fd N] [--server-name NAME] [--demo] [--fixture] [--root-id ID]
//   obc-db status     [--data-dir D | --url http://host:port] [--json]
//   obc-db stop       [--data-dir D]
//   obc-db config     get|set|list [key] [value]
//   obc-db user       list | add NICK [--group G] [--rights 0x0133] [--full-name F] [--id N] [--password-fd N | --no-password]
//                     | passwd NICK [--password-fd N] | disable NICK | enable NICK | delete NICK [--new-owner ID]
//   obc-db group      list | add NAME [--rights …] [--id N] | delete NAME
//   obc-db service    install|uninstall [--user|--system] [--unit-dir D] [--start] [--linger] [--no-systemctl] [--dry-run]
//   obc-db service    status ;  obc-db install-service (= service install --user)
//                     Windows: install|uninstall|status of the "OBC Database" service [--start] [--no-firewall] [--dry-run]
//   obc-db web-link   one-time login URL of the web interface (this machine, 60 s)
//   obc-db import-vdb <dir|file.vdb> --to /path [--id ID] [--name NAME] [--ref ID]... [--no-refs]
//   obc-db import-via <file.via> [--to /path] [--mode rebuild|under-target|target-only] [--overwrite overwrite|skip|duplicate]
//   obc-db import-hub --host H [--port 19396] [--server VizDbServer] --user NICK [--password-fd N] [--from /p] [--to /p]
//                     [--users] [--keywords] [--settings] [--addons] [--dry-run] [--resume] [--rate N]
//   obc-db export-via --from /path [--from …] --to FILE.via [--with-references] [--all-links]
//   obc-db export-vdb --from /path [--from …] --to DIR
//   obc-db backup     [--to DIR] ;  obc-db backups ;  obc-db restore POINT --to NEWDIR
//   obc-db trash      list | restore ID [--folder /path] | purge [ID] [--older-than-days N]
//   obc-db check      [--fix]
//   obc-db version
//
// Passwords are read from a file descriptor or an interactive prompt with
// echo off, never from arguments (`init` also accepts OBC_DB_ADMIN_PASSWORD
// for scripted installs, removed from the environment at once). Admin
// commands use the control socket of a running server (D§4.3) and open a
// stopped directory directly. Exit codes: 0 ok, 1 usage, 2 data directory in
// use, 3 data directory invalid, 4 port in use, 5 server not reachable,
// 10 check found problems.
#include "DbBackup.h"
#include "DbConfig.h"
#include "DbControl.h"
#include "DbExport.h"
#include "DbHubImport.h"
#include "DbImport.h"
#include "DbJobs.h"
#include "DbServer.h"
#include "DbService.h"
#include "DbStore.h"
#include "DbWeb.h"

#include "gh/Cdr.h"

#include <QTemporaryDir>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QLoggingCategory>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSocketNotifier>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <QFileInfo>
#include <QTimer>
#include <QTimeZone>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#endif

#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>

#include <windows.h>

#include <fcntl.h>
#include <io.h>
#endif

using namespace obc::db;

namespace {

constexpr int kExitUsage = 1, kExitLocked = 2, kExitInvalid = 3, kExitPort = 4, kExitUnreachable = 5, kExitCheck = 10;

// --- logging (D§5) ---------------------------------------------------------------------------

QFile *g_logFile = nullptr;
QString g_logPath;
qint64 g_logMax = 20 * 1024 * 1024;
int g_logKeep = 5;
QMutex g_logMutex;
QtMsgType g_minLevel = QtInfoMsg;
bool g_logStderr = true;

int rank(QtMsgType t)
{
    switch (t) {
    case QtDebugMsg:
        return 0;
    case QtInfoMsg:
        return 1;
    case QtWarningMsg:
        return 2;
    case QtCriticalMsg:
        return 3;
    case QtFatalMsg:
        return 4;
    }
    return 1;
}

// Rotation by size: obc-db.log -> .1 -> .2 … (log.max_size_mb, log.keep_files).
void rotateLog()
{
    g_logFile->close();
    for (int i = g_logKeep - 1; i >= 1; --i) {
        const QString from = g_logPath + u'.' + QString::number(i), to = g_logPath + u'.' + QString::number(i + 1);
        QFile::remove(to);
        QFile::rename(from, to);
    }
    if (g_logKeep > 0) {
        QFile::remove(g_logPath + QStringLiteral(".1"));
        QFile::rename(g_logPath, g_logPath + QStringLiteral(".1"));
    } else {
        QFile::remove(g_logPath);
    }
    if (!g_logFile->open(QIODevice::Append | QIODevice::Text))
        g_logStderr = true; // keep logging somewhere
}

// D§5 line format: 2026-11-01T21:00:13.123Z INFO  [corba] …
void logHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    if (rank(type) < rank(g_minLevel))
        return;
    const char *lv = type == QtDebugMsg     ? "DEBUG"
                     : type == QtInfoMsg    ? "INFO "
                     : type == QtWarningMsg ? "WARN "
                                            : "ERROR";
    QString cat = QString::fromLatin1(ctx.category ? ctx.category : "default");
    if (cat.startsWith(QLatin1String("obc.db.")))
        cat = cat.mid(7);
    else if (cat == QLatin1String("obc.gh"))
        cat = QStringLiteral("giop");
    const QByteArray line = QStringLiteral("%1 %2 [%3] %4\n")
                                .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), QLatin1String(lv), cat, msg)
                                .toUtf8();
    QMutexLocker g(&g_logMutex);
    if (g_logStderr)
        fwrite(line.constData(), 1, size_t(line.size()), stderr);
    if (g_logFile) {
        g_logFile->write(line);
        g_logFile->flush();
        if (g_logFile->size() > g_logMax)
            rotateLog();
    }
    if (type == QtFatalMsg)
        abort();
}

void setupLogging(const DbConfig &cfg, const QString &level)
{
    const QString lv = level.isEmpty() ? cfg.logLevel : level;
    g_minLevel = lv == QLatin1String("error")     ? QtCriticalMsg
                 : lv == QLatin1String("warning") ? QtWarningMsg
                 : lv == QLatin1String("debug") || lv == QLatin1String("trace") ? QtDebugMsg
                                                                                : QtInfoMsg;
    // D§5: `trace` adds the hex dumps of obc.db.trace to `debug`.
    QLoggingCategory::setFilterRules(g_minLevel != QtDebugMsg ? QStringLiteral("obc.*.debug=false")
                                     : lv == QLatin1String("trace")
                                         ? QStringLiteral("obc.db.*.debug=true\nobc.gh.debug=false")
                                         : QStringLiteral("obc.db.*.debug=true\nobc.db.trace.debug=false\nobc.gh.debug=false"));
    g_logMax = qint64(cfg.logMaxSizeMb) * 1024 * 1024;
    g_logKeep = cfg.logKeepFiles;
    const QString path = cfg.absoluteLogFile();
    delete g_logFile; // a restart inside the process (Windows) sets up again
    g_logFile = nullptr;
    if (path != QLatin1String("-") && path != QLatin1String("journal")) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        g_logPath = path;
        g_logFile = new QFile(path);
        if (!g_logFile->open(QIODevice::Append | QIODevice::Text)) {
            delete g_logFile;
            g_logFile = nullptr;
        }
    }
    qInstallMessageHandler(logHandler);
}

// --- small helpers -------------------------------------------------------------------------

QByteArray readPasswordFd(int fd)
{
    QFile f;
    if (!f.open(fd, QIODevice::ReadOnly, QFileDevice::DontCloseHandle))
        return {};
    QByteArray pw = f.readLine();
    while (pw.endsWith('\n') || pw.endsWith('\r'))
        pw.chop(1);
    return pw;
}

// Interactive prompt with echo off (D§2); empty when stdin is no terminal.
QByteArray promptPassword(const char *prompt)
{
#ifdef Q_OS_UNIX
    if (!::isatty(STDIN_FILENO))
        return {};
    fprintf(stderr, "%s", prompt);
    fflush(stderr);
    termios old{};
    tcgetattr(STDIN_FILENO, &old);
    termios quiet = old;
    quiet.c_lflag &= ~tcflag_t(ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
    char buf[1024];
    const bool ok = fgets(buf, sizeof buf, stdin) != nullptr;
    tcsetattr(STDIN_FILENO, TCSANOW, &old);
    fprintf(stderr, "\n");
    if (!ok)
        return {};
    QByteArray pw(buf);
    while (pw.endsWith('\n') || pw.endsWith('\r'))
        pw.chop(1);
    return pw;
#elif defined(Q_OS_WIN)
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (!GetConsoleMode(in, &mode))
        return {};
    fprintf(stderr, "%s", prompt);
    fflush(stderr);
    SetConsoleMode(in, mode & ~DWORD(ENABLE_ECHO_INPUT));
    wchar_t buf[1024];
    DWORD n = 0;
    const bool ok = ReadConsoleW(in, buf, 1023, &n, nullptr);
    SetConsoleMode(in, mode);
    fprintf(stderr, "\n");
    if (!ok)
        return {};
    QByteArray pw = QString::fromWCharArray(buf, int(n)).toUtf8();
    while (pw.endsWith('\n') || pw.endsWith('\r'))
        pw.chop(1);
    return pw;
#else
    Q_UNUSED(prompt);
    return {};
#endif
}

std::unique_ptr<QLockFile> lockDataDir(const QString &dir)
{
    QDir().mkpath(dir + QStringLiteral("/run"));
    auto l = std::make_unique<QLockFile>(dir + QStringLiteral("/run/lock"));
    l->setStaleLockTime(0);
    if (!l->tryLock(0))
        return {};
    return l;
}

void printJson(const QJsonObject &o)
{
    printf("%s\n", QJsonDocument(o).toJson(QJsonDocument::Indented).constData());
}

// The control socket of a running server, or {} (D§4.3).
QJsonObject askServer(const QString &dataDir, const QJsonObject &req, QString *error = nullptr, int timeoutMs = 3000)
{
    const DbConfig cfg = DbConfig::load(dataDir);
    return controlRequest(controlSocketPath(cfg), req, timeoutMs, error);
}

#ifdef Q_OS_UNIX
int signalPipe[2] = {-1, -1};

void onSignal(int)
{
    const char c = 1;
    [[maybe_unused]] auto n = ::write(signalPipe[1], &c, 1);
}
#endif

#ifdef Q_OS_WIN
// The SIGTERM / SIGINT of Windows (D§1 graceful stop): Ctrl+C, Ctrl+Break and
// the end of the console, the session or the machine, plus the WM_CLOSE thread
// message of QProcess::terminate() and `taskkill` without /f.
QMutex g_stopLock;
std::function<void()> g_stopRequest;
HANDLE g_serveEnded = nullptr;

void requestStop()
{
    QMutexLocker g(&g_stopLock);
    if (g_stopRequest)
        g_stopRequest();
}

BOOL WINAPI onConsoleCtrl(DWORD type)
{
    requestStop();
    // After these three the system ends the process when the handler returns.
    if (type == CTRL_CLOSE_EVENT || type == CTRL_LOGOFF_EVENT || type == CTRL_SHUTDOWN_EVENT)
        WaitForSingleObject(g_serveEnded, 4500);
    return TRUE;
}

class CloseMessageFilter : public QAbstractNativeEventFilter
{
public:
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const MSG *m = static_cast<const MSG *>(message);
        if (m->message != WM_CLOSE || m->hwnd)
            return false;
        qInfo() << "stop signal";
        requestStop();
        return true;
    }
};
#endif

bool g_restart = false;

// The executable this server was started from (D§1 restart, D§6 status). The
// path is taken at the start: once the file has been replaced, Linux names the
// running image "/proc/self/exe -> … (deleted)", and executing that link would
// start the replaced file again.
struct StartImage {
    QByteArray path;       // native encoding; argv[0]'s own spelling when it names the image (a symbolic link stays one)
    qint64 startedMs = 0;
    qint64 size = -1;      // of the file at `path` when the server started
    qint64 modifiedMs = 0;
    quint64 device = 0, inode = 0;
} g_image;

struct ImageStamp {
    bool exists = false;
    qint64 size = -1, modifiedMs = 0;
    quint64 device = 0, inode = 0;
};

ImageStamp imageStamp(const QByteArray &path)
{
    ImageStamp st;
    if (path.isEmpty())
        return st;
#ifdef Q_OS_UNIX
    struct stat sb;
    if (::stat(path.constData(), &sb) != 0)
        return st;
    st.exists = true;
    st.size = qint64(sb.st_size);
    st.device = quint64(sb.st_dev);
    st.inode = quint64(sb.st_ino);
    st.modifiedMs = QFileInfo(QFile::decodeName(path)).lastModified().toMSecsSinceEpoch();
#else
    const QFileInfo fi(QFile::decodeName(path));
    if (!fi.exists())
        return st;
    st.exists = true;
    st.size = fi.size();
    st.modifiedMs = fi.lastModified().toMSecsSinceEpoch();
#endif
    return st;
}

void rememberStartImage(const char *argv0)
{
    QByteArray image;
#ifdef Q_OS_LINUX
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf);
    if (n > 0 && n < ssize_t(sizeof buf))
        image = QByteArray(buf, n);
#endif
    if (image.isEmpty())
        image = QFile::encodeName(QCoreApplication::applicationFilePath());
    // argv[0] with a directory names the file the caller chose, possibly a
    // symbolic link that an update points elsewhere: keep that spelling.
    QByteArray called = argv0 ? QByteArray(argv0) : QByteArray();
    if (called.contains('/') || called.contains('\\')) {
        called = QFile::encodeName(QDir::cleanPath(QDir::current().absoluteFilePath(QFile::decodeName(called))));
        const ImageStamp a = imageStamp(called), b = imageStamp(image);
#ifdef Q_OS_UNIX
        const bool same = a.exists && b.exists && a.device == b.device && a.inode == b.inode;
#else
        const bool same = a.exists && b.exists
                          && QFileInfo(QFile::decodeName(called)).canonicalFilePath() == QFileInfo(QFile::decodeName(image)).canonicalFilePath();
#endif
        if (same)
            image = called;
    }
    const ImageStamp st = imageStamp(image);
    g_image.path = image;
    g_image.startedMs = QDateTime::currentMSecsSinceEpoch();
    g_image.size = st.size;
    g_image.modifiedMs = st.modifiedMs;
    g_image.device = st.device;
    g_image.inode = st.inode;
}

// "" while the file at the start path is the running image; otherwise what
// happened to it ("replaced", "removed").
QString startImageChange()
{
    const ImageStamp st = imageStamp(g_image.path);
    if (!st.exists)
        return QStringLiteral("removed");
#ifdef Q_OS_UNIX
    if (st.device != g_image.device || st.inode != g_image.inode)
        return QStringLiteral("replaced");
#endif
    if (st.size != g_image.size || st.modifiedMs != g_image.modifiedMs)
        return QStringLiteral("replaced");
    return {};
}

// --- init / import / check (DB1, DB2) --------------------------------------------------------

// The compiled-in demo archive into the (stopped) database of `dataDir`.
bool importDemo(const QString &dataDir, ImportResult *result, QString *error)
{
    QFile in(QStringLiteral(":/obcdb/demo.via"));
    if (!in.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("this build carries no demo content");
        return false;
    }
    // The archive reader takes a file.
    QTemporaryDir tmp;
    const QString file = tmp.filePath(QStringLiteral("demo.via"));
    QFile out(file);
    if (!tmp.isValid() || !out.open(QIODevice::WriteOnly) || out.write(in.readAll()) < 0) {
        *error = QStringLiteral("cannot write a temporary file");
        return false;
    }
    out.close();
    DbStore store;
    if (!store.open(DbConfig::load(dataDir), error))
        return false;
    ImportViaOptions o;
    o.file = file;
    o.keepOwner = false; // the new database's Admin owns it
    o.module = QStringLiteral("obc-db init --demo");
    return importVia(store, o, result, error);
}

int cmdInit(QCommandLineParser &p, const QString &dataDir)
{
    DbInitOptions opt;
    if (p.isSet(QStringLiteral("server-name")))
        opt.serverName = p.value(QStringLiteral("server-name"));
    opt.fixture = p.isSet(QStringLiteral("fixture"));
    if (p.isSet(QStringLiteral("root-id"))) {
        bool ok = false;
        opt.rootId = obc::gh::GhUuid::parse(p.value(QStringLiteral("root-id")), &ok);
        if (!ok) {
            fprintf(stderr, "invalid --root-id\n");
            return kExitUsage;
        }
    }
    if (p.isSet(QStringLiteral("pbkdf2-iterations")))
        opt.pbkdf2Iterations = std::max(1, p.value(QStringLiteral("pbkdf2-iterations")).toInt());
    if (p.isSet(QStringLiteral("admin-password-fd"))) {
        opt.adminPassword = readPasswordFd(p.value(QStringLiteral("admin-password-fd")).toInt());
        if (opt.adminPassword.isEmpty()) {
            fprintf(stderr, "no password on --admin-password-fd\n");
            return kExitUsage;
        }
    } else if (qEnvironmentVariableIsSet("OBC_DB_ADMIN_PASSWORD")) {
        opt.adminPassword = qgetenv("OBC_DB_ADMIN_PASSWORD");
        qunsetenv("OBC_DB_ADMIN_PASSWORD");
    }
    QString err;
    if (!DbStore::initDataDir(dataDir, opt, &err)) {
        fprintf(stderr, "obc-db init: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    printf("initialised %s (server name %s%s)\n", qPrintable(QDir(dataDir).absolutePath()), qPrintable(opt.serverName),
           opt.fixture ? ", test fixture" : "");
    if (!opt.generatedPassword.isEmpty())
        printf("generated Admin password (shown once, not stored anywhere): %s\n", opt.generatedPassword.constData());
    // --demo (or OBC_DB_DEMO=1, for installers): the demo content, as an archive import
    // into the new database. A failure here leaves the database usable and is not fatal.
    const QByteArray demoEnv = qgetenv("OBC_DB_DEMO");
    if (p.isSet(QStringLiteral("demo")) || (!demoEnv.isEmpty() && demoEnv != "0")) {
        QString demoError;
        ImportResult r;
        if (importDemo(dataDir, &r, &demoError))
            printf("demo content added: %d file(s)\n", r.files);
        else
            fprintf(stderr, "obc-db init: the demo content was not added: %s\n", qPrintable(demoError));
    }
    return 0;
}

int cmdImport(QCommandLineParser &p, const QString &dataDir)
{
    const QStringList args = p.positionalArguments();
    if (args.size() < 2 || !p.isSet(QStringLiteral("to"))) {
        fprintf(stderr, "usage: obc-db import-vdb <dir|file.vdb> --to /path [--id ID] [--name NAME] [--ref ID]...\n");
        return kExitUsage;
    }
    auto lock = lockDataDir(dataDir);
    if (!lock) {
        fprintf(stderr, "obc-db: %s is in use by a running server (stop it first)\n", qPrintable(dataDir));
        return kExitLocked;
    }
    const DbConfig cfg = DbConfig::load(dataDir);
    DbStore store;
    QString err;
    if (!store.open(cfg, &err)) {
        fprintf(stderr, "obc-db: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    ImportOptions opt;
    opt.source = args.value(1);
    opt.toPath = p.value(QStringLiteral("to")).toUtf8();
    if (p.isSet(QStringLiteral("id")))
        opt.id = obc::gh::GhUuid::parse(p.value(QStringLiteral("id")));
    if (p.isSet(QStringLiteral("name")))
        opt.name = p.value(QStringLiteral("name")).toUtf8();
    if (p.isSet(QStringLiteral("ref")) || p.isSet(QStringLiteral("no-refs"))) {
        opt.replaceRefs = true;
        for (const QString &r : p.values(QStringLiteral("ref")))
            opt.refs.append(obc::gh::GhUuid::parse(r));
    }
    ImportResult res;
    const bool ok = importVdb(store, opt, &res, &err);
    for (const QString &m : res.messages)
        printf("%s\n", qPrintable(m));
    for (const auto &id : res.ids)
        printf("imported %s\n", qPrintable(id.toEngineString()));
    printf("%d file(s), %d folder(s), %lld bytes, %d skipped%s\n", res.files, res.folders, res.bytes, res.skipped,
           res.missingReferences ? qPrintable(QStringLiteral(", %1 reference(s) to files that are not here").arg(res.missingReferences)) : "");
    if (!ok) {
        fprintf(stderr, "obc-db import-vdb: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    return 0;
}

// ST§10. A running server answers on its control socket: `check` refuses its
// directory (exit 2). Opening the directory runs the start-up recovery first
// (ST§4.1), exactly as a server start would.
int cmdCheck(QCommandLineParser &p, const QString &dataDir)
{
    const QJsonObject running = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("ping")}}, nullptr, 1500);
    if (!running.isEmpty()) {
        fprintf(stderr, "obc-db: %s is served by a running server (pid %lld); stop it first\n", qPrintable(dataDir),
                qint64(running.value(QStringLiteral("pid")).toDouble()));
        return kExitLocked;
    }
    auto lock = lockDataDir(dataDir);
    if (!lock) {
        fprintf(stderr, "obc-db: %s is in use by a running server (stop it first)\n", qPrintable(dataDir));
        return kExitLocked;
    }
    DbStore store;
    QString err;
    if (!store.open(DbConfig::load(dataDir), &err)) {
        fprintf(stderr, "obc-db: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    if (store.recoveredBlobs())
        printf("recovery: removed %d file(s) of interrupted commits\n", store.recoveredBlobs());
    const DbCheckReport r = store.check(p.isSet(QStringLiteral("fix")));
    for (const QString &m : r.problems)
        printf("problem: %s\n", qPrintable(m));
    for (const QString &m : r.warnings)
        printf("warning: %s\n", qPrintable(m));
    for (const QString &m : r.fixed)
        printf("fixed: %s\n", qPrintable(m));
    // After --fix the verdict is that of a second pass.
    const DbCheckReport v = r.fixed.isEmpty() ? r : store.check(false);
    printf("%d file(s), %d revision(s), %d blob file(s): %s\n", v.files, v.revisions, v.blobs,
           v.clean() ? "clean" : qPrintable(QStringLiteral("%1 problem(s)").arg(v.problems.size())));
    return v.clean() ? 0 : kExitCheck;
}


// --- DB4 operations: backup, import, export, trash (ST§6, §8, §4.3) -----------------------------------
GhUuid resolveNodePath(DbStore &st, const QByteArray &path);

// Progress on stderr for operations run by the CLI itself.
class CliProgress : public DbProgress
{
public:
    void progress(const QString &phase, qint64 done, qint64 total) override
    {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (phase == m_phase && now - m_last < 1000 && done != total)
            return;
        m_phase = phase;
        m_last = now;
        if (total > 0)
            fprintf(stderr, "%s: %lld / %lld\n", qPrintable(phase), done, total);
        else
            fprintf(stderr, "%s: %lld\n", qPrintable(phase), done);
    }
    void message(const QString &text) override { fprintf(stderr, "%s\n", qPrintable(text)); }

private:
    QString m_phase;
    qint64 m_last = 0;
};

// "/a/b" -> the folder, or the file "b" in folder "/a" (by link name).
GhUuid resolveNodePath(DbStore &st, const QByteArray &path)
{
    GhUuid cur = st.rootId();
    const QList<QByteArray> parts = path.split('/');
    QList<QByteArray> clean;
    for (const QByteArray &p : parts)
        if (!p.isEmpty())
            clean.append(p);
    for (int i = 0; i < clean.size(); ++i) {
        const DbNode n = st.childByName(cur, clean[i]);
        if (n.isContainer()) {
            cur = n.id;
            continue;
        }
        if (i == clean.size() - 1)
            for (const DbFileEntry &e : st.filesInFolder(cur))
                if (e.linkName == clean[i])
                    return e.node.id;
        return {};
    }
    return cur;
}

// One operation of the request (a server job, or the CLI on a stopped directory).
bool runOperation(DbStore &st, DbServer *server, const QJsonObject &op, DbProgress *progress, QJsonObject *result, QString *error)
{
    const QString kind = op.value(QStringLiteral("op")).toString();
    auto list = [](const QStringList &l) { return QJsonArray::fromStringList(l); };
    if (kind == QLatin1String("backup")) {
        DbBackupResult r;
        if (!backupNow(st, op.value(QStringLiteral("to")).toString(), &r, error, progress))
            return false;
        *result = {{QStringLiteral("id"), r.id}, {QStringLiteral("path"), r.path}, {QStringLiteral("files"), r.files},
                   {QStringLiteral("revisions"), r.revisions}, {QStringLiteral("blobs"), r.blobs}, {QStringLiteral("copied"), r.copied},
                   {QStringLiteral("linked"), r.linked}, {QStringLiteral("reused"), r.reused}, {QStringLiteral("bytes"), r.bytes},
                   {QStringLiteral("ms"), r.ms}, {QStringLiteral("pruned"), r.pruned}, {QStringLiteral("warnings"), list(r.warnings)}};
        return true;
    }
    if (kind == QLatin1String("import-via")) {
        ImportViaOptions o;
        bool okm = false, oko = false;
        o.file = op.value(QStringLiteral("file")).toString();
        o.toPath = op.value(QStringLiteral("to")).toString().toUtf8();
        o.mode = importModeFromText(op.value(QStringLiteral("mode")).toString(), &okm);
        o.overwrite = overwriteFromText(op.value(QStringLiteral("overwrite")).toString(), &oko);
        if (!okm || !oko) {
            *error = QStringLiteral("--mode rebuild|under-target|target-only, --overwrite overwrite|skip|duplicate");
            return false;
        }
        ImportResult r;
        const bool ok = importVia(st, o, &r, error, progress);
        *result = {{QStringLiteral("files"), r.files}, {QStringLiteral("overwritten"), r.overwritten}, {QStringLiteral("folders"), r.folders},
                   {QStringLiteral("links"), r.links}, {QStringLiteral("skipped"), r.skipped}, {QStringLiteral("users"), r.users},
                   {QStringLiteral("types"), r.types}, {QStringLiteral("mismatches"), r.mismatches}, {QStringLiteral("bytes"), r.bytes},
                   {QStringLiteral("messages"), list(r.messages)}};
        if (server && !r.ids.isEmpty())
            server->journal('c', QStringLiteral("Archive %1 imported: %2 file(s)").arg(QFileInfo(o.file).fileName()).arg(r.files).toUtf8());
        return ok;
    }
    if (kind == QLatin1String("import-hub")) {
        HubImportOptions o;
        o.host = op.value(QStringLiteral("host")).toString();
        o.port = quint16(op.value(QStringLiteral("port")).toInt(19396));
        o.server = op.value(QStringLiteral("server")).toString(QStringLiteral("VizDbServer"));
        o.user = op.value(QStringLiteral("user")).toString(QStringLiteral("Admin"));
        o.password = op.value(QStringLiteral("password")).toString().toUtf8();
        o.from = op.value(QStringLiteral("from")).toString(QStringLiteral("/")).toUtf8();
        o.to = op.value(QStringLiteral("to")).toString(QStringLiteral("/")).toUtf8();
        o.users = op.value(QStringLiteral("users")).toBool();
        o.keywords = op.value(QStringLiteral("keywords")).toBool();
        o.settings = op.value(QStringLiteral("settings")).toBool();
        o.addons = op.value(QStringLiteral("addons")).toBool();
        o.dryRun = op.value(QStringLiteral("dry_run")).toBool();
        o.resume = op.value(QStringLiteral("resume")).toBool();
        o.rate = op.value(QStringLiteral("rate")).toDouble(0);
        HubImportResult r;
        const bool ok = importHub(st, o, &r, error, progress);
        *result = {{QStringLiteral("dry_run"), o.dryRun}, {QStringLiteral("folders"), r.folders}, {QStringLiteral("files"), r.files},
                   {QStringLiteral("present"), r.present}, {QStringLiteral("links"), r.links}, {QStringLiteral("users"), r.users},
                   {QStringLiteral("groups"), r.groups}, {QStringLiteral("keywords"), r.keywords}, {QStringLiteral("types"), r.types},
                   {QStringLiteral("settings"), r.settings}, {QStringLiteral("addons"), r.addons}, {QStringLiteral("skipped"), r.skipped},
                   {QStringLiteral("mismatches"), r.mismatches}, {QStringLiteral("refused"), r.refused}, {QStringLiteral("bytes"), r.bytes},
                   {QStringLiteral("messages"), list(r.messages)}};
        return ok;
    }
    if (kind == QLatin1String("export-via") || kind == QLatin1String("export-vdb")) {
        QList<GhUuid> nodes;
        for (const QJsonValue v : op.value(QStringLiteral("from")).toArray()) {
            const GhUuid id = resolveNodePath(st, v.toString().toUtf8());
            if (id.isNull()) {
                *error = QStringLiteral("no folder or file %1").arg(v.toString());
                return false;
            }
            nodes.append(id);
        }
        if (nodes.isEmpty())
            nodes.append(st.rootId());
        const QString to = QFileInfo(op.value(QStringLiteral("to")).toString()).absoluteFilePath();
        ExportResult r;
        bool ok;
        if (kind == QLatin1String("export-via")) {
            ExportViaOptions o;
            o.nodes = nodes;
            o.withReferences = op.value(QStringLiteral("with_references")).toBool();
            o.allLinks = op.value(QStringLiteral("all_links")).toBool();
            ok = exportVia(st, o, to, &r, error, progress);
        } else {
            ok = exportVdb(st, nodes, to, &r, error, progress);
        }
        *result = {{QStringLiteral("to"), to}, {QStringLiteral("files"), r.files}, {QStringLiteral("folders"), r.folders},
                   {QStringLiteral("links"), r.links}, {QStringLiteral("users"), r.users}, {QStringLiteral("bytes"), r.bytes},
                   {QStringLiteral("messages"), list(r.messages)}};
        return ok;
    }
    *error = QStringLiteral("unknown operation %1").arg(kind);
    return false;
}


// trash.list | trash.restore {id, folder} | trash.purge {id | older_than_days} (ST§4.3).
QJsonObject runTrashCommand(DbStore &st, DbServer *server, const QJsonObject &r)
{
    const QString cmd = r.value(QStringLiteral("cmd")).toString();
    auto fail = [](const QString &e) { return QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), e}}; };
    if (cmd == QLatin1String("trash.list")) {
        QJsonArray a;
        for (const DbTrashEntry &t : st.trash()) {
            QString where;
            if (!t.links.isEmpty())
                where = QString::fromUtf8(st.pathName(t.links.first().folder).value_or(QByteArray("?"))) + u'/'
                        + QString::fromUtf8(t.links.first().name);
            a.append(QJsonObject{{QStringLiteral("id"), t.id.toEngineString(false)},
                                 {QStringLiteral("name"), QString::fromUtf8(t.name)},
                                 {QStringLiteral("type"), t.type},
                                 {QStringLiteral("deleted"), QDateTime::fromSecsSinceEpoch(t.deleted, QTimeZone::UTC).toString(Qt::ISODate)},
                                 {QStringLiteral("deleted_by"), t.deletedBy},
                                 {QStringLiteral("path"), where},
                                 {QStringLiteral("size"), t.size}});
        }
        return {{QStringLiteral("ok"), true}, {QStringLiteral("files"), a}};
    }
    bool okId = false;
    const GhUuid id = r.value(QStringLiteral("id")).toString().isEmpty() ? GhUuid() : GhUuid::parse(r.value(QStringLiteral("id")).toString(), &okId);
    if (cmd == QLatin1String("trash.restore")) {
        if (!okId || !st.inTrash(id))
            return fail(QStringLiteral("not in the trash"));
        GhUuid folder;
        if (r.contains(QStringLiteral("folder"))) {
            folder = resolveNodePath(st, r.value(QStringLiteral("folder")).toString().toUtf8());
            if (!st.node(folder).isContainer())
                return fail(QStringLiteral("no such folder"));
        }
        QString why;
        if (!st.restoreFromTrash(id, folder, &why))
            return fail(why);
        if (server)
            for (const DbLink &l : st.linksOfFile(id)) {
                server->dbEvent(l.folder, id, {}, 106);
                obc::gh::CdrWriter c;
                c.writeStringBytes(l.folder.toCallbackHex().toLatin1());
                c.writeI32(256);
                server->broadcast(Notify::Folder, QStringLiteral("UpdateInFolder"), c.data());
            }
        st.journal(0, QByteArray("File restored from the trash: ") + st.pathName(id).value_or(QByteArray()), id);
        return {{QStringLiteral("ok"), true}, {QStringLiteral("restored"), id.toEngineString(false)},
                {QStringLiteral("path"), QString::fromUtf8(st.pathName(id).value_or(QByteArray()))}};
    }
    if (cmd == QLatin1String("trash.purge")) {
        int n = 0;
        if (okId)
            n = st.purgeTrash(id);
        else if (r.contains(QStringLiteral("older_than_days")))
            n = st.purgeTrash({}, quint32(QDateTime::currentSecsSinceEpoch()) - quint32(r.value(QStringLiteral("older_than_days")).toInt()) * 86400u);
        else if (r.value(QStringLiteral("id")).toString().isEmpty())
            n = st.purgeTrash();
        else
            return fail(QStringLiteral("invalid id"));
        if (n)
            st.journal(0, QByteArray("Trash: ") + QByteArray::number(n) + " file(s) purged");
        return {{QStringLiteral("ok"), true}, {QStringLiteral("purged"), n}};
    }
    return fail(QStringLiteral("trash list | restore ID | purge [ID]"));
}

// Runs `op` through a running server's job queue (control socket), or on the
// stopped directory. Exit code 0 on success.
int cliOperation(const QString &dataDir, const QJsonObject &op, bool needsWrite = true)
{
    QString err;
    const QJsonObject started = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("job.start")}, {QStringLiteral("job"), op}}, &err, 5000);
    QJsonObject result;
    if (!started.isEmpty()) {
        if (!started.value(QStringLiteral("ok")).toBool()) {
            fprintf(stderr, "obc-db: %s\n", qPrintable(started.value(QStringLiteral("error")).toString()));
            return kExitUsage;
        }
        const QString id = started.value(QStringLiteral("job")).toString();
        fprintf(stderr, "running on the server (pid %lld) as job %s\n", qint64(started.value(QStringLiteral("pid")).toDouble()), qPrintable(id));
        int shown = 0;
        QString lastPhase;
        for (;;) {
            QThread::msleep(300);
            const QJsonObject j = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("job.get")}, {QStringLiteral("id"), id}}, &err, 5000)
                                      .value(QStringLiteral("job"))
                                      .toObject();
            if (j.isEmpty()) {
                fprintf(stderr, "obc-db: lost the server (%s)\n", qPrintable(err));
                return kExitUnreachable;
            }
            const QJsonArray msgs = j.value(QStringLiteral("messages")).toArray();
            const int total = j.value(QStringLiteral("message_count")).toInt();
            for (int i = std::max(0, int(msgs.size()) - (total - shown)); i < msgs.size(); ++i)
                fprintf(stderr, "%s\n", qPrintable(msgs[i].toString()));
            shown = total;
            const QString phase = j.value(QStringLiteral("phase")).toString();
            if (phase != lastPhase && !phase.isEmpty())
                fprintf(stderr, "%s…\n", qPrintable(phase));
            lastPhase = phase;
            const QString state = j.value(QStringLiteral("state")).toString();
            if (state == QLatin1String("done") || state == QLatin1String("failed") || state == QLatin1String("cancelled")) {
                printJson(j.value(QStringLiteral("result")).toObject());
                if (state != QLatin1String("done")) {
                    fprintf(stderr, "obc-db: %s\n", qPrintable(j.value(QStringLiteral("error")).toString(state)));
                    return kExitInvalid;
                }
                return 0;
            }
        }
    }
    auto lock = lockDataDir(dataDir);
    if (!lock) {
        fprintf(stderr, "obc-db: %s is locked by a server that does not answer on its control socket\n", qPrintable(dataDir));
        return kExitLocked;
    }
    DbStore store;
    if (!store.open(DbConfig::load(dataDir), &err)) {
        fprintf(stderr, "obc-db: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    Q_UNUSED(needsWrite)
    CliProgress progress;
    const bool ok = runOperation(store, nullptr, op, &progress, &result, &err);
    QJsonObject shown = result;
    if (shown.value(QStringLiteral("messages")).toArray().size() > 0) {
        for (const QJsonValue m : shown.value(QStringLiteral("messages")).toArray())
            fprintf(stderr, "%s\n", qPrintable(m.toString()));
        shown.remove(QStringLiteral("messages"));
    }
    printJson(shown);
    if (!ok) {
        fprintf(stderr, "obc-db: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    return 0;
}

int cmdBackups(const QString &dataDir)
{
    const DbConfig cfg = DbConfig::load(dataDir);
    const QList<DbRestorePoint> points = listRestorePoints(cfg.absoluteBackupDir());
    if (points.isEmpty())
        printf("no restore points in %s\n", qPrintable(cfg.absoluteBackupDir()));
    for (const DbRestorePoint &pt : points)
        printf("%s  %s  %d file(s), %d blob(s), %.1f MB, %s\n", qPrintable(pt.id),
               qPrintable(QDateTime::fromMSecsSinceEpoch(pt.time).toString(Qt::ISODate)), pt.files, pt.blobs,
               double(pt.bytes) / 1048576.0, qPrintable(pt.result));
    return 0;
}

int cmdRestore(QCommandLineParser &p, const QString &dataDir)
{
    const QStringList args = p.positionalArguments();
    if (args.size() < 2 || !p.isSet(QStringLiteral("to"))) {
        fprintf(stderr, "usage: obc-db restore <restore point id or directory> --to NEWDIR\n");
        return kExitUsage;
    }
    QString point = args.value(1);
    if (!QFileInfo::exists(point + QStringLiteral("/MANIFEST")))
        point = DbConfig::load(dataDir).absoluteBackupDir() + u'/' + args.value(1);
    DbCheckReport rep;
    QString err;
    CliProgress progress;
    const QString to = QFileInfo(p.value(QStringLiteral("to"))).absoluteFilePath();
    if (!restoreToNewDir(point, to, &rep, &err, &progress)) {
        fprintf(stderr, "obc-db restore: %s\n", qPrintable(err));
        return kExitInvalid;
    }
    for (const QString &m : rep.problems)
        printf("problem: %s\n", qPrintable(m));
    for (const QString &m : rep.warnings)
        printf("warning: %s\n", qPrintable(m));
    printf("restored to %s: %d file(s), %d revision(s), %d blob file(s): %s\n", qPrintable(to), rep.files, rep.revisions, rep.blobs,
           rep.clean() ? "check clean" : qPrintable(QStringLiteral("%1 problem(s)").arg(rep.problems.size())));
    printf("start it with: obc-db serve --data-dir %s  (other ports than a running instance: --naming-port, --server-port, --http-port)\n",
           qPrintable(to));
    return rep.clean() ? 0 : kExitCheck;
}

int cmdTrash(QCommandLineParser &p, const QString &dataDir)
{
    const QStringList args = p.positionalArguments();
    const QString sub = args.value(1, QStringLiteral("list"));
    const QJsonObject running = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("ping")}}, nullptr, 1500);
    QJsonObject req{{QStringLiteral("cmd"), QStringLiteral("trash.") + sub}, {QStringLiteral("id"), args.value(2)}};
    if (p.isSet(QStringLiteral("folder")))
        req.insert(QStringLiteral("folder"), p.value(QStringLiteral("folder")));
    if (p.isSet(QStringLiteral("older-than-days")))
        req.insert(QStringLiteral("older_than_days"), p.value(QStringLiteral("older-than-days")).toInt());
    QJsonObject a;
    if (!running.isEmpty()) {
        QString err;
        a = askServer(dataDir, req, &err, 30000);
    } else {
        auto lock = lockDataDir(dataDir);
        if (!lock) {
            fprintf(stderr, "obc-db: %s is locked\n", qPrintable(dataDir));
            return kExitLocked;
        }
        DbStore store;
        QString err;
        if (!store.open(DbConfig::load(dataDir), &err)) {
            fprintf(stderr, "obc-db: %s\n", qPrintable(err));
            return kExitInvalid;
        }
        a = runTrashCommand(store, nullptr, req);
    }
    if (!a.value(QStringLiteral("ok")).toBool()) {
        fprintf(stderr, "obc-db: %s\n", qPrintable(a.value(QStringLiteral("error")).toString()));
        return kExitUsage;
    }
    if (sub == QLatin1String("list")) {
        const QJsonArray files = a.value(QStringLiteral("files")).toArray();
        if (files.isEmpty())
            printf("the trash is empty\n");
        for (const QJsonValue v : files) {
            const QJsonObject f = v.toObject();
            printf("%s  %s  deleted %s  %s\n", qPrintable(f.value(QStringLiteral("id")).toString()),
                   qPrintable(f.value(QStringLiteral("name")).toString()), qPrintable(f.value(QStringLiteral("deleted")).toString()),
                   qPrintable(f.value(QStringLiteral("path")).toString()));
        }
    } else {
        printJson(a);
    }
    return 0;
}

// --- serve (D§1, §6, §8) --------------------------------------------------------------------------

int cmdServe(QCoreApplication &app, QCommandLineParser &p, const QString &dataDir)
{
    g_image.startedMs = QDateTime::currentMSecsSinceEpoch(); // a restart inside the process (Windows) counts as a new start
    // D§8 step 1: configuration, lock (exit 2).
    auto lock = lockDataDir(dataDir);
    if (!lock) {
        fprintf(stderr, "obc-db: %s is already used by another server\n", qPrintable(dataDir));
        return kExitLocked;
    }
    DbConfig cfg = DbConfig::load(dataDir);
    if (p.isSet(QStringLiteral("naming-port")))
        cfg.namingPort = quint16(p.value(QStringLiteral("naming-port")).toUInt());
    if (p.isSet(QStringLiteral("server-port")))
        cfg.serverPort = quint16(p.value(QStringLiteral("server-port")).toUInt());
    if (p.isSet(QStringLiteral("listen")))
        cfg.listen = p.value(QStringLiteral("listen")).split(u',', Qt::SkipEmptyParts);
    if (p.isSet(QStringLiteral("http-port")))
        cfg.httpPort = quint16(p.value(QStringLiteral("http-port")).toUInt());
    if (p.isSet(QStringLiteral("http-listen")))
        cfg.httpListen = p.value(QStringLiteral("http-listen")).split(u',', Qt::SkipEmptyParts);
    if (p.isSet(QStringLiteral("service")))
        g_logStderr = false; // a service has no console
    setupLogging(cfg, p.value(QStringLiteral("log-level")));
    for (const QString &w : cfg.warnings)
        qWarning().noquote() << w;
    // Step 2: store (recovery, caches).
    DbStore store;
    QString err;
    if (!store.open(cfg, &err)) {
        qCritical().noquote() << err;
        return kExitInvalid;
    }
    if (store.recoveredBlobs())
        qInfo() << "recovery: removed" << store.recoveredBlobs() << "file(s) of interrupted commits";
    // Step 3: free space (ST§12).
    store.refreshSpace();
    if (!store.writable())
        qWarning() << "free disk space is below storage.min_free_mb: starting read-only";
    // Step 4: HTTP, then naming and server ports (exit 4).
    DbServer server(&store, cfg);
    std::unique_ptr<DbWeb> web;
    if (!p.isSet(QStringLiteral("no-http"))) {
        web = std::make_unique<DbWeb>(&server, &store, cfg);
        if (!web->start(&err)) {
            qCritical().noquote() << err;
            return kExitPort;
        }
    }
    if (!server.start(&err)) {
        qCritical().noquote() << err;
        return kExitPort;
    }
    // Graceful stop (D§1): notice to all sessions, open writes get
    // server.shutdown_grace seconds to reach CloseFile, then the loop ends.
    bool stopping = false;
    auto stop = [&](bool restart) {
        if (stopping) {
            qInfo() << "second stop request: stopping now";
            QCoreApplication::exit(0);
            return;
        }
        stopping = true;
        g_restart = restart;
        qInfo() << (restart ? "restarting" : "stopping");
        if (web)
            web->setState(QStringLiteral("stopping"));
        sdNotify(restart ? QByteArray("STATUS=restarting") : QByteArray("STOPPING=1\nSTATUS=stopping"));
        server.serverMessage("OBC Database", restart ? "Server restarting" : "Server shutting down");
        const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + qint64(std::max(0, cfg.shutdownGrace)) * 1000;
        auto *poll = new QTimer(&app);
        poll->setInterval(100);
        QObject::connect(poll, &QTimer::timeout, &app, [&server, poll, deadline] {
            int writes = 0;
            server.openFileCount(&writes);
            if (writes == 0 || QDateTime::currentMSecsSinceEpoch() >= deadline) {
                if (writes)
                    qWarning() << writes << "open write(s) discarded at shutdown";
                poll->stop();
                QCoreApplication::exit(0);
            }
        });
        poll->start();
    };
    server.shutdownHandler = stop;
    if (web)
        web->controlHandler = stop;
    // Control socket (D§4.3).
    DbControlServer control([&](const QJsonObject &r) -> QJsonObject {
        const QString cmd = r.value(QStringLiteral("cmd")).toString();
        if (cmd == QLatin1String("ping"))
            return {{QStringLiteral("ok"), true}, {QStringLiteral("pid"), qint64(QCoreApplication::applicationPid())},
                    {QStringLiteral("data_dir"), cfg.dataDir}};
        if (cmd == QLatin1String("status")) {
            QJsonObject s;
            if (web) {
                s = web->statusJson();
                s.insert(QStringLiteral("url"), web->baseUrl());
            } else {
                s = {{QStringLiteral("status"), stopping ? QStringLiteral("stopping") : QStringLiteral("ok")},
                     {QStringLiteral("sessions"), server.sessions().count()}};
            }
            if (!s.contains(QStringLiteral("server_name"))) { // --no-http: what the health object would say
                s.insert(QStringLiteral("server_name"), cfg.serverName);
                s.insert(QStringLiteral("instance"), store.instanceId());
                s.insert(QStringLiteral("read_only"), !store.writable());
                s.insert(QStringLiteral("uptime_s"), (QDateTime::currentMSecsSinceEpoch() - g_image.startedMs) / 1000);
                s.insert(QStringLiteral("data_dir"), cfg.dataDir);
                s.insert(QStringLiteral("listeners"),
                         QJsonObject{{QStringLiteral("naming"), QJsonObject{{QStringLiteral("port"), int(server.namingPort())}}},
                                     {QStringLiteral("server"), QJsonObject{{QStringLiteral("port"), int(server.serverPort())}}}});
            }
            // D§6: the version of the image that is running (not of the file
            // on disk), where it was started from and whether that file is
            // still the same one.
            s.insert(QStringLiteral("version"), QStringLiteral(OBC_VERSION));
            s.insert(QStringLiteral("executable"), QFile::decodeName(g_image.path));
            s.insert(QStringLiteral("started_ms"), g_image.startedMs);
            const QString change = startImageChange();
            if (!change.isEmpty())
                s.insert(QStringLiteral("executable_changed"), change);
            s.insert(QStringLiteral("ok"), true);
            s.insert(QStringLiteral("pid"), qint64(QCoreApplication::applicationPid()));
            return s;
        }
        if (cmd == QLatin1String("stop") || cmd == QLatin1String("restart")) {
            const bool restart = cmd == QLatin1String("restart");
            QMetaObject::invokeMethod(&app, [stop, restart] { stop(restart); }, Qt::QueuedConnection);
            return {{QStringLiteral("ok"), true}, {QStringLiteral("pid"), qint64(QCoreApplication::applicationPid())},
                    {QStringLiteral("started_ms"), g_image.startedMs}, {QStringLiteral("version"), QStringLiteral(OBC_VERSION)}};
        }
        if (cmd == QLatin1String("reload")) {
            const DbConfig fresh = DbConfig::load(cfg.dataDir);
            store.setMinFreeMb(fresh.minFreeMb); // the live keys of D§3 applied so far
            return {{QStringLiteral("ok"), true}, {QStringLiteral("note"), QStringLiteral("storage.min_free_mb applied; other keys need a restart")}};
        }
        if (cmd == QLatin1String("web.otp")) {
            if (!web)
                return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("no web interface")}};
            const QString otp = web->issueOtp();
            return {{QStringLiteral("ok"), true}, {QStringLiteral("otp"), otp},
                    {QStringLiteral("url"), web->baseUrl() + QStringLiteral("/login?otp=") + otp}};
        }
        // DB4 operations as jobs (the CLI polls job.get; the web uses the same queue).
        if (cmd == QLatin1String("job.start") || cmd == QLatin1String("backup")) {
            QJsonObject op = cmd == QLatin1String("backup") ? QJsonObject{{QStringLiteral("op"), QStringLiteral("backup")}}
                                                            : r.value(QStringLiteral("job")).toObject();
            const QString kind = op.value(QStringLiteral("op")).toString();
            static const QStringList kinds = {"backup", "import-via", "import-hub", "export-via", "export-vdb"};
            if (!kinds.contains(kind))
                return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("unknown operation %1").arg(kind)}};
            DbStore *st = &store;
            DbServer *srv = &server;
            QString title = kind;
            if (kind == QLatin1String("import-hub"))
                title += QStringLiteral(" from %1").arg(op.value(QStringLiteral("host")).toString());
            const QString id = server.jobs().start(kind, 1, title + QStringLiteral(" (command line)"), [st, srv, op](DbJob &job, QString *err) {
                QJsonObject res;
                const bool ok = runOperation(*st, srv, op, &job, &res, err);
                for (const QJsonValue m : res.value(QStringLiteral("messages")).toArray())
                    job.message(m.toString());
                res.remove(QStringLiteral("messages"));
                job.setResult(res);
                return ok;
            });
            return {{QStringLiteral("ok"), true}, {QStringLiteral("job"), id}, {QStringLiteral("pid"), qint64(QCoreApplication::applicationPid())}};
        }
        if (cmd == QLatin1String("job.get") || cmd == QLatin1String("job.cancel")) {
            const auto j = server.jobs().job(r.value(QStringLiteral("id")).toString());
            if (!j)
                return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("no such job")}};
            if (cmd == QLatin1String("job.cancel"))
                server.jobs().cancel(j->id);
            return {{QStringLiteral("ok"), true}, {QStringLiteral("job"), j->json()}};
        }
        if (cmd.startsWith(QLatin1String("trash.")))
            return runTrashCommand(store, &server, r);
        return runAdminCommand(store, &server, r);
    });
    if (p.isSet(QStringLiteral("service")))
        control.allowOnPipe(p.value(QStringLiteral("control-sid")), true); // D§4.2, as group obc-db on Linux
    if (!control.listen(controlSocketPath(cfg), &err, controlPresencePath(cfg))) {
        qCritical().noquote() << "control socket:" << err;
        return kExitLocked;
    }
    // Step 5: journal, READY.
    store.journal(0, QByteArrayLiteral("OBC Database started"), {}, 0, DbStore::serverApplicationId());
    qInfo().noquote() << QStringLiteral("OBC Database %1 serving %2 (instance %3), naming port %4, server port %5, web %6")
                             .arg(QStringLiteral(OBC_VERSION), cfg.dataDir, store.instanceId())
                             .arg(server.namingPort())
                             .arg(server.serverPort())
                             .arg(web ? web->baseUrl() : QStringLiteral("off"));
    if (web) {
        web->setReady(true);
        web->setState(QStringLiteral("ok"));
    }
    sdNotify(QByteArray("READY=1\nSTATUS=serving, 0 sessions\nMAINPID=") + QByteArray::number(QCoreApplication::applicationPid()));
#ifdef Q_OS_UNIX
    if (::pipe(signalPipe) == 0) {
        auto *sn = new QSocketNotifier(signalPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, &app, [stop] {
            char c;
            [[maybe_unused]] auto n = ::read(signalPipe[0], &c, 1);
            qInfo() << "stop signal";
            stop(false);
        });
        std::signal(SIGTERM, onSignal);
        std::signal(SIGINT, onSignal);
    }
    if (p.isSet(QStringLiteral("ready-fd"))) {
        const int fd = p.value(QStringLiteral("ready-fd")).toInt();
        const QByteArray msg = "READY\n";
        [[maybe_unused]] auto n = ::write(fd, msg.constData(), size_t(msg.size()));
        ::close(fd);
    }
#elif defined(Q_OS_WIN)
    {
        QMutexLocker g(&g_stopLock);
        g_stopRequest = [&app, stop] { QMetaObject::invokeMethod(&app, [stop] { stop(false); }, Qt::QueuedConnection); };
    }
    if (!g_serveEnded)
        g_serveEnded = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ResetEvent(g_serveEnded);
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);
    CloseMessageFilter closeFilter;
    app.installNativeEventFilter(&closeFilter);
    winServiceOnStop(requestStop);
    if (p.isSet(QStringLiteral("ready-fd"))) {
        const int fd = p.value(QStringLiteral("ready-fd")).toInt();
        [[maybe_unused]] auto n = _write(fd, "READY\n", 6);
        _close(fd);
    }
#endif
    // Step 6: schedulers (pings and orphan expiry run in DbServer); STATUS= for systemd.
    QTimer status;
    status.setInterval(30000);
    QObject::connect(&status, &QTimer::timeout, &app, [&server] {
        sdNotify("STATUS=serving, " + QByteArray::number(server.sessions().count()) + " sessions");
    });
    status.start();
    QObject::connect(&server, &DbServer::sessionCountChanged, &app, [](int n) {
        sdNotify("STATUS=serving, " + QByteArray::number(n) + " sessions");
    });
    // Scheduled backups (D§3 backup.schedule, read live) and the trash
    // retention (ST§4.3 keep_deleted_days), checked every 30 s / 6 h.
    QDateTime lastTick = QDateTime::currentDateTime();
    QTimer sched;
    sched.setInterval(30000);
    QObject::connect(&sched, &QTimer::timeout, &app, [&] {
        const QDateTime now = QDateTime::currentDateTime();
        const DbConfig live = DbConfig::load(cfg.dataDir);
        const QDateTime due = nextScheduledBackup(live.backupSchedule, lastTick);
        lastTick = now;
        if (!due.isValid() || due > now)
            return;
        for (const auto &j : server.jobs().all())
            if (j->kind == QLatin1String("backup") && !j->finished())
                return;
        DbStore *st = &store;
        server.jobs().start(QStringLiteral("backup"), 1, QStringLiteral("Scheduled backup"), [st](DbJob &job, QString *err) {
            DbBackupResult r;
            if (!backupNow(*st, {}, &r, err, &job))
                return false;
            job.setResult({{QStringLiteral("id"), r.id}, {QStringLiteral("files"), r.files}, {QStringLiteral("blobs"), r.blobs}});
            return true;
        });
    });
    sched.start();
    auto purgeTrash = [&store] {
        if (const int n = store.purgeExpiredTrash())
            qInfo() << "trash:" << n << "file(s) older than storage.keep_deleted_days purged";
    };
    purgeTrash();
    QTimer trashTimer;
    trashTimer.setInterval(6 * 3600 * 1000);
    QObject::connect(&trashTimer, &QTimer::timeout, &app, purgeTrash);
    trashTimer.start();
    const int rc = app.exec();
#ifdef Q_OS_WIN
    winServiceOnStop({});
    app.removeNativeEventFilter(&closeFilter);
#endif
    sched.stop();
    trashTimer.stop();
    server.jobs().cancelAll();
    if (DbConfig::load(cfg.dataDir).backupOnShutdown && !g_restart) {
        DbBackupResult r;
        QString berr;
        if (backupNow(store, {}, &r, &berr))
            qInfo().noquote() << "backup at shutdown:" << r.path;
        else
            qWarning().noquote() << "backup at shutdown failed:" << berr;
    }
    status.stop();
    control.close();
    if (web)
        web->stop();
    server.stop();
    store.journal(0, g_restart ? QByteArrayLiteral("OBC Database restarting") : QByteArrayLiteral("OBC Database stopped"), {}, 0,
                  DbStore::serverApplicationId());
    if (g_restart) {
        const QString change = startImageChange();
#ifdef Q_OS_WIN
        // No exec() here (D§7.2): the server runs again in this process.
        if (!change.isEmpty())
            qWarning().noquote() << QStringLiteral("restarting now in this process: %1 was %2 since the start and is not loaded; "
                                                   "stop and start the server to run it")
                                        .arg(QFile::decodeName(g_image.path), change);
        else
            qInfo() << "restarting now";
#else
        qInfo().noquote() << QStringLiteral("restarting now: %1%2").arg(QFile::decodeName(g_image.path),
                                                                        change.isEmpty() ? QString() : QStringLiteral(" (%1 since the start)").arg(change));
#endif
    } else {
        qInfo() << "stopped";
    }
#ifdef Q_OS_WIN
    SetConsoleCtrlHandler(onConsoleCtrl, FALSE);
    {
        QMutexLocker g(&g_stopLock);
        g_stopRequest = nullptr;
    }
    SetEvent(g_serveEnded);
#endif
    return rc;
}

// --- status / stop (D§2, §6) ---------------------------------------------------------------------

int cmdStatus(QCommandLineParser &p, const QString &dataDir)
{
    const bool asJson = p.isSet(QStringLiteral("json"));
    QJsonObject s;
    if (p.isSet(QStringLiteral("url"))) {
        QNetworkAccessManager nam;
        QNetworkRequest req(QUrl(p.value(QStringLiteral("url")) + QStringLiteral("/health")));
        req.setTransferTimeout(5000);
        QNetworkReply *r = nam.get(req);
        QEventLoop loop;
        QObject::connect(r, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        s = QJsonDocument::fromJson(r->readAll()).object();
        r->deleteLater();
        if (s.isEmpty()) {
            fprintf(stderr, "obc-db: no answer from %s\n", qPrintable(p.value(QStringLiteral("url"))));
            return kExitUnreachable;
        }
        if (asJson)
            printJson(s);
        else
            printf("%s: %s, %d session(s), version %s\n", qPrintable(s.value(QStringLiteral("server_name")).toString()),
                   qPrintable(s.value(QStringLiteral("status")).toString()), s.value(QStringLiteral("sessions")).toInt(),
                   qPrintable(s.value(QStringLiteral("version")).toString()));
        return code == 200 ? 0 : kExitUnreachable;
    }
    QString err;
    s = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("status")}}, &err);
    if (s.isEmpty()) {
        if (asJson)
            printJson({{QStringLiteral("status"), QStringLiteral("stopped")}, {QStringLiteral("data_dir"), dataDir}});
        else
            printf("OBC Database is not running on %s\n", qPrintable(dataDir));
        return kExitUnreachable;
    }
    if (asJson) {
        printJson(s);
        return 0;
    }
    const QJsonObject l = s.value(QStringLiteral("listeners")).toObject();
    printf("OBC Database %s: %s (pid %lld)\n", qPrintable(s.value(QStringLiteral("version")).toString()),
           qPrintable(s.value(QStringLiteral("status")).toString()), qint64(s.value(QStringLiteral("pid")).toDouble()));
    printf("  data directory  %s\n", qPrintable(s.value(QStringLiteral("data_dir")).toString(dataDir)));
    if (s.contains(QStringLiteral("executable_changed")))
        printf("  executable      %s (%s since the start: `obc-db restart` runs the file on disk)\n",
               qPrintable(s.value(QStringLiteral("executable")).toString()), qPrintable(s.value(QStringLiteral("executable_changed")).toString()));
    printf("  server          %s, naming port %d, server port %d\n", qPrintable(s.value(QStringLiteral("server_name")).toString()),
           l.value(QStringLiteral("naming")).toObject().value(QStringLiteral("port")).toInt(),
           l.value(QStringLiteral("server")).toObject().value(QStringLiteral("port")).toInt());
    if (s.contains(QStringLiteral("url")))
        printf("  web interface   %s\n", qPrintable(s.value(QStringLiteral("url")).toString()));
    printf("  sessions        %d, uptime %lld s, read-only %s\n", s.value(QStringLiteral("sessions")).toInt(),
           qint64(s.value(QStringLiteral("uptime_s")).toDouble()), s.value(QStringLiteral("read_only")).toBool() ? "yes" : "no");
    return 0;
}

int cmdStop(const QString &dataDir, bool restart)
{
    QString err;
    const QJsonObject r = askServer(dataDir, {{QStringLiteral("cmd"), restart ? QStringLiteral("restart") : QStringLiteral("stop")}}, &err);
    if (r.isEmpty()) {
        fprintf(stderr, "obc-db: no server is running on %s\n", qPrintable(dataDir));
        return kExitUnreachable;
    }
    const DbConfig cfg = DbConfig::load(dataDir);
    QElapsedTimer t;
    t.start();
    if (restart) {
        printf("restart requested (pid %lld)\n", qint64(r.value(QStringLiteral("pid")).toDouble()));
        fflush(stdout);
        if (!r.contains(QStringLiteral("started_ms")))
            return 0; // a server from before the answer carried its start time
        // Wait for the new start and say what runs now: after an update that
        // is the new version (D§1).
        const qint64 before = qint64(r.value(QStringLiteral("started_ms")).toDouble());
        while (t.elapsed() < qint64(cfg.shutdownGrace + 30) * 1000) {
            QThread::msleep(100);
            const QJsonObject s = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("status")}}, &err, 1000);
            if (s.isEmpty() || !s.contains(QStringLiteral("started_ms")) || qint64(s.value(QStringLiteral("started_ms")).toDouble()) == before)
                continue;
            const QString st = s.value(QStringLiteral("status")).toString();
            if (st != QLatin1String("ok") && st != QLatin1String("degraded"))
                continue;
            const QString was = r.value(QStringLiteral("version")).toString(), now = s.value(QStringLiteral("version")).toString();
            printf("restarted: OBC Database %s%s (pid %lld)\n", qPrintable(now),
                   was != now ? qPrintable(QStringLiteral(", was %1").arg(was)) : "", qint64(s.value(QStringLiteral("pid")).toDouble()));
            if (s.contains(QStringLiteral("executable_changed")))
                printf("  note: %s was %s since the start; the running server is not that file\n",
                       qPrintable(s.value(QStringLiteral("executable")).toString()),
                       qPrintable(s.value(QStringLiteral("executable_changed")).toString()));
            return 0;
        }
        fprintf(stderr, "obc-db: the server did not come back in time\n");
        return kExitUnreachable;
    }
    // Wait until the directory lock is free (the server released it).
    while (t.elapsed() < qint64(cfg.shutdownGrace + 20) * 1000) {
        if (auto l = lockDataDir(dataDir)) {
            printf("stopped (pid %lld)\n", qint64(r.value(QStringLiteral("pid")).toDouble()));
            return 0;
        }
        QThread::msleep(100);
    }
    fprintf(stderr, "obc-db: the server did not stop in time\n");
    return kExitLocked;
}

// --- admin commands: control socket, or the stopped directory (D§2) ---------------------------------

int adminCommand(const QString &dataDir, const QJsonObject &req, QJsonObject *answer)
{
    QString err;
    QJsonObject a = askServer(dataDir, req, &err, 15000);
    if (a.isEmpty()) {
        auto lock = lockDataDir(dataDir);
        if (!lock) {
            fprintf(stderr, "obc-db: %s is locked by a server that does not answer on its control socket\n", qPrintable(dataDir));
            return kExitLocked;
        }
        DbStore store;
        if (!store.open(DbConfig::load(dataDir), &err)) {
            fprintf(stderr, "obc-db: %s\n", qPrintable(err));
            return kExitInvalid;
        }
        a = runAdminCommand(store, nullptr, req);
    }
    *answer = a;
    if (!a.value(QStringLiteral("ok")).toBool()) {
        fprintf(stderr, "obc-db: %s\n", qPrintable(a.value(QStringLiteral("error")).toString()));
        return kExitUsage;
    }
    return 0;
}

QByteArray newPassword(QCommandLineParser &p, bool *ok)
{
    *ok = true;
    if (p.isSet(QStringLiteral("password-fd")))
        return readPasswordFd(p.value(QStringLiteral("password-fd")).toInt());
    const QByteArray a = promptPassword("New password: ");
    if (a.isEmpty()) {
        *ok = false;
        return {};
    }
    if (promptPassword("Repeat: ") != a) {
        fprintf(stderr, "obc-db: the passwords differ\n");
        *ok = false;
        return {};
    }
    return a;
}

int cmdUser(QCommandLineParser &p, const QString &dataDir)
{
    const QStringList a = p.positionalArguments();
    const QString sub = a.value(1);
    QJsonObject ans;
    if (sub == QLatin1String("list")) {
        const int rc = adminCommand(dataDir, {{QStringLiteral("cmd"), QStringLiteral("user.list")}}, &ans);
        if (rc)
            return rc;
        if (p.isSet(QStringLiteral("json")))
            return printJson(ans), 0;
        printf("%6s  %-20s %-24s %6s  %-7s %s\n", "id", "nick", "full name", "group", "rights", "status");
        for (const QJsonValue &v : ans.value(QStringLiteral("users")).toArray()) {
            const QJsonObject u = v.toObject();
            printf("%6d  %-20s %-24s %6d  %-7s %s%s\n", u.value(QStringLiteral("id")).toInt(),
                   qPrintable(u.value(QStringLiteral("nick")).toString()), qPrintable(u.value(QStringLiteral("full_name")).toString()),
                   u.value(QStringLiteral("group")).toInt(), qPrintable(u.value(QStringLiteral("rights")).toString()),
                   u.value(QStringLiteral("active")).toBool() ? "active" : "disabled",
                   u.value(QStringLiteral("password")).toString() == QLatin1String("must_set") ? ", must set password" : "");
        }
        return 0;
    }
    const QString nick = a.value(2);
    if (nick.isEmpty()) {
        fprintf(stderr, "usage: obc-db user list | add NICK | passwd NICK | disable NICK | enable NICK | delete NICK\n");
        return kExitUsage;
    }
    QJsonObject req;
    if (sub == QLatin1String("add")) {
        req = {{QStringLiteral("cmd"), QStringLiteral("user.add")}, {QStringLiteral("nick"), nick}};
        if (p.isSet(QStringLiteral("group")))
            req.insert(QStringLiteral("group"), p.value(QStringLiteral("group")));
        if (p.isSet(QStringLiteral("rights")))
            req.insert(QStringLiteral("rights"), p.value(QStringLiteral("rights")));
        if (p.isSet(QStringLiteral("full-name")))
            req.insert(QStringLiteral("full_name"), p.value(QStringLiteral("full-name")));
        if (p.isSet(QStringLiteral("id")))
            req.insert(QStringLiteral("id"), p.value(QStringLiteral("id")).toInt());
        if (!p.isSet(QStringLiteral("no-password"))) {
            bool ok = false;
            const QByteArray pw = newPassword(p, &ok);
            if (!ok || pw.isEmpty()) {
                fprintf(stderr, "obc-db: a password is needed (--password-fd N, a terminal, or --no-password: must be set later)\n");
                return kExitUsage;
            }
            req.insert(QStringLiteral("password"), QString::fromUtf8(pw));
        }
    } else if (sub == QLatin1String("passwd")) {
        bool ok = false;
        const QByteArray pw = newPassword(p, &ok);
        if (!ok || pw.isEmpty()) {
            fprintf(stderr, "obc-db: no password given (--password-fd N or a terminal)\n");
            return kExitUsage;
        }
        req = {{QStringLiteral("cmd"), QStringLiteral("user.passwd")}, {QStringLiteral("user"), nick}, {QStringLiteral("password"), QString::fromUtf8(pw)}};
    } else if (sub == QLatin1String("disable") || sub == QLatin1String("enable") || sub == QLatin1String("delete")) {
        req = {{QStringLiteral("cmd"), QStringLiteral("user.") + sub}, {QStringLiteral("user"), nick}};
        if (p.isSet(QStringLiteral("new-owner")))
            req.insert(QStringLiteral("new_owner"), p.value(QStringLiteral("new-owner")).toInt());
    } else {
        fprintf(stderr, "obc-db user: unknown subcommand \"%s\"\n", qPrintable(sub));
        return kExitUsage;
    }
    const int rc = adminCommand(dataDir, req, &ans);
    if (!rc)
        printf("%s %s%s\n", qPrintable(sub), qPrintable(nick),
               ans.contains(QStringLiteral("id")) ? qPrintable(QStringLiteral(" (id %1)").arg(ans.value(QStringLiteral("id")).toInt())) : "");
    return rc;
}

int cmdGroup(QCommandLineParser &p, const QString &dataDir)
{
    const QStringList a = p.positionalArguments();
    const QString sub = a.value(1);
    QJsonObject ans;
    if (sub == QLatin1String("list")) {
        const int rc = adminCommand(dataDir, {{QStringLiteral("cmd"), QStringLiteral("group.list")}}, &ans);
        if (rc)
            return rc;
        if (p.isSet(QStringLiteral("json")))
            return printJson(ans), 0;
        printf("%6s  %-24s %-7s %-9s %s\n", "id", "name", "rights", "status", "members");
        for (const QJsonValue &v : ans.value(QStringLiteral("groups")).toArray()) {
            const QJsonObject g = v.toObject();
            printf("%6d  %-24s %-7s %-9s %d\n", g.value(QStringLiteral("id")).toInt(), qPrintable(g.value(QStringLiteral("name")).toString()),
                   qPrintable(g.value(QStringLiteral("rights")).toString()), g.value(QStringLiteral("active")).toBool() ? "active" : "disabled",
                   g.value(QStringLiteral("members")).toInt());
        }
        return 0;
    }
    const QString name = a.value(2);
    if (name.isEmpty() || (sub != QLatin1String("add") && sub != QLatin1String("delete"))) {
        fprintf(stderr, "usage: obc-db group list | add NAME [--rights 0x0133] [--id N] | delete NAME\n");
        return kExitUsage;
    }
    QJsonObject req;
    if (sub == QLatin1String("add")) {
        req = {{QStringLiteral("cmd"), QStringLiteral("group.add")}, {QStringLiteral("name"), name}};
        if (p.isSet(QStringLiteral("rights")))
            req.insert(QStringLiteral("rights"), p.value(QStringLiteral("rights")));
        if (p.isSet(QStringLiteral("id")))
            req.insert(QStringLiteral("id"), p.value(QStringLiteral("id")).toInt());
    } else {
        req = {{QStringLiteral("cmd"), QStringLiteral("group.delete")}, {QStringLiteral("group"), name}};
    }
    const int rc = adminCommand(dataDir, req, &ans);
    if (!rc)
        printf("%s %s\n", qPrintable(sub), qPrintable(name));
    return rc;
}

int cmdConfig(QCommandLineParser &p, const QString &dataDir)
{
    const QStringList a = p.positionalArguments();
    const QString sub = a.value(1);
    QJsonObject ans;
    if (sub == QLatin1String("list") || sub == QLatin1String("get")) {
        const QString key = a.value(2);
        if (sub == QLatin1String("get") && key.isEmpty()) {
            fprintf(stderr, "usage: obc-db config get section.key\n");
            return kExitUsage;
        }
        // Reading the file needs no server.
        const auto raw = DbConfig::rawValues(dataDir);
        const QString k = QString(key).replace(u'.', u'/');
        if (!k.isEmpty()) {
            if (!raw.contains(k)) {
                fprintf(stderr, "obc-db: unknown key %s\n", qPrintable(key));
                return kExitUsage;
            }
            printf("%s\n", qPrintable(raw.value(k)));
            return 0;
        }
        for (auto it = raw.cbegin(); it != raw.cend(); ++it)
            printf("%s = %s\n", qPrintable(QString(it.key()).replace(u'/', u'.')), qPrintable(it.value()));
        return 0;
    }
    if (sub == QLatin1String("set") && a.size() >= 4) {
        const int rc = adminCommand(dataDir, {{QStringLiteral("cmd"), QStringLiteral("config.set")}, {QStringLiteral("key"), a.value(2)},
                                              {QStringLiteral("value"), a.value(3)}},
                                    &ans);
        if (!rc)
            printf("%s = %s%s\n", qPrintable(a.value(2)), qPrintable(a.value(3)),
                   ans.value(QStringLiteral("restart_required")).toBool() ? " (takes effect after a restart)" : "");
        return rc;
    }
    fprintf(stderr, "usage: obc-db config list | get section.key | set section.key value\n");
    return kExitUsage;
}

int cmdService(QCommandLineParser &p, const QString &dataDir, const QString &sub)
{
    ServiceOptions o;
    o.user = !p.isSet(QStringLiteral("system"));
    o.exe = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    if (p.isSet(QStringLiteral("data-dir")) || qEnvironmentVariableIsSet("OBC_DB_DATA"))
        o.dataDir = dataDir;
    o.unitDir = p.value(QStringLiteral("unit-dir"));
    o.runSystemctl = !p.isSet(QStringLiteral("no-systemctl"));
    o.dryRun = p.isSet(QStringLiteral("dry-run"));
    o.start = p.isSet(QStringLiteral("start"));
    o.linger = p.isSet(QStringLiteral("linger"));
    o.firewall = !p.isSet(QStringLiteral("no-firewall"));
    QStringList log;
    int rc = 0;
#ifdef Q_OS_MACOS
    // No service installer for macOS: the unit files of systemd mean nothing there.
    Q_UNUSED(sub);
    fprintf(stderr, "obc-db: service: not available on macOS; start the server from the tray (obc-db-tray) or with obc-db serve\n");
    return kExitUsage;
#endif
#ifdef Q_OS_WIN
    if (sub == QLatin1String("status")) {
        rc = winServiceStatus(&log);
        for (const QString &l : log)
            printf("%s\n", qPrintable(l));
        return rc;
    }
#endif
    if (sub == QLatin1String("install")) {
        rc = serviceInstall(o, &log);
    } else if (sub == QLatin1String("uninstall")) {
        rc = serviceUninstall(o, &log);
    } else if (sub == QLatin1String("status")) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(QStringLiteral("systemctl"), o.user ? QStringList{QStringLiteral("--user"), QStringLiteral("status"), QStringLiteral("obc-db.service")}
                                                       : QStringList{QStringLiteral("status"), QStringLiteral("obc-db.service")});
        proc.waitForFinished(10000);
        printf("%s", proc.readAll().constData());
        return proc.exitCode();
    } else {
        fprintf(stderr, "usage: obc-db service install|uninstall|status [--user|--system] [--unit-dir D] [--start] [--linger] "
                        "[--no-systemctl] [--dry-run]\n");
        return kExitUsage;
    }
    for (const QString &l : log)
        printf("%s\n", qPrintable(l));
    return rc;
}


// ST§8.1: its own option set (--user / --port mean the source hub here).
int cmdImportHub(QCoreApplication &app)
{
    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "obc-db import-hub: read-only copy from a running Graphic Hub (or OBC Database) into this database.\n"
        "Only read operations are sent to the source; it is never locked or changed."));
    p.addHelpOption();
    auto opt = [](const char *name, const char *help, const char *value = nullptr) {
        return value ? QCommandLineOption(QString::fromLatin1(name), QString::fromLatin1(help), QString::fromLatin1(value))
                     : QCommandLineOption(QString::fromLatin1(name), QString::fromLatin1(help));
    };
    p.addOptions({
        opt("data-dir", "target data directory (default $OBC_DB_DATA or the platform default)", "dir"),
        opt("host", "naming service host of the source", "host"),
        opt("port", "naming port of the source (default 19396)", "port"),
        opt("server", "server name of the source (default VizDbServer)", "name"),
        opt("user", "user to log in to the source with (default Admin)", "nick"),
        opt("password-fd", "read the source password from this file descriptor (else a prompt)", "fd"),
        opt("from", "source folder path (default / = everything)", "path"),
        opt("to", "target folder path here (default /)", "path"),
        opt("users", "also users and groups (passwords must be set again)"),
        opt("keywords", "also the keyword table and the files' keywords"),
        opt("settings", "also viz_UserSettings"),
        opt("addons", "also sys_AddOn* rows"),
        opt("dry-run", "count what would be imported, change nothing"),
        opt("resume", "skip the folders a previous run completed"),
        opt("rate", "at most N files per second (default unlimited)", "n"),
    });
    p.addPositionalArgument(QStringLiteral("import-hub"), QStringLiteral("the command"));
    p.process(app);
    const QString dataDir = QDir(p.isSet(QStringLiteral("data-dir")) ? p.value(QStringLiteral("data-dir")) : DbConfig::defaultDataDir())
                                .absolutePath();
    if (!p.isSet(QStringLiteral("host"))) {
        fprintf(stderr, "usage: obc-db import-hub --host H [--port 19396] [--server VizDbServer] [--user NICK] [--password-fd N] "
                        "[--from /p] [--to /p] [--users] [--keywords] [--settings] [--addons] [--dry-run] [--resume] [--rate N]\n");
        return kExitUsage;
    }
    QByteArray password;
    if (p.isSet(QStringLiteral("password-fd")))
        password = readPasswordFd(p.value(QStringLiteral("password-fd")).toInt());
    else
        password = promptPassword(qPrintable(QStringLiteral("Password of %1 on %2: ")
                                                 .arg(p.value(QStringLiteral("user")).isEmpty() ? QStringLiteral("Admin") : p.value(QStringLiteral("user")),
                                                      p.value(QStringLiteral("host")))));
    QJsonObject op{{QStringLiteral("op"), QStringLiteral("import-hub")},
                   {QStringLiteral("host"), p.value(QStringLiteral("host"))},
                   {QStringLiteral("port"), p.isSet(QStringLiteral("port")) ? p.value(QStringLiteral("port")).toInt() : 19396},
                   {QStringLiteral("server"), p.isSet(QStringLiteral("server")) ? p.value(QStringLiteral("server")) : QStringLiteral("VizDbServer")},
                   {QStringLiteral("user"), p.isSet(QStringLiteral("user")) ? p.value(QStringLiteral("user")) : QStringLiteral("Admin")},
                   {QStringLiteral("password"), QString::fromUtf8(password)},
                   {QStringLiteral("from"), p.isSet(QStringLiteral("from")) ? p.value(QStringLiteral("from")) : QStringLiteral("/")},
                   {QStringLiteral("to"), p.isSet(QStringLiteral("to")) ? p.value(QStringLiteral("to")) : QStringLiteral("/")},
                   {QStringLiteral("users"), p.isSet(QStringLiteral("users"))},
                   {QStringLiteral("keywords"), p.isSet(QStringLiteral("keywords"))},
                   {QStringLiteral("settings"), p.isSet(QStringLiteral("settings"))},
                   {QStringLiteral("addons"), p.isSet(QStringLiteral("addons"))},
                   {QStringLiteral("dry_run"), p.isSet(QStringLiteral("dry-run"))},
                   {QStringLiteral("resume"), p.isSet(QStringLiteral("resume"))},
                   {QStringLiteral("rate"), p.value(QStringLiteral("rate")).toDouble()}};
    return cliOperation(dataDir, op);
}

} // namespace

int main(int argc, char **argv)
{
    // The arguments as given, for a restart (QCoreApplication may take some out).
    std::vector<char *> startArgv(argv, argv + argc);
    startArgv.push_back(nullptr);
    QCoreApplication app(argc, argv);
    rememberStartImage(startArgv[0]);
    QCoreApplication::setApplicationName(QStringLiteral("obc-db"));
    QCoreApplication::setApplicationVersion(QStringLiteral(OBC_VERSION));
    if (argc > 1 && QByteArray(argv[1]) == "import-hub")
        return cmdImportHub(app);
    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "OBC Database: Graphic Hub compatible asset server.\n\nCommands: serve | init | status | stop | restart | config | user | group | "
        "service | install-service | web-link | import-vdb | import-via | import-hub | export-via | export-vdb | backup | backups | "
        "restore | trash | check | version\n\nobc-db import-hub --help lists the options of the hub import."));
    p.addHelpOption();
    auto opt = [](const char *name, const char *help, const char *value = nullptr) {
        return value ? QCommandLineOption(QString::fromLatin1(name), QString::fromLatin1(help), QString::fromLatin1(value))
                     : QCommandLineOption(QString::fromLatin1(name), QString::fromLatin1(help));
    };
    p.addOptions({
        opt("data-dir", "data directory (default $OBC_DB_DATA or the platform default)", "dir"),
        opt("admin-password-fd", "init: read the Admin password from this file descriptor", "fd"),
        opt("server-name", "init: server name (default VizDbServer)", "name"),
        opt("demo", "init: add the demo content (a /Demo folder with a sample scene); OBC_DB_DEMO=1 does the same"),
        opt("fixture", "init: the fixed content of the automated tests (tests)"),
        opt("root-id", "init: id of the root project", "id"),
        opt("pbkdf2-iterations", "init: password hash iterations (tests)", "n"),
        opt("foreground", "serve: run in the foreground (the default; accepted for service managers)"),
        opt("log-level", "serve: error | warning | info | debug | trace", "level"),
        opt("naming-port", "serve: override server.naming_port", "port"),
        opt("server-port", "serve: override server.server_port", "port"),
        opt("listen", "serve: override server.listen (comma list)", "addresses"),
        opt("http-port", "serve: override http.port", "port"),
        opt("http-listen", "serve: override http.listen (comma list)", "addresses"),
        opt("no-http", "serve: no web interface"),
        opt("ready-fd", "serve: write READY to this fd once the ports are bound", "fd"),
        opt("json", "status, user list, group list: JSON output"),
        opt("url", "status: ask the /health endpoint of this server instead", "url"),
        opt("group", "user add: group id or name", "group"),
        opt("rights", "user add, group add: rights mask (hex)", "mask"),
        opt("full-name", "user add: full name", "name"),
        opt("password-fd", "user add/passwd: read the password from this file descriptor", "fd"),
        opt("no-password", "user add: no password yet (must be set before the first login)"),
        opt("new-owner", "user delete: user id that gets the user's folders and files", "id"),
        opt("user", "service: a systemd user service (default)"),
        opt("system", "service: a systemd system service"),
        opt("unit-dir", "service: write the unit into this directory instead of the systemd default", "dir"),
        opt("start", "service install: also start it (enable --now)"),
        opt("linger", "service install: loginctl enable-linger (start at boot without a login)"),
        opt("no-systemctl", "service: only write/remove the unit file"),
        opt("dry-run", "service: print what would be done"),
        opt("no-firewall", "service (Windows): leave the firewall alone"),
        opt("service", "serve (Windows): run as a service, started by the Service Control Manager"),
        opt("control-sid", "serve --service (Windows): this user may open the control pipe too", "sid"),
        opt("to", "import-vdb/import-via: target folder path; export-via: the .via file; export-vdb: the directory; "
                  "backup: the backup directory; restore: the new data directory", "path"),
        opt("from", "export-via/export-vdb: folder or file path to export (repeatable; default the whole root)", "path"),
        opt("mode", "import-via: rebuild | under-target | target-only (default rebuild)", "mode"),
        opt("overwrite", "import-via: overwrite | skip | duplicate (default overwrite)", "how"),
        opt("with-references", "export-via: also the files the exported files use"),
        opt("all-links", "export-via: every folder link of a file, not only those below the exported folders"),
        opt("folder", "trash restore: folder path for a file whose folders are gone", "path"),
        opt("older-than-days", "trash purge: only files deleted more than N days ago", "n"),
        opt("id", "import-vdb (one file): id of the new file; user add, group add: the id", "id"),
        opt("name", "import-vdb (one file): name of the new file", "name"),
        opt("ref", "import-vdb (one file): references (list 2), replaces the blob's", "id"),
        opt("no-refs", "import-vdb (one file): no references"),
        opt("fix", "check: remove orphans and rebuild derived rows (never user content)"),
    });
    p.addPositionalArgument(QStringLiteral("command"), QStringLiteral("one of the commands above"));
    p.process(app);
    const QStringList args = p.positionalArguments();
    const QString cmd = args.value(0);
    const QString dataDir = QDir(p.isSet(QStringLiteral("data-dir")) ? p.value(QStringLiteral("data-dir"))
                                                                      : DbConfig::defaultDataDir())
                                .absolutePath();
    if (cmd == QLatin1String("version")) {
        printf("obc-db %s (Graphic Hub protocol 3.1.1)\n", OBC_VERSION);
        return 0;
    }
    if (cmd == QLatin1String("init"))
        return cmdInit(p, dataDir);
    if (cmd == QLatin1String("import-vdb"))
        return cmdImport(p, dataDir);
    if (cmd == QLatin1String("import-via")) {
        if (args.size() < 2) {
            fprintf(stderr, "usage: obc-db import-via <file.via> [--to /path] [--mode rebuild|under-target|target-only] "
                            "[--overwrite overwrite|skip|duplicate]\n");
            return kExitUsage;
        }
        return cliOperation(dataDir, {{QStringLiteral("op"), QStringLiteral("import-via")},
                                      {QStringLiteral("file"), QFileInfo(args.value(1)).absoluteFilePath()},
                                      {QStringLiteral("to"), p.value(QStringLiteral("to"))},
                                      {QStringLiteral("mode"), p.value(QStringLiteral("mode"))},
                                      {QStringLiteral("overwrite"), p.value(QStringLiteral("overwrite"))}});
    }
    if (cmd == QLatin1String("export-via") || cmd == QLatin1String("export-vdb")) {
        if (!p.isSet(QStringLiteral("to"))) {
            fprintf(stderr, "usage: obc-db %s --from /path [--from …] --to %s%s\n", qPrintable(cmd),
                    cmd == QLatin1String("export-via") ? "FILE.via" : "DIR",
                    cmd == QLatin1String("export-via") ? " [--with-references] [--all-links]" : "");
            return kExitUsage;
        }
        return cliOperation(dataDir, {{QStringLiteral("op"), cmd},
                                      {QStringLiteral("from"), QJsonArray::fromStringList(p.values(QStringLiteral("from")))},
                                      {QStringLiteral("to"), QFileInfo(p.value(QStringLiteral("to"))).absoluteFilePath()},
                                      {QStringLiteral("with_references"), p.isSet(QStringLiteral("with-references"))},
                                      {QStringLiteral("all_links"), p.isSet(QStringLiteral("all-links"))}},
                            false);
    }
    if (cmd == QLatin1String("backup"))
        return cliOperation(dataDir, {{QStringLiteral("op"), QStringLiteral("backup")},
                                      {QStringLiteral("to"), p.isSet(QStringLiteral("to")) ? QFileInfo(p.value(QStringLiteral("to"))).absoluteFilePath()
                                                                                            : QString()}},
                            false);
    if (cmd == QLatin1String("backups"))
        return cmdBackups(dataDir);
    if (cmd == QLatin1String("restore"))
        return cmdRestore(p, dataDir);
    if (cmd == QLatin1String("trash"))
        return cmdTrash(p, dataDir);
    if (cmd == QLatin1String("serve")) {
#ifdef Q_OS_WIN
        // No exec() on Windows, and the SCM would see its process go: D§1
        // restart runs the server again in this process (same pid).
        const bool service = p.isSet(QStringLiteral("service"));
        if (service) {
            QString err;
            if (!winServiceConnect(&err)) {
                fprintf(stderr, "obc-db: %s\n", qPrintable(err));
                return kExitUsage;
            }
        }
        int rc;
        do {
            g_restart = false;
            rc = cmdServe(app, p, dataDir);
        } while (g_restart && rc == 0);
        if (service)
            winServiceFinished(rc);
        return rc;
#else
        if (p.isSet(QStringLiteral("service"))) {
            fprintf(stderr, "obc-db: --service is for the Windows Service Control Manager\n");
            return kExitUsage;
        }
        const int rc = cmdServe(app, p, dataDir);
#endif
#ifdef Q_OS_UNIX
        if (g_restart && rc == 0) {
            // D§1 restart: a fresh process image with the same arguments and
            // pid (systemd or launchd keeps the service; the new image sends
            // READY=1 again). The image is the file at the path this server
            // was started from, as it is on disk now: after an update that is
            // the new program. "/proc/self/exe" would be the replaced file.
            fflush(nullptr);
            if (!g_image.path.isEmpty() && ::access(g_image.path.constData(), X_OK) == 0)
                ::execv(g_image.path.constData(), startArgv.data());
            const int err = errno;
#ifdef Q_OS_LINUX
            // The file is gone or cannot be executed: the image that was running, rather than no server.
            fprintf(stderr, "obc-db: restart: cannot execute %s (%s); starting the running image again\n", g_image.path.constData(),
                    strerror(err));
            fflush(stderr);
            ::execv("/proc/self/exe", startArgv.data());
#endif
            fprintf(stderr, "obc-db: restart failed: %s: %s\n", g_image.path.constData(), strerror(errno ? errno : err));
            return 1;
        }
#endif
#ifndef Q_OS_WIN
        return rc;
#endif
    }
    if (cmd == QLatin1String("status"))
        return cmdStatus(p, dataDir);
    if (cmd == QLatin1String("stop"))
        return cmdStop(dataDir, false);
    if (cmd == QLatin1String("restart"))
        return cmdStop(dataDir, true);
    if (cmd == QLatin1String("check"))
        return cmdCheck(p, dataDir);
    if (cmd == QLatin1String("user"))
        return cmdUser(p, dataDir);
    if (cmd == QLatin1String("group"))
        return cmdGroup(p, dataDir);
    if (cmd == QLatin1String("config"))
        return cmdConfig(p, dataDir);
    if (cmd == QLatin1String("service"))
        return cmdService(p, dataDir, args.value(1));
    if (cmd == QLatin1String("web-link")) {
        // WEB§4.2: a one-time login link for this machine (valid 60 s).
        QString err;
        const QJsonObject r = askServer(dataDir, {{QStringLiteral("cmd"), QStringLiteral("web.otp")}}, &err);
        if (r.isEmpty() || !r.value(QStringLiteral("ok")).toBool()) {
            fprintf(stderr, "obc-db: %s\n", qPrintable(r.isEmpty() ? QStringLiteral("no server is running on %1").arg(dataDir)
                                                                   : r.value(QStringLiteral("error")).toString()));
            return r.isEmpty() ? kExitUnreachable : kExitUsage;
        }
        printf("%s\n", qPrintable(r.value(QStringLiteral("url")).toString()));
        return 0;
    }
    if (cmd == QLatin1String("install-service"))
        return cmdService(p, dataDir, QStringLiteral("install"));
    fprintf(stderr, "obc-db: unknown command \"%s\" (see obc-db --help)\n", qPrintable(cmd));
    return kExitUsage;
}
