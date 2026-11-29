// DataObject (specs/plugins/b4k.md PB4K§10): binds a field of a `.dp` object type. The engine has no
// object types (`Type` lists `OBJECT TYPES NOT DEFINED`), so the field is registered as an empty
// structure (`F ={\n}` [V]) whose members never exist: `F={a=1;};`, `F/a=2;`, `F=5;` leave it empty
// [V]. `Type` takes only numbers (anything else is refused, `""` → 0) and reads 0 (no types); the
// hidden reader block is stored (PB4K§14). Object types are PB4K-Q1.
#include "DataObjectParams.h"

#include <DataKit.h>

#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataObject;

namespace {

class DataObject
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataObject.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataObject::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        rebind(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (!m_loaded)
            return;
        if (index == P_FieldName)
            rebind(ctx);
        else if (index == P_Type && ctx.params().i(P_Type) != 0)
            ctx.setParam(P_Type, 0); // no object types: the list has no entry past 0 [V]
    }

private:
    void rebind(obc::Context &ctx)
    {
        const std::string field = trim(ctx.params().str(P_FieldName));
        if (field == m_field)
            return;
        if (!m_field.empty())
            ctx.unregisterField(m_field);
        m_field = field;
        if (!m_field.empty())
            ctx.registerField(m_field, OBC_DATA_STRUCTURE);
    }

    bool m_loaded = false;
    std::string m_field;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataobject", OBC_VERSION(1, 0, 0), "DataObject (a data field of a .dp object type)", DataObject)
