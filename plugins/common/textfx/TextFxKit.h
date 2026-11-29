// The common model of the TextFX plugins (specs/plugins/b4a.md PB4A§2): the timing
// block every TFx plugin but TFxArrange shares (§2.3), the character list of the
// owner's text (TEXT v2 of the SDK, SK-Q22), anchors (§2.2), the seeded generators
// of the approximate plugins (PB4A-Q7) and the TFxArrange / TFxWrite layouts (§2.4).
// No Qt; compiled into each TFx module and into the B4a tests.
#pragma once

#include <obc/plugin.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace obc { class Context; class Params; }

namespace obc::textfx {

// The common parameter block: indices 0 … 11 in every TFx class except TFxArrange.
enum CommonParam : uint32_t {
    C_progress, C_progress_type, C_direction, C_interpolate, C_effect_range, C_wave_center_size,
    C_random_seed_base, C_ignore_space, C_ignore_newline, C_iTextOrder, C_text_dir_ltr, C_text_dir_utd,
};
enum Direction { Start = 0, End = 1, Random = 2, Static = 3, Wave = 4, Center = 5, TwoCenter = 6 };

struct Timing {
    double progress = 0;
    int progressType = 0;  // 0 Absolute (T = 100), 1 Relative (T = 10·N)
    int direction = Start;
    int interpolate = 1;   // 0 Linear, 1 Soft
    double effectRange = 1;
    double waveCenter = 25; // percent
    int seed = 1;
    bool ignoreSpace = true, ignoreNewline = true;
    int textOrder = 0;      // 0 As Is, 1 Horizontal, 2 Vertical
    int leftToRight = 0;    // 0 left to right, 1 right to left
    int upToDown = 0;       // 0 up to down, 1 down to up
};
Timing timingFrom(const obc::Params &p);

// One character of the owner's text (OBCCharInfo).
struct Char {
    uint32_t code = 0;
    double x = 0, y = 0;    // origin on the baseline
    double advance = 0;
    OBCBox ink{};           // relative to the origin; invalid: no outline
    bool outline = false;
};
std::vector<Char> readChars(const obc::Context &ctx, OBCNode n);

// Whether a character takes part (spaces / line breaks skipped when asked).
bool participates(const Timing &t, uint32_t code);
// The weight f ∈ [0, 1] of every character (Begin 0 … End 1), −1 for the skipped ones
// (they keep the neutral state). Interpolation applied. `approximate`: Random order
// (own generator, PB4A-Q7) or a sorted text order (PB4A-Q8).
std::vector<double> weights(const Timing &t, const std::vector<Char> &chars, bool *approximate = nullptr);
// The same for N taking part characters in their order (index i = rank in the text order).
std::vector<double> weightsN(const Timing &t, int n, bool *approximate = nullptr);
double soft(double f); // (1 − cos πf) / 2

// A permutation of 0 … n−1 chosen by `seed` (Random direction; not the original's, PB4A-Q7).
std::vector<int> permutation(int n, int seed);
// A deterministic number in [0, 1) of (seed, a, b, c) (the jitter / explode generators).
double unitHash(uint64_t seed, uint64_t a, uint64_t b, uint64_t c = 0);

// Anchors (PB4A§2.2): h 0 Left / 1 Center / 2 Right, v 0 Top / 1 Center / 2 Base / 3 Bottom
// (the plugins' radio indices). Code 0567 = h + 3·v' with v' Top 1, Base 2, Center 3, Bottom 4.
uint32_t anchorCode(int h, int v);
OBCVec3 anchorOffset(int h, int v, const OBCBox &ink);

// A neutral character effect value.
OBCCharFx neutralFx();

// TFxColor: the per-byte lerp of two 0xRRGGBBAA colours, truncated (PB4A§2.4).
uint32_t lerpColor(uint32_t a, uint32_t b, double f);
uint32_t packColor(const OBCColor &c); // 0 … 1 floats → 0xRRGGBBAA (rounded bytes)

// TFxArrange (PB4A§2.4): every character's absolute origin and rotation on the shape.
struct Arrange {
    double offset = 0, scale = 100;
    int shape = 0;           // 0 Circle, 1 Wave
    double diameter = 500, waveLength = 300, waveWidth = 100, waveHeight = 100, shift = 0, damping = 0;
    int positioning = 0;     // 0 Relative, 1 Absolute
    int direction = 0;       // 0 Clockwise, 1 Counterclockwise
    double rotation = 0;
    bool align = true, justify = false;
};
// fx per character; `approximate` for the Wave shape and the extra rotation (PB4A-Q8).
std::vector<OBCCharFx> arrange(const Arrange &a, const std::vector<Char> &chars, bool *approximate = nullptr);

// TFxWrite (PB4A§2.4): the text shown for the weights of `text`'s characters.
struct Write {
    std::string text;        // UTF-8
    bool fillWithSpace = false;
    int effect = 0;          // 0 Pop, 1 Count, 2 Random, 3 Cursor
    double effectSpeed = 90;
    int selection = 0;       // 0 0-9, 1 a-z, 2 A-Z, 3 a-z A-Z, 4 0-9 a-z A-Z
    std::string cursor;
    int seed = 1;
};
struct Written {
    std::string text;            // UTF-8, the new stored text
    std::vector<bool> written;   // per character of `text`: a character of Write::text (0565 0x10)
};
Written write(const Write &w, const Timing &t, double progressKey, bool *approximate = nullptr);

// UTF-8 ↔ code points.
std::vector<uint32_t> codePoints(std::string_view utf8);
void appendUtf8(std::string &out, uint32_t cp);

} // namespace obc::textfx
