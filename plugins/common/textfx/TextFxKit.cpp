#include "TextFxKit.h"

#include <obc/plugin.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace obc::textfx {

namespace {
constexpr double Pi = 3.14159265358979323846;
double clamp01(double f) { return f < 0 ? 0 : (f > 1 ? 1 : f); }
uint64_t mix64(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

} // namespace

Timing timingFrom(const obc::Params &p)
{
    Timing t;
    t.progress = p.f(C_progress);
    t.progressType = int(p.i(C_progress_type));
    t.direction = int(p.i(C_direction));
    t.interpolate = int(p.i(C_interpolate));
    t.effectRange = p.f(C_effect_range);
    t.waveCenter = p.f(C_wave_center_size);
    t.seed = int(p.i(C_random_seed_base));
    t.ignoreSpace = p.b(C_ignore_space);
    t.ignoreNewline = p.b(C_ignore_newline);
    t.textOrder = int(p.i(C_iTextOrder));
    t.leftToRight = int(p.i(C_text_dir_ltr));
    t.upToDown = int(p.i(C_text_dir_utd));
    return t;
}

std::vector<Char> readChars(const obc::Context &ctx, OBCNode n)
{
    std::vector<Char> out;
    const uint32_t count = ctx.charCount(n);
    out.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        OBCCharInfo info{};
        Char c;
        if (ctx.charInfo(n, i, &info)) {
            c.code = info.code;
            c.x = info.origin.x;
            c.y = info.origin.y;
            c.advance = info.advance;
            c.ink = info.ink;
            c.outline = info.has_outline != 0;
        }
        out.push_back(c);
    }
    return out;
}

bool participates(const Timing &t, uint32_t code)
{
    if (t.ignoreSpace && code == ' ')
        return false;
    if (t.ignoreNewline && (code == '\n' || code == '\r'))
        return false;
    return true;
}

double soft(double f) { return (1 - std::cos(Pi * f)) / 2; }

double unitHash(uint64_t seed, uint64_t a, uint64_t b, uint64_t c)
{
    const uint64_t h = mix64(mix64(mix64(mix64(seed) ^ a) ^ b) ^ c);
    return double(h >> 11) * (1.0 / 9007199254740992.0);
}

std::vector<int> permutation(int n, int seed)
{
    std::vector<int> p(size_t(std::max(n, 0)));
    std::iota(p.begin(), p.end(), 0);
    uint64_t s = mix64(uint64_t(seed) * 0x2545F4914F6CDD1Dull + 1);
    for (int i = n - 1; i > 0; --i) {
        s = mix64(s);
        std::swap(p[size_t(i)], p[size_t(s % uint64_t(i + 1))]);
    }
    return p;
}

std::vector<double> weightsN(const Timing &t, int n, bool *approximate)
{
    std::vector<double> f(size_t(std::max(n, 0)), 0.0);
    if (n <= 0)
        return f;
    const double N = n, p = t.progress;
    const double r = std::min(std::max(t.effectRange, 0.0), N);
    // Relative: "100 % = 10 characters"; the measured records fit T = 10·N·(1 − 10⁻⁵) to their
    // five decimals (0.10001, 0.20002 at N 4; 0.41673, 0.83345 at N 12), 10·N does not [I].
    const double T = t.progressType == 1 ? 10 * N * (1 - 1e-5) : 100;
    if (t.direction == Static) {
        std::fill(f.begin(), f.end(), clamp01(T > 0 ? p / T : 1));
    } else if (t.direction == Wave) {
        // A pulse of half-width r/2 with a plateau moves over the text (PB4A§2.3).
        const double x = (N + r) * p / T - r / 2, h = r / 2, ph = std::clamp(t.waveCenter, 0.0, 100.0) / 100 * h;
        for (int i = 0; i < n; ++i) {
            const double d = std::abs(i - x);
            f[size_t(i)] = d <= ph ? 1 : (h - ph > 0 ? clamp01((h - d) / (h - ph)) : 0);
        }
    } else {
        const double D = 100 * r / N, sigma = (T - D) / N;
        std::vector<int> perm;
        if (t.direction == Random) {
            perm = permutation(n, t.seed);
            if (approximate)
                *approximate = true;
        }
        for (int i = 0; i < n; ++i) {
            double w = i + 1;
            switch (t.direction) {
            case End: w = N - i; break;
            case Center: w = 2 * std::abs(i - N / 2); break;
            case TwoCenter: w = N - 2 * std::abs(i - N / 2); break;
            case Random: w = perm[size_t(i)] + 1; break;
            default: break;
            }
            f[size_t(i)] = D > 0 ? clamp01((p - w * sigma) / D) : (p >= w * sigma ? 1 : 0);
        }
    }
    if (t.interpolate == 1)
        for (double &x : f)
            x = soft(x);
    return f;
}

std::vector<double> weights(const Timing &t, const std::vector<Char> &chars, bool *approximate)
{
    std::vector<size_t> order;
    for (size_t i = 0; i < chars.size(); ++i)
        if (participates(t, chars[i].code))
            order.push_back(i);
    if (t.textOrder == 1 || t.textOrder == 2) {
        // Horizontal / Vertical: by the origin in the given direction (PB4A-Q8, not measured).
        const bool horizontal = t.textOrder == 1;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            if (horizontal)
                return t.leftToRight == 0 ? chars[a].x < chars[b].x : chars[a].x > chars[b].x;
            return t.upToDown == 0 ? chars[a].y > chars[b].y : chars[a].y < chars[b].y;
        });
        if (approximate)
            *approximate = true;
    }
    const std::vector<double> w = weightsN(t, int(order.size()), approximate);
    std::vector<double> out(chars.size(), -1.0);
    for (size_t k = 0; k < order.size(); ++k)
        out[order[k]] = w[k];
    return out;
}

uint32_t anchorCode(int h, int v)
{
    static const uint32_t vc[] = {1, 3, 2, 4}; // Top, Center, Base, Bottom
    return uint32_t(std::clamp(h, 0, 2)) + 3 * vc[std::clamp(v, 0, 3)];
}

OBCVec3 anchorOffset(int h, int v, const OBCBox &ink)
{
    OBCVec3 o{0, 0, 0};
    if (!ink.valid)
        return o;
    switch (std::clamp(h, 0, 2)) {
    case 0: o.x = -ink.min[0]; break;
    case 1: o.x = -(ink.min[0] + ink.max[0]) / 2; break;
    default: o.x = -ink.max[0]; break;
    }
    switch (std::clamp(v, 0, 3)) {
    case 0: o.y = -ink.max[1]; break;
    case 1: o.y = -(ink.min[1] + ink.max[1]) / 2; break;
    case 2: o.y = 0; break;
    default: o.y = -ink.min[1]; break;
    }
    return o;
}

OBCCharFx neutralFx()
{
    OBCCharFx f{};
    f.struct_size = sizeof f;
    f.scale = {1, 1, 1};
    f.size = 1;
    return f;
}

uint32_t lerpColor(uint32_t a, uint32_t b, double f)
{
    uint32_t out = 0;
    for (int s = 24; s >= 0; s -= 8) {
        const double x = double((a >> s) & 0xff), y = double((b >> s) & 0xff);
        const double v = std::clamp(x + (y - x) * f, 0.0, 255.0);
        out |= uint32_t(v) << s; // truncated (0xFF0000FF → 0x0000FF80 at 0.5: 0x7F007FBF)
    }
    return out;
}

uint32_t packColor(const OBCColor &c)
{
    auto b = [](float v) { return uint32_t(std::clamp(std::lround(double(v) * 255.0), 0l, 255l)); };
    return b(c.r) << 24 | b(c.g) << 16 | b(c.b) << 8 | b(c.a);
}

std::vector<OBCCharFx> arrange(const Arrange &a, const std::vector<Char> &chars, bool *approximate)
{
    std::vector<OBCCharFx> out(chars.size(), neutralFx());
    if (chars.empty())
        return out;
    const double R = std::max(a.diameter, 0.1) / 2;
    const double x0 = chars.front().x;
    const double width = std::max(1e-9, chars.back().x + chars.back().advance - x0);
    const double off = 2 * Pi * a.offset / 100;
    for (size_t i = 0; i < chars.size(); ++i) {
        const Char &c = chars[i];
        OBCCharFx &f = out[i];
        f.fields = OBC_CHARFX_POSITION | OBC_CHARFX_ROTATION | OBC_CHARFX_ANCHOR | OBC_CHARFX_USED;
        double theta = 0, centre = 0, z = 0;
        double px = 0, py = 0;
        if (a.shape == 0) {
            // Circle (PB4A§2.4): clockwise from +y; Absolute spreads the text over the whole circle.
            const double k = a.positioning == 1 ? 2 * Pi / width : 1 / R;
            theta = (c.x - (a.positioning == 1 ? x0 : 0)) * k + off;
            centre = (c.x - (a.positioning == 1 ? x0 : 0) + c.advance / 2) * k + off;
            px = R * std::sin(theta);
            py = R * std::cos(theta);
            z = -centre * 180 / Pi;
        } else {
            // Wave [I]: y = height·sin(2π(x + shift·λ/100)/λ), aligned to the slope (PB4A-Q8).
            const double lambda = std::max(a.waveLength, 1.0);
            const double ph = 2 * Pi * (c.x + a.shift * lambda / 100) / lambda;
            const double amp = a.waveHeight * std::exp(-a.damping * c.x / 1000);
            px = c.x;
            py = amp * std::sin(ph);
            z = std::atan2(amp * 2 * Pi / lambda * std::cos(ph), 1) * 180 / Pi;
            if (approximate)
                *approximate = true;
        }
        z = std::remainder(z, 360.0); // (−180, 180]
        if (z <= -180)
            z += 360;
        OBCVec3 rot{0, 0, z};
        if (a.direction == 1) { // Counterclockwise: mirrored in x, turned over
            px = -px;
            rot = {180, 0, 180 + z};
        }
        if (a.rotation != 0) {
            // The extra x rotation after the alignment: R = R(rot)·Rx(rotation) as the Euler
            // triple of R = Rx(a)·Ry(b)·Rz(c) (fits the rot30 records to 1e−5 [V]).
            auto mat = [](const OBCVec3 &e, double m[3][3]) {
                const double ca = std::cos(e.x * Pi / 180), sa = std::sin(e.x * Pi / 180), cb = std::cos(e.y * Pi / 180),
                             sb = std::sin(e.y * Pi / 180), cc = std::cos(e.z * Pi / 180), sc = std::sin(e.z * Pi / 180);
                const double r[3][3] = {{cb * cc, -cb * sc, sb},
                                        {sa * sb * cc + ca * sc, -sa * sb * sc + ca * cc, -sa * cb},
                                        {-ca * sb * cc + sa * sc, ca * sb * sc + sa * cc, ca * cb}};
                std::memcpy(m, r, sizeof r);
            };
            double r0[3][3], rx[3][3], m[3][3];
            mat(rot, r0);
            mat(OBCVec3{a.rotation, 0, 0}, rx);
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    m[i][j] = r0[i][0] * rx[0][j] + r0[i][1] * rx[1][j] + r0[i][2] * rx[2][j];
            rot.y = std::asin(std::clamp(m[0][2], -1.0, 1.0)) * 180 / Pi;
            rot.z = std::atan2(-m[0][1], m[0][0]) * 180 / Pi;
            rot.x = std::atan2(-m[1][2], m[2][2]) * 180 / Pi;
            if (approximate && a.direction == 1)
                *approximate = true; // counterclockwise with a rotation: not measured
        }
        f.position = {px, py, 0};
        if (a.align) {
            f.rotation = rot;
            f.anchor = anchorCode(1, 2);
            f.anchor_offset = anchorOffset(1, 2, c.ink);
            f.used = OBC_CHARUSE_GLYPH | OBC_CHARUSE_TRANSFORM | OBC_CHARUSE_ABSOLUTE;
        } else {
            f.used = OBC_CHARUSE_GLYPH | OBC_CHARUSE_TRANSFORM; // as stored [V]; drawn as an offset
        }
        if (a.scale != 100 || a.justify)
            if (approximate)
                *approximate = true;
    }
    return out;
}

std::vector<uint32_t> codePoints(std::string_view s)
{
    std::vector<uint32_t> out;
    const auto *p = reinterpret_cast<const unsigned char *>(s.data());
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = p[i];
        const int extra = cp < 0x80 ? 0 : cp < 0xE0 ? 1 : cp < 0xF0 ? 2 : 3;
        cp = extra == 0 ? cp : extra == 1 ? (cp & 0x1F) : extra == 2 ? (cp & 0x0F) : (cp & 0x07);
        for (int k = 1; k <= extra && i + size_t(k) < s.size(); ++k)
            cp = (cp << 6) | (p[i + size_t(k)] & 0x3F);
        i += size_t(extra) + 1;
        out.push_back(cp);
    }
    return out;
}

void appendUtf8(std::string &out, uint32_t cp)
{
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

Written write(const Write &w, const Timing &t, double progressKey, bool *approximate)
{
    Written out;
    const std::vector<uint32_t> cps = codePoints(w.text);
    std::vector<Char> chars(cps.size());
    for (size_t i = 0; i < cps.size(); ++i)
        chars[i].code = cps[i];
    const std::vector<double> f = weights(t, chars, approximate);
    static const char *sets[] = {"0123456789", "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
                                 "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ",
                                 "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"};
    const std::string_view set = sets[std::clamp(w.selection, 0, 4)];
    auto emit = [&](uint32_t cp, bool fromText) {
        appendUtf8(out.text, cp);
        out.written.push_back(fromText);
    };
    double last = 1; // the weight of the last taking-part character (skipped ones follow it)
    for (size_t i = 0; i < cps.size(); ++i) {
        double fi = f[i];
        if (fi < 0)
            fi = last >= 1 - 1e-9 ? 1 : 0;
        else
            last = fi;
        if (fi >= 1 - 1e-9) {
            emit(cps[i], true);
        } else if (fi > 1e-9) {
            switch (w.effect) {
            case 1: // Count: up from the space to the character [I, one sample: "W<"]
                emit(cps[i] > 0x20 ? 0x20 + uint32_t(std::floor(fi * double(cps[i] - 0x20))) : cps[i], true);
                break;
            case 2: { // Random: a symbol of the selection (own generator, PB4A-Q7)
                const double u = unitHash(uint64_t(w.seed), i, uint64_t(std::llround(progressKey * 1000)));
                emit(uint32_t(set[size_t(u * double(set.size())) % set.size()]), true);
                if (approximate)
                    *approximate = true;
                break;
            }
            case 3: // Cursor
                for (uint32_t cp : codePoints(w.cursor))
                    emit(cp, true);
                if (w.cursor.empty() && w.fillWithSpace)
                    emit(' ', false);
                break;
            default: // Pop: nothing in progress
                if (w.fillWithSpace)
                    emit(' ', false);
                break;
            }
        } else if (w.fillWithSpace) {
            emit(' ', false);
        }
    }
    return out;
}

} // namespace obc::textfx
