// Shared models of the texture tools (PB4H): see TextureKit.h.
#include "TextureKit.h"

#include <algorithm>
#include <cmath>

namespace obc::texkit {

int sideOf(long index)
{
    return 1 << (std::clamp(index, 0L, 10L) + 1);
}

namespace {

uint8_t byte(double x) { return uint8_t(std::lround(std::clamp(x, 0.0, 1.0) * 255.0)); }

// A lattice hash in [0, 1) (value noise, PB4H§1 [I]).
double lattice(int x, int y, uint32_t seed)
{
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return double(h & 0xffffff) / double(0x1000000);
}

double smooth(double t) { return t * t * (3 - 2 * t); }

double valueNoise(double x, double y, uint32_t seed)
{
    const double fx = std::floor(x), fy = std::floor(y);
    const int ix = int(fx), iy = int(fy);
    const double tx = smooth(x - fx), ty = smooth(y - fy);
    const double a = lattice(ix, iy, seed), b = lattice(ix + 1, iy, seed), c = lattice(ix, iy + 1, seed), d = lattice(ix + 1, iy + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

} // namespace

void texel(uint8_t *out, const std::array<float, 4> &c, float g, int format)
{
    const double lum = 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2];
    switch (format) {
    case RgbA:
        out[0] = byte(c[0]), out[1] = byte(c[1]), out[2] = byte(c[2]), out[3] = byte(c[3]);
        break;
    case Alpha:
        out[0] = out[1] = out[2] = 255, out[3] = byte(g);
        break;
    case Luminance:
        out[0] = out[1] = out[2] = byte(lum), out[3] = 255;
        break;
    case LuminanceAlpha:
        out[0] = out[1] = out[2] = byte(lum), out[3] = byte(c[3]);
        break;
    default:
        out[0] = byte(c[0]), out[1] = byte(c[1]), out[2] = byte(c[2]), out[3] = 255;
        break;
    }
}

float lightBlurWeight(double u, double v, double posX, double posY, double spread)
{
    const double du = u - posX / 100.0, dv = v - posY / 100.0;
    return float(std::exp(-96.0 * (1.0 - spread / 100.0) * (du * du + dv * dv)));
}

namespace {

template<typename W>
std::vector<uint8_t> generate(int w, int h, int format, const std::array<float, 4> &a, const std::array<float, 4> &b, W weight)
{
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; ++y) {
        const double v = 1.0 - (y + 0.5) / h; // rows top-down, v up
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5) / w;
            const float g = weight(u, v);
            std::array<float, 4> c;
            for (int k = 0; k < 4; ++k)
                c[size_t(k)] = b[size_t(k)] + (a[size_t(k)] - b[size_t(k)]) * g;
            texel(&px[(size_t(y) * size_t(w) + size_t(x)) * 4], c, g, format);
        }
    }
    return px;
}

} // namespace

std::vector<uint8_t> lightBlur(int w, int h, int format, double posX, double posY, double spread, const std::array<float, 4> &start,
                               const std::array<float, 4> &end)
{
    return generate(w, h, format, start, end, [&](double u, double v) { return lightBlurWeight(u, v, posX, posY, spread); });
}

float noiseWeight(double u, double v, const NoiseParams &p)
{
    // n = Σ_{o < Turbulence3} noise(f·L^o·(x·FactorX/100, y·FactorY/100)) / 2^o, normalised; L = 2·Turbulence2
    // (the octave step); t = clamp(n·Turbulence1 − (Turbulence1 − 1)/2)^(5/Exponent) [I].
    const double x = u * p.factorX / 100.0 * 4, y = v * p.factorY / 100.0 * 4;
    const int octaves = std::clamp(p.turbulence3, 1, 50);
    const double step = std::clamp(2.0 * p.turbulence2, 1.01, 8.0);
    double n = 0, weight = 0, f = std::max(1, p.frequency), amp = 1;
    for (int o = 0; o < octaves && f < 1e6; ++o) {
        n += amp * valueNoise(x * f, y * f, p.seed + uint32_t(o) * 7919u);
        weight += amp;
        amp *= 0.5;
        f *= step;
    }
    n /= weight;
    const double t = std::clamp(n * p.turbulence1 - (p.turbulence1 - 1) / 2, 0.0, 1.0);
    return float(std::pow(t, 5.0 / std::max(0.01, p.exponent)));
}

std::vector<uint8_t> noise(int w, int h, int format, const NoiseParams &p, const std::array<float, 4> &fg, const std::array<float, 4> &bg)
{
    return generate(w, h, format, fg, bg, [&](double u, double v) { return noiseWeight(u, v, p); });
}

NoisePreset noisePreset(int which)
{
    const double keep = std::nan("");
    switch (which) {
    case 0: return {keep, keep, 1, 10, keep};       // Wave
    case 1: return {2, 2, 8, 2, keep};              // Clouds
    case 2: return {2, 2, 8, 4, 1.5};               // Marbel
    default: return {0.3, 1.4, 15, 10, 10};         // Noise
    }
}

std::array<double, 2> imageProportions(double imageW, double imageH, double containerW, double containerH, double showEntire, double allowStretch)
{
    if (imageW <= 0 || imageH <= 0 || containerW <= 0 || containerH <= 0)
        return {1, 1};
    const double r = (imageW / imageH) / (containerW / containerH);
    const double s = showEntire / 100.0, k = allowStretch / 100.0;
    std::array<double, 2> fill = r >= 1 ? std::array<double, 2>{r, 1} : std::array<double, 2>{1, 1 / r};
    const std::array<double, 2> contain = r >= 1 ? std::array<double, 2>{1, 1 / r} : std::array<double, 2>{r, 1};
    if (r >= 1)
        fill[0] *= 1 - k;
    else
        fill[1] *= 1 - k;
    return {fill[0] * (1 - s) + contain[0] * s, fill[1] * (1 - s) + contain[1] * s};
}

std::vector<Slide> slideShow(int n, double blend, int fadeOut, int startWith)
{
    std::vector<Slide> out(size_t(std::max(0, n)));
    const double b = blend + (startWith ? 100 : 0);
    for (int k = 0; k < n; ++k) {
        Slide &s = out[size_t(k)];
        const bool fade = fadeOut == 1 || (fadeOut == 2 && k == n - 1);
        s.active = 100.0 * k <= b && b < 100.0 * (k + 2);
        if (b < 100.0 * (k + 1))
            s.alpha = std::clamp(b - 100.0 * k, 0.0, 100.0);
        else
            s.alpha = fade ? 100 - std::clamp(b - 100.0 * (k + 1), 0.0, 100.0) : 100;
        if (!s.active)
            s.alpha = 100; // an inactive slide keeps a full alpha (PB4H§8 [V])
    }
    return out;
}

} // namespace obc::texkit
