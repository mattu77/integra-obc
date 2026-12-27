// Counter-based random numbers of the Modern Particle System
// (specs/plugins/particles.md PRT§1.2.2): a pure function of
// (seed, birth index, counter, block) → four 32-bit words, so a particle's
// numbers depend only on who it is, never on the order or the timing of the
// steps that created it, and a GPU compute pass can draw the same numbers.
// The hash is the 4-D PCG permutation of Jarzynski & Olano ("Hash Functions
// for GPU Rendering", JCGT 2020), written so it maps to GLSL uvec4 one to one.
#pragma once

#include <cstdint>

namespace obc::prt {

// One 4-D PCG round trip; v is replaced by the hash (all four lanes).
inline void pcg4d(uint32_t v[4])
{
    for (int i = 0; i < 4; ++i)
        v[i] = v[i] * 1664525u + 1013904223u;
    v[0] += v[1] * v[3];
    v[1] += v[2] * v[0];
    v[2] += v[0] * v[1];
    v[3] += v[1] * v[2];
    for (int i = 0; i < 4; ++i)
        v[i] ^= v[i] >> 16;
    v[0] += v[1] * v[3];
    v[1] += v[2] * v[0];
    v[2] += v[0] * v[1];
    v[3] += v[1] * v[2];
}

// [0, 1) from the top 24 bits (exact in float).
inline float unitFloat(uint32_t u) { return float(u >> 8) * (1.0f / 16777216.0f); }

// The blocks of four numbers a particle draws. Lane i of block b is "attribute" 4·b + i of
// PRT§1.2.2; the order of the quantities follows PRT§1.6.1 (L, emitter, speed, size, spin, ρ).
enum RandomBlock : uint32_t {
    BlockBirth0 = 0,    // [0] lifetime spread, [1..3] emitter samples 1–3
    BlockBirth1 = 1,    // [0] emitter sample 4 (unused today), [1] speed spread, [2] size S1, [3] spin spread
    BlockBirth2 = 2,    // [0] shader seed ρ, [1..3] reserved
};

// Four uniforms in [0, 1) for (seed, index, counter, block).
inline void random4(uint32_t seed, uint32_t index, uint32_t counter, uint32_t block, float out[4])
{
    uint32_t v[4] = {seed, index, counter, block};
    pcg4d(v);
    for (int i = 0; i < 4; ++i)
        out[i] = unitFloat(v[i]);
}

// The per-step numbers (turbulence: three per particle and step, 65 536 particles a step) use a
// cheaper 32-bit hash of (seed, birth index, step): lowbias32 (C. Wellons) over a linear mix,
// split into three 10-bit fields → three values of S() on the symmetric grid
// (2k + 1)/1024 − 1, k = 0 … 1023 (mean 0, variance 1/3 − 1/(3·1024²)).
inline uint32_t hash32(uint32_t seed, uint32_t index, uint32_t counter)
{
    uint32_t x = index * 0x9E3779B1u + counter * 0x85EBCA77u + seed * 0xC2B2AE3Du + 0x27D4EB2Fu;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

inline void signed3(uint32_t h, float out[3])
{
    constexpr float k = 1.0f / 1024.0f;
    out[0] = float(2 * (h & 0x3FFu) + 1) * k - 1.0f;
    out[1] = float(2 * ((h >> 10) & 0x3FFu) + 1) * k - 1.0f;
    out[2] = float(2 * ((h >> 20) & 0x3FFu) + 1) * k - 1.0f;
}

// U() → S() = 2U − 1 in [−1, 1).
inline float signedUnit(float u) { return 2.0f * u - 1.0f; }

} // namespace obc::prt
