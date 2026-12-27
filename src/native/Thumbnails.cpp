#include "Thumbnails.h"

#include "codec/LiveChannels.h"

#include "AssetStore.h"
#include "Elements.h"
#include "Interpreter.h"
#include "Model.h"
#include "Runtime.h"

#include "codec/AssetData.h"
#include "codec/ElementStream.h"
#include "codec/ImageConvert.h"
#include "codec/SceneData.h"
#include "render/Environment.h"
#include "render/MaterialPreview.h"
#include "render/Shading.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <memory>

namespace obc::native {

namespace thumbs {

namespace {

int to8(float v)
{
    return std::clamp(int(std::lround(v * 255.0f)), 0, 255);
}

// A point in the flat-top/bottom hexagon of the badge (normalised; fitted to the
// r2j.json rows and columns at 256: left / right vertices x 0.043 / 0.953 at
// y 0.502, top edge x 0.340 … 0.656 at y 0.078, bottom edge x 0.296 … 0.700 at y 0.863).
bool inBadge(double u, double v)
{
    constexpr double xl = 0.043, xr = 0.953, ym = 0.502, yt = 0.078, yb = 0.863;
    constexpr double tl = 0.340, tr = 0.656, bl = 0.296, br = 0.700;
    if (v < yt || v > yb)
        return false;
    double left, right;
    if (v <= ym) {
        const double t = (v - yt) / (ym - yt);
        left = tl + (xl - tl) * t;
        right = tr + (xr - tr) * t;
    } else {
        const double t = (v - ym) / (yb - ym);
        left = xl + (bl - xl) * t;
        right = xr + (br - xr) * t;
    }
    return u >= left && u <= right;
}

QImage scaledHalf(const QImage &src, int w, int h)
{
    if (w <= 0 || h <= 0)
        return {};
    return src.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

} // namespace

QImage resampleStored(const QImage &iconIn, int w, int h)
{
    if (iconIn.isNull() || w <= 0 || h <= 0)
        return {};
    const QImage icon = iconIn.convertToFormat(QImage::Format_RGB32);
    const int iw = icon.width(), ih = icon.height();
    if (w == iw && h == ih)
        return icon;
    QImage out(w, h, QImage::Format_RGB32);
    if (w % iw == 0 && h % ih == 0 && w / iw == h / ih) { // nearest neighbour
        const int k = w / iw;
        for (int y = 0; y < h; ++y) {
            const QRgb *s = reinterpret_cast<const QRgb *>(icon.constScanLine(y / k));
            QRgb *d = reinterpret_cast<QRgb *>(out.scanLine(y));
            for (int x = 0; x < w; ++x)
                d[x] = s[x / k];
        }
        return out;
    }
    if (iw % w == 0 && ih % h == 0 && iw / w == ih / h) { // box average
        const int k = iw / w, n = k * k;
        for (int y = 0; y < h; ++y) {
            QRgb *d = reinterpret_cast<QRgb *>(out.scanLine(y));
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0;
                for (int j = 0; j < k; ++j) {
                    const QRgb *s = reinterpret_cast<const QRgb *>(icon.constScanLine(y * k + j)) + x * k;
                    for (int i = 0; i < k; ++i) {
                        r += qRed(s[i]);
                        g += qGreen(s[i]);
                        b += qBlue(s[i]);
                    }
                }
                d[x] = qRgb((r + n / 2) / n, (g + n / 2) / n, (b + n / 2) / n);
            }
        }
        return out;
    }
    // Stretched: bilinear with pixel centres.
    for (int y = 0; y < h; ++y) {
        const double sy = std::clamp((y + 0.5) * ih / h - 0.5, 0.0, double(ih - 1));
        const int y0 = int(sy), y1 = std::min(y0 + 1, ih - 1);
        const double fy = sy - y0;
        const QRgb *r0 = reinterpret_cast<const QRgb *>(icon.constScanLine(y0));
        const QRgb *r1 = reinterpret_cast<const QRgb *>(icon.constScanLine(y1));
        QRgb *d = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const double sx = std::clamp((x + 0.5) * iw / w - 0.5, 0.0, double(iw - 1));
            const int x0 = int(sx), x1 = std::min(x0 + 1, iw - 1);
            const double fx = sx - x0;
            auto mix = [&](int (*ch)(QRgb)) {
                const double top = ch(r0[x0]) * (1 - fx) + ch(r0[x1]) * fx;
                const double bot = ch(r1[x0]) * (1 - fx) + ch(r1[x1]) * fx;
                return int(std::lround(top * (1 - fy) + bot * fy));
            };
            d[x] = qRgb(mix(qRed), mix(qGreen), mix(qBlue));
        }
    }
    return out;
}

std::optional<QImage> storedIcon(const codec::AssetItem &item, const QByteArray &unit)
{
    const codec::AssetUnit *u = item.unit(unit);
    if (!u)
        return std::nullopt;
    const codec::UnframeResult raw = u->decoded();
    codec::ParseResult pr = codec::ElementStream::parse(raw.raw);
    if (!pr.ok)
        return std::nullopt;
    const auto icon = codec::IconImage::decode(pr.root);
    if (!icon)
        return std::nullopt;
    QImage img = QImage::fromData(icon->data, "JPEG");
    if (img.isNull())
        return std::nullopt;
    return img.convertToFormat(QImage::Format_RGB32);
}

QImage classicMaterialPreview(const ClassicMaterial &m, int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::black);
    const QRgb badge = qRgb(to8(m.color[0]), to8(m.color[1]), to8(m.color[2]));
    constexpr double r = 0.266, ring = 0.297; // sphere and ring radii (68 / 76 px at 256)
    constexpr double pi = 3.14159265358979323846;
    // Two key lights upper-left / upper-right for the highlights [I].
    const double lh[2][3] = {{-0.45, 0.55, 0.70}, {0.45, 0.55, 0.70}};
    for (int y = 0; y < h; ++y) {
        QRgb *d = reinterpret_cast<QRgb *>(img.scanLine(y));
        const double v = (y + 0.5) / h;
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5) / w;
            const double dx = (u - 0.5) / r, dy = (v - 0.5) / r;
            const double d2 = dx * dx + dy * dy;
            if (d2 <= 1.0) {
                // The sphere: Nx, Ny (up), Nz; intensity fitted to the r2j.json
                // row / column samples (top-lit, black bottom).
                const double nx = dx, ny = -dy, nz = std::sqrt(std::max(0.0, 1.0 - d2));
                const double s = std::max(0.0, 0.583 + 1.188 * ny + 0.672 * nz);
                double spec = 0;
                if (m.shininess > 0) {
                    for (const auto &l : lh) {
                        double hx = l[0], hy = l[1], hz = l[2] + 1.0;
                        const double hl = std::sqrt(hx * hx + hy * hy + hz * hz);
                        const double nh = std::max(0.0, (nx * hx + ny * hy + nz * hz) / hl);
                        spec += std::pow(nh, std::max(1.0f, m.shininess));
                    }
                }
                float c[3];
                for (int k = 0; k < 3; ++k)
                    c[k] = float(m.color[size_t(k)] * s + m.specular[size_t(k)] * spec + m.emission[size_t(k)]);
                d[x] = qRgb(to8(c[0]), to8(c[1]), to8(c[2]));
                continue;
            }
            if (!inBadge(u, v))
                continue;
            const double dist = std::sqrt(d2) * r;
            // The notch under the sphere (6 o'clock): black to the badge's edge.
            if (v > 0.5 && std::abs(u - 0.5) < 0.035)
                continue;
            if (dist <= ring) {
                // The ring with its gaps at 10 and 2 o'clock.
                const double angle = std::atan2(dx, -dy) * 180.0 / pi; // 0 = 12 o'clock, clockwise
                if (std::abs(std::abs(angle) - 60.0) > 4.0)
                    continue;
            }
            d[x] = badge;
        }
    }
    return img;
}

namespace {

using render::Vec3d;

// Bilinear texel of a V4 slot at the mesh uv through its UV transform
// (scene.frag: st = (s, 1 − t), the image top-down), linear [0, 1] RGBA.
std::array<double, 4> sampleSlot(const render::TextureInfo &t, double u, double v)
{
    const auto &a = t.affine;
    const double s = a[0] * u + a[1] * v + a[2];
    const double tt = 1.0 - (a[3] * u + a[4] * v + a[5]);
    const QImage &img = t.image;
    const int W = img.width(), H = img.height();
    std::array<double, 4> out{1, 1, 1, 1};
    if (W <= 0 || H <= 0)
        return out;
    auto wrap = [](int i, int n, bool clamp) { return clamp ? std::clamp(i, 0, n - 1) : ((i % n) + n) % n; };
    auto texel = [&](int x, int y) {
        const uchar *p = img.constScanLine(wrap(y, H, t.clampV)) + 4 * wrap(x, W, t.clampU);
        return std::array<double, 4>{p[0] / 255.0, p[1] / 255.0, p[2] / 255.0, p[3] / 255.0};
    };
    const double fx = s * W - 0.5, fy = tt * H - 0.5;
    if (t.filter == render::TextureInfo::Nearest)
        return texel(int(std::floor(fx + 0.5)), int(std::floor(fy + 0.5)));
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    const double wx = fx - x0, wy = fy - y0;
    const auto p00 = texel(x0, y0), p10 = texel(x0 + 1, y0), p01 = texel(x0, y0 + 1), p11 = texel(x0 + 1, y0 + 1);
    for (int k = 0; k < 4; ++k)
        out[size_t(k)] = (p00[size_t(k)] * (1 - wx) + p10[size_t(k)] * wx) * (1 - wy) + (p01[size_t(k)] * (1 - wx) + p11[size_t(k)] * wx) * wy;
    return out;
}

// The split-sum DFG terms (render::dfg) on a 32 × 32 grid, bilinear.
std::array<double, 2> dfgLookup(double nv, double r)
{
    constexpr int N = 32;
    static const std::vector<std::array<double, 2>> table = [] {
        std::vector<std::array<double, 2>> t(size_t(N * N));
        for (int j = 0; j < N; ++j)
            for (int i = 0; i < N; ++i)
                t[size_t(j * N + i)] = render::dfg((i + 0.5) / N, (j + 0.5) / N, 256);
        return t;
    }();
    const double fx = std::clamp(nv * N - 0.5, 0.0, N - 1.0), fy = std::clamp(r * N - 0.5, 0.0, N - 1.0);
    const int x0 = std::min(int(fx), N - 2), y0 = std::min(int(fy), N - 2);
    const double wx = fx - x0, wy = fy - y0;
    std::array<double, 2> o{};
    for (int k = 0; k < 2; ++k) {
        auto at = [&](int x, int y) { return table[size_t(y * N + x)][size_t(k)]; };
        o[size_t(k)] = (at(x0, y0) * (1 - wx) + at(x0 + 1, y0) * wx) * (1 - wy) + (at(x0, y0 + 1) * (1 - wx) + at(x0 + 1, y0 + 1) * wx) * wy;
    }
    return o;
}

// One sample of the preview sphere (scene.frag's lit V4 branch): linear
// premultiplied RGBA, alpha 0 off the sphere.
std::array<double, 4> shadeSample(const V4Material &mt, const render::PrefilteredEnvironment *env, double px, double py, int w, int h)
{
    namespace pv = render::preview;
    const render::MaterialInfo &m = mt.material;
    const double tanHalf = std::tan(render::radians(pv::verticalFov(w, h)) / 2);
    const double aspect = double(w) / h;
    const Vec3d cam{0, 0, pv::CameraDistance};
    const Vec3d dir = Vec3d{(2 * px / w - 1) * tanHalf * aspect, (1 - 2 * py / h) * tanHalf, -1}.normalized();
    // |cam + t·dir| = 1
    const double bq = render::dot(cam, dir), cq = render::dot(cam, cam) - 1;
    const double disc = bq * bq - cq;
    if (disc < 0)
        return {0, 0, 0, 0};
    const double t = -bq - std::sqrt(disc);
    const Vec3d p = cam + dir * t;
    Vec3d n = p.normalized();
    const double u = 0.5 + std::atan2(n.x, n.z) / (2 * render::Pi);
    const double v = 0.5 + std::asin(std::clamp(n.y, -1.0, 1.0)) / render::Pi;

    std::array<double, 4> c{m.base[0], m.base[1], m.base[2], m.base[3]};
    if (mt.texture) {
        auto tx = sampleSlot(*mt.texture, u, v);
        const bool srgb = m.kind != render::MaterialInfo::Pbr || m.baseColorSrgb;
        for (int k = 0; k < 3; ++k)
            c[size_t(k)] *= srgb ? std::pow(tx[size_t(k)], render::V4Gamma) : tx[size_t(k)];
        c[3] *= tx[3];
    }
    const double alpha = std::clamp(c[3], 0.0, 1.0);
    const Vec3d b{c[0], c[1], c[2]};
    Vec3d out = b;
    const bool lit = m.kind == render::MaterialInfo::Pbr || m.lit;
    auto slot = [&](int i) -> const render::TextureInfo * { return mt.maps.slot[size_t(i)] ? &*mt.maps.slot[size_t(i)] : nullptr; };
    if (lit) {
        if (m.kind == render::MaterialInfo::Pbr && slot(render::V4Maps::Normal)) {
            // Tangent space of the longitude / latitude map: +U east, +V north.
            const auto tn = sampleSlot(*slot(render::V4Maps::Normal), u, v);
            const double rho = std::max(1e-6, std::hypot(n.x, n.z));
            const Vec3d T{n.z / rho, 0, -n.x / rho};
            const Vec3d B = render::cross(n, T);
            const double k = m.normalMapIntensity;
            n = (T * ((tn[0] * 2 - 1) * k) + B * ((tn[1] * 2 - 1) * k) + n * (tn[2] * 2 - 1)).normalized();
        }
        const Vec3d V = (cam - p).normalized();
        const double NV = std::max(render::dot(n, V), 1e-4);
        const Vec3d L = pv::towardsLight();
        const double NL = std::max(render::dot(n, L), 0.0);
        const Vec3d Hh = (L + V).normalized();
        const double NH = std::max(render::dot(n, Hh), 0.0);
        if (m.kind == render::MaterialInfo::Pbr) {
            double r = m.roughness, met = m.metallic;
            if (auto *s = slot(render::V4Maps::Roughness))
                r = m.roughness + m.roughnessScale * sampleSlot(*s, u, v)[0];
            if (auto *s = slot(render::V4Maps::Metallic))
                met = m.metallic + m.metallicScale * sampleSlot(*s, u, v)[0];
            r = std::clamp(r, 0.0, 1.0);
            met = std::clamp(met, 0.0, 1.0);
            constexpr double DielectricF0 = 0.0003;
            const Vec3d F0 = b * met;
            const Vec3d fd{(1 - met) * (1 - F0.x) * b.x / render::Pi, (1 - met) * (1 - F0.y) * b.y / render::Pi,
                           (1 - met) * (1 - F0.z) * b.z / render::Pi};
            Vec3d Lo{0, 0, 0};
            if (NL > 0) {
                const double a = std::max(r * r, 0.002), a2 = a * a;
                const double dd = NH * NH * (a2 - 1) + 1;
                const double D = a2 / (render::Pi * dd * dd);
                const double kk = a * 0.5;
                const double g = (NL / (NL * (1 - kk) + kk)) * (NV / (NV * (1 - kk) + kk)) * D / (4 * NL * NV);
                const Vec3d fs = F0 * g + Vec3d{1, 1, 1} * ((1 - met) * DielectricF0 * g);
                Lo = (fd + fs) * NL;
            }
            const double envScale = m.environmentIntensity;
            if (env && envScale > 0) {
                double ao = 1;
                if (auto *s = slot(render::V4Maps::Ao))
                    ao = 1 + (sampleSlot(*s, u, v)[0] - 1) * m.aoIntensity;
                Vec3d nr = n;
                const double nvr = render::dot(nr, V);
                if (nvr < 0)
                    nr = (nr - V * nvr).normalized();
                Vec3d R = nr * (2 * render::dot(nr, V)) - V;
                const double ar = r * r;
                R = (nr + (R - nr) * ((1 - ar) * (std::sqrt(1 - ar) + ar))).normalized();
                const auto pref = env->prefiltered(R, r);
                const auto ab = dfgLookup(NV, r);
                const auto irr = env->irradiance(n);
                const double kd = render::DiffuseIblScale;
                const Vec3d diffIbl{(1 - met) * (1 - F0.x) * b.x * kd * irr[0] / render::Pi * ao,
                                    (1 - met) * (1 - F0.y) * b.y * kd * irr[1] / render::Pi * ao,
                                    (1 - met) * (1 - F0.z) * b.z * kd * irr[2] / render::Pi * ao};
                const Vec3d specIbl{pref[0] * (F0.x * ab[0] + ab[1]), pref[1] * (F0.y * ab[0] + ab[1]), pref[2] * (F0.z * ab[0] + ab[1])};
                Lo = Lo + (diffIbl + specIbl) * envScale;
            }
            out = Lo;
        } else {
            // R4M§3: (ambient + E·NL·[diffuse/π + specular·(s+2)/(8π)·NH^s]) × base.
            Vec3d amb{m.v4Ambient[0], m.v4Ambient[1], m.v4Ambient[2]};
            Vec3d dif{m.v4Diffuse[0], m.v4Diffuse[1], m.v4Diffuse[2]};
            Vec3d spe{m.v4Specular[0], m.v4Specular[1], m.v4Specular[2]};
            auto mul = [](const Vec3d &x, const std::array<double, 4> &t) { return Vec3d{x.x * t[0], x.y * t[1], x.z * t[2]}; };
            if (auto *s = slot(render::V4Maps::Ambient))
                amb = mul(amb, sampleSlot(*s, u, v));
            if (auto *s = slot(render::V4Maps::Diffuse))
                dif = mul(dif, sampleSlot(*s, u, v));
            if (auto *s = slot(render::V4Maps::Specular))
                spe = mul(spe, sampleSlot(*s, u, v));
            const double sh = m.shininess;
            Vec3d Lo = amb;
            if (NL > 0)
                Lo = Lo + (dif / render::Pi + spe * ((sh + 2) / (8 * render::Pi) * std::pow(NH, sh))) * NL;
            out = Vec3d{Lo.x * b.x, Lo.y * b.y, Lo.z * b.z};
        }
        out = out + Vec3d{m.emissive[0], m.emissive[1], m.emissive[2]}; // the emissive map is not shown (PMT-Q1)
    }
    return {out.x * alpha, out.y * alpha, out.z * alpha, alpha};
}

QImage checkerboard(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        QRgb *d = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x)
            d[x] = render::preview::backgroundPixel(x, y, w, true);
    }
    return img;
}

} // namespace

QImage v4MaterialPreviewCpu(const V4Material &m, int w, int h)
{
    if (m.invisible)
        return checkerboard(w, h);
    const std::shared_ptr<const render::PrefilteredEnvironment> env =
        m.material.kind == render::MaterialInfo::Pbr ? render::defaultEnvironment(true) : nullptr;
    const bool checker = render::preview::item(m.material, m.texture, m.maps).transparent;
    QImage img(w, h, QImage::Format_RGB32);
    constexpr int S = 3;
    for (int y = 0; y < h; ++y) {
        QRgb *d = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            std::array<double, 4> acc{0, 0, 0, 0};
            for (int j = 0; j < S; ++j)
                for (int i = 0; i < S; ++i) {
                    const auto c = shadeSample(m, env.get(), x + (i + 0.5) / S, y + (j + 0.5) / S, w, h);
                    for (int k = 0; k < 4; ++k)
                        acc[size_t(k)] += c[size_t(k)] / (S * S);
                }
            const QRgb bg = render::preview::backgroundPixel(x, y, w, checker);
            const int bc[3] = {qRed(bg), qGreen(bg), qBlue(bg)};
            int o[3];
            for (int k = 0; k < 3; ++k) {
                const double lin = acc[size_t(k)] + (1 - acc[3]) * render::v4Decode(bc[k] / 255.0);
                o[k] = render::preview::encode8(lin);
            }
            d[x] = qRgb(o[0], o[1], o[2]);
        }
    }
    return img;
}

QImage v4MaterialPreview(const V4Material &m, int w, int h)
{
    if (m.invisible)
        return checkerboard(w, h);
    if (render::MaterialPreviewRenderer::enabled())
        if (auto img = render::MaterialPreviewRenderer::render(render::preview::item(m.material, m.texture, m.maps), QSize(w, h)))
            return *img;
    return v4MaterialPreviewCpu(m, w, h);
}

V4Material v4MaterialOf(const codec::Element &object, quint32 cls, const std::function<QImage(quint32 ref)> &image, const QByteArray &imageKey,
                        const QHash<QString, QString> &side)
{
    V4Material out;
    out.invisible = cls == model::kMdInvisible;
    codec::Element copy = object;
    codec::SceneV4Material sm = codec::decodeV4MaterialObject(&copy, cls);
    // Side-table values of the definition (no known file key): the PBR
    // ANGLE_UV (degrees on the wire) and TILING.
    const QString angle = side.value(QStringLiteral("MATERIAL_DEFINITION*ANGLE_UV"));
    if (!angle.isEmpty() && !sm.angleUV.present()) {
        sm.angleUV.el = &copy;
        sm.angleUV.value = float(angle.toDouble() * render::Pi / 180);
    }
    render::V4MaterialSources src;
    src.image = image;
    render::evaluateV4Material(sm, src, &out.material, &out.texture, &out.maps);
    // TILING t: the texture repeats t times over the mesh uv, uv·t before the
    // pivoted transform (PMT§1.2 pbr_tq_til: TILING 2 1 puts the image's left
    // column at the centre) [I order].
    const QStringList tiling = side.value(QStringLiteral("MATERIAL_DEFINITION*TILING")).split(u' ', Qt::SkipEmptyParts);
    if (tiling.size() == 2) {
        const double tx = tiling[0].toDouble(), ty = tiling[1].toDouble();
        auto tile = [&](std::optional<render::TextureInfo> &t) {
            if (!t)
                return;
            t->affine[0] *= tx;
            t->affine[3] *= tx;
            t->affine[1] *= ty;
            t->affine[4] *= ty;
        };
        tile(out.texture);
        for (auto &slot : out.maps.slot)
            tile(slot);
    }
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(codec::ElementStream::serialize([&] {
        codec::Element root;
        root.appendChild(object);
        return root;
    }()));
    hash.addData(QByteArray::number(cls));
    hash.addData(imageKey);
    QStringList sideKeys = side.keys();
    sideKeys.sort();
    for (const QString &k : sideKeys)
        if (k.startsWith(QLatin1String("MATERIAL_DEFINITION*")))
            hash.addData((k + u'=' + side.value(k) + u';').toUtf8());
    out.key = hash.result().toHex();
    return out;
}

namespace {

// Decoded texture images by uuid (content-keyed by the units' bytes), shared
// by the previews; at most 32.
QImage decodedImage(const codec::AssetItem &item, QByteArray *contentKey)
{
    static QMutex mutex;
    static QHash<QByteArray, QImage> cache;
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(item.id.toEngineString(true).toLatin1());
    for (const codec::AssetUnit &u : item.units)
        if (u.name() != "IconSmall" && u.name() != "Icon" && u.name() != "IconLarge")
            h.addData(u.bytes);
    const QByteArray key = h.result();
    *contentKey = key.toHex();
    QMutexLocker lock(&mutex);
    if (auto it = cache.constFind(key); it != cache.cend())
        return *it;
    lock.unlock();
    auto unit = [&](const QByteArray &name) -> QByteArray {
        const codec::AssetUnit *u = item.unit(name);
        return u ? u->decoded().raw : QByteArray();
    };
    QImage img;
    if (auto a = codec::ImageAsset::decodeUnits(unit))
        img = codec::pictureToImage(a->picture).convertToFormat(QImage::Format_RGBA8888);
    lock.relock();
    if (cache.size() >= 32)
        cache.clear();
    cache.insert(key, img);
    return img;
}

} // namespace

std::optional<V4Material> v4MaterialOf(Runtime &rt, const Container &k)
{
    codec::Element *rd = const_cast<codec::Element *>(&k.get().el);
    if (!model::hasMaterialDefinition(rd))
        return std::nullopt;
    const quint32 cls = model::slotObjectClass(rd, 1);
    const codec::Element *m = el::kid(el::tableValue(rd, 1), 0x0600);
    if (!m)
        return std::nullopt;
    Scene *s = rt.scene(k.scene);
    QByteArray imageKey;
    QHash<quint32, QImage> images;
    // The texture references index the scene's link list (S§9.7).
    codec::Element copy = *m;
    const codec::SceneV4Material sm = codec::decodeV4MaterialObject(&copy, cls);
    for (quint32 ref : sm.textureRefs) {
        if (!s || ref >= quint32(s->references.size()) || images.contains(ref))
            continue;
        const codec::AssetId id = s->references[int(ref)];
        const auto it = rt.assets.constFind(id);
        QByteArray key = id.toEngineString(true).toLatin1();
        if (it != rt.assets.cend() && it->item)
            images.insert(ref, decodedImage(*it->item, &key));
        imageKey += QByteArray::number(ref) + ':' + key + ';';
    }
    return v4MaterialOf(*m, cls, [images](quint32 ref) { return images.value(ref); }, imageKey, k.get().side);
}

QImage imageIconPanel(const QImage &imageIn, int w, int h)
{
    QImage out(w, h, QImage::Format_RGB32);
    out.fill(qRgb(209, 209, 209));
    if (imageIn.isNull() || w <= 0 || h <= 0)
        return out;
    const QImage image = imageIn.convertToFormat(QImage::Format_ARGB32);
    bool alpha = false;
    if (imageIn.hasAlphaChannel())
        for (int y = 0; y < image.height() && !alpha; ++y) {
            const QRgb *s = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                if (qAlpha(s[x]) != 255) {
                    alpha = true;
                    break;
                }
        }
    const int W = image.width(), H = alpha ? 2 * image.height() : image.height();
    const double scale = std::min(double(w) / W, double(h) / H);
    const int pw = std::max(1, int(std::lround(W * scale))), ph = std::max(alpha ? 2 : 1, int(std::lround(H * scale)));
    const int x0 = (w - pw) / 2, y0 = (h - ph) / 2;
    QImage colour(image.size(), QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *s = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        QRgb *d = reinterpret_cast<QRgb *>(colour.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            d[x] = qRgb(qRed(s[x]), qGreen(s[x]), qBlue(s[x]));
    }
    QPainter p(&out);
    if (!alpha) {
        p.drawImage(QPoint(x0, y0), scaledHalf(colour, pw, ph));
        return out;
    }
    QImage grey(image.size(), QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        const QRgb *s = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        QRgb *d = reinterpret_cast<QRgb *>(grey.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            d[x] = qRgb(qAlpha(s[x]), qAlpha(s[x]), qAlpha(s[x]));
    }
    const int top = ph / 2;
    p.drawImage(QPoint(x0, y0), scaledHalf(colour, pw, top));
    p.drawImage(QPoint(x0, y0 + top), scaledHalf(grey, pw, ph - top));
    return out;
}

QImage letterbox(const QImage &image, int w, int h, QRgb background)
{
    QImage out(w, h, QImage::Format_RGB32);
    out.fill(background);
    if (image.isNull())
        return out;
    const QImage s = image.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPainter p(&out);
    p.drawImage(QPoint((w - s.width()) / 2, (h - s.height()) / 2), s);
    return out;
}

QImage fallbackIcon(int w, int h)
{
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(w / 32.0, h / 32.0);
    const QColor body(150, 150, 150), dark(105, 105, 105);
    p.setPen(Qt::NoPen);
    p.setBrush(body);
    p.drawRect(QRectF(6, 14, 20, 14)); // box
    p.drawRect(QRectF(4, 10, 24, 5));  // lid
    p.setBrush(dark);
    p.drawRect(QRectF(14.5, 10, 3, 18)); // ribbon
    p.setPen(QPen(dark, 2));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QRectF(9, 5, 7, 5)); // bow
    p.drawEllipse(QRectF(16, 5, 7, 5));
    p.end();
    return img.convertToFormat(QImage::Format_ARGB32);
}

QImage emptySceneIcon(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(qRgb(24, 24, 24));
    return img;
}

QByteArray encodePng(const QImage &image)
{
    if (image.isNull())
        return {};
    for (int quality : {-1, 0}) { // SG§8: over 65 535 bytes → stronger compression, then n = 0
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        image.save(&buf, "PNG", quality);
        if (png.size() <= 65535)
            return png;
    }
    return {};
}

} // namespace thumbs

// --- the service ---------------------------------------------------------------------

namespace {

std::array<float, 3> colorOf(const QString &reply, std::array<float, 3> fb)
{
    const QStringList t = reply.split(u' ', Qt::SkipEmptyParts);
    if (t.size() < 3)
        return fb;
    std::array<float, 3> out;
    for (int k = 0; k < 3; ++k) {
        bool ok = false;
        out[size_t(k)] = t[k].toFloat(&ok);
        if (!ok)
            return fb;
    }
    return out;
}

int typeOfWord(const QString &w)
{
    if (w == QLatin1String("GEOM"))
        return 50;
    if (w == QLatin1String("IMAGE"))
        return 49;
    if (w == QLatin1String("MATERIAL"))
        return 47;
    if (w == QLatin1String("SCENE"))
        return 48;
    if (w == QLatin1String("FONT"))
        return 51;
    return 0;
}

} // namespace

ThumbnailService::ThumbnailService(Interpreter &in, ClassIconLookup classIcons, QObject *parent)
    : QObject(parent)
    , m_in(in)
    , m_classIcons(std::move(classIcons))
{
    // PMT§5.2: the property-change path broadcasts ICON_CHANGED #<md> …; the
    // previews of that object are dropped (the keys hold the parameters, so a
    // stale picture is never served, this only frees them).
    connect(&in, &Interpreter::broadcast, this, [this](const QString &payload) {
        static const QString prefix = QStringLiteral("COMMAND ICON_CHANGED #");
        if (!payload.startsWith(prefix))
            return;
        bool ok = false;
        const Handle h = payload.mid(prefix.size()).section(u' ', 0, 0).toLongLong(&ok);
        if (ok)
            invalidate(h);
    });
}

void ThumbnailService::invalidate(Handle h)
{
    for (const QByteArray &key : m_keysOf.values(h))
        m_previews.remove(key);
    m_keysOf.remove(h);
    ++m_invalidations;
}

QString ThumbnailService::get(const QString &command)
{
    static ClientContext client{QStringLiteral("thumbnails"), ClientContext::Profile::Editor, {}};
    const Reply r = m_in.run(command, client);
    return r.error ? QString() : r.payload;
}

ThumbnailService::Answer ThumbnailService::fallback(int w, int h)
{
    return {thumbs::encodePng(thumbs::fallbackIcon(w, h)), {}};
}

ThumbnailService::Answer ThumbnailService::request(const QString &key, int w, int h)
{
    w = std::clamp(w, 1, 1024);
    h = std::clamp(h, 1, 1024);
    if (key.startsWith(u'#') || key.contains(QLatin1String("*#")))
        return objectIcon(key, w, h);
    if (key.startsWith(u'<')) {
        bool ok = false;
        const codec::AssetId id = codec::AssetId::parse(key, &ok);
        return ok ? assetIcon(id, w, h) : fallback(w, h);
    }
    bool found = false;
    Answer a = classIcon(key, w, h, &found);
    if (found)
        return a;
    if (const qsizetype star = key.indexOf(u'*'); star > 0) {
        // MATERIAL_DEFINITION has no fixed type id: the hub names it (-1, PMT§4).
        const int type = key.left(star) == QLatin1String("MATERIAL_DEFINITION") ? -1 : typeOfWord(key.left(star));
        const QString rest = key.mid(star + 1);
        if (type && !rest.isEmpty() && !rest.startsWith(QLatin1String("BUILT_IN")))
            return poolPathIcon(type, rest, w, h);
    }
    return fallback(w, h);
}

ThumbnailService::Answer ThumbnailService::classIcon(const QString &key, int w, int h, bool *found)
{
    *found = false;
    const QImage svg = m_classIcons ? m_classIcons(key, w, h) : QImage();
    if (svg.isNull())
        return {};
    *found = true;
    return {thumbs::encodePng(svg.convertToFormat(QImage::Format_ARGB32)), {}};
}

ThumbnailService::Answer ThumbnailService::objectIcon(const QString &key, int w, int h)
{
    const QStringList steps = key.split(u'*', Qt::SkipEmptyParts);
    Handle hd = 0;
    qsizetype at = -1;
    for (qsizetype i = 0; i < steps.size(); ++i) {
        if (steps[i].startsWith(u'#')) {
            bool ok = false;
            hd = steps[i].mid(1).toLongLong(&ok);
            if (!ok)
                return fallback(w, h);
            at = i;
            break;
        }
    }
    Runtime &rt = m_in.runtime();
    // A Live channel's image object (live-inputs.md LI§2.2): the channel's class icon.
    auto liveIcon = [&](int n) {
        bool found = false;
        Answer a = classIcon(codec::mediaImageName(n), w, h, &found); // Live n or Clip n − 32 (CL§1.4)
        return found ? a : fallback(w, h);
    };
    if (const int live = rt.liveImageChannel(hd))
        return liveIcon(live);
    const HandleRef *r = hd ? rt.ref(hd) : nullptr;
    if (!r)
        return fallback(w, h);
    const QString after = at + 1 < steps.size() ? steps.mid(at + 1).join(u'*') : QString();
    const QString before = at > 0 ? steps[at - 1] : QString();
    Obj kind = r->kind;
    // #c*<SLOT>: the container's object of that slot.
    if (kind == Obj::Container && !after.isEmpty()) {
        Container *k = rt.container(hd);
        const Handle o = k ? k->get().objects.value(after == QLatin1String("TEXTURE") ? QStringLiteral("IMAGE") : after) : 0;
        if (const int live = rt.liveImageChannel(o))
            return liveIcon(live);
        r = o ? rt.ref(o) : nullptr;
        if (!r)
            return fallback(w, h);
        hd = o;
        kind = r->kind;
    }
    // #<scene>*LIGHT: the light icon.
    if (kind == Obj::Scene && after.startsWith(QLatin1String("LIGHT"))) {
        bool found = false;
        Answer a = classIcon(QStringLiteral("LIGHT"), w, h, &found);
        return found ? a : fallback(w, h);
    }
    // A wrong-kind handle (`MATERIAL*#<geometry>`) answers the fallback.
    auto kindMatches = [&](std::initializer_list<Obj> kinds) {
        return before.isEmpty() || std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
    };
    switch (kind) {
    case Obj::Scene: {
        if (!kindMatches({Obj::Scene}))
            return fallback(w, h);
        Scene *s = rt.scene(hd);
        if (!s)
            return fallback(w, h);
        if (auto icon = thumbs::storedIcon(s->stored, QByteArrayLiteral("IconSmall")))
            return {thumbs::encodePng(thumbs::resampleStored(*icon, w, h)), {}};
        return {thumbs::encodePng(thumbs::emptySceneIcon(w, h)), {}};
    }
    case Obj::Geometry:
    case Obj::GeometryPlugin: {
        if (before != QLatin1String("GEOM") && !before.isEmpty())
            return fallback(w, h);
        Container *k = rt.container(r->container);
        Scene *s = k ? rt.scene(k->scene) : nullptr;
        const codec::Element *el = k ? &k->get().el : nullptr;
        if (!el || !model::hasGeometry(el))
            return fallback(w, h);
        // A referenced geometry asset (<030D <030F <0004 i>>>): its stored icon.
        if (const codec::Element *ref = el::path(el, {0x030D, 0x030F, 0x0004}); ref && s) {
            const quint32 i = el::getU32(ref, 0xFFFFFFFF);
            if (i < quint32(s->references.size()))
                return assetIcon(s->references[int(i)], w, h);
        }
        QString plugin = model::geometryPluginName(el);
        if (const quint32 gk = model::geometryKind(el); gk == codec::SceneGeometry::ClassicText || gk == codec::SceneGeometry::V4Text)
            plugin = QStringLiteral("TEXT");
        else if (gk == 12 || gk == 11) // the built-in RECT / QUAD (scene-tree-commands.md §5.2.1)
            plugin = gk == 12 ? QStringLiteral("RECT") : QStringLiteral("QUAD");
        if (!plugin.isEmpty()) {
            bool found = false;
            Answer a = classIcon(QStringLiteral("BUILT_IN*GEOM*") + plugin, w, h, &found);
            if (found)
                return a;
        }
        return fallback(w, h);
    }
    case Obj::Material:
    case Obj::Background:
    case Obj::SceneLightMaterial: {
        if (before != QLatin1String("MATERIAL") && !before.isEmpty())
            return fallback(w, h);
        const QString loc = QStringLiteral("#%1").arg(hd);
        const QString col = get(loc + QStringLiteral("*COLOR GET"));
        if (col.isEmpty())
            return fallback(w, h);
        thumbs::ClassicMaterial m;
        m.color = colorOf(col, m.color);
        m.specular = colorOf(get(loc + QStringLiteral("*SPECULAR GET")), m.specular);
        m.emission = colorOf(get(loc + QStringLiteral("*EMISSION GET")), m.emission);
        m.shininess = get(loc + QStringLiteral("*SHININESS GET")).toFloat();
        const QByteArray ck = QStringLiteral("C %1 %2 %3 %4 %5 %6 %7 %8 %9")
                                  .arg(m.color[0])
                                  .arg(m.color[1])
                                  .arg(m.color[2])
                                  .arg(m.specular[0] + 10 * m.specular[1] + 100 * m.specular[2])
                                  .arg(m.emission[0] + 10 * m.emission[1] + 100 * m.emission[2])
                                  .arg(m.shininess)
                                  .arg(w)
                                  .arg(h)
                                  .arg(0)
                                  .toLatin1();
        return preview(ck, [m, w, h] { return thumbs::classicMaterialPreview(m, w, h); });
    }
    case Obj::MaterialDefinition: {
        if (before != QLatin1String("MATERIAL_DEFINITION") && !before.isEmpty())
            return fallback(w, h);
        Container *k = r->container ? rt.container(r->container) : nullptr;
        if (!k) {
            // The object of a saved definition asset (SAVE_AS, PMT§3): its stored IconSmall (PMT§4).
            bool ok = false;
            const codec::AssetId id = codec::AssetId::parse(r->slot, &ok);
            return ok ? assetIcon(id, w, h) : fallback(w, h);
        }
        // A renderer shader material (SKA§34.4, ParticleSystem): the plugin's class icon, not a sphere
        // preview (OBC's form; the original's tree icon is not measured).
        if (const codec::Element *rs = model::rendererShaderPlugin(const_cast<codec::Element *>(&k->get().el))) {
            bool found = false;
            Answer a = classIcon(QStringLiteral("BUILT_IN*RENDERER_SHADER*") + el::getString(el::kid(rs, 0x0623)), w, h, &found);
            return found ? a : fallback(w, h);
        }
        const std::optional<thumbs::V4Material> m = thumbs::v4MaterialOf(rt, *k);
        if (!m)
            return fallback(w, h);
        if (m->invisible)
            return preview(QStringLiteral("VI %1 %2").arg(w).arg(h).toLatin1(), [m, w, h] { return thumbs::v4MaterialPreview(*m, w, h); });
        // PMT§5.2: keyed by the definition's parameters, texture uuids and contents, and the size.
        const QByteArray ck = "V " + m->key + ' ' + QByteArray::number(w) + ' ' + QByteArray::number(h);
        if (!m_keysOf.contains(hd, ck))
            m_keysOf.insert(hd, ck);
        return preview(ck, [m, w, h] { return thumbs::v4MaterialPreview(*m, w, h); });
    }
    case Obj::TextureImage:
    case Obj::Texture: {
        if (before != QLatin1String("IMAGE") && before != QLatin1String("TEXTURE_IMAGE") && !before.isEmpty())
            return fallback(w, h);
        // A V4 slot image: the slot is its uuid; a classic texture: <0322 <0770 <078B <0004 i>>>>.
        bool ok = false;
        codec::AssetId id = codec::AssetId::parse(r->slot, &ok);
        if (!ok) {
            Container *k = rt.container(r->container);
            Scene *s = k ? rt.scene(k->scene) : nullptr;
            const codec::Element *ref = k ? el::path(&k->get().el, {0x0322, 0x0770, 0x078B, 0x0004}) : nullptr;
            const quint32 i = el::getU32(ref, 0xFFFFFFFF);
            if (!s || i >= quint32(s->references.size()))
                return fallback(w, h);
            id = s->references[int(i)];
        }
        return assetIcon(id, w, h);
    }
    default:
        return fallback(w, h);
    }
}

ThumbnailService::Answer ThumbnailService::assetIcon(const codec::AssetId &id, int w, int h)
{
    Runtime &rt = m_in.runtime();
    auto answer = [w, h](const codec::AssetItem &item) {
        auto icon = thumbs::storedIcon(item);
        if (!icon)
            icon = thumbs::storedIcon(item, QByteArrayLiteral("IconSmall"));
        return icon ? thumbs::encodePng(thumbs::resampleStored(*icon, w, h)) : thumbs::encodePng(thumbs::fallbackIcon(w, h));
    };
    if (auto it = rt.assets.constFind(id); it != rt.assets.cend() && it->item)
        return {answer(*it->item), {}};
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return fallback(w, h);
    return {{}, [store, id, answer, w, h](Done done) {
                store->fetchClosure(id, [answer, done, w, h, id](QList<codec::AssetItem> items, const QString &error) {
                    const codec::AssetItem *it = nullptr;
                    for (const codec::AssetItem &i : items)
                        if (i.id == id)
                            it = &i;
                    done(error.isEmpty() && it ? answer(*it) : thumbs::encodePng(thumbs::fallbackIcon(w, h)));
                });
            }};
}

ThumbnailService::Answer ThumbnailService::poolPathIcon(int type, const QString &pathIn, int w, int h)
{
    AssetStore *store = m_in.assetStore();
    if (!store || !store->isOnline())
        return fallback(w, h);
    const QString path = pathIn.startsWith(u'/') ? pathIn : u'/' + pathIn;
    QPointer<ThumbnailService> self = this;
    return {{}, [self, store, path, type, w, h](Done done) {
                auto find = [self, store, path, w, h, done](int t) {
                    store->findFile(path, t, [self, done, w, h](std::optional<codec::AssetId> id) {
                        if (!self || !id)
                            return done(thumbs::encodePng(thumbs::fallbackIcon(w, h)));
                        Answer a = self->assetIcon(*id, w, h);
                        if (a.later)
                            return a.later(done);
                        done(a.png);
                    });
                };
                if (type > 0)
                    return find(type);
                store->typeIdOf(QStringLiteral("MATERIAL_DEFINITION"), [find, done, w, h](int t) {
                    if (t <= 0)
                        return done(thumbs::encodePng(thumbs::fallbackIcon(w, h)));
                    find(t);
                });
            }};
}

ThumbnailService::Answer ThumbnailService::preview(const QByteArray &cacheKey, std::function<QImage()> render)
{
    if (auto it = m_previews.constFind(cacheKey); it != m_previews.cend())
        return {*it, {}};
    QPointer<ThumbnailService> self = this;
    return {{}, [self, cacheKey, render](Done done) {
                if (!self)
                    return;
                // Concurrent requests of one picture share one render.
                auto pending = self->m_pending.find(cacheKey);
                if (pending != self->m_pending.end()) {
                    pending->append(done);
                    return;
                }
                self->m_pending.insert(cacheKey, {done});
                // Off the control thread (the GPU preview waits on its own worker,
                // PMT§5.1); the answer comes back through the event loop.
                QThreadPool::globalInstance()->start([self, cacheKey, render] {
                    const QByteArray png = thumbs::encodePng(render());
                    if (!self)
                        return;
                    QMetaObject::invokeMethod(
                        self.data(),
                        [self, cacheKey, png] {
                            if (!self)
                                return;
                            if (self->m_previews.size() > 512) {
                                self->m_previews.clear();
                                self->m_keysOf.clear();
                            }
                            self->m_previews.insert(cacheKey, png);
                            ++self->m_rendered;
                            const QList<Done> waiting = self->m_pending.take(cacheKey);
                            for (const Done &d : waiting)
                                d(png);
                        },
                        Qt::QueuedConnection);
                });
            }};
}

} // namespace obc::native
