// A minimal ScriptModel for the obcscript unit tests: one scene with flat
// containers that have a name, the scene map and SendCommand echo. The real
// object model is tested through the native backend (tst_script_probes).
#pragma once

#include "script/Host.h"
#include "script/ScriptModel.h"

#include <QHash>
#include <QStringList>

class FakeScriptModel : public obc::vs::ScriptModel
{
public:
    qint64 scene = 1000;
    QList<qint64> containers;
    QHash<qint64, QByteArray> names;
    QStringList printed;
    QStringList commands;

    qint64 addContainer()
    {
        const qint64 h = 2000 + containers.size();
        containers << h;
        names.insert(h, "noname");
        return h;
    }

    obc::vs::Value get(obc::vs::ObjRef o, const obc::vs::MemberInfo *m) override
    {
        const auto &t = obc::vs::Types::instance();
        if (m->name == "Scene")
            return obc::vs::Value::fromObject(sceneRef(scene));
        if (m->name == "Map")
            return obc::vs::Value::fromObject({o.handle == scene ? scene : -1, t.cls("SharedMemory")->id});
        if (m->name == "Name")
            return obc::vs::Value::fromString(names.value(o.handle));
        return obc::vs::defaultValue(m->type);
    }
    void set(obc::vs::ObjRef o, const obc::vs::MemberInfo *m, const obc::vs::Value &v) override
    {
        if (m->name == "Name")
            names.insert(o.handle, v.str());
    }
    obc::vs::Value call(obc::vs::ObjRef, const obc::vs::MemberInfo *m, obc::vs::Value *, int) override
    {
        return obc::vs::defaultValue(m->type);
    }
    bool valid(obc::vs::ObjRef o) override { return o.handle == scene || containers.contains(o.handle); }
    QByteArray sendCommand(const QByteArray &command, bool = true) override
    {
        commands << QString::fromUtf8(command);
        return "ok";
    }
    QList<qint64> preorder(qint64) override { return containers; }
    QByteArray describe(qint64 owner) override { return QByteArray::number(owner); }
    void println(const obc::vs::Instance &, const QByteArray &text) override { printed << QString::fromUtf8(text); }
    obc::vs::ObjRef containerRef(qint64 h) override { return {h, obc::vs::Types::instance().cls("Container")->id}; }
    obc::vs::ObjRef sceneRef(qint64 h) override { return {h, obc::vs::Types::instance().cls("Scene")->id}; }
    QByteArray containerPath(qint64 c) override { return "CONTAINER|T0/" + QByteArray::number(containers.indexOf(c) + 1); }
    qint64 containerByPath(qint64, const QByteArray &path) override
    {
        const int i = path.mid(path.lastIndexOf('/') + 1).toInt() - 1;
        return i >= 0 && i < containers.size() ? containers[i] : 0;
    }
};
