// CFx2DFollow (specs/plugins/b4c.md PB4C§8): the active children of its container follow the
// spline of the parent 2DRibbon (PRB§3) at draw time. With L the path length, follower i sits at the
// arc length s_i = L·pathPosition/100 + Σ_{j<i}(w_j + kerning) (Relative; w_j the stored box width)
// or s_i = L·i/N (Absolute) [V]; its box centre is placed on the path, its own x / y ignored; the
// wrap applies to the path position (Interpolate continues along the end tangent, Clamp stops,
// Repeat wraps) [V]; `m_fScale` scales the follower, `m_nAlign` turns it to the tangent,
// `m_fTranslationOffset` moves it along the left-hand normal, `m_fRotation` turns it about the
// tangent, `m_nMirror` runs the path backwards from the start [V]. Nothing is stored (PB4C§0).
#include "CFx2DFollowParams.h"

#include <ContainerFxKit.h>
#include <RibbonCurve.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

using namespace obc::plugins::CFx2DFollow;
namespace cfx = obc::cfx;

namespace {

class CFx2DFollow
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFx2DFollow.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFx2DFollow::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        m_fx.clear();
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const OBCNode ribbon = ctx.parent(self);
        if (!ribbon.h)
            return OBC_OK;
        const OBCGeometryInfo info = ctx.geometryInfo(ribbon);
        if (obc::view(info.plugin_name) != "2DRibbon")
            return OBC_OK;
        const obc::Params values = ctx.geometryParams(ribbon);
        const obc::ribbon::RibbonCurve &curve = curveOf(info, values);
        if (!curve.valid())
            return OBC_OK;
        const obc::Params p = ctx.params();
        const std::vector<cfx::Child> kids = cfx::children(ctx, self, 0, 0); // tree order [V]
        if (kids.empty())
            return OBC_OK;
        const double L = curve.length();
        const bool absolute = p.i(P_m_nPositioning) == 1, align = p.b(P_m_nAlign), mirror = p.b(P_m_nMirror);
        const int wrap = int(p.i(P_m_nPathPositionWrap));
        double pp = p.f(P_m_fPathPosition) / 100.0;
        if (wrap == 1)
            pp = std::clamp(pp, 0.0, 1.0);
        else if (wrap == 2)
            pp -= std::floor(pp);
        const double kerning = p.f(P_m_fKerningScale), scale = p.f(P_m_fScale), offset = p.f(P_m_fTranslationOffset), roll = p.f(P_m_fRotation);
        double s = L * pp;
        for (size_t i = 0; i < kids.size(); ++i) {
            const cfx::Child &c = kids[i];
            const double w = c.box.valid ? c.box.max[0] - c.box.min[0] : 0.0;
            const double si = absolute ? L * double(i) / double(kids.size()) : (mirror ? -s : s);
            if (!absolute)
                s += w + kerning;
            // The point and tangent at the arc length (beyond the ends: along the end tangents).
            const double f = L > 0 ? si / L : 0;
            const double u = curve.paramAtFraction(std::clamp(f, 0.0, 1.0));
            std::array<double, 2> pt = curve.point(u), t = curve.tangent(u);
            const double beyond = f > 1 ? (f - 1) * L : f < 0 ? f * L : 0;
            pt[0] += t[0] * beyond;
            pt[1] += t[1] * beyond;
            const cfx::Vec3 D{pt[0] - t[1] * offset, pt[1] + t[0] * offset, c.position.z}; // left-hand normal (+y on a +x path)
            // The child's drawn box centre (its own transformation without the CENTER property).
            const cfx::Vec3 bc = cfx::anchorPoint(1, 1, c.box);
            const cfx::Mat4 own = cfx::Mat4::translation(c.position) * cfx::rotationXYZ(c.rotation) * cfx::Mat4::scaling(c.scaling);
            const cfx::Vec3 C = own.mapPoint(bc);
            cfx::ChildFx &fx = m_fx.add(c.node.h);
            const double angle = align ? obc::math::degrees(std::atan2(t[1], t[0])) : 0.0;
            fx.before = cfx::Mat4::translation(D) * cfx::Mat4::rotationZ(angle) * cfx::Mat4::rotationX(roll) * cfx::Mat4::translation({-C.x, -C.y, -C.z});
            fx.hasBefore = true;
            if (scale != 1) {
                fx.after = cfx::aboutPivot(bc, cfx::Mat4::scaling({scale, scale, scale}));
                fx.hasAfter = true;
            }
        }
        return OBC_OK;
    }

    void adjustMatrix(obc::Context &ctx, OBCNode owner, OBCMat4 &local) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustMatrix(owner, local);
    }

private:
    // The ribbon's curve, rebuilt only when its values changed (as 2DFollow, PRB§4).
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

    cfx::ChildFxTable m_fx;
    uint64_t m_class = ~0ull, m_instance = ~0ull, m_revision = 0;
    obc::ribbon::RibbonIndices m_indices;
    obc::ribbon::RibbonCurve m_curve;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfx2dfollow", OBC_VERSION(1, 0, 0), "CFX 2D Follow container effect (children along a 2DRibbon)", CFx2DFollow)
