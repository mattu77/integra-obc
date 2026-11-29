// Texture Slot blend modes (specs/plugins/ts.md PTS§4–5): the file numbers and
// the per-channel formulas, the CPU reference of scene.frag's tsBlendColor /
// tsBlendAlpha (keep the two in step).
#pragma once

#include <algorithm>
#include <cmath>

namespace obc::render::ts {

// BLEND_MODE_COLOR (PTS§4).
enum ColorMode {
    Keep = 0, Replace, Add, Average, ColorBurn, ColorDodge, Darken, Difference, Exclusion, Glow, HardLight, HardMix,
    Lighten, LinearBurn, LinearDodge, LinearLight, Multiply, Negation, Normal, Overlay, Phoenix, PinLight, Reflect,
    Screen, SoftLight, Subtract, VividLight, Decal,
    ColorModeCount
};
// BLEND_MODE_ALPHA (PTS§4).
enum AlphaMode { AlphaKeep = 0, AlphaReplace, AlphaMultiply, AlphaAdd, AlphaSubtract, AlphaReverseSubtract, AlphaNegate, AlphaModeCount };

constexpr double Eps = 1e-6;

inline double colorDodge(double t, double s) { return s >= 1 - Eps ? 1 : std::min(t / (1 - s), 1.0); }
inline double colorBurn(double t, double s) { return s <= Eps ? 0 : 1 - std::min((1 - t) / s, 1.0); }
inline double linearLight(double t, double s) { return std::clamp(t + 2 * s - 1, 0.0, 1.0); }

// C = mode(t, s) per channel in [0, 1]; sa is the texel alpha (DECAL). Out-of-range modes keep (PTS§4).
inline double blendColor(int mode, double t, double s, double sa)
{
    double c = t;
    switch (mode) {
    case Replace:
    case Normal: c = s; break;
    case Decal: c = t * (1 - sa) + s * sa; break;
    case Average: c = (t + s) / 2; break;
    case Add:
    case LinearDodge: c = std::min(t + s, 1.0); break;
    case Lighten: c = std::max(t, s); break;
    case Darken: c = std::min(t, s); break;
    case Screen: c = 1 - (1 - t) * (1 - s); break;
    case Multiply: c = t * s; break;
    case Subtract: c = std::max(t - s, 0.0); break;
    case LinearBurn: c = std::max(t + s - 1, 0.0); break;
    case ColorDodge: c = colorDodge(t, s); break;
    case ColorBurn: c = colorBurn(t, s); break;
    case Reflect: c = s >= 1 - Eps ? 1 : std::min(t * t / (1 - s), 1.0); break;
    case Glow: c = t >= 1 - Eps ? 1 : std::min(s * s / (1 - t), 1.0); break;
    case Overlay: c = t < 0.5 ? 2 * t * s : 1 - 2 * (1 - t) * (1 - s); break;
    case HardLight: c = s < 0.5 ? 2 * t * s : 1 - 2 * (1 - t) * (1 - s); break;
    case SoftLight: {
        const double d = t <= 0.25 ? ((16 * t - 12) * t + 4) * t : std::sqrt(t);
        c = s < 0.5 ? t - (1 - 2 * s) * t * (1 - t) : t + (2 * s - 1) * (d - t);
        break;
    }
    case VividLight: c = s < 0.5 ? colorBurn(t, 2 * s) : colorDodge(t, 2 * s - 1); break;
    case LinearLight: c = linearLight(t, s); break;
    case HardMix: c = linearLight(t, s) < 0.5 ? 0 : 1; break;
    case PinLight: c = s < 0.5 ? std::min(t, 2 * s) : std::max(t, 2 * s - 1); break;
    case Difference: c = std::abs(t - s); break;
    case Exclusion: c = t + s - 2 * t * s; break;
    case Phoenix: c = std::min(t, s) - std::max(t, s) + 1; break;
    case Negation: c = 1 - std::abs(1 - t - s); break;
    default: break;
    }
    return std::clamp(c, 0.0, 1.0);
}

inline double blendAlpha(int mode, double ta, double sa)
{
    switch (mode) {
    case AlphaReplace: return sa;
    case AlphaMultiply: return ta * sa;
    case AlphaAdd: return std::min(ta + sa, 1.0);
    case AlphaSubtract: return std::max(ta - sa, 0.0);
    case AlphaReverseSubtract: return std::max(sa - ta, 0.0);
    case AlphaNegate: return ta * (1 - sa);
    default: return ta;
    }
}

} // namespace obc::render::ts
