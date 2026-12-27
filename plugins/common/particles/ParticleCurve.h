// The curve strings of the particle plugins (specs/plugins/particles.md PRT§1.2.4):
// scalar curves "t v t v …" (alpha_curve, tile_curve, size_curve_x/y) and the colour
// gradient "t r g b t r g b …" (color). Parsed once when the string changes, evaluated per
// particle without allocation. No Qt.
//
// Grammar and law (PRT§1.2.4, the same as CFxPlusPlus's curve strings, PB4C§9):
//   - decimal numbers in the C locale separated by anything; text that is not a number is
//     skipped, a leading '+' is accepted; NaN and infinities are skipped;
//   - keys are groups of 2 (scalar) or 4 (colour) numbers; a trailing incomplete group is
//     ignored; at most MaxKeys keys are kept;
//   - keys are sorted by t (stable: equal t keep their order, which gives a step);
//   - piecewise linear between keys, constant before the first and after the last;
//   - a string with no complete key is "unusable": the caller falls back to the default.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace obc::prt {

constexpr std::size_t MaxCurveKeys = 4096;

// Exact O(1) segment lookup of a sorted key list: the range [t_first, t_last) is cut into
// Buckets equal cells, each remembering the first segment that reaches into it; a lookup starts
// there and steps forward over the (few) keys inside the cell.
class SegmentIndex
{
public:
    static constexpr int Buckets = 256;
    void build(const std::vector<float> &t);
    // Segment k with t[k] <= x < t[k+1] (the later of equal keys); t[0] < x < t[n-1].
    std::size_t find(const std::vector<float> &t, float x) const
    {
        int b = int((x - m_t0) * m_scale);
        b = b < 0 ? 0 : (b >= Buckets ? Buckets - 1 : b);
        std::size_t k = m_first[b];
        while (k > 0 && x < t[k])
            --k;
        while (x >= t[k + 1])
            ++k;
        return k;
    }

    float t0() const { return m_t0; }
    float scale() const { return m_scale; }
    const uint32_t *first() const { return m_first; }

private:
    float m_t0 = 0, m_scale = 0;
    uint32_t m_first[Buckets] = {};
};

struct Rgb {
    float r = 1, g = 1, b = 1;
};

// Plain pointers into a Curve / Gradient for hot loops (no reloads through the owning object);
// valid while the curve is not set again.
struct CurveView {
    const float *t, *v, *slope;
    const uint32_t *first;
    float t0, scale;
    uint32_t n;

    float eval(float x) const
    {
        if (x <= t[0])
            return v[0];
        if (x >= t[n - 1])
            return v[n - 1];
        uint32_t k = 0;
        if (n > 2) {
            int b = int((x - t0) * scale);
            b = b < 0 ? 0 : (b >= SegmentIndex::Buckets ? SegmentIndex::Buckets - 1 : b);
            k = first[b];
            while (k > 0 && x < t[k])
                --k;
            while (x >= t[k + 1])
                ++k;
        }
        return v[k] + (x - t[k]) * slope[k];
    }
};

// The per-particle path: a curve sampled at t = i / Cells (i = 0 … Cells) over the particle's
// life [0, 1], linearly interpolated. Exact at the sample points (all multiples of 1/1024) and
// between keys; within a cell holding a key the error is at most |Δslope| / (4·Cells).
constexpr int LifeTableCells = 1024;

// The cell and the fraction of t, computed once per particle for all its tables.
struct LifeSample {
    int i;
    float f;
    explicit LifeSample(float t)
    {
        float x = t * float(LifeTableCells);
        x = x >= 0 ? (x <= float(LifeTableCells) ? x : float(LifeTableCells)) : 0.0f; // NaN → 0
        i = int(x);
        f = x - float(i);
    }
};

struct LifeTable {
    const float *v; // LifeTableCells + 2 entries (the last repeats, so t = 1 needs no clamp)
    float operator()(const LifeSample &s) const { return v[s.i] + (v[s.i + 1] - v[s.i]) * s.f; }
    float eval(float t) const { return (*this)(LifeSample(t)); }
};

struct GradientView {
    const float *t, *inv; // inv[k] = 1 / (t[k+1] − t[k])
    const Rgb *c;
    const uint32_t *first;
    float t0, scale;
    uint32_t n;

    Rgb eval(float x) const
    {
        if (x <= t[0])
            return c[0];
        if (x >= t[n - 1])
            return c[n - 1];
        uint32_t k = 0;
        if (n > 2) {
            int b = int((x - t0) * scale);
            b = b < 0 ? 0 : (b >= SegmentIndex::Buckets ? SegmentIndex::Buckets - 1 : b);
            k = first[b];
            while (k > 0 && x < t[k])
                --k;
            while (x >= t[k + 1])
                ++k;
        }
        const float f = (x - t[k]) * inv[k];
        const Rgb &a = c[k], &b = c[k + 1];
        return {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
    }
};


// The numbers of a string (C locale; the rules above). Appends to out.
void parseNumbers(std::string_view text, std::vector<double> &out);

class Curve
{
public:
    Curve() = default;
    explicit Curve(std::string_view text, std::string_view fallback = {}) { set(text, fallback); }

    // Parses text; when it has no complete key, parses fallback instead; when neither has
    // one the curve is the constant `empty`. Returns true when text itself was usable.
    bool set(std::string_view text, std::string_view fallback = {}, float empty = 0.0f);

    float eval(float t) const { return view().eval(t); }

    LifeTable table() const { return {m_table.data()}; }
    CurveView view() const
    {
        return {m_t.data(), m_v.data(), m_slope.data(), m_index.first(), m_index.t0(), m_index.scale(), uint32_t(m_t.size())};
    }
    std::size_t keys() const { return m_t.size(); }
    float keyT(std::size_t i) const { return m_t[i]; }
    float keyValue(std::size_t i) const { return m_v[i]; }

private:
    void build(const std::vector<double> &numbers);

    void buildTable();

    std::vector<float> m_t{0.0f}, m_v{0.0f}, m_slope{0.0f};
    SegmentIndex m_index;
    std::vector<float> m_table = std::vector<float>(LifeTableCells + 2, 0.0f);
};

class Gradient
{
public:
    Gradient() = default;
    explicit Gradient(std::string_view text, std::string_view fallback = {}, bool srgbKeys = false)
    {
        set(text, fallback, srgbKeys);
    }

    // As Curve::set, with keys t r g b. srgbKeys: the key colours are sRGB-encoded and are
    // decoded to linear when parsed (interpolation then runs in linear light). Empty → white.
    bool set(std::string_view text, std::string_view fallback = {}, bool srgbKeys = false);

    Rgb eval(float t) const { return view().eval(t); }

    // r, g, b tables of LifeTable layout.
    LifeTable table(int channel) const { return {m_table.data() + channel * (LifeTableCells + 2)}; }
    GradientView view() const
    {
        return {m_t.data(), m_inv.data(), m_c.data(), m_index.first(), m_index.t0(), m_index.scale(), uint32_t(m_t.size())};
    }
    bool srgbKeys() const { return m_srgbKeys; }
    std::size_t keys() const { return m_t.size(); }
    float keyT(std::size_t i) const { return m_t[i]; }
    Rgb keyColor(std::size_t i) const { return m_c[i]; }

private:
    void build(const std::vector<double> &numbers, bool srgbKeys);
    void buildTable();

    std::vector<float> m_t{0.0f};
    std::vector<Rgb> m_c{Rgb{}};
    std::vector<float> m_inv{0.0f};
    SegmentIndex m_index;
    std::vector<float> m_table = std::vector<float>(3 * (LifeTableCells + 2), 1.0f);
    bool m_srgbKeys = false;
};

// sRGB transfer function, decode (IEC 61966-2-1).
float srgbToLinear(float c);

} // namespace obc::prt
