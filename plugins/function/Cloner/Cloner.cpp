// Cloner (specs/plugins/b4c.md PB4C§10): a tree-editing plugin (SK-Q14, SCEN v3). On every
// parameter change the first child of its container (the target) is renamed <name>_0_0 and
// min(NumShapes, NumRows·NumCols) − 1 clones <name>_<col>_<row> follow it in row-major order, deep
// copies (of the last existing clone, or the target) whose stored transformations are written:
// Matrix (Step): the target's position plus (col·dx, row·dy, col·dz) on the plane's axes, the
// rotation untouched [V]; Ellipse: (r1·cos θ, r2·sin θ, 0) with θ = minAngle + col·(maxAngle −
// minAngle)/(NumCols − 1), radii R1 + row·dx / R2 + row·dy, rotation θ + offAngle about the plane's
// normal [V XY]; Sphere: Radius·(−cos φ·cos α, sin φ, cos φ·sin α) with the pitch per row and the
// azimuth per column, the rotation the frame whose +z is radial and +y the meridian [V]. Existing
// clones beyond the count stay inactive unless RemoveExcess is set or RemoveOnlyExcess pressed;
// RemoveAll deletes every clone [V]. Bounding-box step mode is treated as Step (PB4C-Q8 [I]).
#include "ClonerParams.h"

#include <ContainerFxKit.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

using namespace obc::plugins::Cloner;
namespace cfx = obc::cfx;

namespace {

class Cloner
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/Cloner.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::Cloner::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index)
    {
        if (index == P_ShowAllContainers)
            return;
        layout(ctx, false, false);
    }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        if (index == P_RemoveAll)
            layout(ctx, true, false);
        else if (index == P_RemoveOnlyExcess)
            layout(ctx, false, true);
    }

private:
    enum Plane { XY = 0, XZ = 1, YZ = 2 };

    // The base of a clone name: "<name>_<col>_<row>" → "<name>".
    static std::string baseName(std::string_view name)
    {
        std::string s(name);
        auto digits = [&](size_t end, size_t *start) {
            size_t i = end;
            while (i > 0 && std::isdigit(static_cast<unsigned char>(s[i - 1])))
                --i;
            *start = i;
            return i < end;
        };
        size_t a = 0, b = 0;
        if (!digits(s.size(), &a) || a == 0 || s[a - 1] != '_')
            return s;
        if (!digits(a - 1, &b) || b == 0 || s[b - 1] != '_')
            return s;
        return s.substr(0, b - 1);
    }

    static void renameTree(obc::Context &ctx, OBCNode n, int col, int row, bool recursive)
    {
        const std::string name = baseName(ctx.name(n)) + "_" + std::to_string(col) + "_" + std::to_string(row);
        ctx.setName(n, name);
        if (!recursive)
            return;
        const uint32_t k = ctx.childCount(n);
        for (uint32_t i = 0; i < k; ++i)
            renameTree(ctx, ctx.child(n, i), col, row, true);
    }

    // (axis1, axis2, axis3) of the plane → (x, y, z) [V all planes].
    static cfx::Vec3 onPlane(int plane, double a1, double a2, double a3)
    {
        switch (plane) {
        case XZ: return {a1, a3, a2};
        case YZ: return {a3, a1, a2};
        default: return {a1, a2, a3};
        }
    }

    void layout(obc::Context &ctx, bool removeAll, bool removeOnlyExcess)
    {
        const OBCNode self = ctx.self();
        if (!self.h || !ctx.hasTreeEdits()) {
            if (self.h)
                ctx.approximate("Cloner: the host has no tree edits (SCEN v3)");
            return;
        }
        uint32_t n = ctx.childCount(self);
        if (n == 0)
            return;
        const obc::Params p = ctx.params();
        const int rows = std::max<int>(1, int(p.i(P_NumRows))), cols = std::max<int>(1, int(p.i(P_NumCols)));
        const int slots = rows * cols;
        const int count = removeAll ? 1 : std::max(1, std::min<int>(int(p.i(P_NumShapes)), slots));
        const int shape = int(p.i(P_Shape)), plane = int(p.i(P_Plane));
        const bool recursive = p.b(P_RecursiveRename), removeExcess = p.b(P_RemoveExcess) || removeOnlyExcess || removeAll;
        const double dx = p.f(P_dx), dy = p.f(P_dy), dz = p.f(P_dz);
        const OBCNode target = ctx.child(self, 0);
        const cfx::Vec3 targetPos = [&] {
            const OBCVec3 v = ctx.position(target);
            return cfx::Vec3{v.x, v.y, v.z};
        }();
        if (shape == 0 && p.i(P_stepMode) == 1)
            ctx.approximate("Cloner: Bounding Box step mode laid out as Step (PB4C-Q8)");
        if (shape != 0 && plane != XY)
            ctx.approximate("Cloner: ellipse / sphere on the XZ / YZ plane by axis permutation (PB4C-Q8 [I])");
        // Every existing container within the rows × cols slots is laid out (an inactive excess
        // one too [V n5_rows2_cols3, ellipse_n4_rows2]); the first `count` are named and active,
        // missing ones up to `count` are created.
        for (int k = 0; k < slots && (k < count || uint32_t(k) < n); ++k) {
            const int col = k % cols, row = k / cols;
            OBCNode node;
            if (uint32_t(k) < n) {
                node = ctx.child(self, uint32_t(k));
            } else {
                // A deep copy of the previous slot's container (the last clone, or the target).
                node = ctx.copyNode(ctx.child(self, uint32_t(k - 1)), self, uint32_t(k));
                if (!node.h)
                    break;
                ++n;
            }
            if (k < count) {
                renameTree(ctx, node, col, row, recursive);
                if (k > 0)
                    ctx.setActive(node, true);
            }
            if (shape == 0) {
                if (k > 0) {
                    const cfx::Vec3 d = onPlane(plane, col * dx, row * dy, col * dz);
                    ctx.setPosition(node, OBCVec3{targetPos.x + d.x, targetPos.y + d.y, targetPos.z + d.z});
                }
            } else if (shape == 1) {
                const double minA = p.f(P_minAngle), maxA = p.f(P_maxAngle);
                const double theta = cols > 1 ? minA + col * (maxA - minA) / (cols - 1) : minA;
                const double r1 = p.f(P_R1) + row * dx, r2 = p.f(P_R2) + row * dy;
                const double t = obc::math::radians(theta);
                const cfx::Vec3 pos = onPlane(plane, r1 * std::cos(t), r2 * std::sin(t), 0);
                ctx.setPosition(node, OBCVec3{pos.x, pos.y, pos.z});
                const double turn = theta + p.f(P_offAngle);
                const cfx::Vec3 rot = plane == XY ? cfx::Vec3{0, 0, turn} : plane == XZ ? cfx::Vec3{0, -turn, 0} : cfx::Vec3{turn, 0, 0};
                ctx.setRotation(node, OBCVec3{rot.x, rot.y, rot.z});
            } else {
                const double minPi = p.f(P_minPi), maxPi = p.f(P_maxPi), minAz = p.f(P_minAz), maxAz = p.f(P_maxAz), R = p.f(P_Radius);
                const double phi = obc::math::radians(rows > 1 ? minPi + row * (maxPi - minPi) / (rows - 1) : minPi);
                const double az = obc::math::radians(cols > 1 ? minAz + col * (maxAz - minAz) / (cols - 1) : minAz);
                const cfx::Vec3 radial{-std::cos(phi) * std::cos(az), std::sin(phi), std::cos(phi) * std::sin(az)};
                const cfx::Vec3 meridian{std::sin(phi) * std::cos(az), std::cos(phi), -std::sin(phi) * std::sin(az)};
                const cfx::Vec3 x = obc::math::cross(meridian, radial);
                cfx::Mat4 m = cfx::Mat4::identity();
                const cfx::Vec3 *cols3[3] = {&x, &meridian, &radial};
                for (int c = 0; c < 3; ++c) {
                    m.at(0, c) = cols3[c]->x;
                    m.at(1, c) = cols3[c]->y;
                    m.at(2, c) = cols3[c]->z;
                }
                const cfx::Vec3 rot = cfx::eulerXYZ(m);
                ctx.setPosition(node, OBCVec3{R * radial.x, R * radial.y, R * radial.z});
                ctx.setRotation(node, OBCVec3{rot.x, rot.y, rot.z});
            }
        }
        // Excess clones: inactive, or removed.
        std::vector<OBCNode> excess;
        for (uint32_t k = uint32_t(count); k < n; ++k)
            excess.push_back(ctx.child(self, k));
        for (const OBCNode &e : excess) {
            if (removeExcess)
                ctx.removeNode(e);
            else
                ctx.setActive(e, false);
        }
        if (removeExcess && p.b(P_ShowAllContainers))
            ctx.setParam(P_ShowAllContainers, 0);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cloner", OBC_VERSION(1, 0, 0), "Cloner (copies of the first child in a matrix, ellipse or sphere)", Cloner)
