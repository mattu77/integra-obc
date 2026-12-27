#include "ParticleCurve.h"

#include <obc/charconv.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace obc::prt {

void parseNumbers(std::string_view text, std::vector<double> &out)
{
    // Not strtod: it reads the process locale's decimal point (a comma in pl_PL).
    const char *p = text.data(), *end = p + text.size();
    while (p < end) {
        if (*p == '+')
            ++p;
        double x = 0;
        const std::from_chars_result r = obc::from_chars(p, end, x);
        if (r.ptr == p) {
            ++p;
            continue;
        }
        if (r.ec == std::errc() && std::isfinite(x))
            out.push_back(x);
        p = r.ptr;
    }
}

namespace {

// Indices of keys sorted by t, stable.
std::vector<std::size_t> sortedKeys(const std::vector<double> &numbers, std::size_t stride)
{
    const std::size_t n = std::min(numbers.size() / stride, MaxCurveKeys);
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return numbers[a * stride] < numbers[b * stride]; });
    return order;
}

float toFloat(double x)
{
    // Finite in, finite out: clamp to the float range so a huge key cannot turn into inf.
    constexpr double big = 3.0e38;
    return float(std::clamp(x, -big, big));
}

} // namespace

void SegmentIndex::build(const std::vector<float> &t)
{
    const std::size_t n = t.size();
    m_t0 = n ? t[0] : 0.0f;
    const double span = n > 1 ? double(t[n - 1]) - double(t[0]) : 0.0;
    m_scale = span > 0 ? float(Buckets / span) : 0.0f;
    // A cell's lookup starts at the last key whose t is at or before the cell's start (one earlier,
    // and find() also steps back, so float rounding of the cell index cannot skip a segment).
    std::size_t k = 0;
    for (int b = 0; b < Buckets; ++b) {
        const double start = double(m_t0) + span * b / Buckets;
        while (k + 2 < n && double(t[k + 1]) <= start)
            ++k;
        m_first[b] = uint32_t(k > 0 ? k - 1 : 0);
    }
}

// --- Curve -------------------------------------------------------------------------------

void Curve::build(const std::vector<double> &numbers)
{
    const std::vector<std::size_t> order = sortedKeys(numbers, 2);
    m_t.resize(order.size());
    m_v.resize(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        m_t[i] = toFloat(numbers[order[i] * 2]);
        m_v[i] = toFloat(numbers[order[i] * 2 + 1]);
    }
    m_slope.assign(order.size(), 0.0f);
    for (std::size_t i = 0; i + 1 < order.size(); ++i) {
        const double dt = double(m_t[i + 1]) - double(m_t[i]);
        m_slope[i] = dt > 0 ? toFloat((double(m_v[i + 1]) - double(m_v[i])) / dt) : 0.0f;
    }
    m_index.build(m_t);
    buildTable();
}

bool Curve::set(std::string_view text, std::string_view fallback, float empty)
{
    std::vector<double> numbers;
    parseNumbers(text, numbers);
    const bool usable = numbers.size() >= 2;
    if (!usable) {
        numbers.clear();
        parseNumbers(fallback, numbers);
    }
    if (numbers.size() < 2) {
        m_t.assign(1, 0.0f);
        m_v.assign(1, empty);
        m_slope.assign(1, 0.0f);
        m_index.build(m_t);
        buildTable();
        return false;
    }
    build(numbers);
    return usable;
}

void Curve::buildTable()
{
    const CurveView v = view();
    for (int i = 0; i <= LifeTableCells; ++i)
        m_table[std::size_t(i)] = v.eval(float(i) / float(LifeTableCells));
    m_table[LifeTableCells + 1] = m_table[LifeTableCells];
}

// --- Gradient ----------------------------------------------------------------------------

float srgbToLinear(float c)
{
    if (c <= 0.04045f)
        return c / 12.92f;
    return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

void Gradient::build(const std::vector<double> &numbers, bool srgbKeys)
{
    const std::vector<std::size_t> order = sortedKeys(numbers, 4);
    m_t.resize(order.size());
    m_c.resize(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        const double *k = &numbers[order[i] * 4];
        m_t[i] = toFloat(k[0]);
        Rgb c{toFloat(k[1]), toFloat(k[2]), toFloat(k[3])};
        if (srgbKeys)
            c = {srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b)};
        m_c[i] = c;
    }
    m_inv.assign(m_t.size(), 0.0f);
    for (std::size_t i = 0; i + 1 < m_t.size(); ++i) {
        const double d = double(m_t[i + 1]) - double(m_t[i]);
        m_inv[i] = d > 0 ? float(1.0 / d) : 0.0f;
    }
    m_index.build(m_t);
    buildTable();
}

bool Gradient::set(std::string_view text, std::string_view fallback, bool srgbKeys)
{
    m_srgbKeys = srgbKeys;
    std::vector<double> numbers;
    parseNumbers(text, numbers);
    const bool usable = numbers.size() >= 4;
    if (!usable) {
        numbers.clear();
        parseNumbers(fallback, numbers);
    }
    if (numbers.size() < 4) {
        m_t.assign(1, 0.0f);
        m_c.assign(1, Rgb{});
        m_inv.assign(1, 0.0f);
        m_index.build(m_t);
        buildTable();
        return false;
    }
    build(numbers, srgbKeys);
    return usable;
}

void Gradient::buildTable()
{
    const GradientView v = view();
    constexpr std::size_t stride = LifeTableCells + 2;
    for (int i = 0; i <= LifeTableCells; ++i) {
        const Rgb c = v.eval(float(i) / float(LifeTableCells));
        m_table[std::size_t(i)] = c.r;
        m_table[stride + std::size_t(i)] = c.g;
        m_table[2 * stride + std::size_t(i)] = c.b;
    }
    for (int ch = 0; ch < 3; ++ch)
        m_table[ch * stride + LifeTableCells + 1] = m_table[ch * stride + LifeTableCells];
}

} // namespace obc::prt
