// CFxPlusPlus (specs/plugins/b4c.md PB4C§9, path parameter resolved by PB4E§11): every active child
// gets a path parameter t_i = path_position/100 + (position_spread/100)·i/(N − 1) (the Out →
// schemes shift the set onto the negative branch) and is drawn at the point P(t_i) of the path
// animation its PathFinder writes (added when the plugin is added, PB4C§0): the point at the
// eased arc-length fraction v(t_i·T)/100 of the path (PB4E§11; outside 0 … 1 along the end tangents),
// with scale = curve_s(t_i)·scale_max, rotation = curve_r(t_i)·rotation_max about its box centre,
// alpha = curve_a(t_i) and, for material-less children, the colour curve. The wrap modes act on
// t (Extrapolate along the end tangents, Clamp, Repeat); the ContainerFx mode keeps the children at
// their own positions plus the path point of the path position. The common timing block changed
// nothing in the measured cases [V] and is not applied. Nothing is stored (PB4C§0).
#include "CFxPlusPlusParams.h"

#include <ContainerFxKit.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace obc::plugins::CFxPlusPlus;
namespace cfx = obc::cfx;

namespace {

class CFxPlusPlus
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxPlusPlus.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxPlusPlus::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        // Adding CFX++ adds a PathFinder to the container (PB4C§0); a loaded scene already has it.
        const OBCNode self = ctx.self();
        if (self.h && !ctx.functionInstance(self, "PathFinder").h && !ctx.addFunction(self, "PathFinder").h)
            ctx.approximate("CFxPlusPlus: no PathFinder on the container (the default curve is used)");
        return OBC_OK;
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        cfx::clampProgress(ctx, index);
        // The engine's CFX++ keeps only Tree / Horizontal: a `container_order` of 2 reads back 0 [V clamp sweep].
        if (index == P_container_order && ctx.params().i(P_container_order) >= 2)
            ctx.setParam(P_container_order, 0);
    }

    OBCResult execute(obc::Context &ctx)
    {
        m_fx.clear();
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const cfx::Timing t = cfx::timingFrom(p);
        const std::vector<cfx::Child> kids = cfx::children(ctx, self, t.order, t.orderDirection);
        if (kids.empty())
            return OBC_OK;
        const cfx::PathModel &curve = path(ctx, self);
        const double pp = p.f(P_path_position) / 100.0, spread = p.f(P_position_spread) / 100.0, offset = p.f(P_position_offset) / 100.0;
        const int scheme = int(p.i(P_iSchemeType)), wrap = int(p.i(P_path_position_wrap));
        const int enPos = int(p.i(P_EnablePosition)), enScale = int(p.i(P_EnableScale)), enRot = int(p.i(P_EnableRotation)),
                  enColor = int(p.i(P_EnableColor)), enAlpha = int(p.i(P_EnableAlpha));
        const bool autoAlign = p.i(P_position_autoalign) > 0;
        const size_t n = kids.size();
        for (size_t i = 0; i < n; ++i) {
            const cfx::Child &c = kids[i];
            const double share = n > 1 ? double(i) / double(n - 1) : 0.0;
            double ti = pp + offset + (scheme >= 2 ? -spread * (1 - share) : spread * share);
            if (wrap == 1)
                ti = std::clamp(ti, 0.0, 1.0);
            else if (wrap == 2)
                ti -= std::floor(ti);
            cfx::ChildFx &fx = m_fx.add(c.node.h);
            if (enPos != 0) {
                if (wrap == 3) {
                    // ContainerFx: the own position plus the path point of the path position [V one case].
                    const cfx::Vec3 P = curve.pointAt(eased(curve, std::clamp(pp, 0.0, 1.0)));
                    fx.before = cfx::Mat4::translation(P);
                } else {
                    const double f = eased(curve, ti);
                    const cfx::Vec3 P = curve.pointAt(f);
                    cfx::Mat4 m = cfx::Mat4::translation({P.x - c.position.x, P.y - c.position.y, P.z - c.position.z});
                    if (autoAlign) {
                        const cfx::Vec3 d = curve.tangentAt(f);
                        m = cfx::Mat4::translation(P) * cfx::Mat4::rotationZ(obc::math::degrees(std::atan2(d.y, d.x)))
                          * cfx::Mat4::translation({-c.position.x, -c.position.y, -c.position.z});
                    }
                    fx.before = m;
                }
                fx.hasBefore = true;
            }
            cfx::Mat4 after = cfx::Mat4::identity();
            bool hasAfter = false;
            const cfx::Vec3 centre = cfx::anchorPoint(1, 1, c.box);
            if (enRot != 0) {
                const cfx::Vec3 r{cfx::curveValue(p.str(P_rotation_x_curve), ti, 0.5) * p.f(P_rotation_max_x),
                                  cfx::curveValue(p.str(P_rotation_y_curve), ti, 0.5) * p.f(P_rotation_max_y),
                                  cfx::curveValue(p.str(P_rotation_z_curve), ti, 0.5) * p.f(P_rotation_max_z)};
                after = after * cfx::aboutPivot(centre, cfx::rotationXYZ(r));
                hasAfter = true;
            }
            if (enScale != 0) {
                const cfx::Vec3 s{cfx::curveValue(p.str(P_scale_x_curve), ti, 0.5) * p.f(P_scale_max_x),
                                  cfx::curveValue(p.str(P_scale_y_curve), ti, 0.5) * p.f(P_scale_max_y),
                                  cfx::curveValue(p.str(P_scale_z_curve), ti, 0.5) * p.f(P_scale_max_z)};
                after = after * cfx::aboutPivot(centre, cfx::Mat4::scaling(s));
                hasAfter = true;
            }
            fx.after = after;
            fx.hasAfter = hasAfter;
            if (enAlpha != 0) {
                fx.alpha = std::clamp(cfx::curveValue(p.str(P_alpha_curve), ti, 1.0), 0.0, 1.0);
                fx.hasAlpha = true;
            }
            if (enColor != 0) {
                fx.color = colorAt(p.str(P_color), ti);
                fx.hasColor = true;
            }
        }
        if (curve.smooth)
            ctx.approximate("CFxPlusPlus: the smooth path spline is a Catmull-Rom (PB4E-Q1)");
        return OBC_OK;
    }

    void adjustMatrix(obc::Context &ctx, OBCNode owner, OBCMat4 &local) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustMatrix(owner, local);
    }
    void adjustAlpha(obc::Context &ctx, OBCNode owner, double &alpha) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustAlpha(owner, alpha);
    }
    void adjustColor(obc::Context &ctx, OBCNode owner, OBCColor &color) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustColor(owner, color);
    }

private:
    // The colour curve "t r g b t r g b …" (the default: white at both keys).
    static OBCColor colorAt(std::string_view curve, double t)
    {
        std::vector<double> v;
        std::string s(curve);
        const char *q = s.c_str();
        while (*q) {
            char *end = nullptr;
            const double x = std::strtod(q, &end);
            if (end == q) {
                ++q;
                continue;
            }
            v.push_back(x);
            q = end;
        }
        const size_t keys = v.size() / 4;
        if (keys == 0)
            return OBCColor{1, 1, 1, 1};
        auto key = [&](size_t k, int c) { return float(v[4 * k + size_t(c)]); };
        if (t <= v[0] || keys == 1)
            return OBCColor{key(0, 1), key(0, 2), key(0, 3), 1};
        for (size_t k = 1; k < keys; ++k) {
            const double t0 = v[4 * (k - 1)], t1 = v[4 * k];
            if (t <= t1) {
                const double u = t1 > t0 ? (t - t0) / (t1 - t0) : 1;
                auto mix = [&](int c) { return float(key(k - 1, c) + (key(k, c) - key(k - 1, c)) * u); };
                return OBCColor{mix(1), mix(2), mix(3), 1};
            }
        }
        return OBCColor{key(keys - 1, 1), key(keys - 1, 2), key(keys - 1, 3), 1};
    }

    // The path parameter t (0 … 1 of the animation's time) as an arc-length fraction: the eased
    // value of the path's keys (PB4E§11); outside 0 … 1 linearly (Extrapolate).
    static double eased(const cfx::PathModel &m, double t)
    {
        if (t < 0 || t > 1)
            return t;
        return m.value(t * m.totalTime()) / 100.0;
    }

    // The path of the container's Position channel (SCEN v4, written by its PathFinder); without one
    // the PathFinder's fresh build, or the default wave.
    const cfx::PathModel &path(const obc::Context &ctx, OBCNode self)
    {
        std::vector<OBCVec3> pts;
        std::vector<double> keys;
        uint32_t spline = OBC_PATH_SMOOTH;
        std::vector<cfx::Vec3> points;
        std::vector<std::pair<double, double>> pairs;
        bool smooth = true;
        if (ctx.pathAnimation(self, &pts, &keys, &spline)) {
            for (const OBCVec3 &v : pts)
                points.push_back({v.x, v.y, v.z});
            for (size_t i = 0; i + 1 < keys.size(); i += 2)
                pairs.emplace_back(keys[i], keys[i + 1]);
            smooth = spline != OBC_PATH_LINEAR;
        } else {
            const cfx::PathShape shape = cfx::readPathFinder(ctx, ctx.functionInstance(self, "PathFinder"));
            points = cfx::pathShapePoints(shape);
            pairs = {{0, 0}, {shape.totalTime, 100}};
            smooth = shape.smooth != 0;
        }
        bool same = points.size() == m_path.points.size() && pairs == m_path.keys && smooth == m_path.smooth;
        for (size_t i = 0; same && i < points.size(); ++i)
            same = points[i] == m_path.points[i];
        if (!same) {
            m_path.points = std::move(points);
            m_path.keys = std::move(pairs);
            m_path.smooth = smooth;
            m_path.prepare();
        }
        return m_path;
    }

    cfx::ChildFxTable m_fx;
    cfx::PathModel m_path;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfxplusplus", OBC_VERSION(1, 0, 0), "CFX++ container effect (children along a PathFinder curve)", CFxPlusPlus)
