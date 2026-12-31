// A plugin instance as the host holds it (SKM§3.1 InstanceRecord; replaces
// render::Plugin): the class, the module's `self`, the parameter block (one
// OBCValue per declared parameter in declaration order, host-owned strings,
// changed bits per callback kind, the revision) and the host's per-instance
// state (owner, gate baseline, failure counters, random stream).
//
// Values keep the semantics of the static plugins (PL§3.1): a declared value
// is "present" once stored, set or (for classes other than RAW_HOST_WRITES)
// defaulted at creation; names the class does not declare are kept aside as
// extras exactly as the earlier name-keyed parameter lists kept them.
#pragma once

#include "HostTypes.h"

#include <QHash>
#include <QString>

#include <array>
#include <string>
#include <vector>

namespace obc::pluginhost {

class InstanceRecord
{
public:
    enum ChangeSet { ForExecute = 0, ForBuild = 1, ForShade = 2 };

    explicit InstanceRecord(const ClassRecord *cls);
    ~InstanceRecord();
    InstanceRecord(const InstanceRecord &) = delete;
    InstanceRecord &operator=(const InstanceRecord &) = delete;

    const ClassRecord &pluginClass() const { return *m_cls; }
    const ClassRecord *classRecord() const { return m_cls; }
    QString name() const { return m_cls->name; }
    uint32_t count() const { return uint32_t(m_values.size()); }

    // The block a callback sees, with the changed bits of `set`.
    const OBCParamBlock *block(ChangeSet set);
    const OBCParamBlock *block() const { return &m_block; }
    void clearChanged(ChangeSet set);

    // Reads by index.
    double numberAt(int i) const { return m_values[size_t(i)].f; }
    std::array<float, 4> colorAt(int i) const
    {
        const OBCColor &c = m_values[size_t(i)].color;
        return {c.r, c.g, c.b, c.a};
    }
    const QString &textAt(int i) const { return m_texts[size_t(i)]; }
    bool present(int i) const { return m_present[size_t(i)] != 0; }

    // Reads by name with the earlier semantics (Plugin::number / PluginParams).
    double number(const QString &name) const;                  // declared default when not present
    double number(const QString &name, double fallback) const; // fallback when not present
    QString text(const QString &name) const;
    bool hasNumber(const QString &name) const;
    bool hasText(const QString &name) const;
    std::array<float, 4> color(const QString &name, std::array<float, 4> fallback = {1, 1, 1, 1}) const;

    // Stores (no callbacks: the scene runs on_param_changed and bumps the revision).
    void setNumberAt(int i, double v);
    void setColorAt(int i, std::array<float, 4> c);
    void setTextAt(int i, const QString &v);
    void setTextAtUtf8(int i, const char *ptr, size_t len);
    bool setExtraNumber(const QString &name, double v); // false when unchanged
    void setExtraText(const QString &name, const QString &v);
    void setExtraColor(const QString &name, std::array<float, 4> c);

    uint64_t revision() const { return m_block.revision; }
    void touch() { ++m_block.revision; }

    // A stable digest of every present value and extra, byte-compatible with
    // PluginParams::fingerprint() (the migration dumps compare them).
    QByteArray fingerprint() const;
    // Same present values and extras (the geometry inputs of a refresh).
    bool sameValues(const InstanceRecord &o) const;
    // A hash of every value (pure geometry sharing, SK§5.2.3).
    uint64_t valuesHash() const;
    bool sameBlockValues(const InstanceRecord &o) const;

    // CONTAINER parameters resolved by the scene, cached by the string's revision.
    OBCNode resolvedNode(int i) const { return m_nodes[size_t(i)]; }
    bool nodeResolved(int i) const { return m_nodeRev[size_t(i)] == m_values[size_t(i)].s.rev; }
    void setResolvedNode(int i, OBCNode n);

    // --- the host's per-instance state ---
    void *self = nullptr;          // the module's instance (create)
    void *owner = nullptr;         // render::LiveNode * (null for scene plugins)
    const void *stored = nullptr;  // codec::ScenePlugin * it was read from (null: created)
    uint64_t handle = 0;           // OBCInstance.h within its scene
    bool function = false;         // in the function pass
    bool active = true;            // FUNCTION*<Name>*ACTIVE; off: out of the pass, its last results stay (PL§3.5)
    bool hasRun = false;           // `self` holds the results of an execute (the draw-time hooks of an inactive one)
    bool hasBaseline = false;
    uint64_t baseline = 0;         // the read signature on the scene as loaded
    uint64_t baselineValues = 0;   // valuesHash() when the baseline was taken
    bool paramsChanged = false;    // re-read with other parameter values than at the baseline: never gated
    uint64_t lastReads = 0;        // the last execute's signature (diagnostics, A/B)
    bool lastGated = false;        // the last execute's writes were dropped by the gate
    uint64_t lastExecuteNs = 0;    // the last execute's time (diagnostics, SK§7.4.5)
    int failures = 0;              // consecutive failed callbacks (SK§7.4.2)
    int slowFrames = 0;            // consecutive executes over the time limit (SK§7.4.5)
    bool suspended = false;
    uint64_t suspendedRevision = 0;
    std::string failMessage;       // CORE.fail of the running callback
    std::array<uint64_t, 4> rng{}; // xoshiro256** (SKA§4.1)
    uint64_t lastLogHash = 0, lastLogNs = 0;
    // PARM.set_saved_number (ABI 1.17, SKA§29): parameter index → the number a scene save writes
    // in place of the current value.
    QHash<int, double> savedNumbers;

private:
    void initValue(int i);
    void markChanged(int i);

    const ClassRecord *m_cls;
    std::vector<OBCValue> m_values;
    std::vector<QString> m_texts;
    std::vector<QByteArray> m_utf8;
    std::vector<uint8_t> m_present;
    std::vector<OBCNode> m_nodes;
    std::vector<uint32_t> m_nodeRev;
    std::array<std::vector<uint64_t>, 3> m_changed;
    OBCParamBlock m_block{};
    QHash<QString, double> m_extraNum;
    QHash<QString, QString> m_extraText;
    QHash<QString, std::array<float, 4>> m_extraColor;
};

} // namespace obc::pluginhost
