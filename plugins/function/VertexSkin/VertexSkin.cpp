// VertexSkin (specs/plugins/vertex-skin.md): the matrices of the bones under Root for the mesh of its
// container; the host deforms the mesh with them (SCEN.set_skin).
#include "VertexSkinParams.h"
#include "../VertexBone/VertexBoneParams.h"

#include <obc/math.hpp>

#include <cmath>
#include <vector>

using namespace obc::plugins::VertexSkin;
namespace bone = obc::plugins::VertexBone;

namespace {

using obc::math::Mat4;

Mat4 fromParams(const obc::Params &p, uint32_t first)
{
    Mat4 m;
    for (uint32_t i = 0; i < 16; ++i)
        m.m[i] = p.f(first + i);
    return m;
}

Mat4 fromHost(const OBCMat4 &in)
{
    Mat4 m;
    for (int i = 0; i < 16; ++i)
        m.m[size_t(i)] = in.m[i];
    return m;
}

// Gauss-Jordan with pivoting; false for a singular matrix.
bool inverted(const Mat4 &in, Mat4 *out)
{
    double a[4][8];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) {
            a[r][c] = in.at(r, c);
            a[r][c + 4] = r == c ? 1 : 0;
        }
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::abs(a[r][c]) > std::abs(a[pivot][c]))
                pivot = r;
        if (std::abs(a[pivot][c]) < 1e-14)
            return false;
        if (pivot != c)
            for (int k = 0; k < 8; ++k)
                std::swap(a[pivot][k], a[c][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; ++k)
            a[c][k] /= d;
        for (int r = 0; r < 4; ++r)
            if (r != c) {
                const double f = a[r][c];
                for (int k = 0; k < 8; ++k)
                    a[r][k] -= f * a[c][k];
            }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out->at(r, c) = a[r][c + 4];
    return true;
}

class VertexSkin
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/VertexSkin.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::VertexSkin::params(); }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const OBCNode root = ctx.containerParam(P_Root);
        OBCMat4 worldSelf, worldRoot;
        Mat4 toMesh;
        if (!root.h || ctx.worldMatrix(self, &worldSelf) != OBC_OK || ctx.worldMatrix(root, &worldRoot) != OBC_OK
            || !inverted(fromHost(worldSelf), &toMesh))
            return OBC_OK;
        const bool ignoreMesh = p.i(P_IgnoreMeshTransformation) != 0;
        // Ignoring the mesh container: the bones place the mesh themselves, its transformation is
        // undone. Otherwise the bones work in the Root's space and the mesh's transformation stays.
        Mat4 toRoot = Mat4::identity();
        if (!ignoreMesh && !inverted(fromHost(worldRoot), &toRoot))
            return OBC_OK;
        const Mat4 before = ignoreMesh ? toMesh : toRoot;
        const Mat4 bind = fromParams(p, P_M_11);
        m_matrices.clear();
        collect(ctx, root, before, bind);
        if (!m_matrices.empty())
            ctx.setSkin(self, m_matrices.data(), uint32_t(m_matrices.size() / 16));
        return OBC_OK;
    }

private:
    void collect(obc::Context &ctx, OBCNode n, const Mat4 &before, const Mat4 &bind)
    {
        if (const OBCInstance b = ctx.functionInstance(n, "VertexBone"); b.h) {
            const obc::Params bp = ctx.paramsOf(b);
            const int index = int(bp.i(bone::P_boneIndex));
            OBCMat4 world;
            if (index >= 0 && ctx.worldMatrix(n, &world) == OBC_OK) {
                if (m_matrices.size() < size_t(index + 1) * 16) {
                    const size_t from = m_matrices.size() / 16;
                    m_matrices.resize(size_t(index + 1) * 16, 0.0f);
                    for (size_t i = from; i <= size_t(index); ++i)
                        for (int k = 0; k < 4; ++k)
                            m_matrices[i * 16 + size_t(k) * 5] = 1;
                }
                const Mat4 skin = before * fromHost(world) * fromParams(bp, bone::P_invBindPose_M11) * bind;
                for (size_t k = 0; k < 16; ++k)
                    m_matrices[size_t(index) * 16 + k] = float(skin.m[k]);
            }
        }
        const uint32_t count = ctx.childCount(n);
        for (uint32_t i = 0; i < count; ++i)
            collect(ctx, ctx.child(n, i), before, bind);
    }

    std::vector<float> m_matrices;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.vertexskin", OBC_VERSION(1, 0, 0), "Vertex Skin function (deforms a mesh by its bones)", VertexSkin)
