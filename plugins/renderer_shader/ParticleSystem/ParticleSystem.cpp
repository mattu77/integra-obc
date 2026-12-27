// The Modern Particle System (specs/plugins/particles.md PRT§1.6, §4.2, §5.3): a RENDERER_SHADER class in
// the V4 material slot. The simulation is plugins/common/particles (obc::prt::Simulator); this module
// feeds it the parameters, steps it on the host's field clock (OBCCallbacks.simulate, SKA§34.2) and
// publishes the live particles through the particle draw service (PRTC, SKA§34.1). The host draws them
// (instanced quads, unlit, the texture of the `texture` parameter) and sorts them per view when
// `sort_particles` is on: the core does not sort, so a set is sorted once, by the camera that draws it.
#include "ParticleSystemParams.h"

#include <ParticleSystemCore.h>

#include <cstddef>
#include <string>
#include <vector>

using namespace obc::plugins::ParticleSystem;

namespace {

// The core's instance record is the host's OBCParticle (SKA§34.1): written in place.
static_assert(sizeof(obc::prt::Instance) == sizeof(OBCParticle), "instance layout");
static_assert(offsetof(obc::prt::Instance, rotation) == offsetof(OBCParticle, rotation), "instance layout");
static_assert(offsetof(obc::prt::Instance, size) == offsetof(OBCParticle, width), "instance layout");
static_assert(offsetof(obc::prt::Instance, seed) == offsetof(OBCParticle, random), "instance layout");
static_assert(offsetof(obc::prt::Instance, t) == offsetof(OBCParticle, life), "instance layout");
static_assert(offsetof(obc::prt::Instance, color) == offsetof(OBCParticle, r), "instance layout");
static_assert(offsetof(obc::prt::Instance, tile) == offsetof(OBCParticle, tile), "instance layout");
static_assert(offsetof(obc::prt::Instance, age) == offsetof(OBCParticle, age), "instance layout");
static_assert(offsetof(obc::prt::Instance, index) == offsetof(OBCParticle, index), "instance layout");
static_assert(ParamCount == uint32_t(obc::prt::ParamCount), "the descriptor and the core's parameter table");

} // namespace

class ParticleSystemShader
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_RENDERER_SHADER;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/ParticleSystem.svg";
        s.enginesListed = s.enginesEffective = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::ParticleSystem::params(); }

    ParticleSystemShader()
    {
        m_numbers.assign(ParamCount, 0.0);
        m_texts.resize(ParamCount);
        m_known.assign(ParamCount, false);
        // The core's chunks on the host's particle workers (PRTC.parallel_for); serial outside simulate.
        m_sim.setParallel([this](unsigned tasks, obc::prt::TaskRef task) {
            if (!m_ctx) {
                for (unsigned i = 0; i < tasks; ++i)
                    task(i);
                return;
            }
            m_ctx->parallelFor(tasks, 1, [&task](uint32_t begin, uint32_t end) {
                for (uint32_t i = begin; i < end; ++i)
                    task(i);
            });
        });
    }

    // Reset Simulation: OBC_SIM_RESET with the next step (SKA§34.1). Build Tile / Alpha / Size X / Y
    // rebuild the custom page's lookups in the original; the curves are parsed on every change here
    // (PRT§1.2.4), so they do nothing.
    OBCResult onButton(obc::Context &c, uint32_t index)
    {
        if (index == P_reset_simulation)
            c.requestReset();
        return OBC_OK;
    }

    OBCResult simulate(obc::Context &c, const OBCSimStep &s)
    {
        const obc::Params p = c.params();
        if (!p.valid() || p.count() < ParamCount)
            return OBC_ERR_GENERIC;
        sync(p);
        OBCMat4 world{};
        obc::prt::Affine emitter;
        if (c.worldMatrix(c.self(), &world) == OBC_OK)
            emitter = obc::prt::Affine::fromColumnMajor(world.m);
        if (s.flags & OBC_SIM_RESET)
            m_sim.reset();
        m_ctx = &c;
        m_sim.simulate(s.dt, int(s.steps), emitter);
        const uint32_t alive = m_sim.alive();
        OBCResult r = OBC_OK;
        if (alive == 0) {
            c.clearParticles();
        } else if (OBCParticle *out = c.beginParticles(alive)) {
            const uint32_t n = m_sim.writeInstances(reinterpret_cast<obc::prt::Instance *>(out), alive);
            r = c.publishParticles(n, settings(c));
        } else {
            r = OBC_ERR_NOT_AVAILABLE;
        }
        m_ctx = nullptr;
        return r;
    }

private:
    obc::prt::Simulator m_sim;
    obc::Context *m_ctx = nullptr; // during simulate (the parallel workers' context)
    uint64_t m_revision = ~0ull;
    std::vector<double> m_numbers;
    std::vector<std::string> m_texts;
    std::vector<bool> m_known;
    std::string m_imageRef;
    OBCImage m_image{0};
    bool m_imageResolved = false;

    // The host's values into the core when the block changed (a SET, an animation channel, a load).
    void sync(const obc::Params &p)
    {
        if (p.revision() == m_revision)
            return;
        m_revision = p.revision();
        for (uint32_t i = 0; i < ParamCount; ++i) {
            switch (obc::prt::kParams[i].kind) {
            case obc::prt::ParamKind::PushButton:
                break;
            case obc::prt::ParamKind::String:
            case obc::prt::ParamKind::Image: {
                const std::string_view v = p.str(i);
                if (!m_known[i] || v != m_texts[i]) {
                    m_texts[i].assign(v.data(), v.size());
                    m_sim.setText(int(i), v);
                    m_known[i] = true;
                }
                break;
            }
            default: {
                const double v = p.f(i);
                if (!m_known[i] || !(v == m_numbers[i])) {
                    m_numbers[i] = v;
                    m_sim.set(int(i), v);
                    m_known[i] = true;
                }
                break;
            }
            }
        }
    }

    OBCImage image(obc::Context &c)
    {
        const std::string &ref = m_sim.params().texture;
        // Again while it is missing: the host may receive the image after the value (a hub fetch).
        if (!m_imageResolved || ref != m_imageRef || (m_image.h == 0 && !ref.empty())) {
            m_imageRef = ref;
            m_image = ref.empty() ? OBCImage{0} : c.resolveImage(ref);
            m_imageResolved = true;
        }
        return m_image;
    }

    OBCParticleSettings settings(obc::Context &c)
    {
        const obc::prt::Params &q = m_sim.params();
        OBCParticleSettings st{};
        st.struct_size = sizeof st;
        st.space = q.reference == obc::prt::Reference::World ? OBC_PARTICLES_WORLD : OBC_PARTICLES_LOCAL;
        // Billboard None: the XY plane of the reference space (PRT§3.1 [I]); Particle: facing the camera.
        st.billboard = q.billboard == obc::prt::Billboard::Particle ? OBC_BILLBOARD_CAMERA : OBC_BILLBOARD_PLANE_XY;
        // Depth test on, depth write off (PRT§4.2); sorted back to front by the drawing view.
        st.flags = (q.sortParticles ? uint32_t(OBC_PARTICLES_SORT) : 0u) | (q.premultiplyAlpha ? uint32_t(OBC_PARTICLES_PREMULTIPLIED) : 0u)
                 | (q.srgb ? uint32_t(OBC_PARTICLES_SRGB) : 0u);
        st.tiles_h = uint32_t(q.tilesH > 0 ? q.tilesH : 1);
        st.tiles_v = uint32_t(q.tilesV > 0 ? q.tilesV : 1);
        // Alpha mask: fragments whose alpha is below threshold % are discarded (PRT§1.6.4).
        st.alpha_threshold = q.alphaMask ? float(q.alphaMaskThreshold / 100.0) : 0.0f;
        st.image = image(c);
        return st;
    }
};

OBC_PLUGIN_MODULE("org.integra.obc.particlesystem", OBC_VERSION(1, 0, 0), "Particle System (Modern renderer shader)", ParticleSystemShader)
