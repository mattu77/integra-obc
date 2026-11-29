// AutoRotate (specs/plugins/b4c.md PB4C§11, [D] / [I], PB4C-Q6): rotates its own container
// continuously, `rotspeed` degrees per evaluated frame about `rotaxis` (Right = positive sense),
// with linear ease ramps of `rotattack` / `rotrelease` frames; Ping Pong oscillates between the two
// angles. The buttons: Ease in (from `startangle`, with the ramp), Ease out, Continue (no ramp),
// Halt. OBC writes the container's rotation in the live pass (the original's stored write is
// open); the behaviour is from the guide only and reported approximate.
#include "AutoRotateParams.h"

#include <ContainerFxKit.h>

#include <algorithm>
#include <cmath>

using namespace obc::plugins::AutoRotate;

namespace {

class AutoRotate
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/AutoRotate.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::AutoRotate::params(); }

    void onButton(obc::Context &ctx, uint32_t index)
    {
        const obc::Params p = ctx.params();
        switch (index) {
        case P_rotstart: // Ease in: from the starting angle with the attack ramp
            m_angle = p.f(P_startangle);
            m_haveAngle = true;
            m_running = true;
            m_rampFrames = int(p.i(P_rotattack));
            m_ramp = 0;
            m_release = -1;
            break;
        case P_rotstop: // Ease out: the release ramp, then halt
            m_release = int(p.i(P_rotrelease));
            m_releaseLeft = m_release;
            break;
        case P_rotrun: // Continue without a ramp
            m_running = true;
            m_rampFrames = 0;
            m_release = -1;
            break;
        case P_rothalt:
            m_running = false;
            m_release = -1;
            break;
        default:
            break;
        }
    }

    OBCResult execute(obc::Context &ctx)
    {
        const OBCNode self = ctx.self();
        if (!self.h)
            return OBC_OK;
        const obc::Params p = ctx.params();
        const int axis = std::clamp(int(p.i(P_rotaxis)), 0, 2);
        OBCVec3 r = ctx.rotation(self);
        if (!m_haveAngle) {
            m_angle = axis == 0 ? r.x : axis == 1 ? r.y : r.z;
            m_haveAngle = true;
        }
        if (!m_running || p.f(P_rotspeed) == 0)
            return OBC_OK;
        double factor = 1;
        if (m_rampFrames > 0) {
            factor = double(m_ramp + 1) / double(m_rampFrames);
            if (++m_ramp >= m_rampFrames)
                m_rampFrames = 0;
        }
        if (m_release >= 0) {
            factor *= m_release > 0 ? double(m_releaseLeft) / double(m_release) : 0.0;
            if (--m_releaseLeft < 0) {
                m_running = false;
                m_release = -1;
            }
        }
        const double step = p.f(P_rotspeed) * factor;
        if (p.i(P_pingpong) == 1) {
            const double a1 = std::min(p.f(P_ppang1), p.f(P_ppang2)), a2 = std::max(p.f(P_ppang1), p.f(P_ppang2));
            m_angle += m_forward ? step : -step;
            if (m_angle >= a2) {
                m_angle = a2;
                m_forward = false;
            } else if (m_angle <= a1) {
                m_angle = a1;
                m_forward = true;
            }
        } else {
            m_angle += p.i(P_rotmode) == 0 ? step : -step;
            m_angle = std::fmod(m_angle, 360.0);
            if (m_angle < 0)
                m_angle += 360;
        }
        (axis == 0 ? r.x : axis == 1 ? r.y : r.z) = m_angle;
        ctx.setRotation(self, r);
        ctx.approximate("AutoRotate: per-frame rotation from the guide's description only (PB4C-Q6)");
        return OBC_OK;
    }

private:
    double m_angle = 0;
    bool m_haveAngle = false;
    bool m_running = true; // continuous once the speed is set [I]
    bool m_forward = true;
    int m_rampFrames = 0, m_ramp = 0;
    int m_release = -1, m_releaseLeft = 0;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.autorotate", OBC_VERSION(1, 0, 0), "Auto Rotate (rotates its container continuously)", AutoRotate)
