// The Windows service of the OBC Database (specs/db/daemon.md D§7.3): the
// `obc-db service` commands and the Service Control Manager side of
// `obc-db serve --service`.
#include "DbService.h"

#include "DbConfig.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QThread>

#include <atomic>
#include <mutex>
#include <thread>

#include <windows.h>

#include <aclapi.h>
#include <sddl.h>
#include <shellapi.h>

namespace obc::db {

void winServiceNotify(const QByteArray &message);
int winServiceInstall(const ServiceOptions &o, QStringList *log);
int winServiceUninstall(const ServiceOptions &o, QStringList *log);

namespace {

const wchar_t kName[] = L"obc-db";
const wchar_t kDisplay[] = L"OBC Database";
const QLatin1String kFirewallRule("OBC Database");

struct ScHandle {
    SC_HANDLE h = nullptr;
    ScHandle(SC_HANDLE v = nullptr) : h(v) {}
    ~ScHandle()
    {
        if (h)
            CloseServiceHandle(h);
    }
    ScHandle(const ScHandle &) = delete;
    ScHandle &operator=(const ScHandle &) = delete;
    operator SC_HANDLE() const { return h; }
    explicit operator bool() const { return h != nullptr; }
};

QString win32Error(DWORD e = GetLastError())
{
    return QStringLiteral("%1 (error %2)").arg(qt_error_string(int(e))).arg(e);
}

QString stateName(DWORD s)
{
    switch (s) {
    case SERVICE_STOPPED: return QStringLiteral("stopped");
    case SERVICE_START_PENDING: return QStringLiteral("start_pending");
    case SERVICE_STOP_PENDING: return QStringLiteral("stop_pending");
    case SERVICE_RUNNING: return QStringLiteral("running");
    case SERVICE_PAUSED:
    case SERVICE_PAUSE_PENDING:
    case SERVICE_CONTINUE_PENDING: return QStringLiteral("paused");
    }
    return QStringLiteral("unknown");
}

// CommandLineToArgvW is the parser the C runtime of the service agrees with.
QString dataDirOf(const QString &imagePath)
{
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(imagePath.toStdWString().c_str(), &argc);
    QString out;
    for (int i = 0; argv && i + 1 < argc; ++i)
        if (QString::fromWCharArray(argv[i]) == QLatin1String("--data-dir"))
            out = QDir::fromNativeSeparators(QString::fromWCharArray(argv[i + 1]));
    if (argv)
        LocalFree(argv);
    return out;
}

QString quoted(const QString &arg)
{
    return u'"' + QDir::toNativeSeparators(arg) + u'"';
}

QString currentUserSid()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray buf(int(size), '\0');
    QString out;
    if (GetTokenInformation(token, TokenUser, buf.data(), size, &size)) {
        LPWSTR text = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buf.data())->User.Sid, &text)) {
            out = QString::fromWCharArray(text);
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return out;
}

// D§4.2, like /var/lib/obc-db 0750: the database holds the password hashes, so
// the inherited read access of %ProgramData% is cut off. The service account
// and the installing user work in it, existing files follow by inheritance.
bool secureDataDir(const QString &dir, const QString &userSid, QString *error)
{
    QString sddl = QStringLiteral("D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;LS)");
    if (!userSid.isEmpty())
        sddl += QStringLiteral("(A;OICI;FA;;;%1)").arg(userSid);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.toStdWString().c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        *error = win32Error();
        return false;
    }
    PACL dacl = nullptr;
    BOOL present = FALSE, defaulted = FALSE;
    GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted);
    std::wstring path = QDir::toNativeSeparators(dir).toStdWString();
    const DWORD e = SetNamedSecurityInfoW(path.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                                          nullptr, dacl, nullptr);
    LocalFree(sd);
    if (e != ERROR_SUCCESS) {
        *error = win32Error(e);
        return false;
    }
    return true;
}

// The service's own ACL: the default for SYSTEM and administrators plus T§3
// item 4: interactive users may start and stop it (RP WP) and read its state.
bool grantInteractiveUsers(SC_HANDLE service, QString *error)
{
    const wchar_t sddl[] = L"D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)"
                           L"(A;;CCLCSWLOCRRC;;;AU)(A;;CCLCSWRPWPLOCRRC;;;IU)";
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) {
        *error = win32Error();
        return false;
    }
    const BOOL ok = SetServiceObjectSecurity(service, DACL_SECURITY_INFORMATION, sd);
    if (!ok)
        *error = win32Error();
    LocalFree(sd);
    return ok;
}

bool configure(SC_HANDLE service, QString *error)
{
    wchar_t text[] = L"Graphic Hub compatible asset server of Integra OBC";
    SERVICE_DESCRIPTIONW description{text};
    // Started with the system, not delayed: a renderer started right after boot needs
    // the database at once (D§7.1). Re-running install clears an older delayed start.
    SERVICE_DELAYED_AUTO_START_INFO delayed{FALSE};
    // Restart=on-failure, RestartSec=3, StartLimitBurst=5 in 60 s (D§7.1).
    SC_ACTION actions[6];
    for (int i = 0; i < 5; ++i)
        actions[i] = {SC_ACTION_RESTART, 3000};
    actions[5] = {SC_ACTION_NONE, 0};
    SERVICE_FAILURE_ACTIONSW failure{};
    failure.dwResetPeriod = 60;
    failure.cActions = 6;
    failure.lpsaActions = actions;
    SERVICE_FAILURE_ACTIONS_FLAG onNonCrash{TRUE}; // a non-zero exit counts too
    if (!ChangeServiceConfig2W(service, SERVICE_CONFIG_DESCRIPTION, &description)
        || !ChangeServiceConfig2W(service, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &delayed)
        || !ChangeServiceConfig2W(service, SERVICE_CONFIG_FAILURE_ACTIONS, &failure)
        || !ChangeServiceConfig2W(service, SERVICE_CONFIG_FAILURE_ACTIONS_FLAG, &onNonCrash)) {
        *error = win32Error();
        return false;
    }
    return true;
}

int runNetsh(const QStringList &args, QStringList *log)
{
    log->append(QStringLiteral("$ netsh %1").arg(args.join(u' ')));
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(QStringLiteral("netsh"), args);
    if (!p.waitForFinished(30000))
        return 1;
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : 1;
}

// D§7.3: inbound rules for the CORBA ports, and for the web port when it does
// not stay on the loopback.
void addFirewallRules(const DbConfig &cfg, QStringList *log, bool dryRun)
{
    QStringList ports{QString::number(cfg.namingPort), QString::number(cfg.serverPort)};
    bool loopback = true;
    for (const QString &a : cfg.httpListen)
        loopback &= a == QLatin1String("127.0.0.1") || a == QLatin1String("::1") || a == QLatin1String("localhost");
    if (!loopback)
        ports << QString::number(cfg.httpPort);
    const QStringList args{QStringLiteral("advfirewall"), QStringLiteral("firewall"), QStringLiteral("add"), QStringLiteral("rule"),
                           QStringLiteral("name=") + kFirewallRule, QStringLiteral("dir=in"), QStringLiteral("action=allow"),
                           QStringLiteral("protocol=TCP"), QStringLiteral("localport=") + ports.join(u',')};
    if (dryRun) {
        log->append(QStringLiteral("would run netsh %1").arg(args.join(u' ')));
        return;
    }
    if (runNetsh(args, log) != 0)
        log->append(QStringLiteral("warning: the firewall rule could not be added; open TCP %1 by hand").arg(ports.join(u',')));
}

void removeFirewallRules(QStringList *log)
{
    runNetsh({QStringLiteral("advfirewall"), QStringLiteral("firewall"), QStringLiteral("delete"), QStringLiteral("rule"),
              QStringLiteral("name=") + kFirewallRule},
             log);
}

// --- the running service ----------------------------------------------------------------------

SERVICE_STATUS_HANDLE g_status = nullptr;
SERVICE_STATUS g_current{};
std::mutex g_lock;
std::function<void()> g_onStop;
bool g_stopRequested = false;
HANDLE g_registered = nullptr, g_finished = nullptr;

void report(DWORD state, DWORD exitCode = 0, DWORD waitHintMs = 0)
{
    std::lock_guard g(g_lock);
    if (!g_status)
        return;
    g_current.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_current.dwCurrentState = state;
    g_current.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    g_current.dwWin32ExitCode = exitCode ? ERROR_SERVICE_SPECIFIC_ERROR : NO_ERROR;
    g_current.dwServiceSpecificExitCode = exitCode;
    g_current.dwCheckPoint = state == SERVICE_RUNNING || state == SERVICE_STOPPED ? 0 : g_current.dwCheckPoint + 1;
    g_current.dwWaitHint = waitHintMs;
    SetServiceStatus(g_status, &g_current);
}

void requestStop()
{
    std::function<void()> f;
    {
        std::lock_guard g(g_lock);
        g_stopRequested = true;
        f = g_onStop;
    }
    if (f)
        f();
}

DWORD WINAPI controlHandler(DWORD control, DWORD, void *, void *)
{
    switch (control) {
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        report(SERVICE_STOP_PENDING, 0, 30000);
        requestStop();
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    }
    return ERROR_CALL_NOT_IMPLEMENTED;
}

void WINAPI serviceMain(DWORD, LPWSTR *)
{
    g_status = RegisterServiceCtrlHandlerExW(kName, controlHandler, nullptr);
    if (!g_status) {
        SetEvent(g_registered);
        return;
    }
    report(SERVICE_START_PENDING, 0, 10000);
    SetEvent(g_registered);
    // The SCM gives up on a pending state whose checkpoint stands still; the
    // start can take long (recovery, a schema migration), the stop too (open
    // writes, D§1 server.shutdown_grace, a backup on shutdown).
    while (WaitForSingleObject(g_finished, 3000) == WAIT_TIMEOUT) {
        DWORD s;
        {
            std::lock_guard g(g_lock);
            s = g_current.dwCurrentState;
        }
        if (s == SERVICE_START_PENDING || s == SERVICE_STOP_PENDING)
            report(s, 0, 10000);
    }
}

} // namespace

void winServiceNotify(const QByteArray &message)
{
    if (!g_status)
        return;
    for (const QByteArray &line : message.split('\n')) {
        if (line == "READY=1")
            report(SERVICE_RUNNING);
        else if (line == "STOPPING=1")
            report(SERVICE_STOP_PENDING, 0, 10000);
    }
}

bool winServiceConnect(QString *error)
{
    g_registered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    static std::atomic<DWORD> failure{0};
    std::thread([] {
        wchar_t name[8];
        wcscpy(name, kName);
        const SERVICE_TABLE_ENTRYW table[] = {{name, serviceMain}, {nullptr, nullptr}};
        if (!StartServiceCtrlDispatcherW(table)) {
            failure = GetLastError();
            SetEvent(g_registered);
        }
    }).detach();
    WaitForSingleObject(g_registered, 30000);
    if (!g_status) {
        const DWORD e = failure.load();
        *error = e == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT
                     ? QStringLiteral("--service: this process was not started by the Service Control Manager")
                     : QStringLiteral("cannot connect to the Service Control Manager: %1").arg(win32Error(e));
        return false;
    }
    return true;
}

void winServiceOnStop(std::function<void()> handler)
{
    bool pending = false;
    {
        std::lock_guard g(g_lock);
        g_onStop = std::move(handler);
        pending = g_stopRequested && g_onStop;
    }
    if (pending)
        requestStop();
}

void winServiceFinished(int exitCode)
{
    winServiceOnStop({});
    if (!g_status)
        return;
    SetEvent(g_finished);
    report(SERVICE_STOPPED, DWORD(exitCode));
}

// --- installation -----------------------------------------------------------------------------

int winServiceInstall(const ServiceOptions &o, QStringList *log)
{
    const QString dataDir = o.dataDir.isEmpty() ? DbConfig::defaultDataDir() : QDir(o.dataDir).absolutePath();
    const QString sid = currentUserSid();
    QString image = quoted(o.exe) + QStringLiteral(" serve --service --data-dir ") + quoted(dataDir);
    if (!sid.isEmpty())
        image += QStringLiteral(" --control-sid ") + sid;
    if (o.dryRun) {
        log->append(QStringLiteral("would register service obc-db (OBC Database), LocalService, automatic:"));
        log->append(image);
        log->append(QStringLiteral("would create %1, access for SYSTEM, Administrators, LocalService and the installing user").arg(dataDir));
        if (o.firewall)
            addFirewallRules(DbConfig::load(dataDir), log, true);
        return 0;
    }
    ScHandle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE | SC_MANAGER_CONNECT));
    if (!scm) {
        const DWORD e = GetLastError();
        log->append(e == ERROR_ACCESS_DENIED ? QStringLiteral("installing a service needs an elevated prompt (Run as administrator)")
                                             : QStringLiteral("cannot open the Service Control Manager: %1").arg(win32Error(e)));
        return 1;
    }
    if (!QDir().mkpath(dataDir)) {
        log->append(QStringLiteral("cannot create %1").arg(dataDir));
        return 1;
    }
    QString err;
    if (!secureDataDir(dataDir, sid, &err)) {
        log->append(QStringLiteral("cannot set the access rights of %1: %2").arg(dataDir, err));
        return 1;
    }
    log->append(QStringLiteral("data directory %1: access for SYSTEM, Administrators, LocalService and this user").arg(dataDir));
    const std::wstring path = image.toStdWString();
    const wchar_t *account = L"NT AUTHORITY\\LocalService";
    ScHandle svc(CreateServiceW(scm, kName, kDisplay, SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                                path.c_str(), nullptr, nullptr, nullptr, account, nullptr));
    if (svc) {
        log->append(QStringLiteral("registered service obc-db: %1").arg(image));
    } else if (GetLastError() == ERROR_SERVICE_EXISTS) {
        // Like rewriting the unit file: an update of the existing entry.
        svc.h = OpenServiceW(scm, kName, SERVICE_ALL_ACCESS);
        if (!svc || !ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, SERVICE_AUTO_START, SERVICE_NO_CHANGE, path.c_str(), nullptr, nullptr, nullptr,
                                          account, nullptr, kDisplay)) {
            log->append(QStringLiteral("cannot update the service: %1").arg(win32Error()));
            return 1;
        }
        log->append(QStringLiteral("updated service obc-db: %1").arg(image));
    } else {
        log->append(QStringLiteral("cannot create the service: %1").arg(win32Error()));
        return 1;
    }
    if (!configure(svc, &err) || !grantInteractiveUsers(svc, &err)) {
        log->append(QStringLiteral("cannot configure the service: %1").arg(err));
        return 1;
    }
    if (o.firewall)
        addFirewallRules(DbConfig::load(dataDir), log, false);
    if (!QFile::exists(dataDir + QStringLiteral("/meta.sqlite")))
        log->append(QStringLiteral("the data directory is empty: run `obc-db init --data-dir \"%1\"` before starting the service").arg(dataDir));
    if (o.start) {
        if (!StartServiceW(svc, 0, nullptr)) {
            log->append(QStringLiteral("cannot start the service: %1").arg(win32Error()));
            return 1;
        }
        log->append(QStringLiteral("started service obc-db"));
    }
    log->append(QStringLiteral("control: sc start|stop obc-db, obc-db service status; log: %1/logs/obc-db.log").arg(dataDir));
    return 0;
}

int winServiceUninstall(const ServiceOptions &o, QStringList *log)
{
    if (o.dryRun) {
        log->append(QStringLiteral("would stop and delete service obc-db and remove the firewall rules; the data directory stays"));
        return 0;
    }
    ScHandle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    ScHandle svc(scm ? OpenServiceW(scm, kName, SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE) : nullptr);
    if (!svc) {
        const DWORD e = GetLastError();
        if (e == ERROR_SERVICE_DOES_NOT_EXIST) {
            log->append(QStringLiteral("service obc-db is not installed"));
            return 0;
        }
        log->append(e == ERROR_ACCESS_DENIED ? QStringLiteral("removing a service needs an elevated prompt (Run as administrator)")
                                             : QStringLiteral("cannot open the service: %1").arg(win32Error(e)));
        return 1;
    }
    QString err;
    if (!winServiceStop(60000, &err))
        log->append(QStringLiteral("warning: %1").arg(err));
    if (!DeleteService(svc)) {
        log->append(QStringLiteral("cannot delete the service: %1").arg(win32Error()));
        return 1;
    }
    log->append(QStringLiteral("removed service obc-db; the data directory stays"));
    if (o.firewall)
        removeFirewallRules(log);
    return 0;
}

// --- queries and control ----------------------------------------------------------------------

WinServiceInfo winServiceQuery()
{
    WinServiceInfo info;
    ScHandle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    ScHandle svc(scm ? OpenServiceW(scm, kName, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG) : nullptr);
    if (!svc)
        return info;
    info.installed = true;
    SERVICE_STATUS_PROCESS st{};
    DWORD needed = 0;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE *>(&st), sizeof st, &needed)) {
        info.state = stateName(st.dwCurrentState);
        info.pid = st.dwProcessId;
        info.exitCode = st.dwWin32ExitCode == ERROR_SERVICE_SPECIFIC_ERROR ? st.dwServiceSpecificExitCode : st.dwWin32ExitCode;
    }
    QueryServiceConfigW(svc, nullptr, 0, &needed);
    QByteArray buf(int(needed), '\0');
    auto *cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(buf.data());
    if (needed && QueryServiceConfigW(svc, cfg, needed, &needed)) {
        info.imagePath = QString::fromWCharArray(cfg->lpBinaryPathName);
        info.account = QString::fromWCharArray(cfg->lpServiceStartName);
        info.dataDir = dataDirOf(info.imagePath);
        info.startType = cfg->dwStartType == SERVICE_AUTO_START     ? QStringLiteral("auto")
                         : cfg->dwStartType == SERVICE_DEMAND_START ? QStringLiteral("demand")
                         : cfg->dwStartType == SERVICE_DISABLED     ? QStringLiteral("disabled")
                                                                    : QString::number(cfg->dwStartType);
        SERVICE_DELAYED_AUTO_START_INFO delayed{};
        if (cfg->dwStartType == SERVICE_AUTO_START
            && QueryServiceConfig2W(svc, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, reinterpret_cast<BYTE *>(&delayed), sizeof delayed, &needed)
            && delayed.fDelayedAutostart)
            info.startType += QStringLiteral(" (delayed)");
    }
    return info;
}

int winServiceStatus(QStringList *log)
{
    const WinServiceInfo i = winServiceQuery();
    if (!i.installed) {
        log->append(QStringLiteral("service obc-db is not installed"));
        return 4;
    }
    log->append(QStringLiteral("service obc-db: %1").arg(i.state));
    if (i.pid)
        log->append(QStringLiteral("pid: %1").arg(i.pid));
    log->append(QStringLiteral("start: %1, account %2").arg(i.startType, i.account));
    log->append(QStringLiteral("data directory: %1").arg(i.dataDir));
    log->append(QStringLiteral("command: %1").arg(i.imagePath));
    if (i.exitCode && i.state == QLatin1String("stopped"))
        log->append(QStringLiteral("last exit code: %1").arg(i.exitCode));
    return i.state == QLatin1String("running") ? 0 : 3;
}

bool winServiceStart(QString *error, bool *denied)
{
    ScHandle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    ScHandle svc(scm ? OpenServiceW(scm, kName, SERVICE_START) : nullptr);
    if (!svc || !StartServiceW(svc, 0, nullptr)) {
        const DWORD e = GetLastError();
        if (e == ERROR_SERVICE_ALREADY_RUNNING)
            return true;
        if (denied)
            *denied = e == ERROR_ACCESS_DENIED;
        *error = QStringLiteral("cannot start service obc-db: %1").arg(win32Error(e));
        return false;
    }
    return true;
}

bool winServiceStop(int waitMs, QString *error, bool *denied)
{
    ScHandle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    ScHandle svc(scm ? OpenServiceW(scm, kName, SERVICE_STOP | SERVICE_QUERY_STATUS) : nullptr);
    SERVICE_STATUS st{};
    if (!svc || !ControlService(svc, SERVICE_CONTROL_STOP, &st)) {
        const DWORD e = GetLastError();
        if (e == ERROR_SERVICE_NOT_ACTIVE)
            return true;
        if (denied)
            *denied = e == ERROR_ACCESS_DENIED;
        *error = QStringLiteral("cannot stop service obc-db: %1").arg(win32Error(e));
        return false;
    }
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < waitMs) {
        if (!QueryServiceStatus(svc, &st) || st.dwCurrentState == SERVICE_STOPPED)
            return true;
        QThread::msleep(100);
    }
    if (waitMs > 0) {
        *error = QStringLiteral("service obc-db did not stop in time");
        return false;
    }
    return true;
}

bool winServiceElevated(bool start, QString *error)
{
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.lpVerb = L"runas";
    info.lpFile = L"sc.exe";
    info.lpParameters = start ? L"start obc-db" : L"stop obc-db";
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) {
        *error = QStringLiteral("cannot elevate: %1").arg(win32Error());
        return false;
    }
    return true;
}

} // namespace obc::db
