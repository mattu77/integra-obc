// The OBC plugin host (specs/plugins/sdk/README.md SK§3, §7, §8.1): module
// discovery (search path, manifests, no code run), loading with the ABI
// checks, class registration and validation (SKA§3.4), duplicate resolution,
// quarantine and the start-up sentinel, the CORE and GPU stage interfaces,
// and the table of interfaces other libraries provide (the render host's
// SCEN/PARM/GEOM/… over LiveScene). No licensing of any kind (SK G7).
#pragma once

#include "HostTypes.h"

#include <QHash>
#include <QMutex>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

namespace obc::pluginhost {

class InstanceRecord;

// A fault record of the persistent quarantine (plugin-faults.jsonl).
struct FaultRecord {
    QString module, hash, callback;
    int signal = 0;
};

// Scenes that hold instances are told before a module is unloaded and after it
// was loaded again (the developer reload, SK§3.4).
class ReloadListener
{
public:
    virtual ~ReloadListener() = default;
    virtual void beforeUnload(const ModuleRecord &module) = 0;
    virtual void afterLoad(const ModuleRecord &module) = 0;
};

class PluginHost
{
public:
    // The process-wide host. Modules load on the first ensureLoaded() (main thread at start-up
    // in the applications; the first scene in tests and tools).
    static PluginHost &instance();

    // Interfaces other libraries implement (before loading).
    void provide(uint32_t iface, uint32_t version, const void *table);
    const void *query(uint32_t iface, uint32_t minVersion) const;

    // The directories searched, in precedence order (SK§3.1); an entry ending in
    // .obcplugin is one bundle. Settable before loading (and after unloadAll()).
    void setSearchPath(const QStringList &dirs);
    QStringList searchPath() const;
    static QStringList defaultSearchPath();
    static QString platformTag(); // linux-x86_64, …

    void ensureLoaded();
    bool loaded() const { return m_loaded; }
    // Unloads every module (no instance may be alive); the next ensureLoaded() scans again.
    bool unloadAll(QString *error = nullptr);
    // Unloads and loads one module again (live instances are recreated by their scenes).
    bool reloadModule(const QString &id, QString *error = nullptr);

    const std::vector<std::unique_ptr<ModuleRecord>> &modules() const { return m_modules; }
    // The live class of (kind, stored name) (aliases included), or null.
    const ClassRecord *findClass(uint32_t kind, QStringView name) const;
    // Any kind (the earlier name-only lookups); geometry first.
    const ClassRecord *findAnyKind(QStringView name) const;
    const ClassRecord *classByHandle(uint64_t handle) const;
    std::vector<const ClassRecord *> classes() const; // live classes in load order
    std::vector<const ClassRecord *> allClasses() const; // including refused ones
    // "module <name> <version> from <dir>: loaded | refused (<reason>)" per candidate.
    QStringList report() const;
    // Classes with a stage shader (SKA§10.2), by stage id (1-based).
    const ClassRecord *stageClass(int id) const;
    int stageCount() const { return int(m_stages.size()); }

    void addReloadListener(ReloadListener *l);
    void removeReloadListener(ReloadListener *l);

    // Quarantine (SK§7.4.4).
    static QString stateDir(); // ~/.local/state/Integra/OBC (OBC_PLUGIN_STATE_DIR overrides)
    QStringList quarantinedModules() const;
    static bool clearQuarantine(const QString &moduleId); // `obcctl plugin enable`
    // A fault in a module during this session: quarantined, its classes opaque.
    void quarantine(ModuleRecord &m, const QString &callback, int signal);

    // Live instances per module (unloading is refused while any is alive).
    void instanceCreated(const ClassRecord *c);
    void instanceDestroyed(const ClassRecord *c);

    const OBCCoreApi *core() const;

private:
    PluginHost();
    void loadAll();
    void loadCandidate(const QString &bundleDir, const QString &origin, int rank);
    void resolveDuplicates();
    void unloadModule(ModuleRecord &m);
    bool loadModuleBinary(ModuleRecord &m, int rank);

    static OBCResult regModule(const OBCRegistrar *r, const OBCModuleInfo *info);
    static OBCResult regAddClass(const OBCRegistrar *r, const OBCClassDesc *desc, OBCClass *out);
    static void regFail(const OBCRegistrar *r, OBCStr message);

    mutable QMutex m_mutex;
    QHash<uint32_t, std::pair<uint32_t, const void *>> m_ifaces;
    QStringList m_searchPath;
    bool m_searchPathSet = false;
    bool m_loaded = false;
    std::vector<std::unique_ptr<ModuleRecord>> m_modules;
    std::vector<std::unique_ptr<ClassRecord>> m_classes;
    std::vector<int> m_rank; // per class: the search-path rank of its module
    std::vector<const ClassRecord *> m_stages;
    QHash<QString, const ClassRecord *> m_byKey; // "kind:name" → live class
    std::vector<ReloadListener *> m_listeners;
    QHash<const ModuleRecord *, int> m_live;
    QList<FaultRecord> m_faults; // the quarantine records at load
};

} // namespace obc::pluginhost
