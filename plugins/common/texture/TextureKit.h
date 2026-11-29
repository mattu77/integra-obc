// Shared models of the texture tools (specs/plugins/b4h.md, PB4H): the generated images of Noise
// and LightBlur, the ImageProportions scaling and the SlideShow children. Plain C++ (no host
// calls), compiled into each module that uses it and into the batch test.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace obc::texkit {

// The generated texture's side for a size radio index (PB4H§1 [V]): 2^(index+1), index 0 … 10.
int sideOf(long index);

// Texture formats of the radios (PB4H§2): Rgb, RgbA, Alpha, Luminance, Luminance Alpha.
enum Format { Rgb = 0, RgbA = 1, Alpha = 2, Luminance = 3, LuminanceAlpha = 4 };

// One RGBA8 texel of colour `c` (0 … 1) with the pattern weight `g` in the given format: Alpha keeps
// only g as alpha (drawn white × g); the luminance formats a grey of the colour's luminance [I].
void texel(uint8_t *out, const std::array<float, 4> &c, float g, int format);

// LightBlur (PB4H§2 [V fit]): c = mix(end, start, g), g = exp(−96·(1 − spread/100)·d²), d in
// texture units from (posX, posY)/100 (v up). RGBA8 rows top-down.
float lightBlurWeight(double u, double v, double posX, double posY, double spread);
std::vector<uint8_t> lightBlur(int w, int h, int format, double posX, double posY, double spread, const std::array<float, 4> &start,
                               const std::array<float, 4> &end);

// Noise (PB4H§1 [I]): fractal value noise between bg and fg.
struct NoiseParams {
    double factorX = 100, factorY = 100, turbulence1 = 1, turbulence2 = 1, exponent = 5;
    int turbulence3 = 10, frequency = 1;
    uint32_t seed = 0;
};
float noiseWeight(double u, double v, const NoiseParams &p);
std::vector<uint8_t> noise(int w, int h, int format, const NoiseParams &p, const std::array<float, 4> &fg, const std::array<float, 4> &bg);

// The preset buttons (PB4H§1 [V]): the parameters each writes, in the order of the Noise
// descriptor (Turbulence1, Turbulence2, Turbulence3, Frequency, Exponent); NaN = left alone.
struct NoisePreset {
    double turbulence1, turbulence2, turbulence3, frequency, exponent;
};
NoisePreset noisePreset(int which); // 0 Wave, 1 Clouds, 2 Marbel, 3 Noise

// ImageProportions (PB4H§5 [V, 70 cases]): the texture scaling for an image w × h on a container
// width × height with ShowEntireImage / AllowStretch in percent.
std::array<double, 2> imageProportions(double imageW, double imageH, double containerW, double containerH, double showEntire, double allowStretch);

// SlideShow (PB4H§8 [V, 24 cases]) for n direct children: active, alpha (0 … 100).
struct Slide {
    bool active = false;
    double alpha = 100;
};
std::vector<Slide> slideShow(int n, double blend, int fadeOut, int startWith);

} // namespace obc::texkit
