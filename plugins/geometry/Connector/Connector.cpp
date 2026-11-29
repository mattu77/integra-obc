// The Connector geometry plugin (specs/plugins/b4b.md PB4B§10): a line from container 1 to
// container 2, each end the chosen point of that container's bounding box per axis (Min /
// Center / Max / CenterBB / Origin), width lineWidth, drawn as Line (a thin quad), Mesh or
// "Viz Engine Renderer" (a quad strip in the linePlane XY / XZ / YZ), with a border of
// borderThickness behind it; lineColor / borderColor as vertex colours [D]. Empty or
// unresolved containers → no geometry [V]. The original builds the connector in the render
// pass (no geometry without a frame, PB4B§10 [V]); OBC builds it whenever the geometry is
// needed, from the containers' positions and boxes (in the connector's own space, the
// containers' rotation and scale are not applied) [I]: an OBC extension of the frame-less
// state, gate G-B4b-4 is visual.
#include "ConnectorParams.h"

#include <GeomKit.h>

#include <algorithm>
#include <array>
#include <cmath>

using namespace obc::geomkit;
using namespace obc::plugins::Connector;

namespace {

Vec3d endPoint(obc::Context &ctx, OBCNode node, int cx, int cy, int cz)
{
    const OBCVec3 pos = ctx.position(node);
    const OBCBox box = ctx.box(node);
    const int choice[3] = {cx, cy, cz};
    double out[3] = {pos.x, pos.y, pos.z};
    if (box.valid) {
        for (int a = 0; a < 3; ++a) {
            switch (choice[a]) {
            case 0: out[a] += box.min[a]; break;
            case 2: out[a] += box.max[a]; break;
            case 4: break; // Origin
            default: out[a] += (box.min[a] + box.max[a]) / 2; break; // Center, CenterBB
            }
        }
    }
    return {out[0], out[1], out[2]};
}

void connector(const obc::Params &p, obc::Context &ctx, MeshOut &m)
{
    const OBCNode a = ctx.containerParam(P_container1), b = ctx.containerParam(P_container2);
    if (!a.h || !b.h)
        return;
    const Vec3d A = endPoint(ctx, a, int(p.i(P_connectionPoint1X)), int(p.i(P_connectionPoint1Y)), int(p.i(P_connectionPoint1Z)));
    const Vec3d B = endPoint(ctx, b, int(p.i(P_connectionPoint2X)), int(p.i(P_connectionPoint2Y)), int(p.i(P_connectionPoint2Z)));
    const double width = std::max(0.0, p.f(P_lineWidth)), border = std::max(0.0, p.f(P_borderThickness));
    const int mode = std::clamp(int(p.i(P_drawingMode)), 0, 2), plane = std::clamp(int(p.i(P_linePlane)), 0, 2);
    const OBCColor lc = p.color(P_lineColor), bc = p.color(P_borderColor);
    const Vec3d n = plane == 0 ? Vec3d{0, 0, 1} : (plane == 1 ? Vec3d{0, 1, 0} : Vec3d{1, 0, 0});
    Vec3d d{B.x - A.x, B.y - A.y, B.z - A.z};
    const double len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1e-9)
        return;
    d = {d.x / len, d.y / len, d.z / len};
    Vec3d side{n.y * d.z - n.z * d.y, n.z * d.x - n.x * d.z, n.x * d.y - n.y * d.x};
    double sl = std::sqrt(side.x * side.x + side.y * side.y + side.z * side.z);
    if (sl < 1e-9) {
        // The line runs along the plane normal: any perpendicular.
        side = std::abs(d.x) < 0.9 ? Vec3d{0, d.z, -d.y} : Vec3d{-d.z, 0, d.x};
        sl = std::sqrt(side.x * side.x + side.y * side.y + side.z * side.z);
    }
    side = {side.x / sl, side.y / sl, side.z / sl};
    const int segments = mode == 0 ? 1 : 4;
    auto strip = [&](double halfWidth, const OBCColor &c, double lift) {
        m.beginPrimitive(P::TriangleStrip);
        for (int i = 0; i <= segments; ++i) {
            const double f = double(i) / segments;
            const Vec3d c0{A.x + d.x * len * f + n.x * lift, A.y + d.y * len * f + n.y * lift, A.z + d.z * len * f + n.z * lift};
            for (const double s : {halfWidth, -halfWidth}) {
                OBCVertex v = vtx(c0.x + side.x * s, c0.y + side.y * s, c0.z + side.z * s, f, s > 0 ? 1 : 0, n);
                v.r = c.r;
                v.g = c.g;
                v.b = c.b;
                v.a = c.a;
                m.add(v);
            }
        }
        m.endPrimitive();
    };
    m.vertexColors = true;
    if (border > 0)
        strip(width / 2 + border, bc, -0.01);
    strip(std::max(width / 2, 0.05), lc, 0);
    m.note = "Connector built without a frame from container positions and boxes (OBC extension, PB4B§10)";
}

} // namespace

class ConnectorGeometry
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Connector.svg";
        s.flags = 0; // impure: reads other containers
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Connector::params(); }
    static OBCResult build(const obc::Params &params, obc::MeshBuilder &builder, obc::Context &ctx)
    {
        MeshOut m(builder);
        if (ctx.raw())
            connector(params, ctx, m);
        m.finish();
        return OBC_OK;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.connector", OBC_VERSION(1, 0, 0), "Connector geometry (a line between two containers, built with the scene)", ConnectorGeometry)
