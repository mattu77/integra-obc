// The plugin host's records (specs/plugins/sdk/migration.md SKM§3.1): loaded
// modules, registered classes with their descriptors in host types, and the
// context base every callback receives. Instances: InstanceRecord.h.
#pragma once

#include "obc/plugin.h"
#include "obc/plugin_gpu.h"

#include <QByteArray>
#include <QLoggingCategory>
#include <QString>
#include <QStringList>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace obc::pluginhost {

class InstanceRecord;
struct ClassRecord;

// One parameter declaration, copied from the module's OBCParamDesc.
struct ParamInfo {
    QString name, label;
    QByteArray nameUtf8;
    uint32_t type = OBC_PARAM_FLOAT;
    uint32_t flags = 0;
    double def = 0, min = 0, max = 0;
    std::array<float, 4> defColor{1, 1, 1, 1};
    QString defText;
    QStringList items; // exactly as declared (the recorded spacing)
    int width = 0, height = 0, maxLength = 0, buttonId = 0;
    QString charset, filter;
    QStringList aliases;
    QString descriptorOverride;

    bool numeric() const;  // FLOAT INT BOOL RADIO LIST DATA SLIDER_* DROPDOWN HLIST
    bool textual() const;  // STRING TEXT IMAGE CONTAINER FONT FILE DIRECTORY
    bool isColor() const { return type == OBC_PARAM_COLOR; }
    bool hasRange() const { return min != 0 || max != 0; }
    bool inDescriptor() const { return !(flags & OBC_PF_NOT_IN_DESCRIPTOR); }
};

struct ModuleRecord {
    QString id, name, version, description, abi;
    QString bundleDir, binaryPath, origin; // origin: the search-path directory
    QByteArray binaryHash;                 // sha256 of the binary (quarantine records)
    uint32_t moduleVersion = 0;
    void *handle = nullptr;                 // dlopen / LoadLibrary handle
    OBCPluginExitFn exitFn = nullptr;
    std::unique_ptr<QLoggingCategory> log;  // obc.plugin.<id>
    QByteArray logName;
    QByteArray faultPrefix;                 // {"module":…,"version":…,"hash":… of a fault record
    QStringList manifestClasses;            // "KIND:Name"
    std::atomic<bool> quarantined{false};   // a fault in this session (SK§7.4.3)
    QString refusal;                        // empty when loaded
    OBCHost host{};                         // the host object this module received
    QByteArray moduleDirUtf8;
    std::vector<ClassRecord *> classes;
};

// A registered class (SK§8.1): module classes are live; catalogue-only classes are opaque.
struct ClassRecord {
    uint64_t handle = 0; // OBCClass.h
    uint32_t kind = 0;
    QString name, displayName, folder, info, iconPath; // iconPath absolute (empty: kind fallback)
    QByteArray nameUtf8;
    uint32_t enginesListed = 0, enginesEffective = 0, version = 0, flags = 0;
    std::vector<ParamInfo> params;
    QStringList aliases;
    OBCCallbacks cb{};
    void *classUser = nullptr;
    ModuleRecord *module = nullptr;
    QString stagePath;       // absolute GLSL stage source (shader kind)
    int stageId = 0;         // > 0 when the class has a registered stage
    QString refusal;         // non-empty: refused (shadowed, invalid, …)

    bool alive() const { return refusal.isEmpty() && module && !module->quarantined.load(std::memory_order_relaxed); }
    bool pure() const { return flags & OBC_CLASS_PURE_GEOMETRY; }
    bool rawHostWrites() const { return flags & OBC_CLASS_RAW_HOST_WRITES; }
    int paramIndex(QStringView name) const;          // -1 when not declared
    int paramIndexUtf8(const char *name, size_t len) const;
    // The PARAMETER descriptor as the engine formats it (P§11.3), without INFO.
    QString descriptorText() const;
    // GET_BUILT_IN_GROUPS id: BUILT_IN*GEOM*<Name>, BUILT_IN*FUNCTION*…, BUILT_IN*SHADER*…
    QString catalogId() const;
};

QString kindName(uint32_t kind);             // GEOMETRY CONTAINER_FUNCTION … (manifests)
uint32_t kindFromName(const QString &name);  // 0 if unknown
QString paramTypeName(uint32_t type);        // FLOAT INT BOOL … (descriptors)
QString formatParam(const ParamInfo &p);     // one descriptor entry, inside the braces

// Receives a plugin's diagnostics for its scene (LiveScene implements it).
class ContextSink
{
public:
    virtual ~ContextSink() = default;
    virtual void approximate(const QString &reason) = 0;
    virtual void warn(const QString &warning) = 0;
    // The same from UTF-8; a repeated text costs no allocation (SK§5.4).
    virtual void approximateUtf8(const char *text, size_t len) { approximate(QString::fromUtf8(text, qsizetype(len))); }
    virtual void warnUtf8(const char *text, size_t len) { warn(QString::fromUtf8(text, qsizetype(len))); }
};

} // namespace obc::pluginhost

// The opaque context of the ABI (SKA§4), host side. The render host derives its
// scene context from it (render/HostContext.h).
struct OBCCtx {
    obc::pluginhost::InstanceRecord *instance = nullptr;
    obc::pluginhost::ContextSink *sink = nullptr;
    uint64_t ownerNode = 0;    // OBCNode.h of the owner container (0 for scene plugins)
    uint32_t domain = OBC_DOMAIN_RENDER;
    uint32_t engine = OBC_ENGINE_V3;
    uint32_t mode = OBC_MODE_LIVE;
    bool buffer = false;       // writes deferred (inside execute)
    bool textMeasured = false; // a read used a system-font text measurement
    bool textStandIn = false;  // such a read measured a text whose font is missing (a system-font stand-in, RX§1.3)
    uint64_t reads = 1469598103934665603ull; // a hash of every value read (PL§3.3 gate)

    // The read signature: a 64-bit mix of the recorded bytes, eight at a time
    // (the gate compares signatures for equality, so any good 64-bit hash of
    // the same read sequence gives the same decisions; a word-wise mix keeps
    // a scalar getter at a few nanoseconds, SKT A10).
    static uint64_t mix(uint64_t h, uint64_t w)
    {
        h = (h ^ w) * 0x9E3779B97F4A7C15ull;
        return h ^ (h >> 29);
    }
    void record(const void *data, size_t size)
    {
        const auto *b = static_cast<const unsigned char *>(data);
        uint64_t h = reads;
        size_t i = 0;
        for (; i + 8 <= size; i += 8) {
            uint64_t w;
            std::memcpy(&w, b + i, 8);
            h = mix(h, w);
        }
        if (i < size) {
            uint64_t w = 0;
            std::memcpy(&w, b + i, size - i);
            h = mix(h, w);
        }
        reads = mix(h, 0x1e00000000000000ull | uint64_t(size)); // the end of one value
    }
    void record(double v) { record(&v, sizeof v); }
};
