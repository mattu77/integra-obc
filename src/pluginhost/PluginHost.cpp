#include "PluginHost.h"

#include "FaultGuard.h"
#include "InstanceRecord.h"
#include "Scratch.h"
#include "platform/XdgDirs.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimeZone>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#include <errno.h>
#include <signal.h>
#endif

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>

Q_LOGGING_CATEGORY(lcPlugin, "obc.plugin")

namespace obc::pluginhost {

namespace {

constexpr uint32_t HostAbi = OBC_ABI_VERSION(OBC_PLUGIN_ABI_MAJOR, OBC_PLUGIN_ABI_MINOR);

QString fromStr(OBCStr s)
{
    return s.ptr ? QString::fromUtf8(s.ptr, qsizetype(s.len)) : QString();
}

bool validName(const QString &n)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_]{1,63}$"));
    return re.match(n).hasMatch();
}

// --- module binaries -----------------------------------------------------------------------

void *openLibrary(const QString &path, QString *error)
{
#if defined(_WIN32)
    HMODULE h = LoadLibraryExW(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!h)
        *error = QStringLiteral("LoadLibrary error %1").arg(GetLastError());
    return reinterpret_cast<void *>(h);
#else
    void *h = dlopen(QFile::encodeName(path).constData(), RTLD_NOW | RTLD_LOCAL);
    if (!h)
        *error = QString::fromLocal8Bit(dlerror());
    return h;
#endif
}

void *symbol(void *lib, const char *name)
{
#if defined(_WIN32)
    return reinterpret_cast<void *>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}

void closeLibrary(void *lib)
{
    if (!lib)
        return;
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(lib));
#else
    dlclose(lib);
#endif
}

// The identity of a binary for the quarantine (SK§7.4.4): a new build is a new binary.
// Path, size and modification time are enough and need no read of the file.
QByteArray fileHash(const QString &path)
{
    const QFileInfo fi(path);
    if (!fi.exists())
        return {};
    const QByteArray id = QFile::encodeName(fi.canonicalFilePath()) + '|' + QByteArray::number(fi.size()) + '|'
                        + QByteArray::number(fi.lastModified(QTimeZone::UTC).toMSecsSinceEpoch());
    return QCryptographicHash::hash(id, QCryptographicHash::Sha256).toHex();
}

// --- quarantine records (SK§7.4.4) ----------------------------------------------------------

QString faultFile() { return PluginHost::stateDir() + QStringLiteral("/plugin-faults.jsonl"); }
// The start-up sentinel is per process (several OBC processes share one state directory and
// may start at the same time): plugin-init.<pid>.sentinel, read at the next start by anyone,
// but believed only when that process is gone.
QString sentinelFile() { return PluginHost::stateDir() + QStringLiteral("/plugin-init.%1.sentinel").arg(QCoreApplication::applicationPid()); }

bool processAlive(qint64 pid)
{
    if (pid <= 0)
        return false;
#ifdef _WIN32
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h)
        return GetLastError() == ERROR_ACCESS_DENIED; // exists, not ours
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
#else
    return kill(pid_t(pid), 0) == 0 || errno == EPERM;
#endif
}

QList<FaultRecord> readFaults()
{
    QList<FaultRecord> out;
    QFile f(faultFile());
    if (!f.open(QIODevice::ReadOnly))
        return out;
    for (const QByteArray &line : f.readAll().split('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        if (o.isEmpty())
            continue;
        out.append({o.value(QLatin1String("module")).toString(), o.value(QLatin1String("hash")).toString(),
                    o.value(QLatin1String("callback")).toString(), o.value(QLatin1String("signal")).toInt()});
    }
    return out;
}

void appendFault(const QString &module, const QString &version, const QByteArray &hash, const QString &callback, int signal)
{
    QDir().mkpath(PluginHost::stateDir());
    QFile f(faultFile());
    if (!f.open(QIODevice::Append))
        return;
    const QJsonObject o{{QStringLiteral("module"), module},       {QStringLiteral("version"), version},
                        {QStringLiteral("hash"), QString::fromLatin1(hash)}, {QStringLiteral("callback"), callback},
                        {QStringLiteral("signal"), signal}};
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n');
}

// --- CORE (SKA§4) ---------------------------------------------------------------------------

OBCInstance coreSelfInstance(const OBCCtx *c) { return OBCInstance{c && c->instance ? c->instance->handle : 0}; }
OBCNode coreSelfNode(const OBCCtx *c) { return OBCNode{c ? c->ownerNode : 0}; }
OBCClass coreSelfClass(const OBCCtx *c) { return OBCClass{c && c->instance ? c->instance->classRecord()->handle : 0}; }
void *coreClassUser(const OBCCtx *c) { return c && c->instance ? c->instance->classRecord()->classUser : nullptr; }
uint32_t coreDomain(const OBCCtx *c) { return c ? c->domain : 0; }
uint32_t coreEngine(const OBCCtx *c) { return c ? c->engine : uint32_t(OBC_ENGINE_V3); }
uint32_t coreMode(const OBCCtx *c) { return c ? c->mode : uint32_t(OBC_MODE_LIVE); }

uint64_t coreMonotonic()
{
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void coreLog(const OBCCtx *c, uint32_t level, OBCStr message)
{
    const QString msg = fromStr(message);
    const QLoggingCategory *cat = &lcPlugin();
    if (c && c->instance) {
        InstanceRecord *inst = c->instance;
        if (const ModuleRecord *m = inst->classRecord()->module; m && m->log)
            cat = m->log.get();
        // Identical messages of one instance: once per second at most (SKA§4.2).
        const uint64_t h = qHash(msg);
        const uint64_t now = coreMonotonic();
        if (h == inst->lastLogHash && now - inst->lastLogNs < 1000000000ull)
            return;
        inst->lastLogHash = h;
        inst->lastLogNs = now;
    }
    switch (level) {
    case OBC_LOG_DEBUG: qCDebug((*cat)).noquote() << msg; break;
    case OBC_LOG_INFO: qCInfo((*cat)).noquote() << msg; break;
    case OBC_LOG_WARNING: qCWarning((*cat)).noquote() << msg; break;
    default: qCCritical((*cat)).noquote() << msg; break;
    }
}

void coreApproximate(OBCCtx *c, OBCStr reason)
{
    if (c && c->sink)
        c->sink->approximateUtf8(reason.ptr ? reason.ptr : "", reason.ptr ? reason.len : 0);
}

void coreWarn(OBCCtx *c, OBCStr warning)
{
    if (c && c->sink)
        c->sink->warnUtf8(warning.ptr ? warning.ptr : "", warning.ptr ? warning.len : 0);
}

void coreFail(OBCCtx *c, OBCStr message)
{
    if (c && c->instance)
        c->instance->failMessage.assign(message.ptr ? message.ptr : "", message.ptr ? message.len : 0);
}

uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }

uint64_t coreRandom(OBCCtx *c)
{
    if (!c || !c->instance)
        return 0;
    std::array<uint64_t, 4> &s = c->instance->rng;
    const uint64_t result = rotl(s[1] * 5, 7) * 9;
    const uint64_t t = s[1] << 17;
    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = rotl(s[3], 45);
    return result;
}

double coreRandomUnit(OBCCtx *c) { return double(coreRandom(c) >> 11) * 0x1.0p-53; }

void *coreScratch(OBCCtx *, size_t bytes, size_t align) { return Scratch::allocate(bytes, align); }

void *coreAlloc(size_t bytes, size_t align)
{
    if (align < alignof(std::max_align_t))
        align = alignof(std::max_align_t);
    bytes = (bytes + align - 1) / align * align;
#if defined(_WIN32)
    return _aligned_malloc(bytes, align);
#else
    return std::aligned_alloc(align, bytes ? bytes : align);
#endif
}

void coreFree(void *p)
{
#if defined(_WIN32)
    _aligned_free(p);
#else
    std::free(p);
#endif
}

const OBCCoreApi g_core = {
    sizeof(OBCCoreApi), 1,       coreSelfInstance, coreSelfNode,   coreSelfClass, coreClassUser, coreDomain,
    coreEngine,         coreMode, coreLog,         coreApproximate, coreWarn,     coreFail,      coreMonotonic,
    coreRandom,         coreRandomUnit, coreScratch, coreAlloc,     coreFree,
};

// --- GPU stage registration (SKA§10.2) -------------------------------------------------------

OBCResult stageRegister(OBCClass cls, OBCStr path);

const OBCGpuStageApi g_stage = {sizeof(OBCGpuStageApi), 3, stageRegister}; // 2: stage template 3 (SKA§30); 3: template 4 (SKA§31)

const void *hostQuery(uint32_t iface, uint32_t minVersion) { return PluginHost::instance().query(iface, minVersion); }

struct RegState {
    PluginHost *host = nullptr;
    ModuleRecord *module = nullptr;
    bool moduleCalled = false;
    QString failure;
    QStringList attempted; // "KIND:Name" of every add_class
    std::vector<ClassRecord *> *classes = nullptr;
    std::vector<std::unique_ptr<ClassRecord>> added;
};

thread_local RegState *t_reg = nullptr; // the module being initialised (register_stage)

} // namespace

// --- PluginHost ----------------------------------------------------------------------------------

PluginHost &PluginHost::instance()
{
    // Never destroyed: modules stay mapped until the process ends (scenes may outlive statics).
    static PluginHost *h = new PluginHost;
    return *h;
}

PluginHost::PluginHost()
{
    m_ifaces.insert(OBC_IFACE_CORE, {1, &g_core});
    m_ifaces.insert(OBC_IFACE_GPU_STAGE, {2, &g_stage});
    if (qEnvironmentVariable("OBC_PLUGIN_FAULT_GUARD") == QLatin1String("0"))
        FaultGuard::setEnabled(false);
}

const OBCCoreApi *PluginHost::core() const
{
    return &g_core;
}

void PluginHost::provide(uint32_t iface, uint32_t version, const void *table)
{
    QMutexLocker lock(&m_mutex);
    m_ifaces.insert(iface, {version, table});
}

const void *PluginHost::query(uint32_t iface, uint32_t minVersion) const
{
    const auto it = m_ifaces.constFind(iface);
    if (it == m_ifaces.cend() || it->first < minVersion)
        return nullptr;
    return it->second;
}

QString PluginHost::platformTag()
{
#if defined(_WIN32)
    const QString os = QStringLiteral("windows");
#elif defined(__APPLE__)
    const QString os = QStringLiteral("macos");
#else
    const QString os = QStringLiteral("linux");
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    return os + QStringLiteral("-arm64");
#else
    return os + QStringLiteral("-x86_64");
#endif
}

QString PluginHost::stateDir()
{
    const QString o = qEnvironmentVariable("OBC_PLUGIN_STATE_DIR");
    if (!o.isEmpty())
        return o;
#if defined(_WIN32)
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Integra/OBC");
#elif defined(__APPLE__)
    if (const QString xdg = obc::platform::xdgOverride("XDG_STATE_HOME"); !xdg.isEmpty())
        return xdg + QStringLiteral("/Integra/OBC");
    return QDir::homePath() + QStringLiteral("/Library/Application Support/Integra/OBC/state");
#else
    const QString xdg = qEnvironmentVariable("XDG_STATE_HOME");
    return (xdg.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/state") : xdg) + QStringLiteral("/Integra/OBC");
#endif
}

QStringList PluginHost::defaultSearchPath()
{
    QStringList dirs;
    // 1. OBC_PLUGIN_PATH
    const QString env = qEnvironmentVariable("OBC_PLUGIN_PATH");
#if defined(_WIN32)
    const QChar sep = u';';
#else
    const QChar sep = u':';
#endif
    dirs << env.split(sep, Qt::SkipEmptyParts);
    if (qEnvironmentVariable("OBC_PLUGIN_DEFAULT_DIRS") == QLatin1String("0"))
        return dirs;
    // 2. per user
#if defined(_WIN32)
    dirs << qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Integra/OBC/plugins");
#elif defined(__APPLE__)
    const QString data = obc::platform::xdgOverride("XDG_DATA_HOME");
    dirs << (data.isEmpty() ? QDir::homePath() + QStringLiteral("/Library/Application Support") : data) + QStringLiteral("/Integra/OBC/plugins");
#else
    const QString data = qEnvironmentVariable("XDG_DATA_HOME");
    dirs << (data.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/share") : data) + QStringLiteral("/Integra/OBC/plugins");
#endif
    // 3. the installation
    QString exeDir = QCoreApplication::instance() ? QCoreApplication::applicationDirPath() : QString();
#if defined(__linux__)
    if (exeDir.isEmpty())
        exeDir = QFileInfo(QFile::symLinkTarget(QStringLiteral("/proc/self/exe"))).absolutePath();
#endif
    if (!exeDir.isEmpty()) {
#if defined(_WIN32)
        dirs << exeDir + QStringLiteral("/plugins");
#elif defined(__APPLE__)
        // Contents/Resources, not Contents/PlugIns: codesign takes every
        // directory there with an extension for a bundle and refuses ours.
        dirs << exeDir + QStringLiteral("/../Resources/plugins");
#endif
        dirs << exeDir + QStringLiteral("/../lib/obc/plugins");
    }
    // 4. a developer build: <build>/plugins when the program runs from the build tree (SKB§5.1).
#ifdef OBC_DEV_PLUGIN_DIR
    const QString build = QStringLiteral(OBC_DEV_BUILD_DIR);
    if (!exeDir.isEmpty() && QDir(exeDir).canonicalPath().startsWith(QDir(build).canonicalPath()))
        dirs << QStringLiteral(OBC_DEV_PLUGIN_DIR);
#endif
    return dirs;
}

void PluginHost::setSearchPath(const QStringList &dirs)
{
    QMutexLocker lock(&m_mutex);
    m_searchPath = dirs;
    m_searchPathSet = true;
}

QStringList PluginHost::searchPath() const
{
    return m_searchPathSet ? m_searchPath : defaultSearchPath();
}

void PluginHost::ensureLoaded()
{
    if (m_loaded)
        return;
    QMutexLocker lock(&m_mutex);
    if (m_loaded)
        return;
    loadAll();
    m_loaded = true;
}

void PluginHost::loadAll()
{
    QElapsedTimer t;
    t.start();
    FaultGuard::setRecordFile(faultFile());
    // A module that took a process down during its init (SK§7.4.4): skipped from now on. A
    // sentinel of a process that is still running is another start in progress, not a fault.
    static const QRegularExpression sentinelName(QStringLiteral("^plugin-init\\.(\\d+)\\.sentinel$"));
    for (const QFileInfo &f : QDir(stateDir()).entryInfoList({QStringLiteral("plugin-init.*.sentinel")}, QDir::Files)) {
        const QRegularExpressionMatch m = sentinelName.match(f.fileName());
        if (!m.hasMatch() || processAlive(m.captured(1).toLongLong()))
            continue;
        QFile s(f.absoluteFilePath());
        if (!s.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject o = QJsonDocument::fromJson(s.readAll()).object();
        s.close();
        s.remove();
        if (!o.isEmpty())
            appendFault(o.value(QLatin1String("module")).toString(), o.value(QLatin1String("version")).toString(),
                        o.value(QLatin1String("hash")).toString().toLatin1(), QStringLiteral("init"), 0);
    }
    m_faults = readFaults();
    QStringList seen;
    int rank = 0;
    for (const QString &d : searchPath()) {
        const QString dir = QDir(d).canonicalPath();
        if (dir.isEmpty() || seen.contains(dir))
            continue;
        seen << dir;
        if (dir.endsWith(QLatin1String(".obcplugin"))) { // a bundle named directly (tools, tests)
            loadCandidate(dir, QFileInfo(dir).absolutePath(), rank++);
            continue;
        }
        QStringList bundles = QDir(dir).entryList({QStringLiteral("*.obcplugin")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &b : bundles)
            loadCandidate(QDir(dir).filePath(b), dir, rank);
        ++rank;
    }
    resolveDuplicates();
    for (const QString &line : report())
        qCInfo(lcPlugin).noquote() << line;
    qCInfo(lcPlugin) << "plugin host:" << m_modules.size() << "modules," << classes().size() << "classes in" << t.elapsed() << "ms";
}

QStringList PluginHost::report() const
{
    QStringList out;
    for (const auto &m : m_modules) {
        out << QStringLiteral("module %1 %2 from %3: %4")
                   .arg(m->name.isEmpty() ? QFileInfo(m->bundleDir).completeBaseName() : m->name, m->version, m->origin,
                        m->refusal.isEmpty() ? (m->quarantined ? QStringLiteral("quarantined") : QStringLiteral("loaded"))
                                             : QStringLiteral("refused (%1)").arg(m->refusal));
        for (const ClassRecord *c : m->classes)
            if (!c->refusal.isEmpty())
                out << QStringLiteral("  class %1 %2: refused (%3)").arg(kindName(c->kind), c->name, c->refusal);
    }
    return out;
}

void PluginHost::loadCandidate(const QString &bundleDir, const QString &origin, int rank)
{
    auto m = std::make_unique<ModuleRecord>();
    m->bundleDir = bundleDir;
    m->origin = origin;
    ModuleRecord &mr = *m;
    m_modules.push_back(std::move(m));
    auto refuse = [&mr](const QString &why) {
        mr.refusal = why;
        return;
    };
    // 1. The manifest only: no code runs for a module refused here (SK§3.1).
    QFile f(bundleDir + QStringLiteral("/manifest.json"));
    if (!f.open(QIODevice::ReadOnly))
        return refuse(QStringLiteral("manifest invalid: no manifest.json"));
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    const QJsonObject o = doc.object();
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return refuse(QStringLiteral("manifest invalid: %1").arg(pe.errorString()));
    mr.id = o.value(QLatin1String("id")).toString();
    mr.name = o.value(QLatin1String("name")).toString();
    mr.version = o.value(QLatin1String("version")).toString();
    mr.description = o.value(QLatin1String("description")).toString();
    mr.abi = o.value(QLatin1String("abi")).toString();
    if (o.value(QLatin1String("obcPlugin")).toInt() != 1 || mr.id.isEmpty() || mr.name.isEmpty() || mr.abi.isEmpty())
        return refuse(QStringLiteral("manifest invalid: obcPlugin, id, name and abi are required"));
    for (const QJsonValue &c : o.value(QLatin1String("classes")).toArray())
        mr.manifestClasses << c.toObject().value(QLatin1String("kind")).toString() + u':' + c.toObject().value(QLatin1String("name")).toString();
    const QStringList abi = mr.abi.split(u'.');
    if (abi.size() != 2)
        return refuse(QStringLiteral("manifest invalid: abi \"%1\"").arg(mr.abi));
    if (abi[0].toInt() != OBC_PLUGIN_ABI_MAJOR)
        return refuse(QStringLiteral("ABI major mismatch: built for ABI %1, host provides %2.%3").arg(mr.abi).arg(OBC_PLUGIN_ABI_MAJOR).arg(OBC_PLUGIN_ABI_MINOR));
    if (abi[1].toInt() > OBC_PLUGIN_ABI_MINOR)
        return refuse(QStringLiteral("built for ABI %1, host provides %2.%3").arg(mr.abi).arg(OBC_PLUGIN_ABI_MAJOR).arg(OBC_PLUGIN_ABI_MINOR));
    QString bin = o.value(QLatin1String("binaries")).toObject().value(platformTag()).toString();
#if defined(__APPLE__)
    if (bin.isEmpty())
        bin = o.value(QLatin1String("binaries")).toObject().value(QLatin1String("macos-universal")).toString();
#endif
    if (bin.isEmpty())
        return refuse(QStringLiteral("no binary for %1").arg(platformTag()));
    mr.binaryPath = QDir(bundleDir).filePath(bin);
    if (!QFileInfo::exists(mr.binaryPath))
        return refuse(QStringLiteral("no binary for %1 (%2 missing)").arg(platformTag(), bin));
    mr.binaryHash = fileHash(mr.binaryPath);
    for (const FaultRecord &r : m_faults)
        if (r.module == mr.id && r.hash.toLatin1() == mr.binaryHash)
            return refuse(QStringLiteral("quarantined after a fault in %1 (to try it again, delete its line from %2)").arg(r.callback, QDir::toNativeSeparators(faultFile())));
    loadModuleBinary(mr, rank);
}

bool PluginHost::loadModuleBinary(ModuleRecord &mr, int rank)
{
    QString e;
    mr.handle = openLibrary(mr.binaryPath, &e);
    if (!mr.handle) {
        mr.refusal = QStringLiteral("load error: ") + e;
        return false;
    }
    auto unload = [&mr](const QString &why) {
        closeLibrary(mr.handle);
        mr.handle = nullptr;
        mr.refusal = why;
        return false;
    };
    const auto abiFn = reinterpret_cast<OBCPluginAbiFn>(symbol(mr.handle, "obc_plugin_abi"));
    const auto initFn = reinterpret_cast<OBCPluginInitFn>(symbol(mr.handle, "obc_plugin_init"));
    mr.exitFn = reinterpret_cast<OBCPluginExitFn>(symbol(mr.handle, "obc_plugin_exit"));
    if (!abiFn)
        return unload(QStringLiteral("missing entry symbol obc_plugin_abi"));
    if (!initFn)
        return unload(QStringLiteral("missing entry symbol obc_plugin_init"));
    const uint32_t abi = abiFn();
    if ((abi >> 16) != OBC_PLUGIN_ABI_MAJOR)
        return unload(QStringLiteral("ABI major mismatch: built for ABI %1.%2, host provides %3.%4")
                          .arg(abi >> 16).arg(abi & 0xffff).arg(OBC_PLUGIN_ABI_MAJOR).arg(OBC_PLUGIN_ABI_MINOR));
    if ((abi & 0xffff) > OBC_PLUGIN_ABI_MINOR)
        return unload(QStringLiteral("built for ABI 1.%1, host provides %2.%3").arg(abi & 0xffff).arg(OBC_PLUGIN_ABI_MAJOR).arg(OBC_PLUGIN_ABI_MINOR));
    if (QStringLiteral("%1.%2").arg(abi >> 16).arg(abi & 0xffff) != mr.abi)
        return unload(QStringLiteral("manifest mismatch: manifest ABI %1, binary ABI %2.%3").arg(mr.abi).arg(abi >> 16).arg(abi & 0xffff));

    mr.logName = QByteArrayLiteral("obc.plugin.") + mr.id.toUtf8();
    mr.log = std::make_unique<QLoggingCategory>(mr.logName.constData());
    mr.faultPrefix = QJsonDocument(QJsonObject{{QStringLiteral("module"), mr.id},
                                               {QStringLiteral("version"), mr.version},
                                               {QStringLiteral("hash"), QString::fromLatin1(mr.binaryHash)}})
                         .toJson(QJsonDocument::Compact);
    mr.faultPrefix.chop(1); // the record continues with the callback and the signal
    mr.moduleDirUtf8 = QDir(mr.bundleDir).absolutePath().toUtf8();
    mr.host.struct_size = sizeof(OBCHost);
    mr.host.abi = HostAbi;
    mr.host.host_name = OBC_STR("OBC Renderer");
    mr.host.host_version = OBC_MAKE_VERSION(0, 1, 0);
#if defined(_WIN32)
    mr.host.platform = OBC_PLATFORM_WINDOWS;
#elif defined(__APPLE__)
    mr.host.platform = OBC_PLATFORM_MACOS;
#else
    mr.host.platform = OBC_PLATFORM_LINUX;
#endif
    mr.host.module_dir = OBCStr{mr.moduleDirUtf8.constData(), size_t(mr.moduleDirUtf8.size())};
    mr.host.query = &hostQuery;

    RegState st;
    st.host = this;
    st.module = &mr;
    OBCRegistrar reg{};
    reg.struct_size = sizeof reg;
    reg.opaque = &st;
    reg.module = &PluginHost::regModule;
    reg.add_class = &PluginHost::regAddClass;
    reg.fail = &PluginHost::regFail;

    // The start-up sentinel: if the process dies inside init, the next start skips the module.
    QDir().mkpath(stateDir());
    if (QFile s(sentinelFile()); s.open(QIODevice::WriteOnly | QIODevice::Truncate))
        s.write(QJsonDocument(QJsonObject{{QStringLiteral("module"), mr.id}, {QStringLiteral("version"), mr.version},
                                          {QStringLiteral("hash"), QString::fromLatin1(mr.binaryHash)}})
                    .toJson(QJsonDocument::Compact));
    t_reg = &st;
    OBCResult r = OBC_ERR_GENERIC;
    const int sig = FaultGuard::run(&mr, "init", [&] { r = initFn(&mr.host, &reg); });
    t_reg = nullptr;
    QFile::remove(sentinelFile());
    if (sig) {
        mr.quarantined = false; // refused, not loaded: the record keeps it out next time
        return unload(QStringLiteral("init crashed (signal %1); quarantined").arg(sig));
    }
    if (r != OBC_OK) {
        if (mr.exitFn)
            FaultGuard::run(&mr, "exit", [&] { mr.exitFn(); });
        return unload(QStringLiteral("init failed (%1)%2").arg(r).arg(st.failure.isEmpty() ? QString() : QStringLiteral(": ") + st.failure));
    }
    // The registered classes must be the manifest's (SK§3.2.4).
    QStringList attempted = st.attempted, manifest = mr.manifestClasses;
    attempted.sort();
    manifest.sort();
    if (attempted != manifest) {
        if (mr.exitFn)
            FaultGuard::run(&mr, "exit", [&] { mr.exitFn(); });
        return unload(QStringLiteral("manifest mismatch: manifest lists %1, the binary registers %2")
                          .arg(manifest.join(QStringLiteral(", ")), attempted.join(QStringLiteral(", "))));
    }
    for (auto &c : st.added) {
        mr.classes.push_back(c.get());
        if (c->stageId < 0 && c->refusal.isEmpty()) {
            m_stages.push_back(c.get());
            c->stageId = int(m_stages.size());
        }
        m_classes.push_back(std::move(c));
        m_rank.push_back(rank);
    }
    return true;
}

OBCResult PluginHost::regModule(const OBCRegistrar *r, const OBCModuleInfo *info)
{
    auto *st = static_cast<RegState *>(r->opaque);
    if (!info || st->moduleCalled)
        return OBC_ERR_INVALID_ARG;
    st->moduleCalled = true;
    const QString id = fromStr(info->id);
    if (id != st->module->id) {
        st->failure = QStringLiteral("module id %1 differs from the manifest's %2").arg(id, st->module->id);
        return OBC_ERR_INVALID_ARG;
    }
    st->module->moduleVersion = info->version;
    if (st->module->description.isEmpty())
        st->module->description = fromStr(info->description);
    return OBC_OK;
}

void PluginHost::regFail(const OBCRegistrar *r, OBCStr message)
{
    static_cast<RegState *>(r->opaque)->failure = fromStr(message);
}

OBCResult PluginHost::regAddClass(const OBCRegistrar *r, const OBCClassDesc *d, OBCClass *out)
{
    auto *st = static_cast<RegState *>(r->opaque);
    if (out)
        *out = OBCClass{0};
    if (!d || d->struct_size < offsetof(OBCClassDesc, class_user) + sizeof(void *))
        return OBC_ERR_INVALID_ARG;
    auto c = std::make_unique<ClassRecord>();
    c->handle = uint64_t(st->host->m_classes.size() + st->added.size() + 1); // its place once the module is accepted
    c->kind = d->kind;
    c->name = fromStr(d->name);
    c->nameUtf8 = c->name.toUtf8();
    c->displayName = fromStr(d->display_name);
    c->folder = fromStr(d->folder);
    c->info = fromStr(d->info);
    c->enginesListed = d->engines_listed;
    c->enginesEffective = d->engines_effective;
    c->version = d->class_version;
    c->flags = d->flags;
    c->classUser = d->class_user;
    c->module = st->module;
    const QString icon = fromStr(d->icon);
    if (!icon.isEmpty())
        c->iconPath = QDir(st->module->bundleDir).filePath(icon);
    for (uint32_t i = 0; i < d->alias_count; ++i)
        c->aliases << fromStr(d->aliases[i]);
    if (d->callbacks) {
        const size_t n = std::min<size_t>(d->callbacks->struct_size, sizeof(OBCCallbacks));
        std::memcpy(&c->cb, d->callbacks, n);
    }
    st->attempted << kindName(c->kind) + u':' + c->name;

    // Validation (SKA§3.4): a refused class is refused alone.
    QString why;
    const uint32_t kind = c->kind;
    if (kind < OBC_KIND_GEOMETRY || kind > OBC_KIND_IMAGE)
        why = QStringLiteral("kind %1 unknown").arg(kind);
    else if (kind > OBC_KIND_RENDERER_SHADER)
        why = QStringLiteral("kind not supported by this host");
    else if (!validName(c->name))
        why = QStringLiteral("invalid name \"%1\"").arg(c->name);
    else if ((c->flags & OBC_CLASS_LOGIC_DOMAIN) && c->cb.execute)
        // ABI 1.21 (SKA§33): a logic-domain class acts through the callbacks the interpreter runs
        // (on_param_changed, on_button, on_scene_event, button keys); a per-frame execute in the
        // interpreter's logic tick is not available yet.
        why = QStringLiteral("logic domain execute not available in this host");
    for (uint32_t i = 0; why.isEmpty() && i < d->param_count; ++i) {
        const OBCParamDesc &pd = d->params[i];
        ParamInfo p;
        p.type = pd.type;
        p.name = fromStr(pd.name);
        p.nameUtf8 = p.name.toUtf8();
        p.label = fromStr(pd.label);
        p.flags = pd.flags;
        p.def = pd.def;
        p.min = pd.min;
        p.max = pd.max;
        p.defColor = {pd.def_color.r, pd.def_color.g, pd.def_color.b, pd.def_color.a};
        p.defText = fromStr(pd.def_text);
        for (uint32_t k = 0; k < pd.item_count; ++k)
            p.items << fromStr(pd.items[k]);
        p.width = pd.width;
        p.height = pd.height;
        p.maxLength = pd.max_length;
        p.buttonId = pd.button_id;
        p.charset = fromStr(pd.charset);
        p.filter = fromStr(pd.filter);
        for (uint32_t k = 0; k < pd.alias_count; ++k)
            p.aliases << fromStr(pd.aliases[k]);
        p.descriptorOverride = fromStr(pd.descriptor_override);
        if (!validName(p.name))
            why = QStringLiteral("invalid parameter name \"%1\"").arg(p.name);
        else if (c->paramIndex(p.name) >= 0)
            why = QStringLiteral("duplicate parameter %1").arg(p.name);
        else if (paramTypeName(p.type).isEmpty())
            why = QStringLiteral("parameter %1: type %2 unknown").arg(p.name).arg(p.type);
        else if (p.type >= 0x100 && !(p.flags & OBC_PF_NOT_STORED))
            why = QStringLiteral("parameter %1: type not storable").arg(p.name);
        else if ((p.type == OBC_PARAM_RADIO || p.type == OBC_PARAM_LIST || p.type == OBC_PARAM_STORED_DROPDOWN)
                 && (p.items.isEmpty() ? p.def != 0 : (p.def < 0 || p.def > double(p.items.size() - 1))))
            // A RADIO without items (a layout filler, imageClip Filler1 / Filler2, PB4H§11) holds 0.
            why = QStringLiteral("parameter %1: items missing or default outside them").arg(p.name);
        else if ((p.type == OBC_PARAM_FLOAT || p.type == OBC_PARAM_INT || p.type == OBC_PARAM_SLIDER_FLOAT || p.type == OBC_PARAM_SLIDER_INT)
                 && p.min > p.max)
            why = QStringLiteral("parameter %1: min > max").arg(p.name);
        c->params.push_back(std::move(p));
    }
    for (uint32_t i = 0; why.isEmpty() && i < d->required_count; ++i) {
        const uint32_t iface = d->required_ifaces[2 * i], version = d->required_ifaces[2 * i + 1];
        if (!st->host->query(iface, version)) {
            const char fourcc[5] = {char(iface & 0xff), char((iface >> 8) & 0xff), char((iface >> 16) & 0xff), char(iface >> 24), 0};
            why = QStringLiteral("required interface missing: %1 v%2").arg(QLatin1String(fourcc)).arg(version);
        }
    }
    if (why.isEmpty()) {
        const OBCCallbacks &cb = c->cb;
        const bool geometry = kind == OBC_KIND_GEOMETRY, shader = kind == OBC_KIND_SHADER, rendererShader = kind == OBC_KIND_RENDERER_SHADER;
        const bool function = kind == OBC_KIND_CONTAINER_FUNCTION || kind == OBC_KIND_SCENE_FUNCTION;
        if (!geometry && (cb.build_geometry || cb.bounding_box))
            why = QStringLiteral("a callback its kind cannot have: build_geometry");
        else if (!function && cb.execute)
            why = QStringLiteral("a callback its kind cannot have: execute");
        else if (kind != OBC_KIND_CONTAINER_FUNCTION && (cb.adjust_matrix || cb.adjust_alpha || cb.adjust_texture || cb.adjust_color))
            why = QStringLiteral("a callback its kind cannot have: adjust_*");
        else if (!shader && cb.shade)
            why = QStringLiteral("a callback its kind cannot have: shade");
        else if (cb.simulate && !geometry && !rendererShader)
            why = QStringLiteral("a callback its kind cannot have: simulate"); // ABI 1.22 (SKA§34.2)
        else if (geometry && !cb.build_geometry && !cb.simulate)
            why = QStringLiteral("GEOMETRY without build_geometry"); // a particle geometry (simulate) publishes through PRTC
        else if (shader && !cb.shade)
            why = QStringLiteral("SHADER without shade");
        else if (cb.gpu_hooks & ~uint32_t(OBC_HOOK_CONTAINER_STAGE))
            why = QStringLiteral("GPU hook not available");
    }
    for (const auto &other : st->added)
        if (why.isEmpty() && other->kind == c->kind && other->name == c->name)
            why = QStringLiteral("duplicate class in the module");
    c->refusal = why;
    ClassRecord *raw = c.get();
    st->added.push_back(std::move(c));
    if (!why.isEmpty()) {
        qCWarning(lcPlugin).noquote() << QStringLiteral("module %1: class %2 refused (%3)").arg(st->module->id, raw->name, why);
        return OBC_ERR_INVALID_ARG;
    }
    if (out)
        *out = OBCClass{raw->handle};
    return OBC_OK;
}

namespace {

OBCResult stageRegister(OBCClass cls, OBCStr path)
{
    RegState *st = t_reg;
    if (!st)
        return OBC_ERR_WRONG_THREAD; // init time only
    for (auto &c : st->added)
        if (c->handle == cls.h) {
            if (c->kind != OBC_KIND_SHADER)
                return OBC_ERR_INVALID_ARG;
            c->stagePath = QDir(st->module->bundleDir).filePath(fromStr(path));
            if (!QFileInfo::exists(c->stagePath))
                return OBC_ERR_INVALID_ARG;
            c->stageId = -1; // numbered when the module is accepted
            return OBC_OK;
        }
    return OBC_ERR_STALE_HANDLE;
}

} // namespace

void PluginHost::resolveDuplicates()
{
    // The earlier search-path directory wins, then the higher class version (SK§7.3).
    m_byKey.clear();
    QHash<QString, int> best;
    for (size_t i = 0; i < m_classes.size(); ++i) {
        ClassRecord &c = *m_classes[i];
        if (!c.refusal.isEmpty() || !c.module->refusal.isEmpty())
            continue;
        const QString key = QString::number(c.kind) + u':' + c.name;
        const auto it = best.constFind(key);
        if (it == best.cend()) {
            best.insert(key, int(i));
            continue;
        }
        ClassRecord &w = *m_classes[size_t(*it)];
        const bool wins = m_rank[i] < m_rank[size_t(*it)] || (m_rank[i] == m_rank[size_t(*it)] && c.version > w.version);
        ClassRecord &loser = wins ? w : c;
        const ClassRecord &winner = wins ? c : w;
        loser.refusal = QStringLiteral("shadowed by %1 %2").arg(winner.module->id, winner.module->version);
        if (wins)
            best.insert(key, int(i));
    }
    for (auto it = best.cbegin(); it != best.cend(); ++it) {
        const ClassRecord *c = m_classes[size_t(*it)].get();
        m_byKey.insert(it.key(), c);
        for (const QString &a : c->aliases)
            if (!m_byKey.contains(QString::number(c->kind) + u':' + a))
                m_byKey.insert(QString::number(c->kind) + u':' + a, c);
    }
}

const ClassRecord *PluginHost::findClass(uint32_t kind, QStringView name) const
{
    const ClassRecord *c = m_byKey.value(QString::number(kind) + u':' + name);
    return c && c->alive() ? c : nullptr;
}

const ClassRecord *PluginHost::findAnyKind(QStringView name) const
{
    for (uint32_t k : {uint32_t(OBC_KIND_GEOMETRY), uint32_t(OBC_KIND_CONTAINER_FUNCTION), uint32_t(OBC_KIND_SCENE_FUNCTION), uint32_t(OBC_KIND_SHADER),
                       uint32_t(OBC_KIND_RENDERER_SHADER)})
        if (const ClassRecord *c = findClass(k, name))
            return c;
    return nullptr;
}

const ClassRecord *PluginHost::classByHandle(uint64_t handle) const
{
    if (handle == 0 || handle > m_classes.size())
        return nullptr;
    return m_classes[size_t(handle - 1)].get();
}

std::vector<const ClassRecord *> PluginHost::classes() const
{
    std::vector<const ClassRecord *> out;
    for (const auto &c : m_classes)
        if (c->alive())
            out.push_back(c.get());
    return out;
}

std::vector<const ClassRecord *> PluginHost::allClasses() const
{
    std::vector<const ClassRecord *> out;
    for (const auto &c : m_classes)
        out.push_back(c.get());
    return out;
}

const ClassRecord *PluginHost::stageClass(int id) const
{
    return id >= 1 && id <= int(m_stages.size()) ? m_stages[size_t(id - 1)] : nullptr;
}

void PluginHost::addReloadListener(ReloadListener *l)
{
    QMutexLocker lock(&m_mutex);
    m_listeners.push_back(l);
}

void PluginHost::removeReloadListener(ReloadListener *l)
{
    QMutexLocker lock(&m_mutex);
    std::erase(m_listeners, l);
}

void PluginHost::instanceCreated(const ClassRecord *c)
{
    QMutexLocker lock(&m_mutex);
    ++m_live[c->module];
}

void PluginHost::instanceDestroyed(const ClassRecord *c)
{
    QMutexLocker lock(&m_mutex);
    --m_live[c->module];
}

QStringList PluginHost::quarantinedModules() const
{
    QStringList out;
    for (const auto &m : m_modules)
        if (m->quarantined || m->refusal.startsWith(QLatin1String("quarantined")))
            out << m->id;
    return out;
}

bool PluginHost::clearQuarantine(const QString &moduleId)
{
    QFile f(faultFile());
    if (!f.exists())
        return false;
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QByteArray kept;
    bool found = false;
    for (const QByteArray &line : f.readAll().split('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        if (o.isEmpty())
            continue;
        if (o.value(QLatin1String("module")).toString() == moduleId) {
            found = true;
            continue;
        }
        kept += line + '\n';
    }
    f.close();
    if (!found)
        return false; // nothing of that module to clear
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(kept);
    return true;
}

void PluginHost::quarantine(ModuleRecord &m, const QString &callback, int signal)
{
    if (m.quarantined.exchange(true))
        return;
    // The record was written by the signal handler; a fault reported otherwise is written here.
    if (signal == 0)
        appendFault(m.id, m.version, m.binaryHash, callback, 0);
    qCCritical(lcPlugin).noquote() << QStringLiteral("module %1 %2 quarantined: fault in %3 (signal %4)").arg(m.id, m.version, callback).arg(signal);
}

void PluginHost::unloadModule(ModuleRecord &m)
{
    if (!m.handle)
        return;
    if (m.exitFn)
        FaultGuard::run(&m, "exit", [&] { m.exitFn(); });
    closeLibrary(m.handle);
    m.handle = nullptr;
}

bool PluginHost::unloadAll(QString *error)
{
    QMutexLocker lock(&m_mutex);
    for (auto it = m_live.cbegin(); it != m_live.cend(); ++it)
        if (it.value() > 0) {
            if (error)
                *error = QStringLiteral("%1 instances of %2 are alive").arg(it.value()).arg(it.key()->id);
            return false;
        }
    for (auto &m : m_modules)
        unloadModule(*m);
    m_byKey.clear();
    m_stages.clear();
    m_classes.clear();
    m_rank.clear();
    m_modules.clear();
    m_live.clear();
    m_loaded = false;
    return true;
}

bool PluginHost::reloadModule(const QString &id, QString *error)
{
    ensureLoaded();
    ModuleRecord *m = nullptr;
    int rank = 0;
    for (auto &mod : m_modules)
        if (mod->id == id && mod->refusal.isEmpty())
            m = mod.get();
    if (!m) {
        if (error)
            *error = QStringLiteral("no loaded module %1").arg(id);
        return false;
    }
    for (size_t i = 0; i < m_classes.size(); ++i)
        if (m_classes[i]->module == m)
            rank = m_rank[i];
    std::vector<ReloadListener *> listeners;
    {
        QMutexLocker lock(&m_mutex);
        listeners = m_listeners;
    }
    for (ReloadListener *l : listeners)
        l->beforeUnload(*m);
    {
        QMutexLocker lock(&m_mutex);
        if (m_live.value(m) > 0) {
            if (error)
                *error = QStringLiteral("instances of %1 are still alive").arg(id);
            return false;
        }
    }
    unloadModule(*m);
    // The old class records stay (refused "reloaded") so that stale pointers stay valid.
    for (ClassRecord *c : m->classes)
        if (c->refusal.isEmpty())
            c->refusal = QStringLiteral("reloaded");
    auto fresh = std::make_unique<ModuleRecord>();
    fresh->bundleDir = m->bundleDir;
    fresh->origin = m->origin;
    fresh->id = m->id;
    fresh->name = m->name;
    fresh->version = m->version;
    fresh->description = m->description;
    fresh->abi = m->abi;
    fresh->binaryPath = m->binaryPath;
    fresh->manifestClasses = m->manifestClasses;
    fresh->binaryHash = fileHash(fresh->binaryPath);
    ModuleRecord *fm = fresh.get();
    m->refusal = QStringLiteral("reloaded");
    m_modules.push_back(std::move(fresh));
    const bool ok = loadModuleBinary(*fm, rank);
    resolveDuplicates();
    for (ReloadListener *l : listeners)
        l->afterLoad(*fm);
    if (!ok && error)
        *error = fm->refusal;
    return ok;
}

} // namespace obc::pluginhost
