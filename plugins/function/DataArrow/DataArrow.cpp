// DataArrow (specs/plugins/b4k.md PB4K§2): writes the Arrow geometry's Point1X / Point1Y (Point1),
// Point2X / Point2Y (Point2) or all four (Point1&2); Z is never touched. The slots start with the
// current values; the field's numbers fill them left to right (strtod prefix per token) up to the
// first token that is not a number or until they are full; then every slot (the unchanged ones too)
// is mapped posMin + (x − dataMin)·(posMax − posMin)/(dataMax − dataMin) and, with clamp, clamped to
// [posMin, posMax] as given [V]. Without an Arrow geometry nothing is written [I].
#include "DataArrowParams.h"

#include <DataKit.h>

#include <cmath>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataArrow;

namespace {

class DataArrow : public FieldReader<DataArrow>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false; // [I] a parameter change writes nothing

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataArrow.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataArrow::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        static const char *const names[4] = {"Point1X", "Point1Y", "Point2X", "Point2Y"};
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h)
            return;
        OBCGeometryInfo info = ctx.geometryInfo(t);
        if (info.source != OBC_GEOMETRY_PLUGIN || std::string_view(info.plugin_name.ptr, info.plugin_name.len) != "Arrow")
            return;
        const long format = p.i(P_Format);
        const size_t first = format == 1 ? 2 : 0, count = format == 2 ? 4 : 2;
        const obc::Params g = ctx.geometryParams(t);
        double slot[4] = {0, 0, 0, 0};
        int32_t index[4] = {-1, -1, -1, -1};
        for (size_t k = 0; k < count; ++k) {
            index[k] = ctx.paramIndex(info.cls, names[first + k]);
            if (index[k] < 0 || !g.valid())
                return;
            slot[k] = g.f(uint32_t(index[k]));
        }
        std::string_view rest = value;
        for (size_t k = 0; k < count; ++k) {
            while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.front())))
                rest.remove_prefix(1);
            const size_t end = std::min(rest.size(), rest.find_first_of(" \t\r\n"));
            std::string_view token = rest.substr(0, end);
            double x = 0;
            if (!nextNumber(token, &x) || !std::isfinite(x))
                break;
            slot[k] = x;
            if (!token.empty()) // `3x 4`: the number ends inside the token, the scan stops
                break;
            rest.remove_prefix(end);
        }
        const double dmin = p.f(P_dataMin), dmax = p.f(P_dataMax), vmin = p.f(P_posMin), vmax = p.f(P_posMax);
        for (size_t k = 0; k < count; ++k) {
            double v = dmax != dmin ? vmin + (slot[k] - dmin) * (vmax - vmin) / (dmax - dmin) : vmin;
            if (p.b(P_clamp)) {
                if (v < vmin)
                    v = vmin;
                if (v > vmax)
                    v = vmax;
            }
            setProperty(ctx, t, std::string("GEOM*") + names[first + k], general(v, 9));
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.dataarrow", OBC_VERSION(1, 0, 0), "DataArrow (data field to the points of an Arrow)", DataArrow)
