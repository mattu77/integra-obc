// CFxExplode (specs/plugins/b4c.md PB4C§6): every active child flies from its place at draw time:
// t_i = duration·f_i, offset = v_i·t_i + (0, −gravity·t_i²/10, 0) [V exact], v_i of magnitude
// force·(1 − u_i·force_spread/100) along +y turned by a random angle within ±opening_angle/2 in
// the xy plane, then by rotate_x about x and rotate_y about z [V]; use_axis keeps the chosen
// components; use_rotation adds a spin growing with rotation_force·t [V coarse]. The random
// values are OBC's own per `random_seed` (PB4A-Q7 [I]). Nothing is stored (PB4C§0).
#include "CFxExplodeParams.h"

#include <ContainerFxKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::plugins::CFxExplode;
namespace cfx = obc::cfx;

namespace {

class CFxExplode
{
public:
    static constexpr bool kAxes[7][3] = {{true, false, false}, {false, true, false}, {false, false, true}, {true, true, false},
                                         {true, false, true},  {false, true, true}, {true, true, true}};
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/CFxExplode.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_ADJUST_CHILDREN;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::CFxExplode::params(); }

    void onParamChanged(obc::Context &ctx, uint32_t index) { cfx::clampProgress(ctx, index); }

    OBCResult execute(obc::Context &ctx)
    {
        m_fx.clear();
        const obc::Params p = ctx.params();
        const cfx::Timing t = cfx::timingFrom(p);
        const std::vector<cfx::Child> kids = cfx::children(ctx, ctx.self(), t.order, t.orderDirection);
        if (kids.empty())
            return OBC_OK;
        bool approx = false;
        const std::vector<double> f = cfx::weights(t, kids.size(), &approx);
        const double duration = p.f(P_duration), opening = p.f(P_opening_angle), force = p.f(P_force), spread = p.f(P_force_spread) / 100.0;
        const double gravity = p.f(P_gravity), rotForce = p.f(P_rotation_force);
        const bool spin = p.b(P_use_rotation);
        const auto &use = kAxes[std::clamp(int(p.i(P_use_axis)), 0, 6)];
        const uint64_t seed = uint64_t(p.i(P_random_seed));
        const cfx::Mat4 turn = cfx::Mat4::rotationZ(p.f(P_rotate_y)) * cfx::Mat4::rotationX(p.f(P_rotate_x));
        bool random = false;
        for (size_t i = 0; i < kids.size(); ++i) {
            const double ti = duration * f[i];
            // The random direction and strength per child (own generator).
            const double ua = cfx::unitHash(seed, i, 1), um = cfx::unitHash(seed, i, 2), us = cfx::unitHash(seed, i, 3);
            const double angle = (ua - 0.5) * opening;
            const double mag = force * (1 - um * spread);
            random = random || opening != 0 || spread != 0;
            cfx::Vec3 v = turn.mapVector({-std::sin(obc::math::radians(angle)) * mag, std::cos(obc::math::radians(angle)) * mag, 0});
            if (!use[0])
                v.x = 0;
            if (!use[1])
                v.y = 0;
            if (!use[2])
                v.z = 0;
            cfx::Vec3 d{v.x * ti, v.y * ti - gravity * ti * ti / 10, v.z * ti};
            cfx::ChildFx &fx = m_fx.add(kids[i].node.h);
            fx.before = cfx::Mat4::translation(d);
            fx.hasBefore = true;
            if (spin && rotForce != 0 && ti != 0) {
                // A spin about the child's box centre, growing with rotation_force·t [I: /100 keeps the
                // default small, as measured].
                const double a = (us - 0.5) * 2 * rotForce * ti / 100.0 * 360.0 / 36.0;
                fx.after = cfx::aboutPivot(cfx::anchorPoint(1, 1, kids[i].box), cfx::Mat4::rotationZ(a));
                fx.hasAfter = true;
                random = true;
            }
        }
        if (random || approx)
            ctx.approximate("CFxExplode: own random generator for directions, spread and spin (PB4A-Q7)");
        return OBC_OK;
    }

    void adjustMatrix(obc::Context &ctx, OBCNode owner, OBCMat4 &local) const
    {
        if (owner.h != ctx.self().h)
            m_fx.adjustMatrix(owner, local);
    }

private:
    cfx::ChildFxTable m_fx;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.cfxexplode", OBC_VERSION(1, 0, 0), "CFX Explode container effect (children thrown apart)", CFxExplode)
