#include "ContainerToolsKit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace obc::ctools {

namespace {
constexpr double Pi = 3.14159265358979323846;
double degrees(double r) { return r * 180.0 / Pi; }
} // namespace

// --- names --------------------------------------------------------------------------------------

std::string spacesToUnderscores(std::string_view s)
{
    std::string out(s);
    std::replace(out.begin(), out.end(), ' ', '_');
    return out;
}

std::string withoutHashes(std::string_view s)
{
    std::string out;
    for (char c : s)
        if (c != '#')
            out += c;
    return out;
}

std::string indexedName(std::string_view name, long index, bool addIndex)
{
    const size_t hashes = size_t(std::count(name.begin(), name.end(), '#'));
    if (hashes == 0)
        return spacesToUnderscores(addIndex ? std::string(name) + std::to_string(index) : std::string(name));
    char digits[32];
    std::snprintf(digits, sizeof digits, "%0*ld", int(hashes), index);
    const size_t n = std::char_traits<char>::length(digits);
    std::string out;
    size_t used = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        if (name[i] != '#') {
            out += name[i];
            continue;
        }
        out += used < n ? digits[used] : '0';
        ++used;
        if (used == hashes && n > hashes)
            break; // more digits than `#`: the name is cut after the last `#` (PB4E-Q2) [V]
    }
    return spacesToUnderscores(out);
}

std::optional<std::string> cobraRename(std::string_view name, std::string_view search, std::string_view replace, int posi, bool addIndex,
                                       long index)
{
    if (search.empty() || search.size() > name.size())
        return std::nullopt;
    size_t at = std::string_view::npos;
    if (posi == 0)
        at = name.substr(0, search.size()) == search ? 0 : std::string_view::npos;
    else if (posi == 1)
        at = name.substr(name.size() - search.size()) == search ? name.size() - search.size() : std::string_view::npos;
    else
        at = name.find(search);
    if (at == std::string_view::npos)
        return std::nullopt;
    std::string r;
    if (!addIndex)
        r = withoutHashes(replace);
    else if (replace.find('#') != std::string_view::npos)
        r = indexedName(replace, index, true);
    else
        r = std::string(replace) + std::to_string(index);
    return spacesToUnderscores(std::string(name.substr(0, at)) + r + std::string(name.substr(at + search.size())));
}

std::string cutCodePoints(std::string_view s, size_t limit)
{
    size_t count = 0, i = 0;
    while (i < s.size()) {
        if (count == limit)
            return std::string(s.substr(0, i));
        const unsigned char c = static_cast<unsigned char>(s[i]);
        i += c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        ++count;
    }
    return std::string(s);
}

// --- Colin --------------------------------------------------------------------------------------

ColinResult colin(const ColinInput &in)
{
    ColinResult r;
    const Vec3 d = in.b - in.a;
    const double len = d.length();
    const double f = (100 - in.hoffs) / 200;
    // The left normal of d̂ in the xy plane.
    const Vec3 n = len > 0 ? Vec3{-d.y / len, d.x / len, 0} : Vec3{0, 1, 0};
    r.position = in.a + d * f - n * in.voffs + Vec3{0, 0, in.zoffs};
    if (in.rotalign != 0) {
        r.rotate = true;
        const double horizontal = std::sqrt(d.x * d.x + d.z * d.z);
        double z = degrees(std::atan2(d.y, d.x < 0 ? -horizontal : horizontal));
        if (in.autoorient && !(z > -90 && z < 90)) {
            z -= 180;
            if (z <= -180)
                z += 360;
        }
        r.rotation = {0, in.rotalign == 2 ? -degrees(std::atan2(d.z, d.x)) : 0.0, z};
    }
    if (in.autoscale && in.targetWidth > 0) {
        r.scale = true;
        r.scaleX = len * (in.scaleval / 100) / in.targetWidth;
    }
    return r;
}

// --- Colorize -----------------------------------------------------------------------------------

std::vector<ColorizePick> colorize(size_t children, const ColorizeGroup *a, const ColorizeGroup *b, const float def[4], long k, int animType)
{
    std::vector<ColorizePick> out(children);
    // The A / B colour of every taking-part child (tree order).
    std::vector<const float *> colA, colB;
    for (int g = 0; g < 10; ++g)
        for (int i = 0; i < std::max(a[g].size, 0); ++i)
            colA.push_back(a[g].rgba);
    for (int g = 0; g < 10; ++g)
        for (int i = 0; i < std::max(b[g].size, 0); ++i)
            colB.push_back(b[g].rgba);
    const size_t m = std::min(children, colA.size());
    const size_t kk = size_t(std::clamp<long>(k, 0, long(m)));
    std::vector<bool> showB(m, false);
    switch (animType) {
    case 1: // Right: the last k
        for (size_t i = m - kk; i < m; ++i)
            showB[i] = true;
        break;
    case 2: { // Center: the k around the middle
        const size_t start = (m - kk) / 2;
        for (size_t i = start; i < start + kk; ++i)
            showB[i] = true;
        break;
    }
    case 3: // Left+Right: alternately from both ends
        for (size_t i = 0; i < kk; ++i)
            showB[i % 2 == 0 ? i / 2 : m - 1 - i / 2] = true;
        break;
    default: // Left: the first k
        for (size_t i = 0; i < kk; ++i)
            showB[i] = true;
        break;
    }
    for (size_t i = 0; i < m; ++i) {
        const float *c = showB[i] ? (i < colB.size() ? colB[i] : def) : colA[i];
        out[i].touched = true;
        std::copy(c, c + 4, out[i].rgba);
    }
    return out;
}

Vec3 cameraEuler(double pan, double tilt, double twist)
{
    using M = obc::math::Mat4;
    const M r = M::rotationY(pan) * M::rotationX(tilt) * M::rotationZ(-twist);
    const double sb = std::clamp(r.at(0, 2), -1.0, 1.0);
    Vec3 e;
    e.y = degrees(std::asin(sb));
    if (std::abs(sb) < 1 - 1e-9) {
        e.z = degrees(std::atan2(-r.at(0, 1), r.at(0, 0)));
        e.x = degrees(std::atan2(-r.at(1, 2), r.at(2, 2)));
    } else {
        e.x = degrees(std::atan2(r.at(2, 1), r.at(1, 1)));
    }
    return e;
}

// --- Object_Zoom --------------------------------------------------------------------------------

ZoomResult objectZoom(const ZoomInput &in)
{
    ZoomResult r;
    const double u = std::clamp(in.counter / 1000.0, 0.0, 1.0);
    const double q = 1 - std::pow(1 - u, 4); // four smoothing steps per evaluation [I]
    const Vec3 target = in.cameraPosition + in.forward * in.destDist;
    Vec3 offset = in.right * in.hoffset + in.up * in.voffset;
    if (!in.cameraSpace) {
        // Outside camera space the original's offset is not linear and vanishes at 1000 (PB4E-Q4).
        offset = offset * (1 - u);
        r.approximate = in.hoffset != 0 || in.voffset != 0;
    }
    r.position = (target + offset) * q;
    r.rotation = in.cameraRotation * q;
    r.scale = std::pow(1 + (in.destSize / 100 - 1) * u, 4);
    return r;
}

// --- TimeDisplace -------------------------------------------------------------------------------

std::vector<int> boxFilterBottomUp(const std::vector<uint8_t> &grey, int width, int height, int w, int h)
{
    std::vector<int> out;
    if (width <= 0 || height <= 0 || w <= 0 || h <= 0 || grey.size() < size_t(width) * size_t(height))
        return out;
    out.reserve(size_t(w) * size_t(h));
    const double sx = double(width) / w, sy = double(height) / h;
    for (int row = h - 1; row >= 0; --row) {
        for (int col = 0; col < w; ++col) {
            // The area of target pixel (col, row) in source pixels, each source pixel weighted by overlap.
            const double x0 = col * sx, x1 = (col + 1) * sx, y0 = row * sy, y1 = (row + 1) * sy;
            double sum = 0, area = 0;
            for (int y = int(std::floor(y0)); y < int(std::ceil(y1)) && y < height; ++y) {
                const double wy = std::min(y1, double(y + 1)) - std::max(y0, double(y));
                if (wy <= 0)
                    continue;
                for (int x = int(std::floor(x0)); x < int(std::ceil(x1)) && x < width; ++x) {
                    const double wx = std::min(x1, double(x + 1)) - std::max(x0, double(x));
                    if (wx <= 0)
                        continue;
                    sum += wx * wy * grey[size_t(y) * size_t(width) + size_t(x)];
                    area += wx * wy;
                }
            }
            out.push_back(area > 0 ? int(std::lround(sum / area)) : 0);
        }
    }
    return out;
}

std::vector<DisplaceResult> timeDisplace(const DisplaceInput &in, size_t containers)
{
    std::vector<DisplaceResult> out(containers);
    std::vector<bool> got(containers, false);
    size_t next = 0;
    const int thr = std::clamp(in.threshold, 0, 255);
    for (int raw : in.pixels) {
        if (next >= containers)
            break;
        const int v = in.invert ? 255 - raw : raw;
        const bool below = in.thresholdAction != 0 && v < thr;
        if (below && in.thresholdAction == 1)
            continue; // Skip Pixel: consumes no container
        DisplaceResult &r = out[next];
        got[next] = true;
        ++next;
        double frames = 0;
        if (below)
            frames = 0;
        else if (in.thresholdAction != 0)
            frames = thr < 255 ? in.range * (v - thr) / (255.0 - thr) : 0;
        else
            frames = in.range * v / 255.0 + in.offset;
        if (in.thresholdAction != 0 && !below)
            frames += in.offset;
        r.seconds = frames / in.fps;
        if (in.thresholdAction == 2)
            r.active = below;
        else if (in.thresholdAction == 3)
            r.active = !below;
    }
    for (size_t i = 0; i < containers; ++i)
        if (!got[i])
            out[i].active = false; // selected containers left without a pixel [V]
    return out;
}

bool wildcardMatch(std::string_view p, std::string_view s)
{
    size_t pi = 0, si = 0, star = std::string_view::npos, mark = 0;
    while (si < s.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == s[si])) {
            ++pi;
            ++si;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++;
            mark = si;
        } else if (star != std::string_view::npos) {
            pi = star + 1;
            si = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*')
        ++pi;
    return pi == p.size();
}

// --- LOD ----------------------------------------------------------------------------------------

int lodLevel(const LodInput &in)
{
    if (in.lock)
        return in.lockCont >= 0 && in.lockCont < in.children ? in.lockCont : -1;
    if (in.children <= 0)
        return -1;
    // Linear in the angle (PB4E§12: zoom 90 with ref 45 doubles the distance) [V].
    const double d = in.distance * in.scale * in.managerScale * (in.refFovy > 0 ? in.zoom / in.refFovy : 1);
    const auto range = [&](int i) { return size_t(i) < in.ranges.size() ? in.ranges[size_t(i)] : HUGE_VAL; };
    if (d >= range(in.children))
        return -1;
    int level = 0;
    for (int i = 1; i < in.children; ++i)
        if (range(i) <= d)
            level = i;
    return level;
}

} // namespace obc::ctools
