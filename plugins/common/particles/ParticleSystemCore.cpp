#include "ParticleSystemCore.h"

#include "ParticleRandom.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace obc::prt {

namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr double Deg = Pi / 180.0;
constexpr double BigSpeed = 999999.875, Big = 10000000.0;

#define PRT_NUM(field) [](Params &p, double v) { p.field = v; }
#define PRT_INT(field) [](Params &p, double v) { p.field = int(v); }
#define PRT_BOOL(field) [](Params &p, double v) { p.field = v != 0; }
#define PRT_ENUM(field, type) [](Params &p, double v) { p.field = type(int(v)); }
#define PRT_TEXT(field) [](Params &p, std::string_view s) { p.field.assign(s.data(), s.size()); }
#define PRT_CURVE(text, curve, def) \
    [](Params &p, std::string_view s) { \
        p.text.assign(s.data(), s.size()); \
        p.curve.set(s, def); \
    }

ParamSpec flt(const char *n, double d, double lo, double hi, void (*set)(Params &, double))
{
    return {n, ParamKind::Float, d, lo, hi, "", set, nullptr, Button::None};
}
ParamSpec integer(const char *n, double d, double lo, double hi, void (*set)(Params &, double))
{
    return {n, ParamKind::Int, d, lo, hi, "", set, nullptr, Button::None};
}
ParamSpec boolean(const char *n, bool d, void (*set)(Params &, double))
{
    return {n, ParamKind::Bool, d ? 1.0 : 0.0, 0, 1, "", set, nullptr, Button::None};
}
ParamSpec radio(const char *n, int d, int items, void (*set)(Params &, double))
{
    return {n, ParamKind::Radio, double(d), 0, double(items - 1), "", set, nullptr, Button::None};
}
ParamSpec text(const char *n, const char *d, void (*set)(Params &, std::string_view))
{
    return {n, ParamKind::String, 0, 0, 0, d, nullptr, set, Button::None};
}
ParamSpec image(const char *n, void (*set)(Params &, std::string_view))
{
    return {n, ParamKind::Image, 0, 0, 0, "", nullptr, set, Button::None};
}
ParamSpec push(const char *n, Button b)
{
    return {n, ParamKind::PushButton, 0, 0, 0, "", nullptr, nullptr, b};
}

} // namespace

// The descriptor of BUILT_IN*RENDERER_SHADER*ParticleSystem (PRT§2.12, catalog-5.3.json) in its
// order, each entry mapped onto the model's field. This table is the only place where a stored
// parameter meets the simulation.
const ParamSpec kParams[ParamCount] = {
    flt("emission_rate", 40, 0, Big, PRT_NUM(emissionRate)),
    radio("number_of_particles", 4, 11, PRT_INT(numberOfParticles)),
    flt("life_time", 3, 0, Big, PRT_NUM(lifeTime)),
    flt("life_time_spread", 0, 0, Big, PRT_NUM(lifeTimeSpread)),
    radio("emitter_type", 1, 3, PRT_ENUM(emitterType, EmitterType)),
    radio("emitter_space", 1, 2, PRT_ENUM(emitterSpace, EmitterSpace)),
    flt("sphere_radius", 25, 0.1, Big, PRT_NUM(sphereRadius)),
    flt("cube_x", 25, 0.1, Big, PRT_NUM(cubeX)),
    flt("cube_y", 25, 0.1, Big, PRT_NUM(cubeY)),
    flt("cube_z", 25, 0.1, Big, PRT_NUM(cubeZ)),
    flt("initial_speed", 50, -BigSpeed, BigSpeed, PRT_NUM(initialSpeed)),
    flt("initial_speed_spread", 0, 0, Big, PRT_NUM(initialSpeedSpread)),
    flt("initial_rot_x", 0, -BigSpeed, BigSpeed, PRT_NUM(initialRotX)),
    flt("initial_rot_z", 0, -BigSpeed, BigSpeed, PRT_NUM(initialRotZ)),
    flt("gravity", 0, -BigSpeed, BigSpeed, PRT_NUM(gravity)),
    flt("turbulence_x", 0, -BigSpeed, BigSpeed, PRT_NUM(turbulence[0])),
    flt("turbulence_y", 0, -BigSpeed, BigSpeed, PRT_NUM(turbulence[1])),
    flt("turbulence_z", 0, -BigSpeed, BigSpeed, PRT_NUM(turbulence[2])),
    flt("wind_force", 0, -BigSpeed, BigSpeed, PRT_NUM(windForce)),
    flt("wind_rot_x", 0, -BigSpeed, BigSpeed, PRT_NUM(windRotX)),
    flt("wind_rot_z", 0, -BigSpeed, BigSpeed, PRT_NUM(windRotZ)),
    flt("air_resistance", 0, 0, 100, PRT_NUM(airResistance)),
    flt("opening_angle_x", 360, 0, 360, PRT_NUM(azimuthRange)),
    flt("opening_angle_z", 20, 0, 360, PRT_NUM(polarRange)),
    radio("reference", 1, 2, PRT_ENUM(reference, Reference)),
    radio("billboard", 1, 2, PRT_ENUM(billboard, Billboard)),
    image("texture", PRT_TEXT(texture)),
    boolean("srgb", true, PRT_BOOL(srgb)),
    boolean("premultiply_alpha", false, PRT_BOOL(premultiplyAlpha)),
    integer("texture_horizontal_tiles", 1, 1, 100, PRT_INT(tilesH)),
    integer("texture_vertical_tiles", 1, 1, 100, PRT_INT(tilesV)),
    boolean("tile_linear", true, PRT_BOOL(tileLinear)),
    text("tile_curve", "0.0 0.0 1.0 1.0", PRT_CURVE(tileCurveText, tileCurve, DefaultTileCurve)),
    text("tile_return_value", "", PRT_TEXT(tileReturnValue)),
    push("build_tile", Button::BuildTile),
    text("alpha_curve", "0.0 1.0 1.0 0.0", PRT_CURVE(alphaCurveText, alphaCurve, DefaultAlphaCurve)),
    text("alpha_return_value", "", PRT_TEXT(alphaReturnValue)),
    push("build_alpha", Button::BuildAlpha),
    text("size_curve_x", "0.0 0.33 1.0 1.0", PRT_CURVE(sizeCurveXText, sizeCurveX, DefaultSizeCurve)),
    text("size_return_value_x", "", PRT_TEXT(sizeReturnValueX)),
    flt("size_scale_x", 30, 0, 1000000000.0, PRT_NUM(sizeScaleX)),
    flt("size_spread_x", 0, 0, Big, PRT_NUM(sizeSpreadX)),
    push("build_size_x", Button::BuildSizeX),
    text("size_curve_y", "0.0 0.33 1.0 1.0", PRT_CURVE(sizeCurveYText, sizeCurveY, DefaultSizeCurve)),
    text("size_return_value_y", "", PRT_TEXT(sizeReturnValueY)),
    flt("size_scale_y", 30, 0, 1000000000.0, PRT_NUM(sizeScaleY)),
    flt("size_spread_y", 0, 0, Big, PRT_NUM(sizeSpreadY)),
    push("build_size_y", Button::BuildSizeY),
    text("color", "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0",
         [](Params &p, std::string_view s) {
             p.colorText.assign(s.data(), s.size());
             p.color.set(s, DefaultColor, Model{}.gradientSrgbKeys);
         }),
    integer("random_seed", 0, 0, 99999, PRT_INT(randomSeed)),
    boolean("burst", false, PRT_BOOL(burst)),
    flt("particle_rotation_speed_z", 0, -Big, Big, PRT_NUM(rotationSpeedZ)),
    flt("particle_rotation_speed_spread_z", 0, 0, Big, PRT_NUM(rotationSpeedSpreadZ)),
    boolean("sort_particles", true, PRT_BOOL(sortParticles)),
    boolean("pause_simulation", false, PRT_BOOL(pauseSimulation)),
    push("reset_simulation", Button::ResetSimulation),
    boolean("alphamask", false, PRT_BOOL(alphaMask)),
    flt("alphamask_threshold", 50, 0, 100, PRT_NUM(alphaMaskThreshold)),
};

#undef PRT_NUM
#undef PRT_INT
#undef PRT_BOOL
#undef PRT_ENUM
#undef PRT_TEXT
#undef PRT_CURVE

int paramIndex(std::string_view name)
{
    for (int i = 0; i < ParamCount; ++i)
        if (name == kParams[i].name)
            return i;
    return -1;
}

bool setParam(Params &p, int index, double value)
{
    if (index < 0 || index >= ParamCount)
        return false;
    const ParamSpec &s = kParams[index];
    if (!s.setNumber)
        return false;
    if (std::isnan(value))
        return false;
    switch (s.kind) {
    case ParamKind::Float:
        value = std::clamp(value, s.min, s.max);
        break;
    case ParamKind::Int:
        value = std::clamp(std::trunc(value), s.min, s.max);
        break;
    case ParamKind::Radio:
        value = std::clamp(std::trunc(value), s.min, s.max);
        break;
    case ParamKind::Bool:
        value = value == 1 ? 1 : 0;
        break;
    default:
        return false;
    }
    s.setNumber(p, value);
    return true;
}

bool setParamText(Params &p, int index, std::string_view text)
{
    if (index < 0 || index >= ParamCount || !kParams[index].setText)
        return false;
    kParams[index].setText(p, text);
    return true;
}

Affine Affine::fromColumnMajor(const double *m16)
{
    Affine a;
    std::memcpy(a.m, m16, sizeof a.m);
    return a;
}

// --- simulator ------------------------------------------------------------------------------

namespace {

struct V3 {
    float x, y, z;
};

V3 mapPoint(const double *m, const V3 &p)
{
    return {float(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]), float(m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]),
            float(m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14])};
}

V3 mapVector(const double *m, const V3 &v)
{
    return {float(m[0] * v.x + m[4] * v.y + m[8] * v.z), float(m[1] * v.x + m[5] * v.y + m[9] * v.z),
            float(m[2] * v.x + m[6] * v.y + m[10] * v.z)};
}

// Inverse of an affine matrix; false when singular.
bool inverseAffine(const double *m, double *r)
{
    const double a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    const double A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const double det = a * A + b * B + c * C;
    if (!(std::abs(det) > 1e-30))
        return false;
    const double k = 1.0 / det;
    double inv[9] = {A * k, -(b * i - c * h) * k, (b * f - c * e) * k, B * k, (a * i - c * g) * k, -(a * f - c * d) * k,
                     C * k, -(a * h - b * g) * k, (a * e - b * d) * k}; // row-major
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            r[col * 4 + row] = inv[row * 3 + col];
    r[3] = r[7] = r[11] = 0;
    r[15] = 1;
    for (int row = 0; row < 3; ++row)
        r[12 + row] = -(r[row] * m[12] + r[4 + row] * m[13] + r[8 + row] * m[14]);
    return true;
}

// Sortable unsigned key of a float, ascending.
inline uint32_t floatKey(float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return (u & 0x80000000u) ? ~u : (u | 0x80000000u);
}

} // namespace

Simulator::Simulator()
{
    applyLimit();
}

bool Simulator::set(int index, double value)
{
    if (index >= 0 && index < ParamCount && kParams[index].kind == ParamKind::PushButton) {
        press(kParams[index].button);
        return true;
    }
    if (!setParam(m_params, index, value))
        return false;
    applyLimit(); // the pool follows "Number of Particles" at once
    return true;
}

bool Simulator::setText(int index, std::string_view text)
{
    return setParamText(m_params, index, text);
}

void Simulator::press(Button b)
{
    if (b == Button::ResetSimulation)
        reset();
    // Build Tile / Alpha / Size: the custom page's lookup rebuild; the core re-parses on every
    // SET, so nothing to do (PRT§1.2.4, §6.2).
}

void Simulator::reset()
{
    m_alive = 0;
    m_accumulator = 0;
    m_birthIndex = 0;
    m_step = 0;
    m_burstArmed = true;
    m_lastBurst = m_params.burst;
    m_havePrevEmitter = false;
    m_bounds = Bounds{};
}

void Simulator::setParallel(ParallelFor pf, unsigned grain)
{
    m_parallel = std::move(pf);
    m_grain = std::max(1024u, grain);
}

void Simulator::ensureCapacity(uint32_t n)
{
    if (m_motion.size() >= n)
        return;
    m_motion.resize(n);
    m_look.resize(n);
    m_motion2.resize(n);
    m_look2.resize(n);
    m_items.resize(n);
    m_items2.resize(n);
    m_dist.resize(n);
}

void Simulator::applyLimit()
{
    const uint32_t n = limitFromIndex(m_params.numberOfParticles);
    if (n != m_capacity) {
        ensureCapacity(n);
        m_capacity = n;
        m_alive = std::min(m_alive, n); // the newest particles go first (PRT§1.3.1 rule)
    }
}

void Simulator::applyReference(const Affine &emitterToWorld)
{
    if (m_params.reference == m_reference)
        return;
    const Reference to = m_params.reference;
    m_reference = to;
    if (m_alive == 0)
        return;
    double inv[16];
    const double *m = emitterToWorld.m;
    if (to == Reference::Local) {
        if (!inverseAffine(emitterToWorld.m, inv) || !m_model.convertOnReferenceChange) {
            m_alive = 0;
            return;
        }
        m = inv;
    } else if (!m_model.convertOnReferenceChange) {
        m_alive = 0;
        return;
    }
    for (uint32_t i = 0; i < m_alive; ++i) {
        Motion &q = m_motion[i];
        const V3 p = mapPoint(m, {q.p[0], q.p[1], q.p[2]});
        const V3 v = mapVector(m, {q.v[0], q.v[1], q.v[2]});
        q.p[0] = p.x, q.p[1] = p.y, q.p[2] = p.z;
        q.v[0] = v.x, q.v[1] = v.y, q.v[2] = v.z;
    }
}

void Simulator::simulate(double dt, int steps, const Affine &emitterToWorld)
{
    for (int i = 0; i < steps; ++i)
        step(dt, emitterToWorld);
}

void Simulator::step(double dt, const Affine &emitterToWorld)
{
    if (m_params.color.srgbKeys() != m_model.gradientSrgbKeys)
        m_params.color.set(m_params.colorText, DefaultColor, m_model.gradientSrgbKeys);
    applyLimit();
    applyReference(emitterToWorld);
    if (m_params.pauseSimulation || !(dt > 0) || !std::isfinite(dt)) {
        m_prevEmitter = emitterToWorld; // no smear across a pause
        m_havePrevEmitter = true;
        return;
    }
    ++m_step;
    update(dt);
    spawn(dt, emitterToWorld);
    m_prevEmitter = emitterToWorld;
    m_havePrevEmitter = true;
}

// --- motion (PRT§1.2.6 order: v += a·dt + Δv_turb; v ·= drag; p += v·dt; age; death) ----------

template <typename Fn>
void Simulator::forChunks(uint32_t n, const Fn &fn)
{
    if (!m_parallel || n < 2 * m_grain) {
        fn(0u, 0u, n);
        return;
    }
    struct Ctx {
        const Fn *fn;
        uint32_t n, grain;
    } ctx{&fn, n, m_grain};
    const TaskRef task{[](const void *p, unsigned c) {
                           const Ctx &x = *static_cast<const Ctx *>(p);
                           (*x.fn)(c, c * x.grain, std::min(x.n, (c + 1) * x.grain));
                       },
                       &ctx};
    m_parallel((n + m_grain - 1) / m_grain, task);
}

unsigned Simulator::chunkCount(uint32_t n) const
{
    return !m_parallel || n < 2 * m_grain ? 1u : (n + m_grain - 1) / m_grain;
}

void Simulator::update(double dt)
{
    if (m_alive == 0)
        return;
    const unsigned chunks = chunkCount(m_alive);
    if (chunks == 1) { // fused update and in-place compaction
        m_alive = updateRange(0, m_alive, m_motion.data(), m_look.data(), m_motion.data(), m_look.data(), 0, dt);
        return;
    }
    // Parallel: count the survivors per chunk, then every chunk writes its survivors at their
    // final place in the second buffers (the pool stays in order), then the buffers swap.
    if (m_chunkCount.size() < chunks + 1)
        m_chunkCount.resize(chunks + 1);
    const float fdt = float(dt);
    const Motion *motion = m_motion.data();
    forChunks(m_alive, [&](unsigned c, uint32_t b, uint32_t e) {
        uint32_t n = 0;
        for (uint32_t i = b; i < e; ++i)
            n += motion[i].age + fdt < motion[i].life;
        m_chunkCount[c] = n;
    });
    uint32_t sum = 0;
    for (unsigned c = 0; c < chunks; ++c) {
        const uint32_t n = m_chunkCount[c];
        m_chunkCount[c] = sum;
        sum += n;
    }
    forChunks(m_alive, [&](unsigned c, uint32_t b, uint32_t e) {
        updateRange(b, e, m_motion.data(), m_look.data(), m_motion2.data(), m_look2.data(), m_chunkCount[c], dt);
    });
    m_motion.swap(m_motion2);
    m_look.swap(m_look2);
    m_alive = sum;
}

uint32_t Simulator::updateRange(uint32_t begin, uint32_t end, const Motion *motion, const Look *look, Motion *motionOut,
                               Look *lookOut, uint32_t w, double dt)
{
    const Params &P = m_params;
    const float fdt = float(dt);
    // Accelerations in the simulation space (emitter space for Local, world for World).
    const double g = P.gravity * m_model.gravityScale;
    const double wf = P.windForce * m_model.windScale;
    // Wind along R_x(rot_x)·R_z(rot_z)·ŷ: R_z(rz)·ŷ = (−sin rz, cos rz, 0), then about X.
    const double rz = P.windRotZ * Deg, rx = P.windRotX * Deg;
    const float ax = float(-wf * std::sin(rz));
    const float ay = float(-g + wf * std::cos(rz) * std::cos(rx));
    const float az = float(wf * std::cos(rz) * std::sin(rx));
    const float dvx = ax * fdt, dvy = ay * fdt, dvz = az * fdt;
    float damp = 1.0f;
    if (P.airResistance > 0)
        damp = float(m_model.drag == Model::Drag::LinearPerStep ? std::max(0.0, 1.0 - P.airResistance * dt)
                                                                : std::pow(1.0 - P.airResistance / 100.0, dt));
    // Turbulence: Δv_i = T_i·ξ_i·√dt, ξ uniform in [−√3, √3] → T_i·√(3·dt)·S().
    const double tk = std::sqrt(3.0 * dt) * m_model.turbulenceScale;
    const float tx = float(P.turbulence[0] * tk), ty = float(P.turbulence[1] * tk), tz = float(P.turbulence[2] * tk);
    const bool turbulent = tx != 0 || ty != 0 || tz != 0;
    const uint32_t seed = uint32_t(P.randomSeed), stepNo = uint32_t(m_step);

    const bool inPlace = motion == motionOut;
    for (uint32_t i = begin; i < end; ++i) {
        const Motion q = motion[i];
        const float a = q.age + fdt;
        if (a >= q.life)
            continue; // dies in this step
        float x = q.v[0] + dvx, y = q.v[1] + dvy, z = q.v[2] + dvz;
        if (turbulent) {
            float xi[3];
            signed3(hash32(seed, look[i].index, stepNo), xi);
            x += tx * xi[0];
            y += ty * xi[1];
            z += tz * xi[2];
        }
        x *= damp, y *= damp, z *= damp;
        Motion &o = motionOut[w];
        const float life = q.life;
        o.p[0] = q.p[0] + x * fdt;
        o.p[1] = q.p[1] + y * fdt;
        o.p[2] = q.p[2] + z * fdt;
        o.v[0] = x, o.v[1] = y, o.v[2] = z;
        o.age = a;
        o.life = life;
        if (!inPlace || w != i)
            lookOut[w] = look[i];
        ++w;
    }
    return w;
}

// --- emission (PRT§1.6.1) and the emitter (PRT§1.6.2) ------------------------------------------

namespace {

struct BirthFrame {
    // Start rotation R_z(rz)·R_x(rx) as a row-major 3 × 3.
    float rot[9];
    float cosPolarMin;   // Sphere
    float azimuth;       // radians, full aperture
    float faceArea[3];   // Cube: areas of the ±X, ±Y, ±Z faces
    float faceTotal;
};

// Position and unit direction of a new particle in emitter space from three uniforms.
void sampleEmitter(const Params &P, const BirthFrame &F, const float u[3], V3 &p, V3 &d)
{
    switch (P.emitterType) {
    case EmitterType::Sphere: {
        const float c = 1.0f - u[0] * (1.0f - F.cosPolarMin);
        const float s = std::sqrt(std::max(0.0f, 1.0f - c * c));
        const float phi = (u[1] - 0.5f) * F.azimuth;
        d = {s * std::sin(phi), c, s * std::cos(phi)};
        float r = float(P.sphereRadius);
        if (P.emitterSpace == EmitterSpace::All)
            r *= std::cbrt(u[2]);
        p = {r * d.x, r * d.y, r * d.z};
        return;
    }
    case EmitterType::Cube: {
        const float hx = float(P.cubeX) * 0.5f, hy = float(P.cubeY) * 0.5f, hz = float(P.cubeZ) * 0.5f;
        if (P.emitterSpace == EmitterSpace::Surface) {
            // Face chosen with probability ∝ area: +X, −X, +Y, −Y, +Z, −Z.
            float pick = u[0] * F.faceTotal;
            int face = 0;
            for (; face < 5; ++face) {
                const float a = F.faceArea[face / 2];
                if (pick < a)
                    break;
                pick -= a;
            }
            const float sign = (face & 1) ? -1.0f : 1.0f;
            const float a = 2.0f * u[1] - 1.0f, b = 2.0f * u[2] - 1.0f;
            switch (face / 2) {
            case 0: p = {sign * hx, a * hy, b * hz}, d = {sign, 0, 0}; break;
            case 1: p = {a * hx, sign * hy, b * hz}, d = {0, sign, 0}; break;
            default: p = {a * hx, b * hy, sign * hz}, d = {0, 0, sign}; break;
            }
        } else {
            const float qx = 2.0f * u[0] - 1.0f, qy = 2.0f * u[1] - 1.0f, qz = 2.0f * u[2] - 1.0f;
            p = {qx * hx, qy * hy, qz * hz};
            // Outward normal of the face nearest to the point (normalised coordinates).
            const float ax = std::abs(qx), ay = std::abs(qy), az = std::abs(qz);
            if (ax >= ay && ax >= az)
                d = {qx < 0 ? -1.0f : 1.0f, 0, 0};
            else if (ay >= az)
                d = {0, qy < 0 ? -1.0f : 1.0f, 0};
            else
                d = {0, 0, qz < 0 ? -1.0f : 1.0f};
        }
        return;
    }
    case EmitterType::Face:
    default:
        p = {(u[0] - 0.5f) * float(P.cubeX), 0.0f, (u[1] - 0.5f) * float(P.cubeZ)};
        d = {0, 1, 0};
        return;
    }
}

} // namespace

void Simulator::spawn(double dt, const Affine &emitterToWorld)
{
    const Params &P = m_params;
    const bool burstRise = P.burst && !m_lastBurst;
    m_lastBurst = P.burst;
    if (burstRise)
        m_burstArmed = true;

    uint32_t births = 0;
    double e0 = 0, rate = 0;
    if (P.burst) {
        if (m_burstArmed) {
            births = m_capacity - std::min(m_alive, m_capacity);
            m_burstArmed = false;
        }
        m_accumulator = 0;
    } else {
        rate = P.emissionRate;
        e0 = m_accumulator;
        const double e1 = e0 + rate * dt;
        const double n = std::floor(e1 + m_model.birthEpsilon);
        m_accumulator = std::max(0.0, e1 - n);
        const uint32_t freeSlots = m_capacity - std::min(m_alive, m_capacity);
        births = n >= double(freeSlots) ? freeSlots : uint32_t(n);
        if (!m_model.dropExcessBirths && n > double(freeSlots))
            m_accumulator += n - double(freeSlots); // deferred to the next steps
    }
    if (births == 0)
        return;

    BirthFrame F{};
    {
        const double cx = std::cos(P.initialRotX * Deg), sx = std::sin(P.initialRotX * Deg);
        const double cz = std::cos(P.initialRotZ * Deg), sz = std::sin(P.initialRotZ * Deg);
        // R_z · R_x, row-major.
        const double r[9] = {cz, -sz * cx, sz * sx, sz, cz * cx, -cz * sx, 0, sx, cx};
        for (int i = 0; i < 9; ++i)
            F.rot[i] = float(r[i]);
        F.cosPolarMin = float(std::cos(std::min(P.polarRange, 360.0) * 0.5 * Deg));
        F.azimuth = float(P.azimuthRange * Deg);
        F.faceArea[0] = float(P.cubeY * P.cubeZ);
        F.faceArea[1] = float(P.cubeX * P.cubeZ);
        F.faceArea[2] = float(P.cubeX * P.cubeY);
        F.faceTotal = 2.0f * (F.faceArea[0] + F.faceArea[1] + F.faceArea[2]);
    }

    const uint32_t seed = uint32_t(P.randomSeed);
    const bool world = m_reference == Reference::World;
    const double *mPrev = m_havePrevEmitter ? m_prevEmitter.m : emitterToWorld.m;
    const double *mCur = emitterToWorld.m;
    for (uint32_t k = 0; k < births; ++k) {
        // Birth instant within the step (seconds from its start) and the particle's age at the end.
        double tau = dt, age0 = 0;
        if (!P.burst) {
            if (m_model.subStepBirths) {
                tau = std::clamp((double(k + 1) - e0) / rate, 0.0, dt);
                age0 = dt - tau;
            }
        } else if (!m_model.burstAgeZero) {
            age0 = dt;
        }
        const uint32_t idx = uint32_t(m_birthIndex++);
        float r0[4], r1[4], r2[4];
        random4(seed, idx, 0, BlockBirth0, r0);
        random4(seed, idx, 0, BlockBirth1, r1);
        random4(seed, idx, 0, BlockBirth2, r2);

        const float life = float(P.lifeTime + P.lifeTimeSpread * signedUnit(r0[0]));
        if (!(life > 0) || float(age0) >= life)
            continue; // not emitted (counts as born)

        V3 p, d;
        sampleEmitter(P, F, r0 + 1, p, d);
        const float s = float(P.initialSpeed + P.initialSpeedSpread * signedUnit(r1[1]));
        V3 v = {s * (F.rot[0] * d.x + F.rot[1] * d.y + F.rot[2] * d.z), s * (F.rot[3] * d.x + F.rot[4] * d.y + F.rot[5] * d.z),
                s * (F.rot[6] * d.x + F.rot[7] * d.y + F.rot[8] * d.z)};
        if (world) {
            double m[16];
            const double f = tau / dt;
            for (int i = 0; i < 16; ++i)
                m[i] = mPrev[i] + (mCur[i] - mPrev[i]) * f;
            p = mapPoint(m, p);
            v = mapVector(m, v);
        }
        const float a0 = float(age0);
        const uint32_t slot = m_alive++;
        Motion &q = m_motion[slot];
        q.p[0] = p.x + v.x * a0;
        q.p[1] = p.y + v.y * a0;
        q.p[2] = p.z + v.z * a0;
        q.v[0] = v.x, q.v[1] = v.y, q.v[2] = v.z;
        q.age = a0;
        q.life = life;
        Look &l = m_look[slot];
        const float s1 = signedUnit(r1[2]);
        const float s2 = m_model.sharedSizeRandom ? s1 : signedUnit(r2[1]);
        l.sx = std::max(0.0f, float(P.sizeScaleX + P.sizeSpreadX * s1));
        l.sy = std::max(0.0f, float(P.sizeScaleY + P.sizeSpreadY * s2));
        l.spin = float(P.rotationSpeedZ + P.rotationSpeedSpreadZ * signedUnit(r1[3]));
        l.rho = r2[0];
        l.index = idx;
    }
}

// --- output -----------------------------------------------------------------------------------

BatchState Simulator::batch() const
{
    const Params &P = m_params;
    return {m_reference,   P.billboard, P.sortParticles, P.srgb, P.premultiplyAlpha, P.alphaMask,
            float(P.alphaMaskThreshold / 100.0), std::max(1, P.tilesH), std::max(1, P.tilesV)};
}

void Simulator::sortByDepth(const float *plane)
{
    // Back to front: descending distance, stable (equal keys keep the pool order). The distance
    // is quantised to 16 bits over this frame's [min, max] (resolution range / 65535) and packed
    // with the 16-bit pool index (the pool holds at most 65 536), then an LSD radix sort of the
    // two key bytes; a pass whose byte is the same for every key is skipped. The result is
    // m_items[j] & 0xFFFF = the pool index of the j-th farthest particle.
    static_assert(MaxParticles <= 65536, "the pool index is packed in 16 bits");
    const uint32_t n = m_alive;
    const unsigned chunks = chunkCount(n);
    if (m_chunkRange.size() < 2 * size_t(chunks)) {
        m_chunkRange.resize(2 * size_t(chunks));
        m_chunkHist.resize(512 * size_t(chunks));
    }
    const float a = plane[0], b = plane[1], c = plane[2], d = plane[3];
    float *dist = m_dist.data();
    const Motion *motion = m_motion.data();
    forChunks(n, [&](unsigned ch, uint32_t begin, uint32_t end) {
        float lo = std::numeric_limits<float>::infinity(), hi = -lo;
        for (uint32_t i = begin; i < end; ++i) {
            const Motion &q = motion[i];
            const float z = a * q.p[0] + b * q.p[1] + c * q.p[2] + d;
            dist[i] = z;
            lo = std::min(lo, z);
            hi = std::max(hi, z);
        }
        m_chunkRange[2 * ch] = lo;
        m_chunkRange[2 * ch + 1] = hi;
    });
    float lo = std::numeric_limits<float>::infinity(), hi = -lo;
    for (unsigned ch = 0; ch < chunks; ++ch) {
        lo = std::min(lo, m_chunkRange[2 * ch]);
        hi = std::max(hi, m_chunkRange[2 * ch + 1]);
    }
    const float scale = hi > lo && std::isfinite(hi - lo) ? 65535.0f / (hi - lo) : 0.0f;
    uint32_t *items = m_items.data();
    forChunks(n, [&](unsigned ch, uint32_t begin, uint32_t end) {
        uint32_t *h = &m_chunkHist[512 * size_t(ch)];
        std::memset(h, 0, 512 * sizeof(uint32_t));
        for (uint32_t i = begin; i < end; ++i) {
            float q = (hi - dist[i]) * scale; // 0 = farthest
            q = q >= 0 ? (q <= 65535.0f ? q : 65535.0f) : 0.0f;
            const uint32_t key = uint32_t(q);
            items[i] = key << 16 | i;
            ++h[key & 0xFF];
            ++h[256 + (key >> 8)];
        }
    });
    uint32_t hist[2][256];
    std::memset(hist, 0, sizeof hist);
    for (unsigned ch = 0; ch < chunks; ++ch)
        for (int j = 0; j < 512; ++j)
            hist[j / 256][j % 256] += m_chunkHist[512 * size_t(ch) + size_t(j)];
    uint32_t *src = items, *dst = m_items2.data();
    for (int pass = 0; pass < 2; ++pass) {
        uint32_t *h = hist[pass];
        bool trivial = false;
        uint32_t sum = 0;
        for (uint32_t j = 0; j < 256; ++j) {
            const uint32_t cnt = h[j];
            if (cnt == n) {
                trivial = true;
                break;
            }
            h[j] = sum;
            sum += cnt;
        }
        if (trivial)
            continue;
        const int sh = 16 + 8 * pass;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t it = src[i];
            dst[h[(it >> sh) & 0xFF]++] = it;
        }
        std::swap(src, dst);
    }
    if (src != items)
        m_items.swap(m_items2);
}

void Simulator::writeRange(Instance *out, uint32_t begin, uint32_t end, const uint32_t *order, float *bb)
{
    const Params &P = m_params;
    const int h = std::max(1, P.tilesH), v = std::max(1, P.tilesV);
    const uint32_t tiles = uint32_t(h * v);
    const float tilesF = float(tiles), lastTile = float(tiles - 1);
    const bool tileLinear = P.tileLinear;
    const float r0 = float(m_model.rotationStart * Deg);
    const float degToRad = float(Deg);
    const LifeTable sizeX = P.sizeCurveX.table(), sizeY = P.sizeCurveY.table(), alpha = P.alphaCurve.table(),
                    tileCurve = P.tileCurve.table(), red = P.color.table(0), green = P.color.table(1),
                    blue = P.color.table(2);
    const Motion *motion = m_motion.data();
    const Look *look = m_look.data();
    Motion *motionOut = m_motion2.data();
    Look *lookOut = m_look2.data();
    float mn[3] = {bb[0], bb[1], bb[2]}, mx[3] = {bb[3], bb[4], bb[5]};
    for (uint32_t j = begin; j < end; ++j) {
        // Sorted: gather the j-th farthest and store it at j of the reordered pool.
        const uint32_t i = order ? order[j] & 0xFFFFu : j;
        const Motion q = motion[i];
        const Look l = look[i];
        if (order) {
            motionOut[j] = q;
            lookOut[j] = l;
        }
        const float age = q.age;
        const float t = age / q.life;
        const LifeSample ls(t);
        Instance &o = out[j];
        o.position[0] = q.p[0];
        o.position[1] = q.p[1];
        o.position[2] = q.p[2];
        o.rotation = r0 + l.spin * age * degToRad;
        const float sxv = l.sx * sizeX(ls), syv = l.sy * sizeY(ls);
        o.size[0] = sxv;
        o.size[1] = syv;
        o.seed = l.rho;
        o.t = t;
        o.color[0] = red(ls);
        o.color[1] = green(ls);
        o.color[2] = blue(ls);
        o.color[3] = alpha(ls);
        float ft = (tileLinear ? t : tileCurve(ls)) * tilesF;
        ft = ft >= 0 ? (ft <= lastTile ? ft : lastTile) : 0.0f; // also NaN → 0
        o.tile = uint32_t(ft);
        o.age = age;
        o.index = l.index;
        o.reserved = 0;
        const float r = 0.5f * (sxv + syv); // ≥ the half diagonal, any rotation
        mn[0] = std::min(mn[0], q.p[0] - r);
        mn[1] = std::min(mn[1], q.p[1] - r);
        mn[2] = std::min(mn[2], q.p[2] - r);
        mx[0] = std::max(mx[0], q.p[0] + r);
        mx[1] = std::max(mx[1], q.p[1] + r);
        mx[2] = std::max(mx[2], q.p[2] + r);
    }
    bb[0] = mn[0], bb[1] = mn[1], bb[2] = mn[2], bb[3] = mx[0], bb[4] = mx[1], bb[5] = mx[2];
}

uint32_t Simulator::writeInstances(Instance *out, uint32_t maxCount, const float *depthPlane)
{
    if (m_params.color.srgbKeys() != m_model.gradientSrgbKeys)
        m_params.color.set(m_params.colorText, DefaultColor, m_model.gradientSrgbKeys);
    const uint32_t count = std::min(m_alive, maxCount);
    m_bounds = Bounds{};
    if (count == 0 || !out)
        return 0;
    const bool sorted = m_params.sortParticles && depthPlane && m_alive > 1;
    if (sorted) {
        // Sort, then reorder the pool itself back to front: the output is written sequentially,
        // and next frame the pool is almost in order already, so the reordering reads stay
        // nearly sequential (a gather straight into the output would miss the cache per particle).
        sortByDepth(depthPlane);
    }
    const uint32_t *order = sorted ? m_items.data() : nullptr; // & 0xFFFF = pool index
    constexpr float inf = std::numeric_limits<float>::infinity();
    float bb[6] = {inf, inf, inf, -inf, -inf, -inf};
    const unsigned chunks = chunkCount(count);
    if (m_boundsScratch.size() < size_t(chunks) * 6)
        m_boundsScratch.resize(size_t(chunks) * 6);
    forChunks(count, [&](unsigned c, uint32_t begin, uint32_t end) {
        float *p = &m_boundsScratch[size_t(c) * 6];
        p[0] = p[1] = p[2] = inf;
        p[3] = p[4] = p[5] = -inf;
        writeRange(out, begin, end, order, p);
    });
    for (unsigned c = 0; c < chunks; ++c)
        for (int k = 0; k < 3; ++k) {
            bb[k] = std::min(bb[k], m_boundsScratch[size_t(c) * 6 + k]);
            bb[3 + k] = std::max(bb[3 + k], m_boundsScratch[size_t(c) * 6 + 3 + k]);
        }
    if (sorted) {
        // The output loop wrote the pool in the new order into the second buffers (the part past
        // maxCount is copied here).
        for (uint32_t j = count; j < m_alive; ++j) {
            m_motion2[j] = m_motion[order[j] & 0xFFFFu];
            m_look2[j] = m_look[order[j] & 0xFFFFu];
        }
        m_motion.swap(m_motion2);
        m_look.swap(m_look2);
    }
    for (int k = 0; k < 3; ++k) {
        m_bounds.min[k] = bb[k];
        m_bounds.max[k] = bb[3 + k];
    }
    m_bounds.empty = false;
    return count;
}

Simulator::Particle Simulator::particle(uint32_t i) const
{
    Particle p{};
    if (i >= m_alive)
        return p;
    const Motion &q = m_motion[i];
    const Look &l = m_look[i];
    std::memcpy(p.position, q.p, sizeof p.position);
    std::memcpy(p.velocity, q.v, sizeof p.velocity);
    p.age = q.age;
    p.life = q.life;
    p.sizeFactor[0] = l.sx, p.sizeFactor[1] = l.sy;
    p.spin = l.spin;
    p.seed = l.rho;
    p.index = l.index;
    return p;
}

} // namespace obc::prt
