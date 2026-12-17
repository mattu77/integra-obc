// VizScript in the native backend (specs/script/runtime.md VR§11): the
// obcscript host bound to the runtime. It implements the object model over
// the live scenes (ScriptModel, object-model.md VO), runs the host's events
// at the native commands' moments (compile, load, save, close, animation,
// the per-field logic tick) and moves script state in and out of scene files
// (persistence.md VP).
#pragma once

#include "Interpreter.h"
#include "Runtime.h"

#include "script/Host.h"
#include "script/ScriptModel.h"

#include <QElapsedTimer>
#include <QHash>
#include <QSet>

#include <memory>
#include <utility>
#include <vector>

namespace obc::native {

class Commands;

class ScriptBridge final : public vs::ScriptModel, public ScriptHooks
{
public:
    explicit ScriptBridge(Interpreter &in);
    ~ScriptBridge() override;

    vs::Host &host() { return *m_host; }
    Interpreter &interpreter() { return m_in; }

    // The holder of a container script (k) or of the scene script (k null).
    vs::Holder &holder(Container *k, Scene &s);
    vs::Holder *existing(Handle owner) { return m_host->holder(owner); }
    // The holder's source (0702) and name (070D).
    QByteArray source(Container *k, Scene &s) const;
    vs::Status status(Handle owner);
    // The script plugin handle of a holder (SCRIPT REFRESH, $script_plugin_<n>).
    Handle pluginHandle(Container *k, Scene &s) const;

    // Scenes (VR§3, §4.4).
    void sceneCreated(Scene &s);  // SCENE NEW: the scene script runs the empty source
    void sceneLoaded(Scene &s);   // SCENE LOAD (VR§3.3)
    void sceneClosing(Scene &s);  // SCENE CLOSE: OnSceneClose, the instances go
    void sceneReloading(Scene &s); // SCENE RELOAD: the instances go without callbacks
    // VP§1, §2: the run flags, the "compiled" flags and 06B1 in a document
    // about to be saved (`root` is the stream root assembled for the save).
    void writeSaveState(Scene &s, codec::Element &root);
    bool savesContainerScripts(Scene &s);
    // The FILE parameter values of the scene's running scripts: the scene's
    // ExternalFileReferences unit lists them (sg.md VSG§4.1, a06).
    QStringList externalFiles(Scene &s);

    // The per-field logic tick (VR§6.1 step 4) for every shown scene.
    void tick();
    bool wantsTicks() const;
    // Measurements (gates A11, A13): the duration of every logic tick (VR§6.1
    // steps 1–6, measured by the backend's field timer) since the last take,
    // kept while `recordTicks` is on, and of the last load's script work.
    struct TickTime {
        qint64 total = 0, animation = 0, perField = 0; // ns: steps 1–6, steps 1–3, step 4
        qint64 cpu = 0;                                 // the thread's CPU time in the tick
    };
    void setRecordTicks(bool on) { m_recordTicks = on; }
    void addTickTime(qint64 ns, qint64 cpuNs = 0)
    {
        if (m_recordTicks)
            m_tickNs.append({ns, m_lastAnimationNs, m_lastPerFieldNs, cpuNs});
    }
    QList<TickTime> takeTickTimes() { return std::exchange(m_tickNs, {}); }
    qint64 lastLoadNs() const { return m_loadNs; }

    // Parameters of a container's script for the native channel code.
    ParameterInfo parameter(const Container &k, const QString &name) override;

    // ScriptHooks
    void containerGone(Handle container) override;
    bool parameterWritten(Container &k, const QByteArray &name, double value, Callback mode) override;
    void geometryChanged(Container &k, bool text) override;
    void channelCreated(Container &k, const QString &name) override;
    QString statusWord(Handle owner) override { return QString::fromLatin1(vs::statusWord(status(owner))); }

    // ScriptModel
    vs::Value get(vs::ObjRef o, const vs::MemberInfo *m) override;
    void set(vs::ObjRef o, const vs::MemberInfo *m, const vs::Value &v) override;
    vs::Value call(vs::ObjRef o, const vs::MemberInfo *m, vs::Value *args, int n) override;
    bool valid(vs::ObjRef o) override;
    qint64 vizId(vs::ObjRef o) override;
    bool getNumber(vs::ObjRef o, const vs::MemberInfo *m, double *out, vs::PropSlot &slot) override;
    bool setNumber(vs::ObjRef o, const vs::MemberInfo *m, double v, vs::PropSlot &slot) override;
    bool getObject(vs::ObjRef o, const vs::MemberInfo *m, vs::ObjRef *out, vs::PropSlot &slot) override;
    bool callFast(vs::ObjRef o, const vs::MemberInfo *m, vs::Value *args, int n, vs::Value *result, vs::PropSlot &slot) override;
    QByteArray sendCommand(const QByteArray &command, bool wantReply = true) override;
    QList<qint64> preorder(qint64 scene) override;
    quint64 treeRevision(qint64 scene) override;
    QByteArray describe(qint64 owner) override;
    void println(const vs::Instance &inst, const QByteArray &text) override;
    void engineCommand(const QByteArray &text) override;
    vs::ObjRef containerRef(qint64 handle) override;
    vs::ObjRef sceneRef(qint64 handle) override;
    QByteArray containerPath(qint64 container) override;
    qint64 containerByPath(qint64 scene, const QByteArray &path) override;

    // Handles of the singleton objects (System, VizCommunication) and their maps.
    static constexpr qint64 SystemHandle = -1, VizCommunicationHandle = -2;
    static constexpr qint64 SystemMap = -3, VizCommunicationMap = -4;

    // Class ids used by the object model.
    struct Classes {
        quint32 base, container, scene, position, rotation, scaling, center, alpha, geometry, text, plugin, script, shm, system, stage,
            director, channel, keyframe, viz, material, texture, key, expert, camera, light, image, phong, pbr, infoText, invisible;
    };
    const Classes &cls() const { return m_cls; }

    // The object model's implementations (ScriptObjects.cpp).
    using Getter = vs::Value (*)(ScriptBridge &, vs::ObjRef, const vs::MemberInfo *);
    using Setter = void (*)(ScriptBridge &, vs::ObjRef, const vs::MemberInfo *, const vs::Value &);
    using Method = vs::Value (*)(ScriptBridge &, vs::ObjRef, const vs::MemberInfo *, vs::Value *, int);
    Runtime &rt() { return m_in.runtime(); }
    // Runs a command as the script client and returns its reply text.
    QString run(const QString &command, bool *error = nullptr);
    // Geometry.Register(Text)ChangedCallback / UnregisterChangedCallback (VR§4.6) of the
    // running script on the geometry of `container`: kind 1 text, 2 changed, 0 unregister.
    void subscribeGeometry(Handle container, int kind);

private:
    void registerMembers(); // ScriptObjects.cpp

    Interpreter &m_in;
    std::unique_ptr<vs::Host> m_host;
    ClientContext m_client;
    Classes m_cls{};
    std::vector<Getter> m_get;
    std::vector<Setter> m_set;
    std::vector<Method> m_call;
    // Members with a direct property slot (ScriptModel::getNumber / setNumber):
    // the transformation vector (0 position … 3 center) or 4 = alpha, and the component.
    struct NumericMember {
        qint8 kind = -1, component = 0;
    };
    std::vector<NumericMember> m_numeric;
    // getObject: Container.Position … Center 0 … 3, Container.Alpha 4, Container.Geometry 5,
    // Geometry.PluginInstance 6, Base.Scene 7, Scene.Map 8; −1 none.
    std::vector<qint8> m_partMember;
    std::vector<bool> m_setParameterNumber; // PluginInstance / Geometry .SetParameterDouble / Int / Bool
    Container *slotContainer(vs::ObjRef o, vs::PropSlot &slot);
    // OnGeometryChanged subscriptions (VR§4.6), in registration order: the subscriber, the
    // container whose geometry it watches and that geometry's handle (a GEOM SET ends it).
    struct GeometrySubscription {
        std::weak_ptr<vs::Instance> instance;
        Handle container = 0, geometry = 0;
        bool text = false, changed = false;
    };
    QList<GeometrySubscription> m_geometrySubscriptions;
    void stubUsed(const vs::MemberInfo *m) { m_host->stubUsed(m); }
    QSet<QString> m_refused;   // sandbox notes, once per member (VR§10)
    // SendCommand (VR§7): the split location and verb per command prefix
    // ("#123*TRANSFORMATION*SCALING SET "), so a script's repeated command is
    // parsed once; the arguments are split per call.
    struct CommandPrefix {
        std::shared_ptr<const ParsedCommand> parsed;
        // Resolved: #<h>*TRANSFORMATION*<V>[*<axis>] SET / SET_RELATIVE (Commands::transformationSet).
        bool transform = false;
        Handle handle = 0;
        int member = 0, axis = -1;
        bool relative = false;
    };
    QHash<QByteArray, CommandPrefix> m_commandPrefixes;
    qint64 m_tickField = -1;   // the output field of the running logic tick, else -1
    bool m_recordTicks = false;
    QList<TickTime> m_tickNs;
    qint64 m_lastAnimationNs = 0, m_lastPerFieldNs = 0;
    qint64 m_loadNs = 0;
    friend struct ObjectModel;
};

} // namespace obc::native
