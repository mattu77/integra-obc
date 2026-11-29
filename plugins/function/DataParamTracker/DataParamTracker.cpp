// DataParamTracker (specs/plugins/b4k.md PB4K§5): a render-time writer. In every frame pass it writes
// the GET text of the tracked parameter to its field (registered at load, " " until the first render;
// a change shows after the next render [V]): Geometry — a parameter of the geometry plugin by its
// declared name (FLOAT as "%f": `42.000000`), `text` of a V3 classic text; Function — parameter
// `paramName` of the container's function `functionName` (Omo `vis_con` → `2`); Alpha — the
// container's alpha value when it has an Alpha function [I: never measured with one]. The container
// is its own or the IsOther one (PARENT … REMOTE). An unknown parameter / function, an upper-case
// command-language name (`TEXT`), a V4 text (no name tracked it, PB4K-Q8) and Alpha without an Alpha
// function leave the field as it is [V]. `alwaysUpdate` 0 writes only a changed value [I: behaved like
// 1 in the measured cases]; the object container (`useObjContainer` …) is stored, not used (PB4K-Q1).
#include "DataParamTrackerParams.h"

#include <DataKit.h>

#include <optional>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataParamTracker;

namespace {

class DataParamTracker
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataParamTracker.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataParamTracker::params(); }

    void onLoad(obc::Context &ctx)
    {
        m_loaded = true;
        rebind(ctx);
    }
    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (m_loaded && index == P_FieldName)
            rebind(ctx);
    }

    OBCResult execute(obc::Context &ctx)
    {
        if (m_field.empty())
            return OBC_OK;
        const std::optional<std::string> v = tracked(ctx);
        if (!v || (!ctx.params().b(P_alwaysUpdate) && m_last && *m_last == *v))
            return OBC_OK;
        m_last = v;
        ctx.setField(m_field, *v);
        return OBC_OK;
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
        m_last.reset();
        if (!m_field.empty())
            ctx.registerField(m_field);
    }

    static std::string format(const obc::Params &p, uint32_t type, uint32_t i)
    {
        switch (type) {
        case OBC_PARAM_FLOAT:
        case OBC_PARAM_SLIDER_FLOAT: return fixed(p.f(i), 6);
        case OBC_PARAM_COLOR: {
            const OBCColor c = p.color(i);
            return fixed(c.r, 6) + " " + fixed(c.g, 6) + " " + fixed(c.b, 6) + " " + fixed(c.a, 6);
        }
        case OBC_PARAM_STRING:
        case OBC_PARAM_TEXT:
        case OBC_PARAM_IMAGE:
        case OBC_PARAM_CONTAINER:
        case OBC_PARAM_FONT:
        case OBC_PARAM_FILE:
        case OBC_PARAM_STORED_FILE:
        case OBC_PARAM_STORED_FONT: return std::string(p.str(i));
        default: return std::to_string(p.i(i));
        }
    }

    // A parameter of class `cls` by its declared name (case-sensitive), from the block `block`.
    static std::optional<std::string> param(const obc::Context &ctx, OBCClass cls, const obc::Params &block, const std::string &name)
    {
        if (!cls.h || !block.valid() || name.empty())
            return std::nullopt;
        const int32_t i = ctx.paramIndex(cls, name);
        if (i < 0)
            return std::nullopt;
        return format(block, ctx.paramType(cls, uint32_t(i)), uint32_t(i));
    }

    std::optional<std::string> tracked(const obc::Context &ctx) const
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h)
            return std::nullopt;
        const std::string name = trim(p.str(P_paramName));
        switch (p.i(P_paramType)) {
        case 0: {
            const OBCGeometryInfo g = ctx.geometryInfo(t);
            if (g.source == OBC_GEOMETRY_CLASSIC_TEXT)
                return name == "text" ? std::optional<std::string>(std::string(ctx.text(t))) : std::nullopt;
            if (g.source != OBC_GEOMETRY_PLUGIN)
                return std::nullopt; // a V4 text and the built-in kinds: nothing tracked [V, PB4K-Q8]
            return param(ctx, g.cls, ctx.geometryParams(t), name);
        }
        case 1: {
            const std::string fn = trim(p.str(P_functionName));
            if (fn.empty())
                return std::nullopt;
            const OBCInstance f = ctx.functionInstance(t, fn);
            if (!f.h)
                return std::nullopt;
            return param(ctx, ctx.findClass(OBC_KIND_CONTAINER_FUNCTION, fn), ctx.paramsOf(f), name);
        }
        default: {
            const OBCTransform tr = ctx.transform(t, OBC_TF_ALPHA);
            if (!tr.alpha_on)
                return std::nullopt; // no Alpha function [V]
            return fixed(tr.alpha * 100.0, 6);
        }
        }
    }

    bool m_loaded = false;
    std::string m_field;
    std::optional<std::string> m_last;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataparamtracker", OBC_VERSION(1, 0, 0), "DataParamTracker (a parameter's value into a data field at render)", DataParamTracker)
