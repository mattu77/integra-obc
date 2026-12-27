// Particle sets of plugins (SDK ABI 1.22, specs/plugins/sdk/api.md SKA§34): what a GEOMETRY or
// RENDERER_SHADER instance publishes through PRTC each frame, shared without copies between the
// live scene (which owns a small pool of buffers per container), the evaluated scene's draw items
// and the renderer (one instance-buffer upload per frame, instanced quads).
#pragma once

#include "Geometry.h"

#include "obc/plugin.h"

#include <QImage>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace obc::render {

struct ParticleSet {
    std::vector<OBCParticle> particles; // room for `capacity`; the first `count` are drawn
    quint32 count = 0;
    OBCParticleSettings settings{};
    QImage image;           // V4: the texture (RGBA8888; null: none, the quads are drawn white)
    BoundingBox box;        // the reported extent in the set's space (LOCAL: the container's, WORLD: the world's)
    BoundingBox drawBox;    // the drawn quads' extent (any orientation), same space
    quint64 revision = 0;   // a new value with every publish
    const void *publisher = nullptr; // the publishing instance (InstanceRecord)
    double time = 0;        // the simulated seconds since the publisher's reset (the stage's field time)
};

// Per container that hosts a particle class: the buffers and the published set.
struct ParticleState {
    std::vector<std::shared_ptr<ParticleSet>> pool; // a buffer is reused once nothing else holds it
    std::shared_ptr<ParticleSet> begun;             // PRTC.begin until publish / clear
    std::shared_ptr<const ParticleSet> current;     // drawn
    quint64 revision = 0;
};

// The extent of the first `count` particles. `reported` (#c*BOUNDING_BOX, INFO_STATE): each centre ± half the
// sprite in the sprite plane and the centre across it (the measured law of RFxSmoke, particles.md §11.2 [V]:
// centre ± size on x and y, z the centre; the XZ plane: x and z); `drawn` (draw order, culling): a sphere of
// half the diagonal around each centre (any rotation and billboard).
inline void particleBounds(const OBCParticle *p, quint32 count, uint32_t billboard, BoundingBox *reported, BoundingBox *drawn)
{
    *reported = *drawn = BoundingBox{};
    if (!count)
        return;
    const int across = billboard == OBC_BILLBOARD_PLANE_XZ ? 1 : 2; // the axis the sprites do not extend along
    const int vertical = billboard == OBC_BILLBOARD_PLANE_XZ ? 2 : 1;
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    double dlo[3] = {1e300, 1e300, 1e300}, dhi[3] = {-1e300, -1e300, -1e300};
    for (quint32 i = 0; i < count; ++i) {
        const OBCParticle &q = p[i];
        const double r = 0.5 * std::sqrt(double(q.width) * q.width + double(q.height) * q.height);
        const double c[3] = {q.x, q.y, q.z};
        double h[3] = {0.5 * std::abs(q.width), 0, 0};
        h[vertical] = 0.5 * std::abs(q.height);
        h[across] = 0;
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], c[k] - h[k]);
            hi[k] = std::max(hi[k], c[k] + h[k]);
            dlo[k] = std::min(dlo[k], c[k] - r);
            dhi[k] = std::max(dhi[k], c[k] + r);
        }
    }
    if (!(dlo[0] <= dhi[0] && dlo[1] <= dhi[1] && dlo[2] <= dhi[2]))
        return; // non-finite values
    reported->min = {lo[0], lo[1], lo[2]};
    reported->max = {hi[0], hi[1], hi[2]};
    reported->valid = true;
    drawn->min = {dlo[0], dlo[1], dlo[2]};
    drawn->max = {dhi[0], dhi[1], dhi[2]};
    drawn->valid = true;
}

} // namespace obc::render
