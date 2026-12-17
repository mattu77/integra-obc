// The VizScript host (runtime.md VR§1–§7, VR§11): script holders and their
// instances, compile and run orders, callback dispatch, parameters, shared
// memory maps, INVOKE, the static tables. One Host serves one model (the
// native runtime); everything runs on one thread (the interpreter thread).
#pragma once

#include "Program.h"
#include "ScriptModel.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QLoggingCategory>
#include <QMap>
#include <QSet>
#include <QStringList>

#include <functional>
#include <memory>

namespace obc::vs {

Q_DECLARE_LOGGING_CATEGORY(lcScript)

class Host;
class Instance;

// A compile result (VL§11.1).
struct CompileResult {
    bool ok = true;
    int line0 = 0, col0 = 0;     // 0-based
    QByteArray message;
    bool positioned = true;      // "multiple definitions" has no (l/c) suffix
    // COMPILESTATUS: "<l0> <c0> {OK}" / "<l0> <c0> {Error: <m> (<l1>/<c1>)}".
    QByteArray statusText() const;
    // COMPILESCRIPT: "<l0> <c0> {<m>}".
    QByteArray checkText() const;
};

enum class Status { Editing, Running, Error };
QByteArray statusWord(Status s); // EDITING / RUNNING / RUN_TIME_ERROR

// A registered parameter (VR§5.1, sg.md VSG§1) and its value.
struct Parameter {
    // The registration kinds of VSG§1.1, in the reference's order.
    enum Kind {
        Int, Float, String, Bool, Color, Container, Text, Image, List, DropDown, HList, SliderInt, SliderFloat,
        Label, Radio, Separator, Spacer, File, Dir, PushButton, Info
    };
    Kind kind = Int;
    QByteArray name, label;
    // Int kinds (Int, SliderInt, the index kinds): Int; Float kinds: Double
    // (an f32); Bool; Color; Container: Object; the text kinds: String.
    Value value;
    // The descriptor's variable part: as registered (PARAMETER) and as the
    // UpdateGui* calls changed it (DYNAMIC_PARAMETER, the inline DATA form).
    struct Range {
        Value def;
        double min = 0, max = 0;
        QList<QByteArray> entries;
    };
    Range reg, cur;
    bool dynamic = false;       // cur differs from reg (VSG§2.1)
    int width = 0, height = 0, maxLength = 0, buttonId = 0, pixels = 0;
    QByteArray charset, separator, filePath, fileName, filter;
    bool hidden = false;        // SetHideParameter (VSG§1.3)
    bool animatable = true;     // SetAnimateParameter (VSG§1.4)
    // GUI flags (VSG§2.1): DATA order { value ENABLED SHOW UPDATE }.
    bool show = true, enabled = true, update = true;
    bool animatedFresh = false; // a channel was just created (VR§5.3)
    int storedType() const;     // S§8.5 type number (VSG§4.1)
    bool hasValue() const { return kind != PushButton && kind != Separator && kind != Spacer && kind != Info; }
    bool isIndex() const { return kind == List || kind == DropDown || kind == HList || kind == Radio; }
    bool isInt() const { return kind == Int || kind == SliderInt || isIndex(); }
    bool isFloat() const { return kind == Float || kind == SliderFloat; }
    bool isText() const
    {
        return kind == String || kind == Text || kind == Image || kind == Label || kind == File || kind == Dir;
    }
    // Animatable kinds of VSG§1.4 (the channel class follows the value type).
    bool canAnimate() const { return animatable && (isFloat() || kind == Int || kind == SliderInt || kind == Radio || kind == Bool || kind == Color); }
};

// The values a scene file stores for one running script (persistence.md VP§2).
struct StoredParameter {
    QByteArray name;
    int type = 0;     // S§8.5
    QByteArray text;  // strings, CONTAINER|… paths
    qint64 integer = 0;
    double real = 0;
    std::array<quint8, 4> color{};
};

struct Holder {
    qint64 owner = 0;        // container or scene handle
    qint64 scene = 0;
    bool sceneScript = false;
    qint64 plugin = 0;       // the holder's script plugin handle (SCRIPT REFRESH, $script_plugin_<n>)
    int order = 0;           // creation order (COMPILE_ALL, VR§3.2)
    Status status = Status::Editing;
    CompileResult last;      // the last compile (COMPILESTATUS)
    bool compiled = false;   // compiled by a command since creation or load (070A)
    bool entry = true;       // a loaded running holder had its 06B1 entry (some stored scenes lack it)
    QByteArray goodSource;   // the last successfully compiled source (CANCEL)
    std::shared_ptr<Instance> instance;
};

class Instance
{
public:
    Host *host = nullptr;
    Holder *holder = nullptr;
    std::shared_ptr<const Program> program;
    std::vector<Value> globals;
    ObjRef self;
    qint64 scene = 0;
    bool alive = true;
    bool registering = false; // inside OnInitParameters
    QList<Parameter> params;  // registration order, `info` last (VSG§1.1)
    QByteArray lastRegistered; // SetHideParameter / SetAnimateParameter act on it
    // Script-plugin metadata (VR§9).
    QByteArray pluginName, pluginFolder, pluginDisplayName;
    int pluginType = 0;

    Parameter *param(const QByteArray &name);
    // The bytecode's property slots of this instance (Program::propertySites):
    // the program is shared by holders with the same source, the slots are not.
    std::vector<PropSlot> propertySlots;
};

// One shared-memory map (VR§4.5).
struct SharedMap {
    QMap<QByteArray, Value> values;
    struct Subscriber {
        std::weak_ptr<Instance> instance;
        QByteArray key; // empty: every key
    };
    QList<Subscriber> subscribers;
};

class Host
{
public:
    explicit Host(ScriptModel *model);
    ~Host();

    ScriptModel *model() const { return m_model; }
    Exec &exec() { return *m_exec; }

    // Holders.
    Holder *holder(qint64 owner);
    Holder &ensureHolder(qint64 owner, qint64 scene, bool sceneScript, qint64 plugin);
    void destroyHolder(qint64 owner); // the instance goes without callbacks (VS-SC36)
    QList<Holder *> holdersOf(qint64 scene);

    // Compile and run (VR§3.1); the result is also stored in the holder.
    CompileResult compile(Holder &h, const QByteArray &source);
    // COMPILESCRIPT and the editor-support rows: compile without running.
    CompileResult check(const Holder &h, const QByteArray &source);
    std::shared_ptr<const Program> parse(const Holder &h, const QByteArray &source, CompileResult *result);
    void stop(Holder &h);                  // STOP; the scene script stops its scene's container scripts
    void cancel(Holder &h);                // CANCEL (VR§1)
    // CONTAINERSCRIPTS COMPILE_ALL / STOP_ALL; `changed` gets every holder whose state changed.
    void compileAll(qint64 scene, const std::function<QByteArray(qint64 owner)> &source, QList<Holder *> *changed = nullptr);
    void stopAll(qint64 scene, QList<Holder *> *changed = nullptr);

    // Scene load (VR§3.3).
    struct Stored {
        qint64 owner = 0;
        bool sceneScript = false;
        qint64 plugin = 0;
        QByteArray source;
        bool running = false;
        bool edited = false;
        QList<StoredParameter> params;
        bool hasEntry = false; // a 06B1 entry was found
    };
    void loadScene(qint64 scene, const QList<Stored> &scripts);
    // Events.
    void sceneSaving(qint64 scene, bool post);
    void sceneClosing(qint64 scene); // OnSceneClose, then every holder and the scene map go
    void tick(qint64 scene);         // OnExecPerField (VR§6.1 step 4)
    bool hasPerField(qint64 scene) const;
    bool hasRunning(qint64 scene) const; // a live instance with OnExecPerField or parameters (which may be animated)

    // Parameters (VR§5, VSG§1–§3).
    QByteArray parameterText(Holder &h, const QByteArray &name, bool *found);
    // SET (VSG§1.2): parses, clamps, stores, calls OnParameterChanged (changed
    // only, with the LIST/HLIST/IMAGE exceptions), then OnGuiStatus.
    enum class SetResult { Ok, InvalidCommand, InternalError };
    SetResult setParameter(Holder &h, const QByteArray &name, const QByteArray &arg);
    // PluginInstance.SetParameter* (VSG§1.5): no clamping, STRING truncated,
    // nested OnParameterChanged when the value changed. False: no such parameter.
    bool setParameterValue(Instance &inst, const QByteArray &name, const Value &v);
    // GetParameter* (VSG§1.5) with the engine's type-mismatch results.
    Value getParameterValue(Instance &inst, const QByteArray &name, const Type *type);
    // INVOKE of a push button from the GUI: OnGuiStatus, OnExecAction, OnGuiStatus.
    bool pushButton(Holder &h, const QByteArray &name);
    // PluginInstance.PushButton: OnExecAction only (nested).
    bool pushButtonNested(Instance &inst, const QByteArray &name);
    // OnGuiStatus (VSG§3.5): DATA reads and RECOMPUTE_STATUS.
    void guiStatus(Holder &h);
    QByteArray parameterDescriptors(Holder &h, bool dynamic = false); // PLUGIN*PARAMETER / INSTANCE*DYNAMIC_PARAMETER
    QByteArray parameterValues(Holder &h, bool escaped = true);       // INSTANCE*DATA GET_WITH_ESCAPED_CHARS / GET
    QByteArray infoText(Holder &h, bool *found);                      // INSTANCE*INFO_TEXT GET
    // The DATA entry of one parameter (RECOMPUTE_PARAMETER broadcasts).
    static QByteArray dataEntry(const Parameter &p, bool escaped = true);
    // Runtime GUI calls (VSG§2): no effect inside OnInitParameters.
    void guiCall(Instance &inst, const QByteArray &call, const QByteArray &name, const QList<Value> &args);
    QList<StoredParameter> storedParameters(Holder &h);
    // The block a save writes for `h` (VSG§4.2): when the holder's source was
    // edited after the running compile, the new source's registrations with
    // the running values where name and stored type match.
    QList<StoredParameter> storedParametersFor(Holder &h, const QByteArray &source);
    // Animation (VR§5.3): a channel of parameter `name` was created / the
    // evaluator wrote new values; then the change callbacks.
    void channelCreated(Holder &h, const QByteArray &name);
    // One written value (VR§5.3, §5.4): stored, then OnParameterChanged when it changed (or the
    // channel is new) for IfChanged, always for Always, never for Never. True: a callback ran.
    enum class Notify { IfChanged, Always, Never };
    bool animatedValue(qint64 owner, const QByteArray &name, double value, Notify notify);

    // INVOKE (VC§3): the formatted return value, or an error.
    bool invoke(Holder &h, const QByteArray &proc, const QList<QByteArray> &args, QByteArray *reply);

    // Shared memory (VR§4.5): maps by handle (a scene's handle, or the
    // model's handles for System.Map / VizCommunication.Map).
    SharedMap &map(qint64 handle) { return m_maps[handle]; }
    bool hasMap(qint64 handle) const { return m_maps.contains(handle); }
    Value mapGet(qint64 handle, const QByteArray &key) const;
    void mapSet(qint64 handle, const QByteArray &key, const Value &v, bool notify = true);
    bool mapDelete(qint64 handle, const QByteArray &key);
    void mapClear(qint64 handle);
    void mapSubscribe(qint64 handle, const std::shared_ptr<Instance> &inst, const QByteArray &key, bool on);
    void dropMap(qint64 handle) { m_maps.remove(handle); }

    // Editor support (VC§2).
    static QByteArray keywords();
    static QByteArray symbols();
    QByteArray functionsText(const Holder &h, const QByteArray &source, bool functionsGet); // GETFUNCTIONS / FUNCTIONS GET
    QByteArray callbacksText(const Holder &h, const QByteArray &source);                      // GETCALLBACKS
    static QByteArray callbacksGetText(bool sceneScript);                                     // CALLBACKS GET
    QByteArray dataText(const Holder &h, const QByteArray &source, const QByteArray &name);  // DATA GET
    QByteArray functionLocation(const Holder &h, const QByteArray &source, const QByteArray &name);

    // The VM's entry points (callbacks, INVOKE, dynamic calls).
    Value call(Instance &inst, const Proc *proc, const QList<Value> &args, bool *aborted = nullptr);
    bool callback(Instance &inst, Callback cb, const QList<Value> &args = {});
    // x.Script.Proc(args) and Scene.<member> (VL§9.3).
    Value dynamicCall(Instance &caller, ObjRef target, const QByteArray &lowerName, QList<Value> args);
    Instance *sceneInstance(qint64 scene);
    // The instance whose code runs now (the innermost entry through call()), else null.
    Instance *current() const { return m_current; }
    // A member without an implementation (a T3 stub, VO§1) was used: logged at info level once
    // per member and script (`inst`: the calling one, else current()).
    void stubUsed(const MemberInfo *m, const Instance *inst = nullptr);
    Instance *instanceOf(qint64 owner);
    void println(const Instance &inst, const QByteArray &text) { m_model->println(inst, text); }

    // Watchdog (VR§8.4): 0 disables.
    void setWatchdogMs(int ms) { m_watchdogMs = ms; }
    // Called when an instance stopped by itself (call depth, watchdog): the
    // backend refreshes the editor (tree icon, broadcasts).
    std::function<void(Holder &)> onStopped;

    // Callback names and signatures of the two tables.
    static const QList<QPair<QByteArray, QByteArray>> &callbackTable(bool sceneScript);

private:
    void initialise(Holder &h, std::shared_ptr<const Program> program); // VR§3.1 steps 1–2
    void finishInit(Instance &inst, const QList<StoredParameter> *stored); // steps 3–5
    void destroyInstance(Holder &h);
    void notifyMap(qint64 handle, const QByteArray &key, bool deleted);
    void changed(Instance &inst, const QByteArray &name);
    static QList<StoredParameter> stored(const QList<Parameter> &params, ScriptModel *model);
    void stopAborted(Instance *inst, const ScriptAbort &a, const QByteArray &callback);
    QList<Holder *> containerHoldersInTree(qint64 scene);

    ScriptModel *m_model;
    std::unique_ptr<Exec> m_exec;
    QHash<qint64, Holder *> m_holders;
    std::vector<std::unique_ptr<Holder>> m_holderStore;
    QHash<qint64, SharedMap> m_maps;
    struct CachedProgram {
        std::weak_ptr<const Program> program;
        std::weak_ptr<const Program> sceneProgram; // what Scene.<member> resolved against
        bool hadScene = false;
    };
    QHash<QByteArray, CachedProgram> m_programs; // by kind + source
    // containerHoldersInTree per scene while the tree and the holder set stay.
    struct TreeOrder {
        quint64 revision = 0, holders = 0;
        QList<Holder *> list;
    };
    QHash<qint64, TreeOrder> m_treeOrders;
    quint64 m_holdersGeneration = 1;
    int m_nextOrder = 0;
    Instance *m_current = nullptr;
    QSet<QPair<qint64, int>> m_stubsLogged;
    int m_watchdogMs = 250;
};

} // namespace obc::vs
