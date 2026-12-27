// The RealFX simulation core (specs/plugins/particles.md PRT§1.2 … §1.4, §3, §9): RFxSmoke's
// particle pool, emission, spawn shapes, emission direction, built-in forces, look over life, and the
// laws of the RealFX modifiers (RFxTurb, RFxVortex, RFxMagnet, RFxLatLong, the colliders) as
// composable steps. Host-independent: no Qt, no plugin context. The host side feeds `StepInputs`
// (matrices, modifier and collider parameter blocks, images / outlines behind small interfaces) and
// reads `Instance` records (PRT§9 H2) and the batch state.
//
// Determinism: births draw from a plugin-owned xoshiro256** stream seeded per instance and re-seeded
// at every reset (PRT§1.2.2); per-step noise of a particle (turbulence jitter, collision scatter) is a
// counter hash of (seed, birth index, step, purpose) so the update of each particle is independent
// of the others (the update may run on worker threads and stays bit-identical).
#pragma once

#include "RealFxParams.h"

#include <obc/math.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <string_view>
#include <vector>

namespace obc::rfx {

using Vec3 = obc::math::Vec3;
using Mat4 = obc::math::Mat4;

// --- Maths ------------------------------------------------------------------------------------
// An affine map y = A·x + t (A row-major 3×3).
struct Affine {
    std::array<double, 9> a{1, 0, 0, 0, 1, 0, 0, 0, 1};
    Vec3 t{};

    static Affine fromMat4(const Mat4 &m);
    Mat4 toMat4() const;
    Vec3 point(const Vec3 &p) const
    {
        return {a[0] * p.x + a[1] * p.y + a[2] * p.z + t.x, a[3] * p.x + a[4] * p.y + a[5] * p.z + t.y,
                a[6] * p.x + a[7] * p.y + a[8] * p.z + t.z};
    }
    Vec3 vector(const Vec3 &v) const
    {
        return {a[0] * v.x + a[1] * v.y + a[2] * v.z, a[3] * v.x + a[4] * v.y + a[5] * v.z, a[6] * v.x + a[7] * v.y + a[8] * v.z};
    }
    // Aᵀ·v (normals through the inverse: n_world = (A⁻¹)ᵀ n_object).
    Vec3 transposed(const Vec3 &v) const
    {
        return {a[0] * v.x + a[3] * v.y + a[6] * v.z, a[1] * v.x + a[4] * v.y + a[7] * v.z, a[2] * v.x + a[5] * v.y + a[8] * v.z};
    }
    Affine operator*(const Affine &o) const;
    Affine inverse() const; // identity linear part when singular
    Vec3 column(int c) const { return {a[size_t(c)], a[size_t(3 + c)], a[size_t(6 + c)]}; }
    bool operator==(const Affine &o) const { return a == o.a && t == o.t; }
};
// Rotation matrices (degrees, right-handed, PRT§1.2.5).
Affine rotX(double deg);
Affine rotY(double deg);
Affine rotZ(double deg);

// --- Random numbers (PRT§1.2.2) ----------------------------------------------------------------
class Rng
{
public:
    explicit Rng(uint64_t seed = 0) { reseed(seed); }
    void reseed(uint64_t seed);
    uint64_t next();
    double U() { return double(next() >> 11) * 0x1.0p-53; } // [0, 1)
    double S() { return 2.0 * U() - 1.0; }                    // [−1, 1)

private:
    uint64_t m_s[4]{};
};
uint64_t splitmix64(uint64_t &state);
// Counter hashes: 64 bits, and [0, 1); `unit21(h, i)` = the i-th of three 21-bit uniforms of one hash
// (centred in their cells, in (0, 1)).
uint64_t hash64(uint64_t seed, uint64_t a, uint64_t b, uint64_t c);
double hashU(uint64_t seed, uint64_t a, uint64_t b, uint64_t c);
inline double unit21(uint64_t h, int i) { return (double((h >> (21 * i)) & 0x1FFFFF) + 0.5) * 0x1.0p-21; }

// --- Curves (PRT§1.2.4) ------------------------------------------------------------------------
// "t v t v …" (scalar, group 2) or "t r g b …" (colour, group 4): whitespace-separated C-locale
// numbers (the cfx::numbers tokeniser; non-numbers and non-finite values skipped), keys stably sorted
// by t, piecewise linear, constant outside the keys; a trailing incomplete group is ignored; no
// complete group → the fallback string (the descriptor default).
class KeyCurve
{
public:
    // True when `text` gave at least one key (false: the fallback was used).
    bool parse(std::string_view text, std::string_view fallback, int group);
    int group() const { return m_group; }
    size_t keyCount() const { return m_group ? m_values.size() / size_t(m_group) : 0; }
    // The `group − 1` values at t.
    void eval(double t, double *out) const;
    double eval1(double t) const
    {
        double v = 0;
        eval(t, &v);
        return v;
    }

private:
    int m_group = 2;
    std::vector<double> m_values; // groups, sorted by t
};

// --- Noise (PRT§1.4.1) -------------------------------------------------------------------------
// Three decorrelated channels of 4-D improved gradient noise, permutation from a seed; each channel
// clamped to [−1, 1].
class Noise4
{
public:
    explicit Noise4(uint64_t seed = 0) { reseed(seed); }
    void reseed(uint64_t seed);
    Vec3 eval(double x, double y, double z, double w) const;

private:
    // Per hash: the three channels' gradients, component-major ([component][channel], channel 3
    // unused) so the corner products run four channels wide. Single precision (the field is a look,
    // not a measured law).
    struct alignas(16) Grad {
        float g[4][4];
    };
    std::array<uint8_t, 512> m_perm{};
    std::array<Grad, 256> m_grad{};
};

// --- Host inputs -------------------------------------------------------------------------------
// CPU pixels of an image (PRT§9 H7): tightly packed RGBA8, top row first.
class ImageSource
{
public:
    virtual ~ImageSource() = default;
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual const uint8_t *rgba8() const = 0;
    virtual uint64_t revision() const = 0; // changes whenever the pixels change
};

// The outline of a 2D spawn container (PRT§1.3.3 Container, §9 H6): boundary segments in the spawn
// container's object space.
class OutlineSource
{
public:
    virtual ~OutlineSource() = default;
    virtual size_t segmentCount() const = 0;
    virtual void segment(size_t i, Vec3 &a, Vec3 &b) const = 0;
    virtual uint64_t revision() const = 0;
};

enum class ModKind : uint8_t { Turb, Vortex, Magnet, LatLong, ColliderTgt };

// One RealFX container function on the RFxSmoke container, in stored order (PRT§1.4).
struct Modifier {
    ModKind kind = ModKind::Turb;
    bool active = true;
    uint64_t id = 0; // stable identity (keeps its per-particle state between steps)
    TurbParams turb;
    VortexParams vortex;
    MagnetParams magnet;
    LatLongParams latLong;
    ColliderTgtParams target;
};

// One RfxColliderSrc anywhere in the scene (PRT§1.4.5).
struct ColliderSource {
    ColliderSrcParams params;
    Mat4 world = Mat4::identity();     // the source container's world matrix
    Vec3 boxMin{-50, -50, -50}, boxMax{50, 50, 50}; // its geometry box, object space
    bool sphereGeometry = false;       // the geometry is the Sphere plugin (ObjectType Auto → Sphere)
};

struct StepInputs {
    Mat4 emitterWorld = Mat4::identity(); // the RFxSmoke container's world matrix
    const Modifier *modifiers = nullptr;
    size_t modifierCount = 0;
    const ColliderSource *colliders = nullptr;
    size_t colliderCount = 0;
    const OutlineSource *spawnOutline = nullptr; // spawn_cont_name's outline
    Mat4 spawnWorld = Mat4::identity();          // spawn_cont_name's world matrix
    const ImageSource *spawnImage = nullptr;
    const ImageSource *windImage = nullptr;
    double globeRadius = 0; // > 0: radius of a Globe geometry on the container / parent (LatLong)
};

// --- Output (PRT§9 H2) -------------------------------------------------------------------------
struct Instance {
    float centre[3];  // simulation space: emitter space (Local) or world (World), see BatchState
    float rotation;   // radians, counter-clockwise about the sprite normal
    float size[2];    // the size values: the box half-extent (PRT§11.2); drawn Laws::spriteWidthPerSize × as wide
    uint32_t rgba8;   // R | G << 8 | B << 16 | A << 24 (straight alpha)
    uint32_t flags;   // reserved, 0
    float uvRect[4];  // u0 v0 u1 v1 (0 0 1 1)
    float attrs[4];   // ρ, normalised age t, age (s), birth index
};
static_assert(sizeof(Instance) == 64, "particle instance record is 64 bytes");

// One particle's look in float precision (what a host record is made from).
struct Sprite {
    Vec3 centre;      // simulation space
    float rotation;   // radians
    float size[2];    // the size values (see Instance)
    float rgba[4];    // straight colour
    float rho, t, age;
    uint32_t index;
};

struct BatchState {
    int reference = 0;      // 0 Local (draw with the container matrix), 1 World (identity)
    int billboard = 1;      // 0 None (particle plane), 1 Particle (camera facing)
    int plane = 0;          // ParticlePlane 0 XY, 1 XZ (PRT§3.1)
    bool sort = false;
    bool depthWrite = false;
    bool globe = false;     // RFxLatLong active: sprites oriented on the globe (Billboard None)
    int globeOrientation = 0; // 0 Horizontal (tangent), 1 Radial
};

// One live particle (PRT§1.3 state).
struct Particle {
    Vec3 p, v;             // simulation space (LatLong: displacement in the flat map space); v in units/s
    double age = 0;        // fields·dt
    uint32_t fields = 0;   // fields lived, the birth field included (1 when first drawn)
    double life = 0;       // L before Death Acceleration
    float bx = 0, by = 0, dx = 0, dy = 0; // birth / death sizes
    float r0 = 0, spin = 0, rho = 0;
    float fade = 1;        // proximity fade of the last step
    float heading = 0;     // direction of motion in the particle plane (degrees, Rot Follow Path)
    uint32_t index = 0;    // birth index since the last reset
    float lon0 = 0, lat0 = 0, alt0 = 0; // LatLong birth point (radians / units)
};

// --- Composable laws (pure; unit-tested on single particles) ------------------------------------
struct SpawnShape {
    int type = 0;          // 0 Cube, 1 Sphere
    Vec3 half{};           // half-extents (0 on unused axes)
    double range = 1;      // spawn_offset / 100
};
// A spawn point of the Cube / Sphere shell sampling (PRT§1.3.3).
Vec3 spawnPoint(const SpawnShape &s, Rng &rng);

struct Emission {
    Affine orient;                 // R_x(rot_x)·R_z(rot_z)·R_y(twist) [V for the X/Z order]
    double halfAx = 0, halfAz = 0; // degrees
    bool alignToCenter = false;
};
// The unit direction of a birth (PRT§1.3.4); draws the α, β calls even when aligned.
Vec3 emitDirection(const Emission &e, const Vec3 &spawn, Rng &rng);

// Wind (PRT§1.3.5 [V]): the constant velocity F · R_x(rot_x) · R_z(rot_z) · x̂ (units/s).
Vec3 windVelocity(double force, double rotX, double rotZ);
// Air resistance factor per field (PRT§1.3.5 [V]: 1 − k/1000).
double dragFactor(double k, double divisor = 1000.0);
// Inertia relaxation factor 1 − e^(−dt/τ).
double relaxFactor(double dt, double tau);

struct MagnetLaw {
    Vec3 centre{};
    double amount = 0, power = 0, minClamp = 1;
};
Vec3 magnetAccel(const MagnetLaw &m, const Vec3 &p);

struct VortexLaw {
    Vec3 centre{};
    Vec3 axis{0, 1, 0}; // unit
    double amount = 0;
};
Vec3 vortexTarget(const VortexLaw &v, const Vec3 &p);

struct TurbLaw {
    double amount = 0, invWavelength = 1.0 / 25, time = 0;
    const Noise4 *noise = nullptr;
};
Vec3 turbTarget(const TurbLaw &t, const Vec3 &p);

// A collider shape in simulation space (PRT§1.4.5).
struct ColliderShape {
    bool sphere = true;
    Vec3 centre{};
    double radius = 0;          // sphere
    Affine toShape, fromShape;  // box: simulation ↔ source object space
    Vec3 boxCentre{}, half{};   // box, object space
    Vec3 axisScale{1, 1, 1};    // lengths of fromShape's columns (object → simulation units)
    double bounce = 0.5, random = 0.2; // fractions
    double fadeSize = 0;        // s of the proximity fade
    uint8_t mask = 1;
};
ColliderShape colliderShape(const ColliderSource &src, const Affine &toSim);
// Contact: true when p was inside (p projected onto the surface, v reflected per PRT§1.4.5 when it
// points inwards; `scatter` = a hash whose three unit21 values drive the Random term). `normal`
// receives the outward normal.
bool collide(const ColliderShape &c, Vec3 &p, Vec3 &v, uint64_t scatter, Vec3 *normal = nullptr);
// Distance from p to the shape's surface (0 inside).
double surfaceDistance(const ColliderShape &c, const Vec3 &p);

struct LatLongLaw {
    double radius = 100;
    double lon0 = 0, lon1 = 0, sinLat0 = 0, sinLat1 = 0, alt0 = 0, alt1 = 0; // radians / units
    double trim = 0, sizeScale = 1;
    int orientation = 0;
};
// The globe point of a particle born at (lon0, lat0, alt0) displaced by s in its flat map space.
Vec3 latLongMap(const LatLongLaw &l, double lon0, double lat0, double alt0, const Vec3 &s);

// The BOUNDING_BOX rule of Smoke::bounds over draw records (float precision).
bool boundsOf(const Instance *rec, size_t n, Vec3 &mn, Vec3 &mx);

// --- The simulation ----------------------------------------------------------------------------
// Runs work over [0, n) in ranges; the default runs it on the calling thread.
using ParallelFor = std::function<void(size_t n, const std::function<void(size_t begin, size_t end)> &work)>;

// A persistent pool of worker threads (PRT§8.14 allows worker threads for the simulation): run()
// splits [0, n) into one contiguous range per thread (the caller takes the first) and returns when
// all are done. The split does not change results: every particle's update is independent.
class WorkerPool
{
public:
    explicit WorkerPool(int threads); // total threads including the caller; ≤ 1 → no workers
    ~WorkerPool();
    WorkerPool(const WorkerPool &) = delete;
    WorkerPool &operator=(const WorkerPool &) = delete;
    int threads() const { return int(m_workers.size()) + 1; }
    void run(size_t n, const std::function<void(size_t begin, size_t end)> &work);
    ParallelFor parallelFor() { return [this](size_t n, const auto &work) { run(n, work); }; }

private:
    void loop(int index);
    struct Shared;
    std::unique_ptr<Shared> m_shared;
    std::vector<std::thread> m_workers;
};

class Smoke
{
public:
    explicit Smoke(uint64_t seed = 0);
    ~Smoke();
    Smoke(const Smoke &) = delete;
    Smoke &operator=(const Smoke &) = delete;
    Smoke(Smoke &&) noexcept;
    Smoke &operator=(Smoke &&) noexcept;

    void setSeed(uint64_t seed); // takes effect at the next reset (and now, when nothing ran yet)
    void setFieldRate(double rate);
    double fieldRate() const { return m_rate; }
    double dt() const { return 1.0 / m_rate; }
    void setLaws(const Laws &laws);
    const Laws &laws() const { return m_laws; }
    void setParams(const SmokeParams &p); // parses the curves when they changed
    const SmokeParams &params() const { return m_params; }
    void setParallel(ParallelFor fn) { m_parallel = std::move(fn); }

    // Reset Particles (PRT§1.3.7): clear the pool and the emission state, re-seed; the preroll runs
    // before the next step.
    void reset();
    // `steps` field steps (dt = 1/field rate), the pending preroll first. Freeze Motion skips them.
    void simulate(const StepInputs &in, int steps = 1);
    // Offline: steps for time t (PRT§1.2.1).
    static int stepsForTime(double t, double rate);

    size_t alive() const { return m_particles.size(); }
    const Particle &particle(size_t i) const { return m_particles[i]; }
    double time() const { return m_time; }
    uint64_t stepCount() const { return m_step; }
    uint64_t births() const { return m_births; }

    // The draw records of the live particles after the last step (sprites trimmed by LatLong are left
    // out); returns the count written (≤ capacity).
    size_t writeInstances(Instance *out, size_t capacity) const;
    BatchState batch() const;
    // The original's live BOUNDING_BOX (PRT§11.2 [V]): every drawn particle counts as centre ± its
    // size on x / y and its centre on z (simulation space); false when nothing is drawn. The host path
    // uses boundsOf() on the records it already has.
    bool bounds(Vec3 &mn, Vec3 &mx) const;

    // The look of particle i at its age (PRT§1.3.6).
    void look(const Particle &q, float &sx, float &sy, float &rotDeg, float rgba[4]) const;
    // The draw record of one particle; false when LatLong's trim hides it.
    bool instance(const Particle &q, Instance &out) const;
    bool sprite(const Particle &q, Sprite &out) const;

private:
    struct ModState {
        uint64_t id = 0;
        ModKind kind = ModKind::Turb;
        int ordinal = 0;
        bool used = false;
        std::vector<Vec3> w; // per particle (Turb / Vortex)
        Noise4 noise;
    };
    struct StepModel; // the per-step compiled forces (RealFxSmoke.cpp)

    void stepOnce(const StepInputs &in);
    void compile(const StepInputs &in);
    void update(size_t begin, size_t end);
    void emit(const StepInputs &in);
    bool birth(Particle &q, const StepInputs &in);
    void syncModStates(const StepInputs &in);
    void compactDead();
    Vec3 spawnPosition(const StepInputs &in);
    bool imageSpawn(const ImageSource &img, Vec3 &out);
    bool outlineSpawn(const StepInputs &in, Vec3 &out);

    Laws m_laws;
    SmokeParams m_params;
    double m_rate = 50;
    uint64_t m_seed = 0;
    Rng m_rng;
    KeyCurve m_alpha, m_color;
    std::string m_alphaText, m_colorText;
    bool m_curvesParsed = false;

    std::vector<Particle> m_particles;
    std::vector<uint8_t> m_dead;
    std::vector<ModState> m_mods;
    double m_emit = 0;      // E
    uint64_t m_pending = 0; // deferred births
    double m_time = 0;
    uint64_t m_step = 0, m_births = 0;
    bool m_needPreroll = true;

    // Output state of the last step (LatLong mapping, World draw).
    bool m_globe = false;
    LatLongLaw m_latLong;
    Affine m_globeToSim; // emitter → simulation (identity for Local)

    // Spawn caches.
    const ImageSource *m_imgSrc = nullptr;
    uint64_t m_imgRev = ~uint64_t(0);
    bool m_imgBinary = true;
    int m_imgW = 0, m_imgH = 0;
    std::vector<uint32_t> m_imgPixels; // binary: qualifying pixel indices
    std::vector<double> m_imgCdf;      // weighted: cumulative weights
    const OutlineSource *m_outSrc = nullptr;
    uint64_t m_outRev = ~uint64_t(0);
    std::vector<Vec3> m_outA, m_outB;
    std::vector<double> m_outCum;

    ParallelFor m_parallel;
    std::unique_ptr<StepModel> m_sm;
};

} // namespace obc::rfx
