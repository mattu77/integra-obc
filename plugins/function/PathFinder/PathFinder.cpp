// PathFinder (specs/plugins/b4e.md PB4E§11, resolves PB4C-Q7): the container's Position channel as
// a path animation (SCEN.set_path_animation, ABI 1.5): two keys (0, 0) and (fTotalTime, 100) and
// the shape's path points (Circle, Wave, Spring, Line formulas [V 72 cases]), written on load and
// on every SET. A SET of the current shape's resolution resamples the existing path (the old
// path at the new key times) except for the Circle, which rebuilds; a SET of iSmoothLevel keeps
// the points and changes the spline; every other SET rebuilds from the formulas [V]. The
// original's re-derived value keys of a resampled path are not reproduced (two keys stay) and the
// smooth levels' spline is a Catmull-Rom (PB4E-Q1): both reported approximate.
#include "PathFinderParams.h"

#include <ContainerFxKit.h>

#include <vector>

using namespace obc::plugins::PathFinder;
namespace cfx = obc::cfx;

namespace {

class PathFinder
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/PathFinder.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::PathFinder::params(); }

    OBCResult onLoad(obc::Context &ctx)
    {
        m_shape = cfx::readPathFinder(ctx, ctx.instance());
        rebuild();
        write(ctx);
        return OBC_OK;
    }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        const cfx::PathShape old = m_shape;
        m_shape = cfx::readPathFinder(ctx, ctx.instance());
        const bool resolution = (index == P_nLineRes && m_shape.shape == 3) || (index == P_nWaveRes && m_shape.shape == 1)
                             || (index == P_nSpringRes && m_shape.shape == 2) || (index == P_nCircleRes && m_shape.shape == 0);
        if (index == P_bDummyAnimation)
            return;
        if (index == P_iSmoothLevel) {
            m_model.smooth = m_shape.smooth != 0;
        } else if (index == P_fTotalTime) {
            m_model.keys = {{0, 0}, {m_shape.totalTime, 100}};
        } else if (resolution && cfx::resolutionResamples(m_shape.shape) && old.shape == m_shape.shape && m_model.points.size() >= 2) {
            m_model.points = m_model.resampled(cfx::pathPointCount(m_shape));
            m_resampled = true;
        } else {
            rebuild();
        }
        m_model.prepare();
        write(ctx);
    }

private:
    void rebuild()
    {
        m_model.points = cfx::pathShapePoints(m_shape);
        m_model.keys = {{0, 0}, {m_shape.totalTime, 100}};
        m_model.smooth = m_shape.smooth != 0;
        m_model.prepare();
        m_resampled = false;
    }

    void write(obc::Context &ctx) const
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return;
        if (!ctx.hasToolServices()) {
            ctx.approximate("PathFinder: the host has no path animation (SCEN v4)");
            return;
        }
        std::vector<OBCVec3> pts;
        for (const cfx::Vec3 &v : m_model.points)
            pts.push_back(OBCVec3{v.x, v.y, v.z});
        std::vector<double> keys;
        for (const auto &k : m_model.keys) {
            keys.push_back(k.first);
            keys.push_back(k.second);
        }
        OBCPathAnimation a{};
        a.struct_size = sizeof a;
        a.spline = m_model.smooth ? OBC_PATH_SMOOTH : OBC_PATH_LINEAR;
        a.points = pts.data();
        a.point_count = uint32_t(pts.size());
        a.keys = keys.data();
        a.key_count = uint32_t(m_model.keys.size());
        ctx.setPathAnimation(self, &a);
        if (m_model.smooth)
            ctx.approximate("PathFinder: the spline of the smooth levels is a Catmull-Rom (PB4E-Q1)");
        if (m_resampled)
            ctx.approximate("PathFinder: a resampled path keeps two value keys (the original re-derives them, PB4E§11)");
    }

    cfx::PathShape m_shape;
    cfx::PathModel m_model;
    bool m_resampled = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.pathfinder", OBC_VERSION(1, 1, 0), "PathFinder (a Position path animation from a shape)", PathFinder)
