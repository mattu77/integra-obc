// The RealFX parameter blocks and the parameter → model mapping (specs/plugins/particles.md PRT§1.3,
// §1.4, §2). Everything a measuring session on the original may change lives in this header:
//  - the parameter structs carry the descriptor names and defaults (PRT§2) and one table per class
//    maps descriptor name → field (so the bundle sets values generically and a test checks the
//    names against the catalogue);
//  - `Laws` holds every inferred [I] constant / choice of PRT§1 in one place: a measured correction
//    is a change of one default here (or a new enum value), never a hunt through the simulation.
// No Qt, no host: compiled into the RealFX module and into its test.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace obc::rfx {

// --- The laws (PRT§1.2 … §1.4) -----------------------------------------------------------------
// Measured rules are tagged [V] (PRT§11, at 50 fields/s); the others are OBC's inferred answers [I].
//
// The Legacy step (PRT§1.2.6 as superseded by §11.3), per field, velocity v in units/s
// (u = v·dt units per field):
//   1. births of the step at the spawn point with age 0 (no in-step ages) [V]
//   2. every particle, newborns included, moves: p ← p + (v + wind + Σw)·dt [V for v and wind]
//   3. collisions; field count n ← n + 1; dies when n ≥ L_eff·rate
//   4. v ← v·(1 − k/dragPerFieldDivisor) − (0, gravity, 0) [V] + magnets·dt + turbulence jitter [I];
//      modifier components w relax towards their targets [I]
struct Laws {
    // PRT§1.2.3: Legacy spreads are percent of the value (x' = x·(1 + p/100·S())); false = absolute
    // (x' = x + p·S()).
    bool percentSpreads = true;

    // PRT§1.3.1: births beyond the free slots wait (true, "collects … then spawns") or are dropped.
    bool deferBirths = true;
    // PRT§1.3.1 [V]: Reset Particles keeps the emission accumulator E (the first birth after a reset
    // comes when E reaches 1, not a full 1/rate later).
    bool resetKeepsEmission = true;
    // PRT§1.3.2 / PRT-Q8: Death Acceleration scales the lifetime of living particles too (true) or
    // only of new ones (false).
    bool liveDeathAcceleration = true;
    // PRT§1.3.7: the preroll runs while Freeze Motion is on (so preroll + freeze shows a still frame).
    bool prerollIgnoresFreeze = true;

    // PRT§1.3.3: half-extent = spawn range × this (0.5: the range is the full size of the region).
    double spawnRangeToHalfExtent = 0.5;
    // PRT§1.3.4: tilt = opening angle × this × S() (0.5: the opening angle is the full aperture).
    double openingAngleToHalf = 0.5;
    // PRT§1.3.4 / PRT-Q6: opening_angle_twist in degrees (static rotation about Y); a rate in deg/s
    // when false.
    bool twistIsStatic = true;

    // PRT§1.3.5 [V]: gravity g changes u by g·dt per field, i.e. v by g per field (an acceleration of
    // g·field_rate units/s²). Scale of the parameter.
    double gravityScale = 1.0;
    // PRT§1.3.5 [V]: wind is a constant velocity wind_force·ŵ (units/s), not an acceleration.
    double windScale = 1.0;
    // PRT§1.3.5 [V]: air resistance k multiplies v by (1 − k/this) per field, after the move.
    double dragPerFieldDivisor = 1000.0;
    // Turbulence X/Y/Z [I]: Δv = T·ξ·√dt·turbulenceScale per field, ξ uniform with unit variance.
    double turbulenceScale = 1.0;
    // Wind image [I]: texel byte b → (b − windImageNeutral)/windImageHalfRange, clamped to [−1, 1],
    // times wind_force: a velocity replacing the constant wind.
    double windImageNeutral = 128.0;
    double windImageHalfRange = 127.0;
    // Spawn image (binary mode) [I]: a pixel qualifies when luminance·alpha ≥ this.
    double spawnImageThreshold = 0.5;

    // The drawn sprite's width per size value [I]: the measured box counts centre ± size (PRT§11.2), so a
    // sprite is 2 × size wide; no Legacy frame was measured (PRT-Q19).
    double spriteWidthPerSize = 2.0;
    // PRT§1.3.6 [V]: the look's normalised age in the particle's n-th field (n = 1 when first drawn)
    // is t = n/(L_eff·rate + this) (life 0.5 s: n/26).
    double lookAgeExtraFields = 1.0;
    // PRT§1.3.6 / PRT-Q10: the spin (Rot Change) is the total turn over the life (true) or degrees
    // per second (false).
    bool spinPerLife = true;

    // PRT§1.4 / PRT-Q12, Q13 [I]: modifiers.
    double inertiaToSeconds = 0.01;    // τ = Inertia × this (s)
    double turbUpdateRateToHz = 0.01;  // noise time = t × UpdateRate × this
    double turbAmountScale = 1.0;      // field speed = Amount × this (units/s)
    double vortexAmountScale = 1.0;    // tangential speed = Amount × this (units/s)
    double magnetAmountScale = 1.0;    // acceleration = Amount × this (units/s²) at distance 1

    // PRT§1.2.1 [I]: a draw catches up with at most this many steps.
    int maxCatchUpSteps = 4;
};

// --- Parameter blocks (PRT§2, descriptor order, engine names) ----------------------------------
// The IMAGE / CONTAINER parameters (wind_image, spawn_image, spawn_cont_name) and the strings the
// plugin never interprets (return_value) are host inputs, not fields; push buttons are actions.
struct SmokeParams {
    int number_of_particles = 100;
    double birth_rate = 30;
    double size_birth_x = 5, size_death_x = 15, size_birth_y = 5, size_death_y = 15;
    bool size_lock = true;
    double rot_start = 0, rot_start_spread = 0, rot_change = 0, rot_change_spread = 0;
    bool rot_follow_path = false;
    std::string alpha_curve = "0.0 1.0 1.0 0.0";
    std::string color = "0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0";
    double life_time = 3, life_time_spread = 0;
    int spawn_type = 0; // 0 Cube, 1 Sphere, 2 Container, 3 Image
    double spawn_range_x = 0, spawn_range_y = 0, spawn_range_z = 0;
    double spawn_offset = 100;
    double opening_angle_x = 45, opening_angle_z = 45, opening_angle_twist = 0;
    bool opening_angle_lock = true;
    double initial_speed = 50, initial_speed_spread = 0, initial_rot_x = 0, initial_rot_z = 0;
    bool initial_align_to_spawn_center = false;
    double gravity = 0, turbulence_x = 0, turbulence_y = 0, turbulence_z = 0;
    double wind_force = 0, wind_rot_x = 0, wind_rot_z = 0, air_resistance = 0;
    int reference = 0; // 0 Local, 1 World
    int billboard = 1; // 0 None, 1 Particle
    bool show_forces = false, sort = false, disable_depth = true, use_array = false, freeze_motion = false;
    int spawn_cont_ref_plane = 0; // 0 XY, 1 XZ
    int spawn_cont_coord = 1;     // 0 Local, 1 World
    double life_time_scale = 100;
    double size_birth_spread_x = 0, size_birth_spread_y = 0, size_death_spread_x = 0, size_death_spread_y = 0;
    double wind_image_range_x = 0, wind_image_range_y = 0;
    bool use_wind_image = false;
    bool spawn_image_bool = true;
    int preroll_fields = 0;
    int ParticlePlane = 0; // 0 XY, 1 XZ
    double NormSpeed = 0, NormSize = 0;
};

struct TurbParams { double Amount = 200, Inertia = 100, Wavelength = 25, UpdateRate = 100; };
struct VortexParams { double Amount = 200, Inertia = 100, CenterX = 0, CenterY = 0, CenterZ = 0, RotX = 0, RotY = 0; };
struct MagnetParams { double Amount = 200, CenterX = 0, CenterY = 0, CenterZ = 0, PowerLaw = 0, MinClamp = 1; };
struct LatLongParams {
    double Radius = 100, SpawnLong0 = 0, SpawnLong1 = 50, SpawnLat0 = 0, SpawnLat1 = 50;
    bool UpdateFromGlobe = true;
    double SpawnAlt0 = 1, SpawnAlt1 = 1;
    int Orientation = 0; // 0 Horizontal, 1 Radial
    double TrimRadius = 0;
    bool NormSize = false;
};
struct ColliderTgtParams {
    bool Flag1 = true, Flag2 = false, Flag3 = false, Flag4 = false, Flag5 = false, Flag6 = false, Flag7 = false, Flag8 = false;
    bool IsBounce = true, ProximityFade = false;
    double FadeRange = 20;
    uint8_t mask() const;
};
struct ColliderSrcParams {
    int ObjectType = 0; // 0 Auto, 1 Sphere, 2 Box
    double Bounce = 50, Random = 20;
    bool Flag1 = true, Flag2 = false, Flag3 = false, Flag4 = false, Flag5 = false, Flag6 = false, Flag7 = false, Flag8 = false;
    uint8_t mask() const;
};
struct CollisionManagerParams { int Spheres = 0, Boxes = 0; }; // stored only (PRT§1.4.5)

// --- Name → field tables -----------------------------------------------------------------------
enum class FieldKind : uint8_t { Int, Float, Bool, Radio, String, Image, Container, PushButton, Unmodelled };

// One descriptor entry. `field` is the address of the value inside a block (nullptr for the
// entries that are host inputs, actions or stored-only strings).
struct ParamRef {
    const char *name;
    FieldKind kind;
    void *field;
};

// The entries of a block in descriptor order (bind a block to get its addresses). count = the
// descriptor's parameter count (RFxSmoke 66, …).
size_t smokeParamCount();
ParamRef smokeParam(SmokeParams &p, size_t i);
size_t turbParamCount();
ParamRef turbParam(TurbParams &p, size_t i);
size_t vortexParamCount();
ParamRef vortexParam(VortexParams &p, size_t i);
size_t magnetParamCount();
ParamRef magnetParam(MagnetParams &p, size_t i);
size_t latLongParamCount();
ParamRef latLongParam(LatLongParams &p, size_t i);
size_t colliderTgtParamCount();
ParamRef colliderTgtParam(ColliderTgtParams &p, size_t i);
size_t colliderSrcParamCount();
ParamRef colliderSrcParam(ColliderSrcParams &p, size_t i);
size_t collisionManagerParamCount();
ParamRef collisionManagerParam(CollisionManagerParams &p, size_t i);

// Assign through a ParamRef: numbers to Int / Float / Bool / Radio (Bool: value == 1, as the host
// clamps), text to String. False when the entry has no field or the kind does not take the value.
bool assign(const ParamRef &r, double value);
bool assign(const ParamRef &r, std::string_view text);
// By name over a whole block (linear lookup; the bundle caches indices).
bool setSmoke(SmokeParams &p, std::string_view name, double value);
bool setSmoke(SmokeParams &p, std::string_view name, std::string_view text);

} // namespace obc::rfx
