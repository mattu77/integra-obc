// The RealFX bundle (specs/plugins/particles.md PRT§1.1): the eleven Legacy (V3) particle classes of the
// original in one module.
//   RFxSmoke              GEOMETRY: the particle system. It simulates through OBCCallbacks.simulate with
//                         the host-independent core of plugins/common/realfx and draws what it publishes
//                         through PRTC (SKA§34), as sprites with the container's classic look.
//   RFxTurb RFxVortex RFxMagnet RFxLatLong RFxColliderTgt RfxColliderSrc
//                         container functions: parameters only; RFxSmoke reads them every step
//                         (SCEN.function_instances, PARM.block_of; PRT§1.4).
//   RFxCollisionManager   scene function: stored and shown; not added automatically (PRT§5.1 [V]).
//   RFx2DSphere RFxClouds RFxFlame
//                         classic shaders: stage functions reading the particle inputs of template 5.
#include "RealFxKit.h"

#include "params/RFx2DSphereParams.h"
#include "params/RFxCloudsParams.h"
#include "params/RFxColliderTgtParams.h"
#include "params/RFxCollisionManagerParams.h"
#include "params/RFxFlameParams.h"
#include "params/RFxLatLongParams.h"
#include "params/RFxMagnetParams.h"
#include "params/RFxSmokeParams.h"
#include "params/RFxTurbParams.h"
#include "params/RFxVortexParams.h"
#include "params/RfxColliderSrcParams.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {

using obc::math::Mat4;
using obc::math::Vec3;
namespace rfx = obc::rfx;

// --- descriptor ↔ core field tables --------------------------------------------------------------

// The class's parameter index of each core table entry (by name; the table and the class list are both
// in descriptor order, the class may hold hidden entries in between).
template<typename Block, typename RefFn>
std::vector<int> bindIndices(const obc::ParamList &list, size_t count, RefFn ref)
{
    Block probe;
    std::vector<int> out(count, -1);
    for (size_t i = 0; i < count; ++i) {
        const rfx::ParamRef r = ref(probe, i);
        for (uint32_t k = 0; k < list.size(); ++k)
            if (obc::view(list.data()[k].name) == r.name) {
                out[i] = int(k);
                break;
            }
    }
    return out;
}

template<typename Block, typename RefFn>
void readBlock(const obc::Params &p, const std::vector<int> &idx, Block &out, RefFn ref)
{
    for (size_t i = 0; i < idx.size(); ++i) {
        if (idx[i] < 0 || uint32_t(idx[i]) >= p.count())
            continue;
        const rfx::ParamRef r = ref(out, i);
        switch (r.kind) {
        case rfx::FieldKind::Int:
        case rfx::FieldKind::Float:
        case rfx::FieldKind::Bool:
        case rfx::FieldKind::Radio: rfx::assign(r, p.f(uint32_t(idx[i]))); break;
        case rfx::FieldKind::String: rfx::assign(r, p.str(uint32_t(idx[i]))); break;
        default: break;
        }
    }
}

template<typename Block, typename CountFn, typename RefFn> struct Table {
    const obc::ParamList &list;
    CountFn count;
    RefFn ref;
    const std::vector<int> &indices() const
    {
        static const std::vector<int> idx = bindIndices<Block>(list, count(), ref);
        return idx;
    }
    void read(const obc::Params &p, Block &out) const { readBlock(p, indices(), out, ref); }
};
template<typename Block, typename CountFn, typename RefFn> Table<Block, CountFn, RefFn> table(const obc::ParamList &l, CountFn c, RefFn r)
{
    return {l, c, r};
}

const auto &smokeTable()
{
    static const auto t = table<rfx::SmokeParams>(obc::plugins::RFxSmoke::params(), rfx::smokeParamCount, rfx::smokeParam);
    return t;
}

Mat4 toMat4(const OBCMat4 &m)
{
    Mat4 r;
    std::memcpy(&r, m.m, sizeof m.m);
    return r;
}

int paramIndex(const obc::ParamList &l, const char *name)
{
    for (uint32_t k = 0; k < l.size(); ++k)
        if (obc::view(l.data()[k].name) == name)
            return int(k);
    return -1;
}

// --- host inputs ------------------------------------------------------------------------------------

// An IMAGE parameter's pixels (ASST, top-down RGBA8), copied when the reference changes.
class HostImage : public rfx::ImageSource
{
public:
    // False when the parameter names no image (or the host has no pixel access).
    bool load(obc::Context &ctx, std::string_view ref)
    {
        if (ref.empty()) {
            m_ref.clear();
            m_px.clear();
            return false;
        }
        if (ref == m_ref)
            return !m_px.empty();
        m_ref.assign(ref);
        m_px.clear();
        m_w = m_h = 0;
        ++m_rev;
        const OBCAssetApi *a = obc::Host::get().assets();
        const OBCImage img = ctx.resolveImage(ref);
        if (!a || !img.h)
            return false;
        OBCImageInfo info{};
        info.struct_size = sizeof info;
        if (a->image_info(ctx.raw(), img, &info) != OBC_OK || info.width <= 0 || info.height <= 0)
            return false;
        size_t stride = 0;
        const uint8_t *px = a->image_pixels(ctx.raw(), img, OBC_PIXELS_RGBA8, &stride);
        if (!px)
            return false;
        m_w = info.width;
        m_h = info.height;
        m_px.resize(size_t(m_w) * size_t(m_h) * 4);
        for (int y = 0; y < m_h; ++y)
            std::memcpy(m_px.data() + size_t(y) * size_t(m_w) * 4, px + size_t(y) * stride, size_t(m_w) * 4);
        a->release_pixels(ctx.raw(), img);
        return true;
    }
    int width() const override { return m_w; }
    int height() const override { return m_h; }
    const uint8_t *rgba8() const override { return m_px.data(); }
    uint64_t revision() const override { return m_rev; }

private:
    std::string m_ref;
    std::vector<uint8_t> m_px;
    int m_w = 0, m_h = 0;
    uint64_t m_rev = 0;
};

// The spawn container's outline: the rectangle of its geometry box in its XY plane. The host has no
// read of another container's mesh boundary yet (SKA§34, open), so this is the box fallback of PRT§9 H6.
// The spawn container's outline (PRT§3.1 Container): the boundary edges of its mesh (SCEN 13, ABI 1.23);
// its geometry box's rectangle when the host has no outline read or the mesh no boundary (approximate).
class SpawnOutline : public rfx::OutlineSource
{
public:
    // True: the mesh boundary; false: the box rectangle.
    bool set(obc::Context &ctx, OBCNode n, const OBCBox &b)
    {
        std::vector<OBCVec3> pts;
        const bool mesh = ctx.geometryOutline(n, &pts) && !pts.empty();
        if (!mesh) {
            const OBCVec3 c[4] = {{b.min[0], b.min[1], 0}, {b.max[0], b.min[1], 0}, {b.max[0], b.max[1], 0}, {b.min[0], b.max[1], 0}};
            pts.clear();
            for (int i = 0; i < 4; ++i) {
                pts.push_back(c[i]);
                pts.push_back(c[(i + 1) % 4]);
            }
        }
        const bool same = pts.size() == m_pts.size()
                          && std::equal(pts.begin(), pts.end(), m_pts.begin(), [](const OBCVec3 &x, const OBCVec3 &y) {
                                 return x.x == y.x && x.y == y.y && x.z == y.z;
                             });
        if (!same) {
            m_pts = std::move(pts);
            ++m_rev;
        }
        return mesh;
    }
    size_t segmentCount() const override { return m_pts.size() / 2; }
    void segment(size_t i, Vec3 &a, Vec3 &b) const override
    {
        const OBCVec3 &p = m_pts[2 * i], &q = m_pts[2 * i + 1];
        a = {p.x, p.y, p.z};
        b = {q.x, q.y, q.z};
    }
    uint64_t revision() const override { return m_rev; }

private:
    std::vector<OBCVec3> m_pts;
    uint64_t m_rev = 1;
};

uint64_t fnv(std::string_view s, uint64_t h = 1469598103934665603ull)
{
    for (unsigned char c : s)
        h = (h ^ c) * 1099511628211ull;
    return h;
}

// --- RFxSmoke --------------------------------------------------------------------------------------

class RFxSmoke
{
public:
    static obc::ClassSpec spec()
    {
        using namespace obc::plugins::RFxSmoke;
        obc::ClassSpec s;
        s.kind = OBC_KIND_GEOMETRY;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/RFxSmoke.svg";
        s.flags = OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.enginesEffective = OBC_ENGINE_V3; // a Modern scene keeps it and draws nothing (PRT§0)
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::RFxSmoke::params(); }

    OBCResult simulate(obc::Context &ctx, const OBCSimStep &s)
    {
        const OBCNode self = ctx.self();
        if (!m_seeded || (s.flags & OBC_SIM_RESET)) {
            m_smoke.setSeed(seedOf(ctx, self));
            m_seeded = true;
        }
        m_smoke.setFieldRate(s.field_rate > 0 ? s.field_rate : 50.0);
        const obc::Params p = ctx.params();
        if (!p.valid())
            return OBC_ERR_GENERIC;
        if (p.revision() != m_rev || m_forceParams) {
            rfx::SmokeParams sp;
            smokeTable().read(p, sp);
            if (m_forceParams) // Build Alpha: the curves are read again (PRT§6.2)
                m_smoke.setParams(rfx::SmokeParams{});
            m_smoke.setParams(sp);
            m_rev = p.revision();
            m_forceParams = false;
        }
        if (s.flags & OBC_SIM_RESET)
            m_smoke.reset();

        rfx::StepInputs in;
        OBCMat4 wm{};
        if (ctx.worldMatrix(self, &wm) == OBC_OK)
            in.emitterWorld = toMat4(wm);
        gatherModifiers(ctx, self, in);
        gatherColliders(ctx, in);
        gatherImagesAndContainer(ctx, p, in);

        // The particle update runs on the host's worker pool (PRTC.parallel_for).
        obc::Context *c = &ctx;
        m_smoke.setParallel([c](size_t n, const std::function<void(size_t, size_t)> &work) {
            c->parallelFor(uint32_t(n), 0, [&](uint32_t b, uint32_t e) { work(b, e); });
        });
        m_smoke.simulate(in, int(s.steps));
        m_smoke.setParallel(nullptr);
        return publish(ctx, self, in);
    }

    OBCResult onButton(obc::Context &ctx, uint32_t index)
    {
        using namespace obc::plugins::RFxSmoke;
        if (index == P_reset)
            ctx.requestReset();
        else if (index == P_build_alpha)
            m_forceParams = true;
        return OBC_OK;
    }

private:
    // A seed of the instance from its container's path: the same scene gives the same particles.
    static uint64_t seedOf(obc::Context &ctx, OBCNode n)
    {
        uint64_t h = 1469598103934665603ull;
        for (OBCNode k = n; k.h; k = ctx.parent(k)) {
            h = fnv(ctx.name(k), h);
            h = fnv("/", h) ^ ctx.index(k);
        }
        return h;
    }

    void gatherModifiers(obc::Context &ctx, OBCNode self, rfx::StepInputs &in)
    {
        m_mods.clear();
        struct Kind {
            const char *name;
            rfx::ModKind kind;
        };
        static const Kind kinds[] = {{obc::plugins::RFxTurb::Name, rfx::ModKind::Turb},
                                     {obc::plugins::RFxVortex::Name, rfx::ModKind::Vortex},
                                     {obc::plugins::RFxMagnet::Name, rfx::ModKind::Magnet},
                                     {obc::plugins::RFxLatLong::Name, rfx::ModKind::LatLong},
                                     {obc::plugins::RFxColliderTgt::Name, rfx::ModKind::ColliderTgt}};
        static const auto turb = table<rfx::TurbParams>(obc::plugins::RFxTurb::params(), rfx::turbParamCount, rfx::turbParam);
        static const auto vortex = table<rfx::VortexParams>(obc::plugins::RFxVortex::params(), rfx::vortexParamCount, rfx::vortexParam);
        static const auto magnet = table<rfx::MagnetParams>(obc::plugins::RFxMagnet::params(), rfx::magnetParamCount, rfx::magnetParam);
        static const auto latLong = table<rfx::LatLongParams>(obc::plugins::RFxLatLong::params(), rfx::latLongParamCount, rfx::latLongParam);
        static const auto target
            = table<rfx::ColliderTgtParams>(obc::plugins::RFxColliderTgt::params(), rfx::colliderTgtParamCount, rfx::colliderTgtParam);
        for (const Kind &k : kinds) {
            for (const OBCInstance i : ctx.functionInstances(k.name)) {
                if (ctx.owner(i).h != self.h)
                    continue;
                const obc::Params p = ctx.paramsOf(i);
                if (!p.valid())
                    continue;
                rfx::Modifier m;
                m.kind = k.kind;
                m.id = i.h;
                switch (k.kind) {
                case rfx::ModKind::Turb: turb.read(p, m.turb); break;
                case rfx::ModKind::Vortex: vortex.read(p, m.vortex); break;
                case rfx::ModKind::Magnet: magnet.read(p, m.magnet); break;
                case rfx::ModKind::LatLong: latLong.read(p, m.latLong); break;
                case rfx::ModKind::ColliderTgt: target.read(p, m.target); break;
                }
                m_mods.push_back(m);
            }
        }
        in.modifiers = m_mods.data();
        in.modifierCount = m_mods.size();
        // LatLong's UpdateFromGlobe: a Globe geometry on the container or its parent.
        for (OBCNode n : {self, ctx.parent(self)}) {
            if (!n.h)
                continue;
            const OBCGeometryInfo g = ctx.geometryInfo(n);
            if (obc::view(g.plugin_name) == "Globe") {
                in.globeRadius = ctx.geometryParam(n, "GlobeRadius", 0);
                break;
            }
        }
    }

    void gatherColliders(obc::Context &ctx, rfx::StepInputs &in)
    {
        m_colliders.clear();
        static const auto src = table<rfx::ColliderSrcParams>(obc::plugins::RfxColliderSrc::params(), rfx::colliderSrcParamCount, rfx::colliderSrcParam);
        const bool targeted = std::any_of(m_mods.begin(), m_mods.end(), [](const rfx::Modifier &m) { return m.kind == rfx::ModKind::ColliderTgt; });
        if (!targeted)
            return;
        for (const OBCInstance i : ctx.functionInstances(obc::plugins::RfxColliderSrc::Name)) {
            const OBCNode owner = ctx.owner(i);
            const obc::Params p = ctx.paramsOf(i);
            if (!owner.h || !p.valid() || !ctx.active(owner))
                continue;
            rfx::ColliderSource c;
            src.read(p, c.params);
            OBCMat4 wm{};
            if (ctx.worldMatrix(owner, &wm) == OBC_OK)
                c.world = toMat4(wm);
            const OBCBox b = ctx.geometryBox(owner);
            if (b.valid) {
                c.boxMin = {b.min[0], b.min[1], b.min[2]};
                c.boxMax = {b.max[0], b.max[1], b.max[2]};
            }
            c.sphereGeometry = obc::view(ctx.geometryInfo(owner).plugin_name) == "Sphere";
            m_colliders.push_back(c);
        }
        in.colliders = m_colliders.data();
        in.colliderCount = m_colliders.size();
    }

    void gatherImagesAndContainer(obc::Context &ctx, const obc::Params &p, rfx::StepInputs &in)
    {
        static const obc::ParamList &l = params();
        static const int windImage = paramIndex(l, "wind_image"), spawnImage = paramIndex(l, "spawn_image"),
                         spawnCont = paramIndex(l, "spawn_cont_name");
        const rfx::SmokeParams &sp = m_smoke.params();
        if (sp.use_wind_image && windImage >= 0 && m_wind.load(ctx, p.str(uint32_t(windImage))))
            in.windImage = &m_wind;
        if (sp.spawn_type == 3 && spawnImage >= 0 && m_spawn.load(ctx, p.str(uint32_t(spawnImage))))
            in.spawnImage = &m_spawn;
        if (sp.spawn_type == 2 && spawnCont >= 0) {
            const OBCNode n = ctx.containerParam(uint32_t(spawnCont));
            if (n.h) {
                const OBCBox b = ctx.geometryBox(n);
                if (b.valid) {
                    const bool mesh = m_outline.set(ctx, n, b);
                    in.spawnOutline = &m_outline;
                    OBCMat4 wm{};
                    if (ctx.worldMatrix(n, &wm) == OBC_OK)
                        in.spawnWorld = toMat4(wm);
                    if (!mesh && !m_outlineNoted) {
                        ctx.approximate("RFxSmoke: Container spawn uses the spawn container's box outline (no mesh boundary)");
                        m_outlineNoted = true;
                    }
                }
            }
        }
    }

    OBCResult publish(obc::Context &ctx, OBCNode self, const rfx::StepInputs &in)
    {
        const size_t n = m_smoke.alive();
        if (n == 0) {
            ctx.clearParticles();
            ctx.setBoxOverride(self, nullptr);
            return OBC_OK;
        }
        OBCParticle *out = ctx.beginParticles(uint32_t(n));
        if (!out)
            return OBC_ERR_NOT_AVAILABLE;
        const float width = float(m_smoke.laws().spriteWidthPerSize);
        // One record per particle; LatLong's trim drops some (kept as zero-size records at the end of
        // their chunk would show nothing, but the count must be exact: trimmed sets are compacted).
        m_drawn.assign(n, 1);
        const OBCResult filled = ctx.parallelFor(uint32_t(n), 4096, [&](uint32_t b, uint32_t e) {
            for (uint32_t i = b; i < e; ++i) {
                rfx::Sprite sp;
                OBCParticle &q = out[i];
                if (!m_smoke.sprite(m_smoke.particle(i), sp)) {
                    m_drawn[i] = 0;
                    continue;
                }
                q.x = float(sp.centre.x);
                q.y = float(sp.centre.y);
                q.z = float(sp.centre.z);
                q.rotation = sp.rotation;
                q.width = sp.size[0] * width;
                q.height = sp.size[1] * width;
                q.random = sp.rho;
                q.life = sp.t;
                q.r = sp.rgba[0];
                q.g = sp.rgba[1];
                q.b = sp.rgba[2];
                q.a = sp.rgba[3];
                q.tile = 0;
                q.age = sp.age;
                q.index = sp.index;
                q._reserved = 0;
            }
        });
        if (filled != OBC_OK)
            return filled;
        uint32_t count = uint32_t(n);
        if (std::find(m_drawn.begin(), m_drawn.end(), 0) != m_drawn.end()) {
            count = 0;
            for (size_t i = 0; i < n; ++i)
                if (m_drawn[i])
                    out[count++] = out[i];
        }
        if (count == 0) {
            ctx.clearParticles();
            ctx.setBoxOverride(self, nullptr);
            return OBC_OK;
        }
        const rfx::BatchState b = m_smoke.batch();
        OBCParticleSettings st{};
        st.struct_size = sizeof st;
        st.space = b.reference == 1 ? OBC_PARTICLES_WORLD : OBC_PARTICLES_LOCAL;
        st.billboard = b.billboard == 1 && !b.globe ? OBC_BILLBOARD_CAMERA : (b.plane == 1 ? OBC_BILLBOARD_PLANE_XZ : OBC_BILLBOARD_PLANE_XY);
        st.flags = (b.sort ? uint32_t(OBC_PARTICLES_SORT) : 0u) | (b.depthWrite ? uint32_t(OBC_PARTICLES_DEPTH_WRITE) : 0u);
        st.tiles_h = st.tiles_v = 1;
        const OBCResult r = ctx.publishParticles(count, st);
        // BOUNDING_BOX (PRT§11.2 [V]): centre ± size on x / y, the centre on z, in the container's space.
        OBCBox box{};
        bool any = false;
        for (uint32_t i = 0; i < count; ++i) {
            const OBCParticle &q = out[i];
            const double hx = q.width / width, hy = q.height / width;
            const double lo[3] = {q.x - hx, q.y - hy, q.z}, hi[3] = {q.x + hx, q.y + hy, q.z};
            for (int k = 0; k < 3; ++k) {
                box.min[k] = any ? std::min(box.min[k], lo[k]) : lo[k];
                box.max[k] = any ? std::max(box.max[k], hi[k]) : hi[k];
            }
            any = true;
        }
        if (b.reference == 1) { // world → the container's space
            const rfx::Affine inv = rfx::Affine::fromMat4(in.emitterWorld).inverse();
            OBCBox l{};
            for (int c = 0; c < 8; ++c) {
                const Vec3 v = inv.point({(c & 1) ? box.max[0] : box.min[0], (c & 2) ? box.max[1] : box.min[1], (c & 4) ? box.max[2] : box.min[2]});
                const double w[3] = {v.x, v.y, v.z};
                for (int k = 0; k < 3; ++k) {
                    l.min[k] = c ? std::min(l.min[k], w[k]) : w[k];
                    l.max[k] = c ? std::max(l.max[k], w[k]) : w[k];
                }
            }
            box = l;
        }
        box.valid = 1;
        ctx.setBoxOverride(self, &box);
        return r;
    }

    rfx::Smoke m_smoke;
    bool m_seeded = false, m_forceParams = false, m_outlineNoted = false;
    uint64_t m_rev = ~0ull;
    std::vector<rfx::Modifier> m_mods;
    std::vector<rfx::ColliderSource> m_colliders;
    std::vector<uint8_t> m_drawn;
    HostImage m_wind, m_spawn;
    SpawnOutline m_outline;
};

// --- the modifiers (parameters only; read by RFxSmoke) ----------------------------------------------

template<typename P> obc::ClassSpec functionSpec(const char *icon, uint32_t kind = OBC_KIND_CONTAINER_FUNCTION)
{
    obc::ClassSpec s;
    s.kind = kind;
    s.name = P::Name;
    s.displayName = P::DisplayName;
    s.folder = P::Folder;
    s.icon = icon;
    s.enginesListed = P::EnginesListed;
    s.enginesEffective = OBC_ENGINE_V3; // they act only through an RFxSmoke of a Legacy scene (PRT§0)
    return s;
}

#define RFX_FUNCTION(Cls, Kind)                                                                                         \
    class Cls                                                                                                           \
    {                                                                                                                   \
    public:                                                                                                             \
        struct P {                                                                                                      \
            static constexpr const char *Name = obc::plugins::Cls::Name;                                                \
            static constexpr const char *DisplayName = obc::plugins::Cls::DisplayName;                                  \
            static constexpr const char *Folder = obc::plugins::Cls::Folder;                                            \
            static constexpr uint32_t EnginesListed = obc::plugins::Cls::EnginesListed;                                 \
        };                                                                                                              \
        static obc::ClassSpec spec() { return functionSpec<P>("icons/" #Cls ".svg", Kind); }                           \
        static const obc::ParamList &params() { return obc::plugins::Cls::params(); }                                   \
    };

RFX_FUNCTION(RFxTurb, OBC_KIND_CONTAINER_FUNCTION)
RFX_FUNCTION(RFxVortex, OBC_KIND_CONTAINER_FUNCTION)
RFX_FUNCTION(RFxMagnet, OBC_KIND_CONTAINER_FUNCTION)
RFX_FUNCTION(RFxLatLong, OBC_KIND_CONTAINER_FUNCTION)
RFX_FUNCTION(RFxColliderTgt, OBC_KIND_CONTAINER_FUNCTION)
RFX_FUNCTION(RfxColliderSrc, OBC_KIND_CONTAINER_FUNCTION)
// The scene's collider registry (PRT§1.4.5): Spheres / Boxes are stored and shown and limit nothing.
// It is added by `<scene>*FUNCTION SET` only, never automatically (PRT§5.1 [V], §6.3).
RFX_FUNCTION(RFxCollisionManager, OBC_KIND_SCENE_FUNCTION)

// --- the shaders ------------------------------------------------------------------------------------

template<typename P> obc::ClassSpec shaderSpec(const char *icon, const char *stage)
{
    obc::ClassSpec s;
    s.kind = OBC_KIND_SHADER;
    s.name = P::Name;
    s.displayName = P::DisplayName;
    s.folder = P::Folder;
    s.icon = icon;
    s.enginesListed = P::EnginesListed;
    s.enginesEffective = OBC_ENGINE_V3; // classic shaders act in Legacy scenes only
    s.stage = stage;
    return s;
}

void put4(float *dst, double a, double b, double c, double d)
{
    dst[0] = float(a);
    dst[1] = float(b);
    dst[2] = float(c);
    dst[3] = float(d);
}

// RFx2DSphere (PRT§1.5): v[0] = (ColorMode, Radius / 100, Blend / 100, 0).
class RFx2DSphere
{
public:
    static obc::ClassSpec spec() { return shaderSpec<P>("icons/RFx2DSphere.svg", "stages/RFx2DSphere.glsl"); }
    static const obc::ParamList &params() { return obc::plugins::RFx2DSphere::params(); }
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        using namespace obc::plugins::RFx2DSphere;
        const obc::Params p = ctx.params();
        put4(out.uniforms, double(std::clamp(int(p.i(P_ColorMode)), 0, 2)), std::max(p.f(P_Radius), 1.0) / 100, p.f(P_Blend) / 100, 0);
        return true;
    }

private:
    struct P {
        static constexpr const char *Name = obc::plugins::RFx2DSphere::Name, *DisplayName = obc::plugins::RFx2DSphere::DisplayName,
                                    *Folder = obc::plugins::RFx2DSphere::Folder;
        static constexpr uint32_t EnginesListed = obc::plugins::RFx2DSphere::EnginesListed;
    };
};

// RFxClouds (PRT§1.5): v[0] = (Brightness, TurbScaleX, TurbScaleY, TurbSpeed) / 100.
class RFxClouds
{
public:
    static obc::ClassSpec spec() { return shaderSpec<P>("icons/RFxClouds.svg", "stages/RFxClouds.glsl"); }
    static const obc::ParamList &params() { return obc::plugins::RFxClouds::params(); }
    bool shade(obc::Context &ctx, OBCStageParams &out) const
    {
        using namespace obc::plugins::RFxClouds;
        const obc::Params p = ctx.params();
        put4(out.uniforms, p.f(P_Brightness) / 100, p.f(P_TurbScaleX) / 100, p.f(P_TurbScaleY) / 100, p.f(P_TurbSpeed) / 100);
        return true;
    }

private:
    struct P {
        static constexpr const char *Name = obc::plugins::RFxClouds::Name, *DisplayName = obc::plugins::RFxClouds::DisplayName,
                                    *Folder = obc::plugins::RFxClouds::Folder;
        static constexpr uint32_t EnginesListed = obc::plugins::RFxClouds::EnginesListed;
    };
};

// RFxFlame (PRT§1.5): no parameters.
class RFxFlame
{
public:
    static obc::ClassSpec spec() { return shaderSpec<P>("icons/RFxFlame.svg", "stages/RFxFlame.glsl"); }
    static const obc::ParamList &params() { return obc::plugins::RFxFlame::params(); }
    bool shade(obc::Context &, OBCStageParams &) const { return true; }

private:
    struct P {
        static constexpr const char *Name = obc::plugins::RFxFlame::Name, *DisplayName = obc::plugins::RFxFlame::DisplayName,
                                    *Folder = obc::plugins::RFxFlame::Folder;
        static constexpr uint32_t EnginesListed = obc::plugins::RFxFlame::EnginesListed;
    };
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.realfx", OBC_VERSION(1, 0, 0), "RealFX: RFxSmoke particles, their modifiers and shaders (Legacy)", RFxSmoke,
                  RFxTurb, RFxVortex, RFxMagnet, RFxLatLong, RFxColliderTgt, RfxColliderSrc, RFxCollisionManager, RFx2DSphere, RFxClouds,
                  RFxFlame)
