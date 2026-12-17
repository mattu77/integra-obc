// The engine side of the object model (object-model.md VO§1, runtime.md
// VR§11): obcscript reaches the live scene only through this interface. The
// native backend implements it over its runtime; tests implement it over a
// fake. Members arrive as resolved binding entries (MemberInfo::id), so an
// implementation dispatches on an integer, never on names.
#pragma once

#include "Types.h"
#include "Value.h"

#include <QByteArray>
#include <QList>

namespace obc::vs {

class Instance;

// A property access site's cache for the fast numeric paths (the model's
// "direct property slot", runtime.md VR§8.1): what the model resolved for the
// last object at this site. Opaque to the VM.
struct PropSlot {
    qint64 handle = 0;
    void *target = nullptr;
    quint64 tag = 0;
};

class ScriptModel
{
public:
    virtual ~ScriptModel() = default;

    // Properties and methods of engine objects. `o` is never Null here (the
    // VM answers Null access itself, VL§9.2). Out parameters arrive as Refs.
    virtual Value get(ObjRef o, const MemberInfo *m) = 0;
    virtual void set(ObjRef o, const MemberInfo *m, const Value &v) = 0;
    virtual Value call(ObjRef o, const MemberInfo *m, Value *args, int n) = 0;
    // The handle still names an object of that class.
    virtual bool valid(ObjRef o) = 0;
    // Base.VizId: the handle the command language names the object by (a view object such as a
    // container's Geometry may differ from the handle it is reached through).
    virtual qint64 vizId(ObjRef o) { return o.handle; }
    // Fast paths for numeric properties (Position.x, Alpha.Value, …): the
    // same effect as get / set with a Double, without Values and dispatch;
    // false when the member has none (the VM then calls get / set).
    virtual bool getNumber(ObjRef o, const MemberInfo *m, double *out, PropSlot &slot)
    {
        Q_UNUSED(o);
        Q_UNUSED(m);
        Q_UNUSED(out);
        Q_UNUSED(slot);
        return false;
    }
    // The same for object-valued properties that name a part of the object
    // (Container.Position, Container.Alpha, …).
    virtual bool getObject(ObjRef o, const MemberInfo *m, ObjRef *out, PropSlot &slot)
    {
        Q_UNUSED(o);
        Q_UNUSED(m);
        Q_UNUSED(out);
        Q_UNUSED(slot);
        return false;
    }
    // A method call with a fast path (PluginInstance.SetParameterDouble, …):
    // false when there is none or these arguments need the general call.
    virtual bool callFast(ObjRef o, const MemberInfo *m, Value *args, int n, Value *result, PropSlot &slot)
    {
        Q_UNUSED(o);
        Q_UNUSED(m);
        Q_UNUSED(args);
        Q_UNUSED(n);
        Q_UNUSED(result);
        Q_UNUSED(slot);
        return false;
    }
    virtual bool setNumber(ObjRef o, const MemberInfo *m, double v, PropSlot &slot)
    {
        Q_UNUSED(o);
        Q_UNUSED(m);
        Q_UNUSED(v);
        Q_UNUSED(slot);
        return false;
    }

    // VR§7: a command through the command interpreter (client "script");
    // the reply text, "ERROR <…> : …" for errors.
    // `wantReply` false: the script discards the reply (the command still runs).
    virtual QByteArray sendCommand(const QByteArray &command, bool wantReply = true) = 0;

    // An unsolicited "0 COMMAND <text>" to every client (the script GUI
    // refresh requests PLUGIN_EDITOR RECOMPUTE[_PARAMETER], sg.md VSG§2.1).
    virtual void engineCommand(const QByteArray &text) { Q_UNUSED(text); }

    // The containers of a scene in tree pre-order (handles).
    virtual QList<qint64> preorder(qint64 scene) = 0;
    // A value that changes whenever that order may have changed (0: unknown,
    // the host then asks preorder every time).
    virtual quint64 treeRevision(qint64 scene)
    {
        Q_UNUSED(scene);
        return 0;
    }
    // A container's location for messages and Println: "<scene>/<path>".
    virtual QByteArray describe(qint64 owner) = 0;
    // Println (VR§11): the log category obc.script and the Script Editor.
    virtual void println(const Instance &inst, const QByteArray &text) = 0;

    // The object a script holder belongs to as the class it is seen as.
    virtual ObjRef containerRef(qint64 handle) = 0;
    virtual ObjRef sceneRef(qint64 handle) = 0;

    // Parameters of type CONTAINER: the stored form "CONTAINER|T0/<path>"
    // and back (persistence.md VP§2.2).
    virtual QByteArray containerPath(qint64 container) = 0;
    virtual qint64 containerByPath(qint64 scene, const QByteArray &path) = 0;
};

} // namespace obc::vs
