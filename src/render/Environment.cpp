#include "Environment.h"

#include "AssetLibrary.h"

#include "codec/AssetData.h"
#include "codec/ElementStream.h"

#include <QFile>
#include <QFloat16>
#include <QHash>
#include <QMutex>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <future>
#include <thread>

namespace obc::render {

namespace {

// Runs fn(row) for rows [0, n) on the hardware threads.
void parallelRows(int n, const std::function<void(int)> &fn)
{
    const int threads = std::clamp(int(std::thread::hardware_concurrency()), 1, 32);
    if (threads == 1 || n < 8) {
        for (int i = 0; i < n; ++i)
            fn(i);
        return;
    }
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (int i = next++; i < n; i = next++)
                fn(i);
        });
    for (std::thread &t : pool)
        t.join();
}

// Direction of texel centre (x, y) of a w × h map in our convention.
Vec3d texelDir(double x, double y, int w, int h)
{
    const double phi = ((x + 0.5) / w - 0.5) * 2 * Pi, theta = (y + 0.5) / h * Pi;
    return {std::sin(theta) * std::sin(phi), std::cos(theta), std::sin(theta) * std::cos(phi)};
}

// 2 × 2 box reduction (odd sizes keep their last row / column).
LatLongMap halve(const LatLongMap &m)
{
    LatLongMap o;
    o.width = std::max(1, m.width / 2);
    o.height = std::max(1, m.height / 2);
    o.rgb.assign(size_t(o.width) * o.height * 3, 0.f);
    for (int y = 0; y < o.height; ++y)
        for (int x = 0; x < o.width; ++x)
            for (int k = 0; k < 3; ++k) {
                float s = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = std::min(2 * x + dx, m.width - 1), sy = std::min(2 * y + dy, m.height - 1);
                        s += m.rgb[(size_t(sy) * m.width + sx) * 3 + k];
                    }
                o.rgb[(size_t(y) * o.width + x) * 3 + k] = s / 4;
            }
    return o;
}

LatLongMap reduceTo(const LatLongMap &m, int width)
{
    LatLongMap r = m;
    while (r.width > width)
        r = halve(r);
    return r;
}

// One GGX prefilter level (R4E§3, N = V = R): out(R) = Σ L(l)·D(h)·N·L·dΩ / Σ
// D(h)·N·L·dΩ over the source texels, h = normalize(R + l), so that
// N·H = sqrt((1 + R·l)/2). The sum is restricted to where D exceeds 10⁻³ of
// its peak.
LatLongMap prefilter(const LatLongMap &src, double roughness, int ow, int oh)
{
    const int sw = src.width, sh = src.height;
    std::vector<float> dir(size_t(sw) * sh * 3), solid(size_t(sw) * sh);
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x) {
            const Vec3d d = texelDir(x, y, sw, sh);
            const size_t i = size_t(y) * sw + x;
            dir[3 * i] = float(d.x), dir[3 * i + 1] = float(d.y), dir[3 * i + 2] = float(d.z);
            solid[i] = float(std::sin((y + 0.5) / sh * Pi));
        }
    const double alpha = roughness * roughness, a2 = alpha * alpha;
    const double eps = 1e-3, k = a2 / std::sqrt(eps);
    double nlCut = 0;
    if (k < 1) {
        const double c2 = (k - 1) / (a2 - 1);
        nlCut = std::max(0.0, 2 * c2 - 1);
    }
    const double dTheta = std::acos(nlCut);
    LatLongMap out;
    out.width = ow;
    out.height = oh;
    out.rgb.assign(size_t(ow) * oh * 3, 0.f);
    const float fa2 = float(a2), fCut = float(nlCut);
    parallelRows(oh, [&](int y) {
        const double thetaR = (y + 0.5) / oh * Pi;
        const double tMin = thetaR - dTheta, tMax = thetaR + dTheta;
        const int r0 = std::max(0, int(std::floor(tMin / Pi * sh)) - 1), r1 = std::min(sh - 1, int(std::ceil(tMax / Pi * sh)) + 1);
        bool allColumns = tMin <= 0 || tMax >= Pi;
        double dPhi = Pi;
        if (!allColumns) {
            const double s = std::sin(dTheta) / std::sin(thetaR);
            if (s >= 1)
                allColumns = true;
            else
                dPhi = std::asin(s);
        }
        const int halfCols = allColumns ? sw : std::min(sw, int(std::ceil(dPhi / (2 * Pi) * sw)) + 2);
        for (int x = 0; x < ow; ++x) {
            const Vec3d R = texelDir(x, y, ow, oh);
            const float rx = float(R.x), ry = float(R.y), rz = float(R.z);
            const int cx = int(std::floor(((x + 0.5) / ow) * sw));
            double acc[3] = {0, 0, 0}, wsum = 0;
            const int c0 = allColumns ? 0 : cx - halfCols, c1 = allColumns ? sw - 1 : cx + halfCols;
            for (int sy = r0; sy <= r1; ++sy) {
                const size_t rowBase = size_t(sy) * sw;
                for (int c = c0; c <= c1; ++c) {
                    const int sx = ((c % sw) + sw) % sw;
                    const size_t i = rowBase + sx;
                    const float nl = rx * dir[3 * i] + ry * dir[3 * i + 1] + rz * dir[3 * i + 2];
                    if (nl <= fCut || nl <= 0)
                        continue;
                    const float nh2 = 0.5f * (1 + nl);
                    const float dd = nh2 * (fa2 - 1) + 1;
                    const float w = fa2 / (dd * dd) * nl * solid[i];
                    const float *p = &src.rgb[3 * i];
                    acc[0] += w * p[0], acc[1] += w * p[1], acc[2] += w * p[2];
                    wsum += w;
                }
            }
            float *o = &out.rgb[(size_t(y) * ow + x) * 3];
            if (wsum > 0)
                for (int c = 0; c < 3; ++c)
                    o[c] = float(acc[c] / wsum);
            else
                for (int c = 0; c < 3; ++c)
                    o[c] = 0;
        }
    });
    return out;
}

// A map of the solid-angle-weighted mean of `m`.
LatLongMap constantMap(const LatLongMap &m, int w, int h)
{
    double acc[3] = {0, 0, 0}, wsum = 0;
    for (int y = 0; y < m.height; ++y) {
        const double wt = std::sin((y + 0.5) / m.height * Pi);
        for (int x = 0; x < m.width; ++x)
            for (int c = 0; c < 3; ++c)
                acc[c] += wt * m.rgb[(size_t(y) * m.width + x) * 3 + c];
        wsum += wt * m.width;
    }
    LatLongMap o;
    o.width = w;
    o.height = h;
    o.rgb.resize(size_t(w) * h * 3);
    for (size_t i = 0; i < size_t(w) * h; ++i)
        for (int c = 0; c < 3; ++c)
            o.rgb[3 * i + size_t(c)] = float(acc[c] / wsum);
    return o;
}

// Real SH basis Y_lm(d) in the order of PrefilteredEnvironment::irradianceSh.
std::array<double, 9> shBasis(const Vec3d &d)
{
    return {0.282095,
            0.488603 * d.y,
            0.488603 * d.z,
            0.488603 * d.x,
            1.092548 * d.x * d.y,
            1.092548 * d.y * d.z,
            0.315392 * (3 * d.z * d.z - 1),
            1.092548 * d.x * d.z,
            0.546274 * (d.x * d.x - d.y * d.y)};
}

std::array<std::array<float, 3>, 9> irradianceSh(const LatLongMap &m)
{
    std::array<std::array<double, 3>, 9> L{};
    const double dA = (Pi / m.height) * (2 * Pi / m.width);
    for (int y = 0; y < m.height; ++y)
        for (int x = 0; x < m.width; ++x) {
            const Vec3d d = texelDir(x, y, m.width, m.height);
            const double w = std::sin((y + 0.5) / m.height * Pi) * dA;
            const auto Y = shBasis(d);
            const float *p = &m.rgb[(size_t(y) * m.width + x) * 3];
            for (int j = 0; j < 9; ++j)
                for (int c = 0; c < 3; ++c)
                    L[size_t(j)][size_t(c)] += p[c] * Y[size_t(j)] * w;
        }
    // Cosine convolution: Â0 = π, Â1 = 2π/3, Â2 = π/4.
    const double A[9] = {Pi, 2 * Pi / 3, 2 * Pi / 3, 2 * Pi / 3, Pi / 4, Pi / 4, Pi / 4, Pi / 4, Pi / 4};
    std::array<std::array<float, 3>, 9> out{};
    for (int j = 0; j < 9; ++j)
        for (int c = 0; c < 3; ++c)
            out[size_t(j)][size_t(c)] = float(A[j] * L[size_t(j)][size_t(c)]);
    return out;
}

std::atomic<quint64> nextKey{1};

// OBC's own default environment, used where the measured one is not compiled in: a clear
// sky over a dark ground with a sun, 256 × 128, in the mapping of Environment.h.
[[maybe_unused]] LatLongMap ownSky()
{
    LatLongMap m;
    m.width = 256;
    m.height = 128;
    m.rgb.resize(size_t(m.width) * m.height * 3);
    const double pi = 3.14159265358979323846;
    const double sunEl = 45 * pi / 180, sunAz = 30 * pi / 180;
    const double sun[3] = {std::cos(sunEl) * std::sin(sunAz), std::sin(sunEl), std::cos(sunEl) * std::cos(sunAz)};
    const double zenith[3] = {0.10, 0.20, 0.45}, horizon[3] = {0.55, 0.65, 0.75}, ground[3] = {0.10, 0.09, 0.08};
    for (int y = 0; y < m.height; ++y) {
        const double theta = (y + 0.5) / m.height * pi;
        for (int x = 0; x < m.width; ++x) {
            const double phi = ((x + 0.5) / m.width - 0.5) * 2 * pi;
            const double d[3] = {std::sin(theta) * std::sin(phi), std::cos(theta), std::sin(theta) * std::cos(phi)};
            const double up = d[1];
            const double t = up > 0 ? std::pow(up, 0.5) : std::min(1.0, -up * 8);
            const double c = std::max(0.0, d[0] * sun[0] + d[1] * sun[1] + d[2] * sun[2]);
            const double glow = up > 0 ? 0.3 * std::pow(c, 16) + 4.0 * std::pow(c, 1500) : 0;
            for (int k = 0; k < 3; ++k) {
                const double base = up > 0 ? horizon[k] + (zenith[k] - horizon[k]) * t : horizon[k] + (ground[k] - horizon[k]) * t;
                m.rgb[(size_t(y) * m.width + x) * 3 + size_t(k)] = float(base + glow);
            }
        }
    }
    return m;
}

LatLongMap loadPfm(const QString &path)
{
    LatLongMap m;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return m;
    const QByteArray all = f.readAll();
    // "PF\n<w> <h>\n<scale>\n" then float32 RGB rows bottom-up (little-endian for a negative scale).
    qsizetype pos = 0;
    QList<QByteArray> tokens;
    while (tokens.size() < 4 && pos < all.size()) {
        while (pos < all.size() && std::isspace(uchar(all[pos])))
            ++pos;
        const qsizetype start = pos;
        while (pos < all.size() && !std::isspace(uchar(all[pos])))
            ++pos;
        tokens << all.mid(start, pos - start);
    }
    ++pos; // the single whitespace after the scale
    if (tokens.size() < 4 || tokens[0] != "PF" || tokens[3].toDouble() >= 0)
        return m;
    const int w = tokens[1].toInt(), h = tokens[2].toInt();
    if (w <= 0 || h <= 0 || all.size() - pos < qsizetype(w) * h * 12)
        return m;
    m.width = w;
    m.height = h;
    m.rgb.resize(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y)
        std::memcpy(&m.rgb[size_t(h - 1 - y) * w * 3], all.constData() + pos + qsizetype(y) * w * 12, size_t(w) * 12);
    return m;
}

// The image's own mapping (R4E§4) resampled into our convention.
LatLongMap fromImageMapping(const LatLongMap &src, int width)
{
    LatLongMap out;
    out.width = std::min(width, src.width);
    out.height = std::max(1, out.width / 2);
    out.rgb.resize(size_t(out.width) * out.height * 3);
    parallelRows(out.height, [&](int y) {
        for (int x = 0; x < out.width; ++x) {
            const Vec3d d = texelDir(x, y, out.width, out.height);
            double u = std::atan2(-d.x, d.z) / (2 * Pi) + 0.25;
            u -= std::floor(u);
            const double v = std::acos(std::clamp(d.y, -1.0, 1.0)) / Pi;
            // Box-filter the source footprint of this texel (the source is larger).
            const int fx = std::max(1, src.width / out.width), fy = std::max(1, src.height / out.height);
            const int sx0 = int(std::floor(u * src.width - fx / 2.0)), sy0 = int(std::floor(v * src.height - fy / 2.0));
            double acc[3] = {0, 0, 0};
            for (int j = 0; j < fy; ++j)
                for (int i = 0; i < fx; ++i) {
                    const int sx = ((sx0 + i) % src.width + src.width) % src.width;
                    const int sy = std::clamp(sy0 + j, 0, src.height - 1);
                    for (int c = 0; c < 3; ++c)
                        acc[c] += src.rgb[(size_t(sy) * src.width + sx) * 3 + c];
                }
            for (int c = 0; c < 3; ++c)
                out.rgb[(size_t(y) * out.width + x) * 3 + c] = float(acc[c] / (fx * fy));
        }
    });
    return out;
}

} // namespace

std::array<float, 3> LatLongMap::bilinear(const Vec3d &d) const
{
    const double u = (std::atan2(d.x, d.z) / (2 * Pi) + 0.5) * width - 0.5;
    const double v = std::acos(std::clamp(d.y, -1.0, 1.0)) / Pi * height - 0.5;
    const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
    const double fx = u - x0, fy = v - y0;
    std::array<float, 3> out{0, 0, 0};
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const int x = ((x0 + i) % width + width) % width, y = std::clamp(y0 + j, 0, height - 1);
            const double w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
            for (int c = 0; c < 3; ++c)
                out[size_t(c)] += float(w * rgb[(size_t(y) * width + x) * 3 + c]);
        }
    return out;
}

std::shared_ptr<const PrefilteredEnvironment> prepareEnvironment(const LatLongMap &mapIn, const QString &source)
{
    if (mapIn.isNull())
        return nullptr;
    auto env = std::make_shared<PrefilteredEnvironment>();
    env->key = nextKey++;
    env->source = source;
    const LatLongMap base = mapIn;
    const int bw = base.width;
    // Band widths: the base for the mirror level, then at most 256 (r ≤ 0.2) and 128 (r ≥ 0.3).
    std::array<LatLongMap, PrefilteredEnvironment::Levels> levels;
    for (int i = 0; i < PrefilteredEnvironment::Levels; ++i) {
        const double r = double(i) / (PrefilteredEnvironment::Levels - 1);
        int w = i == 0 ? bw : (i == 1 ? std::max(bw / 2, std::min(bw, 256)) : (r <= 0.2 + 1e-9 ? std::min(bw, 256) : std::min(bw, 128)));
        if (i == 0) {
            levels[0] = base;
            continue;
        }
        // The roughest level is the environment's mean radiance: the engine's
        // r = 1 metal is radially symmetric, Pref(R, 1)·(A + B)(N·V) with Pref
        // the solid-angle mean of the map within 2 % (ibl_def_m_r100;
        // QUESTIONS.md, implementation notes R2c, R2-9).
        if (i == PrefilteredEnvironment::Levels - 1) {
            levels[size_t(i)] = constantMap(base, 8, 4);
            continue;
        }
        // The source resolution follows the lobe width.
        const int srcWidth = r <= 0.1 + 1e-9 ? bw : r <= 0.2 + 1e-9 ? 512 : r <= 0.3 + 1e-9 ? 128 : 64;
        const LatLongMap src = reduceTo(base, std::min(bw, srcWidth));
        levels[size_t(i)] = prefilter(src, r, w, std::max(1, w / 2));
    }
    int width = 0, height = 0;
    for (int i = 0; i < PrefilteredEnvironment::Levels; ++i) {
        PrefilteredEnvironment::Band &b = env->bands[size_t(i)];
        b.y = height;
        b.width = levels[size_t(i)].width;
        b.height = levels[size_t(i)].height;
        height += b.height;
        width = std::max(width, b.width + 2);
    }
    env->atlasSize = QSize(width, height);
    env->atlas = QByteArray(qsizetype(width) * height * 4 * qsizetype(sizeof(qfloat16)), '\0');
    auto *texels = reinterpret_cast<qfloat16 *>(env->atlas.data());
    for (int i = 0; i < PrefilteredEnvironment::Levels; ++i) {
        const LatLongMap &l = levels[size_t(i)];
        const PrefilteredEnvironment::Band &b = env->bands[size_t(i)];
        for (int y = 0; y < l.height; ++y)
            for (int c = 0; c < l.width + 2; ++c) {
                const int sx = (c - 1 + l.width) % l.width; // one wrap column on either side
                const float *p = &l.rgb[(size_t(y) * l.width + sx) * 3];
                qfloat16 *t = texels + (qsizetype(b.y + y) * width + c) * 4;
                t[0] = qfloat16(p[0]), t[1] = qfloat16(p[1]), t[2] = qfloat16(p[2]), t[3] = qfloat16(1.f);
            }
    }
    env->irradianceSh = irradianceSh(reduceTo(base, 256));
    return env;
}

std::array<double, 3> PrefilteredEnvironment::irradiance(const Vec3d &n) const
{
    const auto Y = shBasis(n);
    std::array<double, 3> e{0, 0, 0};
    for (int j = 0; j < 9; ++j)
        for (int c = 0; c < 3; ++c)
            e[size_t(c)] += irradianceSh[size_t(j)][size_t(c)] * Y[size_t(j)];
    return e;
}

std::array<double, 3> PrefilteredEnvironment::prefiltered(const Vec3d &d, double roughness) const
{
    const auto *texels = reinterpret_cast<const qfloat16 *>(atlas.constData());
    auto fetch = [&](int level) {
        const Band &b = bands[size_t(level)];
        const double xs = (std::atan2(d.x, d.z) / (2 * Pi) + 0.5) * b.width + 1 - 0.5;
        const double ys = std::clamp(std::acos(std::clamp(d.y, -1.0, 1.0)) / Pi * b.height, 0.5, b.height - 0.5) - 0.5;
        const int x0 = int(std::floor(xs)), y0 = int(std::floor(ys));
        const double fx = xs - x0, fy = ys - y0;
        std::array<double, 3> out{0, 0, 0};
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i) {
                const int x = std::clamp(x0 + i, 0, b.width + 1), y = b.y + std::clamp(y0 + j, 0, b.height - 1);
                const double w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                for (int c = 0; c < 3; ++c)
                    out[size_t(c)] += w * float(texels[(qsizetype(y) * atlasSize.width() + x) * 4 + c]);
            }
        return out;
    };
    const double l = std::clamp(roughness, 0.0, 1.0) * (Levels - 1);
    const int l0 = int(std::floor(l)), l1 = std::min(l0 + 1, Levels - 1);
    const auto a = fetch(l0), b = fetch(l1);
    const double t = l - l0;
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

namespace {

// Environments are prepared on a worker (R4F: the frame loop must not wait
// for a prefilter); a caller that needs the result now (offscreen renders,
// the lab replay) waits for it.
struct Prepared {
    std::shared_ptr<const PrefilteredEnvironment> env;
    QString error;
};
using PreparedFuture = std::shared_future<Prepared>;

std::shared_ptr<const PrefilteredEnvironment> resolve(const PreparedFuture &f, bool wait, QString *error)
{
    if (!wait && f.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return nullptr; // still being prepared
    const Prepared &p = f.get();
    if (error)
        *error = p.error;
    return p.env;
}

Prepared prepareImage(const codec::AssetItem &itemIn, const codec::AssetId &id, int maxWidth)
{
    const codec::AssetItem *item = &itemIn;
    auto fail = [&](const QString &e) { return Prepared{nullptr, id.toEngineString() + QStringLiteral(": ") + e}; };
    // Level 0, the picture of `Data` (AD§2.1–2.2: rows bottom-up), box-reduced
    // to at most maxWidth while decoding. The MMLevel units are already
    // blurred (GGX levels of the engine's own prefilter, R2-10), not plain
    // mips, so they are not used for the mirror level.
    const codec::AssetUnit *dataUnit = item->unit("Data");
    if (!dataUnit)
        return fail(QStringLiteral("environment image has no Data unit"));
    std::optional<codec::ImageAsset> asset;
    {
        const codec::ParseResult pr = codec::ElementStream::parse(dataUnit->decoded().raw);
        if (!pr.ok)
            return fail(pr.error);
        QString e;
        asset = codec::ImageAsset::decode(pr.root, &e);
        if (!asset)
            return fail(e);
    }
    const codec::ImagePicture &pic = asset->picture;
    if (!pic.isValid() || pic.channels() < 3)
        return fail(QStringLiteral("environment picture format 0x%1 not RGB").arg(pic.glFormat, 0, 16));
    LatLongMap src;
    int factor = 1;
    while (int(pic.width) / factor > maxWidth)
        factor *= 2;
    src.width = std::max(1, int(pic.width) / factor);
    src.height = std::max(1, int(pic.height) / factor);
    src.rgb.assign(size_t(src.width) * src.height * 3, 0.f);
    // 8-bit pictures are linear RGB8 [I]; float pictures (RGB32F etc., the HDR
    // environment images) are taken as stored. Non-finite or negative texels
    // are dropped (0) so a bad texel cannot poison the prefilter.
    parallelRows(src.height, [&](int y) {
        for (int x = 0; x < src.width; ++x) {
            double acc[3] = {0, 0, 0};
            for (int j = 0; j < factor; ++j) {
                const int sy = int(pic.height) - 1 - (y * factor + j); // top-down row → stored row
                const qsizetype row = qsizetype(sy) * pic.width;
                for (int i = 0; i < factor; ++i)
                    for (int c = 0; c < 3; ++c) {
                        const float v = pic.channel(row + x * factor + i, c);
                        if (std::isfinite(v) && v > 0)
                            acc[c] += v;
                    }
            }
            for (int c = 0; c < 3; ++c)
                src.rgb[(size_t(y) * src.width + x) * 3 + size_t(c)] = float(acc[c] / double(factor * factor));
        }
    });
    asset.reset();
    return {prepareEnvironment(fromImageMapping(src, maxWidth), id.toEngineString()), {}};
}

} // namespace

std::shared_ptr<const PrefilteredEnvironment> defaultEnvironment(bool wait)
{
    static const PreparedFuture future = std::async(std::launch::async, [] {
                                             return Prepared{prepareEnvironment(
#ifdef OBC_ENGINE_DATA
                                                                 loadPfm(QStringLiteral(":/obcrender/data/default_env.pfm")),
#else
                                                                 ownSky(),
#endif
                                                                                QStringLiteral("default")),
                                                             {}};
                                         }).share();
    return resolve(future, wait, nullptr);
}

std::shared_ptr<const PrefilteredEnvironment> environmentForImage(AssetLibrary &assets, const codec::AssetId &id, bool wait,
                                                                  QString *error, int maxWidth)
{
    static QMutex mutex;
    static QHash<QString, PreparedFuture> cache;
    static QStringList order; // least recently used first
    // Environments that left the cache but are still held (a scene with more
    // material environments than the cache keeps): handed out again instead of
    // being prepared a second time.
    static QHash<QString, std::weak_ptr<const PrefilteredEnvironment>> held;
    if (error)
        error->clear();
    const QString key = id.toEngineString() + u'@' + QString::number(maxWidth);
    PreparedFuture future;
    {
        QMutexLocker lock(&mutex);
        if (auto it = cache.constFind(key); it != cache.constEnd()) {
            if (order.last() != key) {
                order.removeOne(key);
                order.append(key);
            }
            future = *it;
        } else if (auto h = held.constFind(key); h != held.constEnd()) {
            if (auto env = h->lock())
                return env;
            held.erase(h);
        }
    }
    if (!future.valid()) {
        // The item (shared, read-only unit data) is taken here; the library itself is not thread-safe.
        auto item = assets.item(id);
        if (!item) {
            if (error)
                *error = id.toEngineString() + QStringLiteral(": environment image not found");
            return nullptr;
        }
        future = std::async(std::launch::async, [item = std::move(*item), id, maxWidth] { return prepareImage(item, id, maxWidth); }).share();
        QMutexLocker lock(&mutex);
        cache.insert(key, future);
        order.append(key);
        while (order.size() > ImageEnvironmentCacheSize) {
            const QString old = order.takeFirst();
            const PreparedFuture f = cache.take(old);
            held.removeIf([](const auto &h) { return h.value().expired(); });
            if (f.wait_for(std::chrono::seconds(0)) == std::future_status::ready && f.get().env)
                held.insert(old, f.get().env);
        }
    }
    return resolve(future, wait, error);
}

std::array<double, 2> dfg(double nv, double roughness, int samples)
{
    nv = std::max(nv, 1e-4);
    const double alpha = std::max(roughness * roughness, 1e-4), a2 = alpha * alpha;
    const Vec3d V{std::sqrt(1 - nv * nv), 0, nv};
    const double k = alpha / 2; // Schlick-Smith (R4E§3)
    double A = 0, B = 0;
    for (int i = 0; i < samples; ++i) {
        // Hammersley point → GGX half vector about N = +z.
        quint32 bits = quint32(i);
        bits = (bits << 16u) | (bits >> 16u);
        bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
        bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
        bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
        bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
        const double e1 = (i + 0.5) / samples, e2 = bits * 2.3283064365386963e-10;
        const double phi = 2 * Pi * e2;
        const double cosT = std::sqrt((1 - e1) / (1 + (a2 - 1) * e1)), sinT = std::sqrt(1 - cosT * cosT);
        const Vec3d H{sinT * std::cos(phi), sinT * std::sin(phi), cosT};
        const double vh = dot(V, H);
        const Vec3d L = H * (2 * vh) - V;
        const double nl = L.z, nh = H.z;
        if (nl <= 0 || vh <= 0)
            continue;
        const double g = nl / (nl * (1 - k) + k) * (nv / (nv * (1 - k) + k));
        const double gVis = g * vh / (nh * nv);
        const double fc = std::pow(1 - vh, 5);
        A += (1 - fc) * gVis;
        B += fc * gVis;
    }
    return {A / samples, B / samples};
}

QByteArray dfgTable()
{
    static const QByteArray table = [] {
        QByteArray t(DfgSize * DfgSize * 4 * qsizetype(sizeof(qfloat16)), '\0');
        auto *p = reinterpret_cast<qfloat16 *>(t.data());
        parallelRows(DfgSize, [&](int y) {
            for (int x = 0; x < DfgSize; ++x) {
                const auto ab = dfg((x + 0.5) / DfgSize, (y + 0.5) / DfgSize);
                qfloat16 *o = p + (qsizetype(y) * DfgSize + x) * 4;
                o[0] = qfloat16(float(ab[0])), o[1] = qfloat16(float(ab[1])), o[2] = qfloat16(0.f), o[3] = qfloat16(1.f);
            }
        });
        return t;
    }();
    return table;
}

} // namespace obc::render
