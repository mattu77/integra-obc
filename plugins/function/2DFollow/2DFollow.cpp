// The 2DFollow function plugin (specs/plugins/2dribbon.md, PRB§4), moved from
// the renderer (SKM§3.4): places its container on a 2DRibbon's curve. The
// ribbon's parameters are read through the host (SKA§6.5) with indices
// resolved once per ribbon class.
#include "2DFollowParams.h"

#include <RibbonCurve.h>

#include <array>
#include <string>
#include <LayoutKit.h>
#include <obc/math.hpp>

#include <algorithm>
#include <cmath>

using namespace obc::layout;
using namespace obc::plugins::P2DFollow;

namespace {

class Follow2D
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/2DFollow.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::P2DFollow::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const OBCNode ribbon = p.f(P_set_remote_container) != 0 ? ctx.containerParam(P_2DRibbon_cont) : ctx.parent(self);
        if (!ribbon.h)
            return OBC_OK;
        const OBCGeometryInfo info = ctx.geometryInfo(ribbon);
        if (obc::view(info.plugin_name) != "2DRibbon")
            return OBC_OK;
        const obc::Params values = ctx.geometryParams(ribbon);
        const obc::ribbon::RibbonCurve &curve = curveOf(info, values);
        if (!curve.valid())
            return OBC_OK;
        const int wrap = int(p.i(P_pos_wrap)); // Interpolate, Clamp, Repeat
        const int spans = curve.spans();
        std::array<double, 2> pt, t;
        double beyond = 0; // Interpolate: distance past an end, along its tangent
        if (int(p.i(P_progress_mode)) == 0) {
            double f = p.f(P_path_position) / 100.0;
            if (wrap == 2)
                f -= std::floor(f);
            else if (wrap == 1)
                f = std::clamp(f, 0.0, 1.0);
            else if (f > 1)
                beyond = (f - 1) * curve.length();
            else if (f < 0)
                beyond = f * curve.length();
            const double u = curve.paramAtFraction(f);
            pt = curve.point(u);
            t = curve.tangent(u);
        } else {
            // A 1-based control-point number (2 → the second point) [V].
            double u = p.f(P_path_position_control_points) - 1;
            if (wrap == 2)
                u -= std::floor(u / spans) * spans;
            else if (wrap == 1 || (u >= 0 && u <= spans))
                u = std::clamp(u, 0.0, double(spans));
            else {
                const double v = std::clamp(u, 0.0, double(spans));
                const double l = std::hypot(curve.point(v)[0] - curve.point(v + (u > spans ? -1 : 1))[0],
                                            curve.point(v)[1] - curve.point(v + (u > spans ? -1 : 1))[1]);
                beyond = (u - v) * l; // [I]: the span length per unit beyond the end
                u = v;
            }
            pt = curve.point(u);
            t = curve.tangent(u);
        }
        pt[0] += t[0] * beyond;
        pt[1] += t[1] * beyond;
        // Translation Offset: to the right-hand side of the direction of travel [V].
        const double off = p.f(P_perp_offset);
        OBCVec3 pos = ctx.position(self);
        pos.x = pt[0] + t[1] * off;
        pos.y = pt[1] - t[0] * off;
        ctx.setPosition(self, pos);
        // Keep Orientation adds the tangent's angle (30 on a straight path with
        // offset 30); off, the z rotation is the offset alone (0 on the wiggled
        // path) [V].
        OBCVec3 r = ctx.rotation(self);
        r.z = (p.f(P_set_rotation) != 0 ? obc::math::degrees(std::atan2(t[1], t[0])) : 0.0) + p.f(P_rotation_offset);
        ctx.setRotation(self, r);
        return OBC_OK;
    }

private:
    // The ribbon's curve, rebuilt only when its values changed (the same curve as a
    // rebuild every frame: it depends on the values alone).
    const obc::ribbon::RibbonCurve &curveOf(const OBCGeometryInfo &info, const obc::Params &values)
    {
        if (info.cls.h != m_class) {
            m_class = info.cls.h;
            m_indices = obc::ribbon::RibbonIndices();
            const OBCParamApi &parm = obc::Host::get().params();
            auto index = [&](const std::string &name) { return info.cls.h ? int(parm.param_index(info.cls, obc::str(name))) : -1; };
            m_indices.nofControlPoints = index("nofControlPoints");
            m_indices.periodic = index("periodic");
            m_indices.nofPolygons = index("nofPolygons");
            m_indices.constantWidth = index("constantWidth");
            for (int i = 1; i <= obc::ribbon::MaxPoints; ++i) {
                const std::string n = std::to_string(i);
                m_indices.x[size_t(i - 1)] = index("controlPointX_" + n);
                m_indices.y[size_t(i - 1)] = index("controlPointY_" + n);
                m_indices.w[size_t(i - 1)] = index("controlPointW_" + n);
            }
            m_instance = ~0ull;
        }
        const uint64_t revision = values.valid() ? values.revision() : 0;
        if (info.instance.h != m_instance || revision != m_revision || !values.valid()) {
            obc::ribbon::RibbonSource src;
            src.block = values.block();
            src.indices = &m_indices;
            m_curve = obc::ribbon::curveFromParams(src);
            m_instance = info.instance.h;
            m_revision = revision;
        }
        return m_curve;
    }

    uint64_t m_class = ~0ull, m_instance = ~0ull, m_revision = 0;
    obc::ribbon::RibbonIndices m_indices;
    obc::ribbon::RibbonCurve m_curve;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.2dfollow", OBC_VERSION(1, 0, 0), "2D Follow function (places its container on a 2D Ribbon)", Follow2D)
