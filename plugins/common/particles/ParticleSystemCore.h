// The host-independent simulation core of the Modern (V4) Particle System
// (BUILT_IN*RENDERER_SHADER*ParticleSystem; specs/plugins/particles.md PRT§1.6, §3, §4.2, §9 H2).
// Pure C++17, no Qt, no host calls: the plugin feeds it parameter values, the emitter matrix
// and a time step, and copies the instance records it writes into the host's draw service.
//
//   Params      the 58 parameters as typed fields (curve strings parsed on set);
//   kParams     the one parameter table: name, kind, default, range, and the setter that maps
//               the stored value onto Params (descriptor order of catalog-5.3.json);
//   Model       the law constants and switches, each tagged [V] measured (PRT§11) or [I]
//               inferred: measured corrections go here;
//   Simulator   pool, emission, emitter, forces, ageing; writes Instance records (64 bytes)
//               optionally sorted back to front.
//
// Per step (PRT§1.2.6 as measured for Modern, §11.4): existing particles v += (gravity + wind)·dt
// + turbulence, v ·= max(0, 1 − k·dt), p += v·dt, age += dt, die at age ≥ L; then the step's
// births at the spawn point with age 0.
//
// Determinism: every random number is a hash of (seed, birth index, counter) (ParticleRandom.h),
// so a run depends only on the parameters, the sequence of dt values and the emitter matrices,
// never on the pool order or on threads; the optional parallel path gives bit-identical results.
// Curves are evaluated per particle from 1024-cell tables (ParticleCurve.h LifeTable).
#pragma once

#include "ParticleCurve.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace obc::prt {

// --- parameters ------------------------------------------------------------------------

enum class EmitterType : int { Cube = 0, Sphere = 1, Face = 2 };
enum class EmitterSpace : int { Surface = 0, All = 1 };
enum class Reference : int { Local = 0, World = 1 };
enum class Billboard : int { None = 0, Particle = 1 };

// The "Number of Particles" radio (index → pool size).
constexpr uint32_t LimitTable[11] = {0, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536};
constexpr uint32_t MaxParticles = 65536;
inline uint32_t limitFromIndex(int index)
{
    return LimitTable[index < 0 ? 0 : (index > 10 ? 10 : index)];
}

// Descriptor defaults of the curve strings (PRT§2.12).
constexpr std::string_view DefaultAlphaCurve = "0.0 1.0 1.0 0.0";
constexpr std::string_view DefaultTileCurve = "0.0 0.0 1.0 1.0";
constexpr std::string_view DefaultSizeCurve = "0.0 0.33 1.0 1.0";
constexpr std::string_view DefaultColor = "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0";

struct Params {
    // Emission (PRT§1.6.1)
    double emissionRate = 40;
    int numberOfParticles = 4; // radio index, LimitTable
    double lifeTime = 3, lifeTimeSpread = 0;
    bool burst = false;
    int randomSeed = 0;
    // Emitter (PRT§1.6.2)
    EmitterType emitterType = EmitterType::Sphere;
    EmitterSpace emitterSpace = EmitterSpace::All;
    double sphereRadius = 25, cubeX = 25, cubeY = 25, cubeZ = 25;
    double azimuthRange = 360, polarRange = 20; // opening_angle_x, opening_angle_z
    double initialSpeed = 50, initialSpeedSpread = 0, initialRotX = 0, initialRotZ = 0;
    // Forces (PRT§1.6.3)
    double gravity = 0;
    double turbulence[3] = {0, 0, 0};
    double windForce = 0, windRotX = 0, windRotZ = 0;
    double airResistance = 0;
    // Look (PRT§1.6.4)
    Reference reference = Reference::World;
    Billboard billboard = Billboard::Particle;
    std::string texture;
    bool srgb = true, premultiplyAlpha = false;
    int tilesH = 1, tilesV = 1;
    bool tileLinear = true;
    Curve tileCurve{DefaultTileCurve};
    Curve alphaCurve{DefaultAlphaCurve};
    Curve sizeCurveX{DefaultSizeCurve}, sizeCurveY{DefaultSizeCurve};
    double sizeScaleX = 30, sizeSpreadX = 0, sizeScaleY = 30, sizeSpreadY = 0;
    Gradient color{DefaultColor};
    double rotationSpeedZ = 0, rotationSpeedSpreadZ = 0;
    bool alphaMask = false;
    double alphaMaskThreshold = 50;
    // Switches (PRT§1.6.5)
    bool sortParticles = true, pauseSimulation = false;
    // Stored verbatim, never interpreted (PRT§1.2.4): the custom page's return strings and the
    // curve strings as set (the parsed curves above are what the simulation uses).
    std::string tileCurveText{DefaultTileCurve}, alphaCurveText{DefaultAlphaCurve};
    std::string sizeCurveXText{DefaultSizeCurve}, sizeCurveYText{DefaultSizeCurve};
    std::string colorText{DefaultColor};
    std::string tileReturnValue, alphaReturnValue, sizeReturnValueX, sizeReturnValueY;
};

enum class ParamKind { Float, Int, Bool, Radio, String, Image, PushButton };

// Push buttons the core reacts to (Simulator::press).
enum class Button { None, ResetSimulation, BuildTile, BuildAlpha, BuildSizeX, BuildSizeY };

struct ParamSpec {
    const char *name;
    ParamKind kind;
    double defaultValue;    // numbers, bools, radio index
    double min, max;        // FLOAT / INT range; RADIO: 0 … items − 1
    const char *defaultText; // STRING / IMAGE default
    void (*setNumber)(Params &, double); // FLOAT INT BOOL RADIO (value already clamped)
    void (*setText)(Params &, std::string_view); // STRING IMAGE
    Button button;          // PUSHBUTTON
};

constexpr int ParamCount = 58;
extern const ParamSpec kParams[ParamCount];

// Index of a parameter by its engine name, −1 when unknown.
int paramIndex(std::string_view name);

// Stores a number with the descriptor's clamp rules (FLOAT/INT clamp to range, INT truncates,
// RADIO past the end → last, BOOL ≠ 1 → 0; PRT§2.12). Returns false for a wrong kind / index.
bool setParam(Params &p, int index, double value);
// Stores a string (STRING / IMAGE). Curve strings fall back to their default when unusable.
bool setParamText(Params &p, int index, std::string_view text);

// --- model (inferred laws, PRT [I]) ---------------------------------------------------------

// Tags as in the spec: [V] measured on the original renderer (PRT§11.4, §11.5), [I] inferred.
struct Model {
    enum class Drag {
        LinearPerStep,  // v ← v·max(0, 1 − k·dt)                       [V PRT§1.6.3, §11.4]
        PercentPerSecond // v ← v·(1 − k/100)^dt (the Legacy draft law)  [I]
    };
    // PRT§1.6.1: births of a step get age 0 at the spawn point, not moved in their step [V].
    // true → each birth gets the in-step age since the accumulator crossed its integer and is
    // moved by it (sub-step spawning, smoother at high rates) [I, not the original].
    bool subStepBirths = false;
    // PRT§1.6.1: births beyond the free slots are dropped (true) or deferred (false) [I].
    bool dropExcessBirths = true;
    // PRT§1.6.1: emission accumulator rounding guard [V: 50/s → 1 per step at 50 fields/s].
    double birthEpsilon = 1e-9;
    // PRT§1.6.3: a = (0, −gravity·gravityScale, 0) units/s² [V].
    double gravityScale = 1;
    // PRT§1.6.3: wind acceleration windForce·windScale units/s² along +Y at rotations 0 [V];
    // turned by R_x(wind_rot_x)·R_z(wind_rot_z) [I].
    double windScale = 1;
    // PRT§1.6.3: Δv = T·turbulenceScale·ξ·√dt per step, ξ uniform with unit variance [I].
    double turbulenceScale = 1;
    Drag drag = Drag::LinearPerStep;
    // PRT§1.6.4: one S() shared by the size spreads of both axes [I].
    bool sharedSizeRandom = true;
    // PRT§1.6.4: the colour keys are sRGB-encoded picker colours, decoded to linear [I; a
    // constant red gradient drew exactly 255 0 0, consistent with either].
    bool gradientSrgbKeys = true;
    // PRT§1.6.4: r = r0 + ω·age with r0 = rotationStart degrees [I].
    double rotationStart = 0;
    // PRT§1.6.1: burst particles are born with age 0 (true) or with dt (false) [I].
    bool burstAgeZero = true;
    // PRT§3.1: switching Reference converts the live particles into the new space (true) or
    // clears them (false) [I].
    bool convertOnReferenceChange = true;
};

// --- output --------------------------------------------------------------------------------

// One particle for the draw service (PRT§9 H2), 64 bytes, std430 / vertex-buffer friendly.
struct Instance {
    float position[3]; // centre in the reference space (Local: emitter space; World: world)
    float rotation;    // radians, counter-clockwise about the view axis (Billboard Particle) or
                       // the particle plane's normal (Billboard None)
    float size[2];     // full width / height in units
    float seed;        // ρ in [0, 1)
    float t;           // normalised age in [0, 1)
    float color[4];    // linear rgb (gradient) and alpha (alpha curve), straight alpha
    uint32_t tile;     // sprite-sheet cell, 0 … H·V − 1, row-major from the top-left
    float age;         // seconds
    uint32_t index;    // birth index since the last reset
    float reserved;    // 0
};
static_assert(sizeof(Instance) == 64, "the particle instance record is 64 bytes");

// The uv rectangle (u0, v0, u1, v1; uv (0, 0) = bottom-left, PRT§3.1) of tile k of an H × V sheet.
inline void tileRect(uint32_t k, int h, int v, float rect[4])
{
    const uint32_t col = k % uint32_t(h), row = k / uint32_t(h);
    rect[0] = float(col) / float(h);
    rect[2] = float(col + 1) / float(h);
    rect[1] = 1.0f - float(row + 1) / float(v);
    rect[3] = 1.0f - float(row) / float(v);
}

// Draw state of the batch (constant per frame; PRT§4.2).
struct BatchState {
    Reference reference;
    Billboard billboard;
    bool sorted;
    bool srgb, premultiplyAlpha;
    bool alphaMask;
    float alphaMaskThreshold; // 0 … 1
    int tilesH, tilesV;
};

struct Bounds {
    float min[3], max[3];
    bool empty = true;
};

// Column-major 4 × 4 affine matrix (emitter → world), the layout of obc::math::Mat4::m.
struct Affine {
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static Affine fromColumnMajor(const double *m16);
};

// Optional parallel execution: runs task(i) for i = 0 … tasks − 1 (any thread, any order) and
// returns when all ran. TaskRef is a non-owning callable, so no frame allocates.
struct TaskRef {
    void (*call)(const void *ctx, unsigned task);
    const void *ctx;
    void operator()(unsigned task) const { call(ctx, task); }
};
using ParallelFor = std::function<void(unsigned tasks, TaskRef task)>;

// --- simulator ------------------------------------------------------------------------------

class Simulator
{
public:
    Simulator();

    Params &params() { return m_params; }
    const Params &params() const { return m_params; }
    Model &model() { return m_model; }
    const Model &model() const { return m_model; }

    // Parameter access through the table; push buttons act (reset_simulation resets).
    bool set(int index, double value);
    bool setText(int index, std::string_view text);
    void press(Button b);

    // Clears the pool, the accumulator and the birth / step counters; re-arms burst.
    void reset();

    // One simulation step of dt seconds with the emitter's world matrix at the end of the step
    // (used for World reference births and Reference switches). Does nothing while paused.
    void step(double dt, const Affine &emitterToWorld);
    void step(double dt) { step(dt, Affine{}); }
    // `steps` steps of dt (catch-up, preroll, offline time).
    void simulate(double dt, int steps, const Affine &emitterToWorld);

    // Optional worker pool for the per-particle loops (motion, depth keys, output); chunks of
    // `grain` particles. Without it everything runs on the calling thread.
    void setParallel(ParallelFor pf, unsigned grain = 8192);

    uint32_t alive() const { return m_alive; }
    uint32_t capacity() const { return m_capacity; } // the current limit
    uint64_t births() const { return m_birthIndex; }  // particles born since reset
    uint64_t stepCount() const { return m_step; }

    // Writes the live particles (at most maxCount) into out and returns the count. With
    // params().sortParticles and a depth plane the order is back to front: farthest first,
    // where distance = plane[0]·x + plane[1]·y + plane[2]·z + plane[3] for the particle centre in
    // the reference space (for Local: the third row of −(view · model); World: of −view).
    // Sorting reorders the pool itself into that order (particle(i) follows it); without sorting
    // the order is the pool's (births append, oldest first until a sort). Updates bounds().
    uint32_t writeInstances(Instance *out, uint32_t maxCount, const float *depthPlane = nullptr);

    BatchState batch() const;
    const Bounds &bounds() const { return m_bounds; } // of the last writeInstances, sprite extents

    // Read access to the pool for tests and tools (index < alive()).
    struct Particle {
        float position[3], velocity[3];
        float age, life;
        float sizeFactor[2]; // Sx, Sy (units)
        float spin;          // degrees per second
        float seed;
        uint32_t index;
    };
    Particle particle(uint32_t i) const;

private:
    void ensureCapacity(uint32_t n);
    void applyLimit();
    void applyReference(const Affine &emitterToWorld);
    struct Motion;
    struct Look;
    template <typename Fn>
    void forChunks(uint32_t n, const Fn &fn); // fn(chunk, begin, end)
    unsigned chunkCount(uint32_t n) const;
    void update(double dt);
    uint32_t updateRange(uint32_t begin, uint32_t end, const Motion *motion, const Look *look, Motion *motionOut,
                         Look *lookOut, uint32_t written, double dt);
    void spawn(double dt, const Affine &emitterToWorld); // (not "emit": a Qt macro in hosts that include the header)
    void birth(uint32_t slot, float age0, double birthFraction, const Affine &emitterToWorld);
    void sortByDepth(const float *plane);
    void writeRange(Instance *out, uint32_t begin, uint32_t end, const uint32_t *order, float *bounds);

    Params m_params;
    Model m_model;

    // Pool: the first m_alive entries live, oldest first. Two records per particle (the state the
    // motion step touches, and what only births and the output read), not one array per field:
    // a dozen equally aligned streams thrash the L1 sets (4K aliasing).
    struct Motion {
        float p[3], v[3], age, life;
    };
    struct Look {
        float sx, sy, spin, rho;
        uint32_t index;
    };
    std::vector<Motion> m_motion, m_motion2; // 2: the reorder target of the depth sort
    std::vector<Look> m_look, m_look2;
    // Sort scratch: (16-bit key << 16 | pool index) items, and the resulting order.
    std::vector<uint32_t> m_items, m_items2;
    std::vector<float> m_dist;
    std::vector<float> m_chunkRange;
    std::vector<uint32_t> m_chunkHist;
    std::vector<uint32_t> m_chunkCount;
    std::vector<float> m_boundsScratch;

    uint32_t m_capacity = 0, m_alive = 0;
    double m_accumulator = 0;
    uint64_t m_birthIndex = 0, m_step = 0;
    bool m_burstArmed = true, m_lastBurst = false;
    Reference m_reference = Reference::World;
    Affine m_prevEmitter;
    bool m_havePrevEmitter = false;
    Bounds m_bounds;
    ParallelFor m_parallel;
    unsigned m_grain = 8192;
};

} // namespace obc::prt
