// RFxSmoke's simulation (PRT§1.2.6 as measured in PRT§11.3, §1.3 emission / births / forces / look,
// §1.4 the modifiers in stored order). The step order is documented with `Laws` (RealFxParams.h).
#include "RealFxKit.h"

#include <algorithm>
#include <cmath>

namespace obc::rfx {

namespace {

constexpr double kSqrt3 = 1.7320508075688772;

enum HashPurpose : uint64_t { HJitter = 0, HScatter = 8 };

uint32_t packRgba(const float c[4])
{
    auto b = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return b(c[0]) | (b(c[1]) << 8) | (b(c[2]) << 16) | (b(c[3]) << 24);
}

// The (x, y) coordinates of a point in the particle plane (PRT§3.1: XY → (x, y), XZ → (x, −z)).
inline void planeCoords(int plane, const Vec3 &p, double &x, double &y)
{
    x = p.x;
    y = plane == 1 ? -p.z : p.y;
}

double spreadPercent(bool percent, double value, double spread, double s)
{
    return percent ? value * (1.0 + spread / 100.0 * s) : value + spread * s;
}

} // namespace

// The forces and inputs of one step, compiled from the parameters, the laws and the step's inputs.
struct Smoke::StepModel {
    double dt = 0.02;
    uint64_t step = 0;
    bool world = false;
    Affine emitter, toSim, simToEmitter;

    Vec3 gravity{};    // Δv per field (units/s)
    Vec3 wind{};       // constant wind velocity (units/s)
    Vec3 jitter{};     // T·√dt·√3 (ξ = S()·√3)
    bool hasJitter = false;
    double drag = 1;
    bool hasDrag = false;

    bool windImage = false;
    const uint8_t *windPx = nullptr;
    int windW = 0, windH = 0;
    double windRangeX = 0, windRangeY = 0, windForce = 0;
    int plane = 0;

    std::vector<MagnetLaw> magnets;
    struct Relax {
        std::vector<Vec3> *w = nullptr;
        bool turb = true;
        TurbLaw t;
        VortexLaw v;
        double k = 1;
    };
    std::vector<Relax> relax;

    bool hasTarget = false, bounceOn = true, fadeOn = false;
    double fadeRange = 0.2;
    std::vector<ColliderShape> colliders;

    bool globe = false;
    LatLongLaw latLong;

    SpawnShape spawn;
    Emission emission;
    double lifeScale = 1;
    bool followPath = false;
};

Smoke::Smoke(uint64_t seed) : m_seed(seed), m_rng(seed), m_sm(std::make_unique<StepModel>())
{
    setParams(m_params);
}

Smoke::~Smoke() = default;
Smoke::Smoke(Smoke &&) noexcept = default;
Smoke &Smoke::operator=(Smoke &&) noexcept = default;

void Smoke::setSeed(uint64_t seed)
{
    m_seed = seed;
    if (m_step == 0 && m_births == 0) {
        m_rng.reseed(seed);
        for (ModState &s : m_mods)
            s.noise.reseed(seed ^ (uint64_t(s.ordinal + 1) * 0x9E3779B97F4A7C15ull));
    }
}

void Smoke::setFieldRate(double rate) { m_rate = rate > 0 && std::isfinite(rate) ? rate : 50.0; }

void Smoke::setLaws(const Laws &laws) { m_laws = laws; }

void Smoke::setParams(const SmokeParams &p)
{
    m_params = p;
    if (!m_curvesParsed || m_alphaText != p.alpha_curve) {
        m_alpha.parse(p.alpha_curve, SmokeParams().alpha_curve, 2);
        m_alphaText = p.alpha_curve;
    }
    if (!m_curvesParsed || m_colorText != p.color) {
        m_color.parse(p.color, SmokeParams().color, 4);
        m_colorText = p.color;
    }
    m_curvesParsed = true;
}

void Smoke::reset()
{
    m_particles.clear();
    for (ModState &s : m_mods) {
        s.w.clear();
        s.noise.reseed(m_seed ^ (uint64_t(s.ordinal + 1) * 0x9E3779B97F4A7C15ull));
    }
    if (!m_laws.resetKeepsEmission)
        m_emit = 0;
    m_pending = 0;
    m_time = 0;
    m_step = 0;
    m_births = 0;
    m_rng.reseed(m_seed);
    m_needPreroll = true;
}

int Smoke::stepsForTime(double t, double rate) { return t > 0 ? int(std::lround(t * rate)) : 0; }

void Smoke::simulate(const StepInputs &in, int steps)
{
    if (m_needPreroll) {
        m_needPreroll = false;
        if (m_laws.prerollIgnoresFreeze || !m_params.freeze_motion)
            for (int i = 0; i < m_params.preroll_fields; ++i)
                stepOnce(in);
    }
    if (m_params.freeze_motion)
        return;
    for (int i = 0; i < steps; ++i)
        stepOnce(in);
}

void Smoke::syncModStates(const StepInputs &in)
{
    for (ModState &s : m_mods)
        s.used = false;
    int ordinal = 0;
    for (size_t i = 0; i < in.modifierCount; ++i) {
        const Modifier &m = in.modifiers[i];
        if (m.kind != ModKind::Turb && m.kind != ModKind::Vortex)
            continue;
        const int ord = ordinal++;
        auto it = std::find_if(m_mods.begin(), m_mods.end(), [&](const ModState &s) { return s.id == m.id && s.kind == m.kind; });
        if (it != m_mods.end()) {
            it->used = true;
            continue;
        }
        ModState s;
        s.id = m.id;
        s.kind = m.kind;
        s.ordinal = ord;
        s.used = true;
        s.w.assign(m_particles.size(), Vec3{});
        s.noise.reseed(m_seed ^ (uint64_t(ord + 1) * 0x9E3779B97F4A7C15ull));
        m_mods.push_back(std::move(s));
    }
    m_mods.erase(std::remove_if(m_mods.begin(), m_mods.end(), [](const ModState &s) { return !s.used; }), m_mods.end());
}

void Smoke::compile(const StepInputs &in)
{
    StepModel &sm = *m_sm;
    const SmokeParams &p = m_params;
    const Laws &L = m_laws;
    sm.dt = 1.0 / m_rate;
    sm.step = m_step;
    sm.emitter = Affine::fromMat4(in.emitterWorld);
    sm.world = p.reference == 1;
    sm.toSim = sm.world ? sm.emitter : Affine{};
    sm.simToEmitter = sm.world ? sm.emitter.inverse() : Affine{};
    sm.plane = p.ParticlePlane == 1 ? 1 : 0;

    // Built-in forces (PRT§1.3.5).
    sm.windImage = p.use_wind_image && in.windImage && in.windImage->width() > 0 && in.windImage->height() > 0
                   && in.windImage->rgba8() && p.wind_image_range_x > 0 && p.wind_image_range_y > 0;
    sm.gravity = Vec3{0, -p.gravity * L.gravityScale, 0};
    sm.wind = Vec3{};
    if (!sm.windImage)
        sm.wind = windVelocity(p.wind_force * L.windScale, p.wind_rot_x, p.wind_rot_z);
    else {
        sm.windPx = in.windImage->rgba8();
        sm.windW = in.windImage->width();
        sm.windH = in.windImage->height();
        sm.windRangeX = p.wind_image_range_x;
        sm.windRangeY = p.wind_image_range_y;
        sm.windForce = p.wind_force * L.windScale;
    }
    const double js = std::sqrt(sm.dt) * kSqrt3 * L.turbulenceScale;
    sm.jitter = Vec3{p.turbulence_x, p.turbulence_y, p.turbulence_z} * js;
    sm.hasJitter = p.turbulence_x != 0 || p.turbulence_y != 0 || p.turbulence_z != 0;
    sm.drag = dragFactor(p.air_resistance, L.dragPerFieldDivisor);
    sm.hasDrag = p.air_resistance != 0;

    // Modifiers in stored order (PRT§1.4).
    syncModStates(in);
    sm.magnets.clear();
    sm.relax.clear();
    sm.hasTarget = false;
    sm.colliders.clear();
    sm.globe = false;
    for (size_t i = 0; i < in.modifierCount; ++i) {
        const Modifier &m = in.modifiers[i];
        ModState *st = nullptr;
        if (m.kind == ModKind::Turb || m.kind == ModKind::Vortex)
            for (ModState &s : m_mods)
                if (s.id == m.id && s.kind == m.kind)
                    st = &s;
        if (!m.active)
            continue;
        switch (m.kind) {
        case ModKind::Magnet: {
            MagnetLaw law;
            law.centre = sm.toSim.point({m.magnet.CenterX, m.magnet.CenterY, m.magnet.CenterZ});
            law.amount = m.magnet.Amount * L.magnetAmountScale;
            law.power = m.magnet.PowerLaw;
            law.minClamp = m.magnet.MinClamp;
            sm.magnets.push_back(law);
            break;
        }
        case ModKind::Turb: {
            StepModel::Relax r;
            r.w = &st->w;
            r.turb = true;
            r.t.amount = m.turb.Amount * L.turbAmountScale;
            r.t.invWavelength = m.turb.Wavelength > 0 ? 1.0 / m.turb.Wavelength : 1.0;
            r.t.time = m_time * m.turb.UpdateRate * L.turbUpdateRateToHz;
            r.t.noise = &st->noise;
            r.k = relaxFactor(sm.dt, m.turb.Inertia * L.inertiaToSeconds);
            sm.relax.push_back(r);
            break;
        }
        case ModKind::Vortex: {
            StepModel::Relax r;
            r.w = &st->w;
            r.turb = false;
            r.v.centre = sm.toSim.point({m.vortex.CenterX, m.vortex.CenterY, m.vortex.CenterZ});
            const Vec3 axis = (rotY(m.vortex.RotY) * rotX(m.vortex.RotX)).vector({0, 1, 0});
            r.v.axis = sm.toSim.vector(axis).normalized();
            r.v.amount = m.vortex.Amount * L.vortexAmountScale;
            r.k = relaxFactor(sm.dt, m.vortex.Inertia * L.inertiaToSeconds);
            sm.relax.push_back(r);
            break;
        }
        case ModKind::LatLong:
            if (!sm.globe) {
                const LatLongParams &g = m.latLong;
                LatLongLaw &l = sm.latLong;
                sm.globe = true;
                l.radius = g.UpdateFromGlobe && in.globeRadius > 0 ? in.globeRadius : g.Radius;
                l.lon0 = obc::math::radians(g.SpawnLong0);
                l.lon1 = obc::math::radians(g.SpawnLong1);
                l.sinLat0 = std::sin(obc::math::radians(g.SpawnLat0));
                l.sinLat1 = std::sin(obc::math::radians(g.SpawnLat1));
                l.alt0 = g.SpawnAlt0;
                l.alt1 = g.SpawnAlt1;
                l.trim = g.TrimRadius;
                l.sizeScale = g.NormSize ? l.radius / 100.0 : 1.0;
                l.orientation = g.Orientation;
            }
            break;
        case ModKind::ColliderTgt:
            if (!sm.hasTarget) {
                sm.hasTarget = true;
                sm.bounceOn = m.target.IsBounce;
                sm.fadeOn = m.target.ProximityFade;
                sm.fadeRange = m.target.FadeRange / 100.0;
                const uint8_t mask = m.target.mask();
                const Affine toSim = sm.world ? Affine{} : sm.emitter.inverse();
                for (size_t c = 0; c < in.colliderCount; ++c)
                    if (in.colliders[c].params.mask() & mask)
                        sm.colliders.push_back(colliderShape(in.colliders[c], toSim));
            }
            break;
        }
    }

    // Births (PRT§1.3.3, §1.3.4).
    sm.spawn.type = p.spawn_type == 1 ? 1 : 0;
    sm.spawn.half = Vec3{p.spawn_range_x, p.spawn_range_y, p.spawn_range_z} * L.spawnRangeToHalfExtent;
    sm.spawn.range = p.spawn_offset / 100.0;
    const double ax = p.opening_angle_x;
    const double az = p.opening_angle_lock ? std::min(ax, 180.0) : p.opening_angle_z;
    sm.emission.halfAx = ax * L.openingAngleToHalf;
    sm.emission.halfAz = az * L.openingAngleToHalf;
    sm.emission.alignToCenter = p.initial_align_to_spawn_center;
    const double twist = L.twistIsStatic ? p.opening_angle_twist : p.opening_angle_twist * m_time;
    sm.emission.orient = rotX(p.initial_rot_x) * rotZ(p.initial_rot_z) * rotY(twist);
    sm.lifeScale = p.life_time_scale / 100.0;
    sm.followPath = p.rot_follow_path;
}

void Smoke::update(size_t begin, size_t end)
{
    const StepModel &sm = *m_sm;
    const double dt = sm.dt;
    const double lifeFields = (m_laws.liveDeathAcceleration ? sm.lifeScale : 1.0) * m_rate;
    for (size_t i = begin; i < end; ++i) {
        Particle &q = m_particles[i];
        // 2. the move: p ← p + (v + wind + Σw)·dt (newborns included)
        Vec3 vel = q.v + sm.wind;
        if (sm.windImage) {
            const Vec3 pe = sm.world ? sm.simToEmitter.point(q.p) : q.p;
            double x, y;
            planeCoords(sm.plane, pe, x, y);
            const double u = x / sm.windRangeX + 0.5, v = 0.5 - y / sm.windRangeY;
            if (u >= 0 && u < 1 && v >= 0 && v < 1) {
                const int px = std::min(int(u * sm.windW), sm.windW - 1), py = std::min(int(v * sm.windH), sm.windH - 1);
                const uint8_t *t = sm.windPx + (size_t(py) * size_t(sm.windW) + size_t(px)) * 4;
                auto comp = [&](uint8_t b) {
                    return std::clamp((double(b) - m_laws.windImageNeutral) / m_laws.windImageHalfRange, -1.0, 1.0);
                };
                vel += Vec3{comp(t[0]), comp(t[1]), comp(t[2])} * sm.windForce;
            }
        }
        for (const StepModel::Relax &r : sm.relax)
            vel += (*r.w)[i];
        q.p += vel * dt;
        // 3. collisions (PRT§1.4.5), ageing
        bool dead = false;
        if (sm.hasTarget && !sm.colliders.empty()) {
            double fade = 1;
            for (size_t c = 0; c < sm.colliders.size(); ++c) {
                const ColliderShape &shape = sm.colliders[c];
                const uint64_t scatter = shape.random > 0 ? hash64(m_seed, q.index, sm.step, HScatter + c) : 0;
                if (collide(shape, q.p, q.v, scatter) && !sm.bounceOn) {
                    dead = true;
                    break;
                }
                if (sm.fadeOn) {
                    const double range = sm.fadeRange * shape.fadeSize;
                    const double f = range > 0 ? std::clamp(surfaceDistance(shape, q.p) / range, 0.0, 1.0) : 1.0;
                    fade = std::min(fade, f);
                }
            }
            q.fade = float(fade);
        } else {
            q.fade = 1;
        }
        if (sm.followPath) {
            double x, y;
            planeCoords(sm.plane, vel, x, y);
            q.heading = float(obc::math::degrees(std::atan2(y, x)));
        }
        ++q.fields;
        q.age = q.fields * dt;
        if (dead || double(q.fields) >= q.life * lifeFields - 1e-9) {
            m_dead[i] = 1;
            continue;
        }
        // 4. velocity after the move: drag, gravity, magnets, turbulence; modifier components
        if (sm.hasDrag)
            q.v = q.v * sm.drag;
        Vec3 a{};
        for (const MagnetLaw &m : sm.magnets)
            a += magnetAccel(m, q.p);
        q.v += sm.gravity + a * dt;
        if (sm.hasJitter) {
            const uint64_t h = hash64(m_seed, q.index, sm.step, HJitter);
            q.v.x += sm.jitter.x * (2.0 * unit21(h, 0) - 1.0);
            q.v.y += sm.jitter.y * (2.0 * unit21(h, 1) - 1.0);
            q.v.z += sm.jitter.z * (2.0 * unit21(h, 2) - 1.0);
        }
        for (const StepModel::Relax &r : sm.relax) {
            Vec3 &w = (*r.w)[i];
            const Vec3 u = r.turb ? turbTarget(r.t, q.p) : vortexTarget(r.v, q.p);
            w += (u - w) * r.k;
        }
    }
}

void Smoke::compactDead()
{
    const size_t n = m_particles.size();
    size_t out = 0;
    for (size_t i = 0; i < n; ++i) {
        if (m_dead[i])
            continue;
        if (out != i) {
            m_particles[out] = m_particles[i];
            for (ModState &s : m_mods)
                s.w[out] = s.w[i];
        }
        ++out;
    }
    m_particles.resize(out);
    for (ModState &s : m_mods)
        s.w.resize(out);
}

void Smoke::stepOnce(const StepInputs &in)
{
    compile(in);
    // Number of Particles lowered: the highest pool indices go first (PRT§1.3.1).
    const size_t cap = size_t(std::max(0, m_params.number_of_particles));
    if (m_particles.size() > cap) {
        m_particles.resize(cap);
        for (ModState &s : m_mods)
            s.w.resize(cap);
    }
    // 1. births, then 2 … 4 for every particle (PRT§11.3).
    emit(in);
    const size_t n = m_particles.size();
    m_dead.assign(n, 0);
    if (n) {
        if (m_parallel && n >= 2048)
            m_parallel(n, [this](size_t b, size_t e) { update(b, e); });
        else
            update(0, n);
        compactDead();
    }
    m_time += m_sm->dt;
    ++m_step;
    m_globe = m_sm->globe;
    m_latLong = m_sm->latLong;
    m_globeToSim = m_sm->toSim;
}

void Smoke::emit(const StepInputs &in)
{
    const StepModel &sm = *m_sm;
    const uint64_t cap = uint64_t(std::max(0, m_params.number_of_particles));
    m_emit += std::max(0.0, m_params.birth_rate) * sm.dt;
    const double req = std::floor(m_emit + 1e-9);
    m_emit -= req;
    const uint64_t nreq = req > double(cap) ? cap : uint64_t(req);
    const uint64_t room = cap - std::min<uint64_t>(cap, m_particles.size());
    uint64_t n;
    if (m_laws.deferBirths) {
        m_pending = std::min(m_pending + nreq, cap);
        n = std::min(m_pending, room);
        m_pending -= n;
    } else {
        n = std::min(nreq, room);
    }
    if (n == 0)
        return;
    m_particles.reserve(cap);
    for (uint64_t k = 0; k < n; ++k) {
        Particle q;
        if (birth(q, in))
            m_particles.push_back(q);
    }
    for (ModState &s : m_mods)
        s.w.resize(m_particles.size(), Vec3{});
}

bool Smoke::birth(Particle &q, const StepInputs &in)
{
    const StepModel &sm = *m_sm;
    const SmokeParams &p = m_params;
    const bool pct = m_laws.percentSpreads;
    q.index = uint32_t(m_births++);
    // 1. lifetime
    const double life = spreadPercent(pct, p.life_time, p.life_time_spread, m_rng.S());
    if (life * sm.lifeScale * m_rate <= 1.0 + 1e-9) // gone in its first field, never drawn
        return false;
    q.life = m_laws.liveDeathAcceleration ? life : life * sm.lifeScale;
    // 2. spawn position (RFxLatLong replaces it)
    Vec3 pos;
    if (sm.globe) {
        const LatLongLaw &l = sm.latLong;
        q.lon0 = float(l.lon0 + m_rng.U() * (l.lon1 - l.lon0));
        q.lat0 = float(std::asin(std::clamp(l.sinLat0 + m_rng.U() * (l.sinLat1 - l.sinLat0), -1.0, 1.0)));
        q.alt0 = float(l.alt0 + m_rng.U() * (l.alt1 - l.alt0));
    } else {
        pos = spawnPosition(in);
    }
    // 3. direction, 4. speed
    const Vec3 d = emitDirection(sm.emission, pos, m_rng);
    const double speed = spreadPercent(pct, p.initial_speed, p.initial_speed_spread, m_rng.S());
    Vec3 v = d * speed;
    // 5. sizes
    q.bx = float(spreadPercent(pct, p.size_birth_x, p.size_birth_spread_x, m_rng.S()));
    q.dx = float(spreadPercent(pct, p.size_death_x, p.size_death_spread_x, m_rng.S()));
    q.by = float(spreadPercent(pct, p.size_birth_y, p.size_birth_spread_y, m_rng.S()));
    q.dy = float(spreadPercent(pct, p.size_death_y, p.size_death_spread_y, m_rng.S()));
    if (p.size_lock) {
        q.by = q.bx;
        q.dy = q.dx;
    }
    // 6. start rotation, 7. spin (degrees)
    q.r0 = float(p.rot_start + p.rot_start_spread * m_rng.S());
    q.spin = float(p.rot_change + p.rot_change_spread * m_rng.S());
    // 8. shader seed
    q.rho = float(m_rng.U());

    if (sm.world && !sm.globe) { // World: placed by the emitter matrix of the birth field
        pos = sm.emitter.point(pos);
        v = sm.emitter.vector(v);
    }
    q.p = pos;
    q.v = v;
    q.age = 0;
    q.fields = 0;
    q.fade = 1;
    if (sm.followPath) {
        double x, y;
        planeCoords(sm.plane, v, x, y);
        q.heading = float(obc::math::degrees(std::atan2(y, x)));
    }
    return true;
}

Vec3 Smoke::spawnPosition(const StepInputs &in)
{
    const StepModel &sm = *m_sm;
    Vec3 out;
    if (m_params.spawn_type == 2 && outlineSpawn(in, out))
        return out;
    if (m_params.spawn_type == 3 && in.spawnImage && imageSpawn(*in.spawnImage, out))
        return out;
    return spawnPoint(sm.spawn, m_rng);
}

bool Smoke::outlineSpawn(const StepInputs &in, Vec3 &out)
{
    const OutlineSource *src = in.spawnOutline;
    if (!src)
        return false;
    if (src != m_outSrc || src->revision() != m_outRev) {
        m_outSrc = src;
        m_outRev = src->revision();
        const size_t n = src->segmentCount();
        m_outA.resize(n);
        m_outB.resize(n);
        m_outCum.resize(n);
        double total = 0;
        for (size_t i = 0; i < n; ++i) {
            src->segment(i, m_outA[i], m_outB[i]);
            total += (m_outB[i] - m_outA[i]).length();
            m_outCum[i] = total;
        }
    }
    if (m_outCum.empty() || !(m_outCum.back() > 0))
        return false;
    const double x = m_rng.U() * m_outCum.back();
    const size_t i = std::min(size_t(std::upper_bound(m_outCum.begin(), m_outCum.end(), x) - m_outCum.begin()), m_outCum.size() - 1);
    const double start = i ? m_outCum[i - 1] : 0.0, len = m_outCum[i] - start;
    const Vec3 a = m_outA[i], b = m_outB[i];
    const Vec3 q = len > 0 ? a + (b - a) * ((x - start) / len) : a;
    // Ref Plane: XY keeps (x, y, 0), XZ maps (x, y) → (x, 0, −y).
    const Vec3 mapped = m_params.spawn_cont_ref_plane == 1 ? Vec3{q.x, 0, -q.y} : Vec3{q.x, q.y, 0};
    if (m_params.spawn_cont_coord == 1) // World: placed by the spawn container, expressed in emitter space
        out = (m_sm->emitter.inverse() * Affine::fromMat4(in.spawnWorld)).point(mapped);
    else
        out = mapped;
    return true;
}

bool Smoke::imageSpawn(const ImageSource &img, Vec3 &out)
{
    const bool binary = m_params.spawn_image_bool;
    if (&img != m_imgSrc || img.revision() != m_imgRev || binary != m_imgBinary) {
        m_imgSrc = &img;
        m_imgRev = img.revision();
        m_imgBinary = binary;
        m_imgW = img.width();
        m_imgH = img.height();
        m_imgPixels.clear();
        m_imgCdf.clear();
        const uint8_t *px = img.rgba8();
        if (px && m_imgW > 0 && m_imgH > 0) {
            const size_t count = size_t(m_imgW) * size_t(m_imgH);
            double total = 0;
            if (!binary)
                m_imgCdf.resize(count);
            for (size_t i = 0; i < count; ++i) {
                const uint8_t *t = px + i * 4;
                const double lum = (0.299 * t[0] + 0.587 * t[1] + 0.114 * t[2]) / 255.0;
                const double w = lum * (t[3] / 255.0);
                if (binary) {
                    if (w >= m_laws.spawnImageThreshold)
                        m_imgPixels.push_back(uint32_t(i));
                } else {
                    total += w;
                    m_imgCdf[i] = total;
                }
            }
            if (!binary && !(total > 0))
                m_imgCdf.clear();
        }
    }
    size_t idx;
    if (binary) {
        if (m_imgPixels.empty())
            return false;
        idx = m_imgPixels[std::min(size_t(m_rng.U() * double(m_imgPixels.size())), m_imgPixels.size() - 1)];
    } else {
        if (m_imgCdf.empty())
            return false;
        const double x = m_rng.U() * m_imgCdf.back();
        idx = std::min(size_t(std::upper_bound(m_imgCdf.begin(), m_imgCdf.end(), x) - m_imgCdf.begin()), m_imgCdf.size() - 1);
    }
    const double u = (double(idx % size_t(m_imgW)) + m_rng.U()) / m_imgW;
    const double v = (double(idx / size_t(m_imgW)) + m_rng.U()) / m_imgH;
    const Vec3 h = m_sm->spawn.half;
    out = {(2 * u - 1) * h.x, (1 - 2 * v) * h.y, m_rng.S() * h.z};
    return true;
}

namespace {
// t = n/(L_eff·rate + extra) (PRT§1.3.6 [V]).
double lookAge(const Particle &q, double lifeScale, double rate, double extra)
{
    const double denom = q.life * lifeScale * rate + extra;
    return denom > 0 ? std::clamp(double(q.fields) / denom, 0.0, 1.0) : 1.0;
}
} // namespace

void Smoke::look(const Particle &q, float &sx, float &sy, float &rotDeg, float rgba[4]) const
{
    const double scale = m_laws.liveDeathAcceleration ? m_params.life_time_scale / 100.0 : 1.0;
    const double t = lookAge(q, scale, m_rate, m_laws.lookAgeExtraFields);
    sx = float(q.bx + (q.dx - q.bx) * t);
    sy = float(q.by + (q.dy - q.by) * t);
    if (m_params.rot_follow_path)
        rotDeg = q.r0 + q.heading;
    else
        rotDeg = float(q.r0 + q.spin * (m_laws.spinPerLife ? t : q.age));
    double c[3];
    m_color.eval(t, c);
    rgba[0] = float(std::clamp(c[0], 0.0, 1.0));
    rgba[1] = float(std::clamp(c[1], 0.0, 1.0));
    rgba[2] = float(std::clamp(c[2], 0.0, 1.0));
    rgba[3] = float(std::clamp(m_alpha.eval1(t), 0.0, 1.0) * q.fade);
}

bool Smoke::sprite(const Particle &q, Sprite &o) const
{
    Vec3 c = q.p;
    float sx, sy, rot;
    look(q, sx, sy, rot, o.rgba);
    if (m_globe) {
        const Vec3 g = latLongMap(m_latLong, q.lon0, q.lat0, q.alt0, q.p);
        if (g.length() < m_latLong.radius + m_latLong.trim)
            return false;
        c = m_globeToSim.point(g);
        sx *= float(m_latLong.sizeScale);
        sy *= float(m_latLong.sizeScale);
    }
    const double scale = m_laws.liveDeathAcceleration ? m_params.life_time_scale / 100.0 : 1.0;
    o.centre = c;
    o.rotation = float(obc::math::radians(rot));
    o.size[0] = sx;
    o.size[1] = sy;
    o.rho = q.rho;
    o.t = float(lookAge(q, scale, m_rate, m_laws.lookAgeExtraFields));
    o.age = float(q.age);
    o.index = q.index;
    return true;
}

bool Smoke::instance(const Particle &q, Instance &o) const
{
    Sprite s;
    if (!sprite(q, s))
        return false;
    o.centre[0] = float(s.centre.x);
    o.centre[1] = float(s.centre.y);
    o.centre[2] = float(s.centre.z);
    o.rotation = s.rotation;
    o.size[0] = s.size[0];
    o.size[1] = s.size[1];
    o.rgba8 = packRgba(s.rgba);
    o.flags = 0;
    o.uvRect[0] = 0;
    o.uvRect[1] = 0;
    o.uvRect[2] = 1;
    o.uvRect[3] = 1;
    o.attrs[0] = s.rho;
    o.attrs[1] = s.t;
    o.attrs[2] = s.age;
    o.attrs[3] = float(s.index);
    return true;
}

size_t Smoke::writeInstances(Instance *out, size_t capacity) const
{
    if (!m_globe) { // one record per particle: independent, so the pool may split it
        const size_t n = std::min(capacity, m_particles.size());
        auto work = [&](size_t b, size_t e) {
            for (size_t i = b; i < e; ++i)
                instance(m_particles[i], out[i]);
        };
        if (m_parallel && n >= 2048)
            m_parallel(n, work);
        else
            work(0, n);
        return n;
    }
    size_t k = 0;
    for (const Particle &q : m_particles) {
        if (k >= capacity)
            break;
        if (instance(q, out[k]))
            ++k;
    }
    return k;
}

bool boundsOf(const Instance *rec, size_t n, Vec3 &mn, Vec3 &mx)
{
    if (n == 0)
        return false;
    float lo[3] = {rec[0].centre[0], rec[0].centre[1], rec[0].centre[2]}, hi[3] = {lo[0], lo[1], lo[2]};
    for (size_t i = 0; i < n; ++i) {
        const Instance &r = rec[i];
        lo[0] = std::min(lo[0], r.centre[0] - r.size[0]);
        hi[0] = std::max(hi[0], r.centre[0] + r.size[0]);
        lo[1] = std::min(lo[1], r.centre[1] - r.size[1]);
        hi[1] = std::max(hi[1], r.centre[1] + r.size[1]);
        lo[2] = std::min(lo[2], r.centre[2]);
        hi[2] = std::max(hi[2], r.centre[2]);
    }
    mn = {lo[0], lo[1], lo[2]};
    mx = {hi[0], hi[1], hi[2]};
    return true;
}

BatchState Smoke::batch() const
{
    BatchState b;
    b.reference = m_params.reference == 1 ? 1 : 0;
    b.billboard = m_params.billboard == 0 ? 0 : 1;
    b.plane = m_params.ParticlePlane == 1 ? 1 : 0;
    b.sort = m_params.sort;
    b.depthWrite = !m_params.disable_depth;
    b.globe = m_globe;
    b.globeOrientation = m_latLong.orientation;
    return b;
}

bool Smoke::bounds(Vec3 &mn, Vec3 &mx) const
{
    // PRT§11.2 [V]: each particle counts as centre ± (size x, size y) on x / y and its centre on z.
    bool any = false;
    for (const Particle &q : m_particles) {
        Vec3 c = q.p;
        float sx, sy, rot, rgba[4];
        look(q, sx, sy, rot, rgba);
        if (m_globe) {
            const Vec3 g = latLongMap(m_latLong, q.lon0, q.lat0, q.alt0, q.p);
            if (g.length() < m_latLong.radius + m_latLong.trim)
                continue;
            c = m_globeToSim.point(g);
            sx *= float(m_latLong.sizeScale);
            sy *= float(m_latLong.sizeScale);
        }
        const Vec3 lo{c.x - sx, c.y - sy, c.z}, hi{c.x + sx, c.y + sy, c.z};
        if (!any) {
            mn = lo;
            mx = hi;
            any = true;
        } else {
            mn = {std::min(mn.x, lo.x), std::min(mn.y, lo.y), std::min(mn.z, lo.z)};
            mx = {std::max(mx.x, hi.x), std::max(mx.y, hi.y), std::max(mx.z, hi.z)};
        }
    }
    return any;
}

} // namespace obc::rfx
