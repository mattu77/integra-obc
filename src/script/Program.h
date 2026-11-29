// A compiled VizScript program and the state of its execution (runtime.md
// VR§2, VR§8): procedures over a resolved tree with slot-indexed variables,
// instances with their globals, the VM state (value stack, call depth,
// watchdog).
#pragma once

#include "Lexer.h"
#include "Types.h"
#include "Value.h"

#include <QByteArray>
#include <QHash>
#include <QList>

#include <memory>
#include <vector>

namespace obc::vs {

class Host;
class Instance;
struct Exec;
struct Block;
struct Code;
struct Stmt;

// The callbacks of VR§4.1 (the order of the container table, then the
// scene-only one).
enum class Callback : quint8 {
    OnInitParameters,
    OnInit,
    OnScenePreSave,
    OnScenePostSave,
    OnSceneClose,
    OnEnter,
    OnLeave,
    OnEnterSubContainer,
    OnLeaveSubContainer,
    OnExecPerField,
    OnExecAction,
    OnGuiStatus,
    OnParameterChanged,
    OnKeyDown,
    OnKeyUp,
    OnButtonDown6DOF,
    OnButtonUp6DOF,
    OnMove6DOF,
    OnMoveRelative6DOF,
    OnScale6DOF,
    OnMTHit,
    OnMTMenu,
    OnMTControlPZR2D,
    OnMTControlButton,
    OnMTControlInactive,
    OnTouchTrace,
    OnGesture,
    OnMouseMove,
    OnLButtonDown,
    OnLButtonUp,
    OnMButtonDown,
    OnMButtonUp,
    OnRButtonDown,
    OnRButtonUp,
    OnMouseWheel,
    OnSharedMemoryVariableChanged,
    OnSharedMemoryVariableDeleted,
    OnGeometryChanged,
    OnRequestStatusUpdate,
    OnPreview,
    OnEvent,
    OnRequest,
    OnResponse,
    OnPostLoad, // scene scripts only
    Count
};

struct ProcParam {
    QByteArray name;
    const Type *type = nullptr;
    bool byRef = true; // VL§10: ByRef by default
    int slot = 0;      // the parameter's slot (a Ref for ByRef parameters)
    int temp = -1;     // ByRef: the slot that holds a by-value argument
};

struct Proc {
    QByteArray name;
    bool isFunction = false;
    const Type *ret = nullptr;
    QList<ProcParam> params;
    int nSlots = 0;
    int retSlot = -1;
    Block *body = nullptr;
    const Code *code = nullptr; // the lowered body (Bytecode.h), owned by the program
    Pos pos;          // the Sub / Function keyword (FUNCTIONLOCATION, 0-based there)
    int index = 0;
};

struct GlobalVar {
    QByteArray name;
    const Type *type = nullptr;
};

class Program
{
public:
    Program() = default;
    Program(const Program &) = delete;
    Program &operator=(const Program &) = delete;
    ~Program();

    bool sceneScript = false;
    QByteArray selfName;              // $script_plugin_<n>
    std::vector<Proc *> procs;
    QHash<QByteArray, int> procIndex; // lower-case name
    std::vector<GlobalVar> globals;
    QHash<QByteArray, int> globalIndex;
    QHash<QByteArray, const Type *> structs;
    Proc *init = nullptr;             // global initializers and top-level statements (VL§4.3)
    int callbacks[int(Callback::Count)];
    int propertySites = 0;            // the bytecode's property slots (Instance::propertySlots)
    bool usesPerField() const { return callbacks[int(Callback::OnExecPerField)] >= 0; }

    // Ownership of the tree.
    template<typename T, typename... A>
    T *make(A &&...a)
    {
        auto p = std::make_unique<T>(std::forward<A>(a)...);
        T *r = p.get();
        m_nodes.push_back(std::move(p));
        return r;
    }
    struct NodeBase {
        virtual ~NodeBase() = default;
    };
    std::vector<std::unique_ptr<NodeBase>> m_nodes;
    std::vector<std::unique_ptr<Proc>> m_procs;
    std::vector<std::unique_ptr<Type>> m_types;
    std::vector<std::unique_ptr<StructDef>> m_structDefs;
};

// The abort of a running callback: the call-depth stop (VL§10) or the
// watchdog (VR§8.4). Caught at the instance's entry; the instance stops.
struct ScriptAbort {
    enum Reason { Depth, Watchdog };
    Reason reason = Depth;
    Instance *instance = nullptr;
    Pos pos;
};

// The VM: one per host, used by every instance (one thread).
struct Exec {
    Exec();
    std::vector<Value> stack;
    int top = 0;
    int depth = 0;                    // frames across instances (VL§10)
    static constexpr int MaxDepth = 200;
    qint64 deadlineNs = 0;            // 0: no watchdog
    int ticks = 0;
    Host *host = nullptr;
    void checkTime(Instance *inst, const Stmt *at);
    // The watchdog's clock (ns): a coarse monotonic clock (a few ms of
    // resolution, no system call even with an HPET clock source).
    static qint64 nowNs();
};

struct Frame {
    Exec *x = nullptr;
    Instance *inst = nullptr;
    Value *regs = nullptr;
    const Stmt *cur = nullptr;
    const void *discarded = nullptr; // the expression statement's expression (its value is not used)
    bool resultUnused = false;       // set for the built-in being called: its result is discarded
};

} // namespace obc::vs
