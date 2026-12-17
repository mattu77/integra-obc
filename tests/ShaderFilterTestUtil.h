// Helpers of the FilterColorBalance and FilterBlur tests (specs/plugins/shaders.md PSH§1,
// specs/plugins/b4g.md PB4G§2.1): the measured laws on the CPU, generated test images, the texture
// coordinate of every frame pixel of a drawn rectangle (from the evaluated scene's own mapping)
// and a texture lookup with the texture's wrap and filter modes. No recorded data.
#pragma once

#include "SoftMaskTestUtil.h"

#include <array>
#include <cmath>
#include <functional>
#include <optional>

namespace obc::filtertest {

using softmask::Frame;
using softmask::H;
using softmask::Session;
using softmask::W;

using Rgba = std::array<double, 4>; // straight, 0 … 1

// --- FilterColorBalance (PSH§1.2) -------------------------------------------------------------

struct Balance {
    double brightness = 100, contrast = 100, saturation = 100, hue = 0;
    int mode = 0;
};

// f of PSH§1.2 for one texture sample (straight rgba, 0 … 1): Mode 0 M · rgb + t · a, Mode 1
// transpose(M) · rgb; not clamped. Written step by step (contrast, hue, saturation, brightness),
// not as the plugin builds its matrix.
inline std::array<double, 3> balanceF(const Balance &p, const Rgba &tex)
{
    const double pi = 3.14159265358979323846;
    const double B = p.brightness / 100, C = p.contrast / 100, S = p.saturation / 100, th = p.hue * pi / 180;
    const double w[3] = {0.3086, 0.6094, 0.0820};
    // The linear part applied to a vector, and the translation of grey.
    auto linear = [&](const std::array<double, 3> &x) {
        std::array<double, 3> c1{x[0] * C, x[1] * C, x[2] * C};
        // Rotation by th about (1, 1, 1) / √3 (Rodrigues).
        const double k = 1 / std::sqrt(3.0), co = std::cos(th), si = std::sin(th);
        const double dot = k * (c1[0] + c1[1] + c1[2]);
        const std::array<double, 3> cross{k * (c1[2] - c1[1]), k * (c1[0] - c1[2]), k * (c1[1] - c1[0])}; // axis × c1
        std::array<double, 3> c2;
        for (int i = 0; i < 3; ++i)
            c2[size_t(i)] = c1[size_t(i)] * co + cross[size_t(i)] * si + k * dot * (1 - co);
        const double L = w[0] * c2[0] + w[1] * c2[1] + w[2] * c2[2];
        return std::array<double, 3>{(L + (c2[0] - L) * S) * B, (L + (c2[1] - L) * S) * B, (L + (c2[2] - L) * S) * B};
    };
    if (p.mode == 0) {
        std::array<double, 3> f = linear({tex[0], tex[1], tex[2]});
        const double t = B * (1 - C) / 2 * tex[3];
        return {f[0] + t, f[1] + t, f[2] + t};
    }
    // The transposed matrix: its rows are the images of the unit vectors.
    const std::array<double, 3> ex = linear({1, 0, 0}), ey = linear({0, 1, 0}), ez = linear({0, 0, 1});
    return {ex[0] * tex[0] + ex[1] * tex[1] + ex[2] * tex[2], ey[0] * tex[0] + ey[1] * tex[1] + ey[2] * tex[2],
            ez[0] * tex[0] + ez[1] * tex[1] + ez[2] * tex[2]};
}

// The frame's premultiplied rgba (0 … 255, not rounded) of PSH§1.2: clamp(colour · f) · alpha.
inline Rgba balanceFrame(const Balance &p, const Rgba &tex, const Rgba &colour = {1, 1, 1, 1})
{
    const std::array<double, 3> f = balanceF(p, tex);
    const double a = colour[3] * tex[3];
    Rgba out;
    for (int i = 0; i < 3; ++i)
        out[size_t(i)] = std::clamp(colour[size_t(i)] * f[size_t(i)], 0.0, 1.0) * a * 255.0;
    out[3] = a * 255.0;
    return out;
}

// --- generated images ---------------------------------------------------------------------------

// 64 × 48: r = 4x, g = 5y, b = (3x + 2y) mod 256, a red 4 × 4 block top-left and a blue one
// bottom-left (the pattern PSH§1.1 describes); `alpha`: a = 4·((x + 2y) mod 64), 0 … 252.
inline QImage testImage(bool alpha = false)
{
    QImage i(64, 48, QImage::Format_RGBA8888);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x) {
            QColor c(4 * x, 5 * y, (3 * x + 2 * y) % 256, alpha ? 4 * ((x + 2 * y) % 64) : 255);
            if (x < 4 && y < 4)
                c = QColor(255, 0, 0, c.alpha());
            if (x < 4 && y >= 44)
                c = QColor(0, 0, 255, c.alpha());
            i.setPixelColor(x, y, c);
        }
    return i;
}

// --- texture lookups ----------------------------------------------------------------------------

struct Lookup {
    QImage image; // RGBA8888, top-down; st = (s, t from the top) as the renderer samples it
    bool linear = false, clamp = false;

    Rgba texel(int x, int y) const
    {
        const int w = image.width(), h = image.height();
        if (clamp) {
            x = std::clamp(x, 0, w - 1);
            y = std::clamp(y, 0, h - 1);
        } else {
            x = ((x % w) + w) % w;
            y = ((y % h) + h) % h;
        }
        const uchar *p = image.constScanLine(y) + 4 * x;
        return {p[0] / 255.0, p[1] / 255.0, p[2] / 255.0, p[3] / 255.0};
    }
    Rgba at(double s, double t) const
    {
        const double x = s * image.width(), y = t * image.height();
        if (!linear)
            return texel(int(std::floor(x)), int(std::floor(y)));
        const double fx = x - 0.5, fy = y - 0.5;
        const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
        const double ax = fx - x0, ay = fy - y0;
        const Rgba a = texel(x0, y0), b = texel(x0 + 1, y0), c = texel(x0, y0 + 1), d = texel(x0 + 1, y0 + 1);
        Rgba out;
        for (size_t i = 0; i < 4; ++i)
            out[i] = (a[i] * (1 - ax) + b[i] * ax) * (1 - ay) + (c[i] * (1 - ax) + d[i] * ax) * ay;
        return out;
    }
    // A nearest lookup within `eps` texels of a texel border: the rasteriser's interpolated
    // coordinate may fall on either side.
    bool onBorder(double s, double t, double eps = 0.02) const
    {
        if (linear)
            return false;
        const double x = s * image.width(), y = t * image.height();
        return std::abs(x - std::round(x)) < eps || std::abs(y - std::round(y)) < eps;
    }
};

// --- FilterBlur (PB4G§2.1.2) ------------------------------------------------------------------

struct Tap {
    int i, j;
    double weight;
};

inline QList<Tap> blurTaps(int quality)
{
    QList<Tap> taps;
    if (quality == 0) {
        for (int j : {-1, 1})
            for (int i : {-1, 1})
                taps.append({i, j, 0.25});
    } else if (quality == 1) {
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
                if (i || j)
                    taps.append({i, j, 0.125});
    } else {
        const int k[5][5] = {{1, 4, 7, 4, 1}, {4, 16, 26, 16, 4}, {7, 26, 41, 26, 7}, {4, 16, 26, 16, 4}, {1, 4, 7, 4, 1}};
        for (int j = -2; j <= 2; ++j)
            for (int i = -2; i <= 2; ++i)
                taps.append({i, j, k[j + 2][i + 2] / 273.0});
    }
    return taps;
}

// Σ w · texture(st + (i, j) · d), d = Range / 10000; *border: some tap lies on a texel border.
inline Rgba blurred(const Lookup &tex, int quality, double range, double s, double t, bool *border = nullptr)
{
    const double d = range / 10000.0;
    Rgba sum{0, 0, 0, 0};
    if (border)
        *border = false;
    if (d <= 0) {
        if (border)
            *border = tex.onBorder(s, t);
        return tex.at(s, t);
    }
    for (const Tap &k : blurTaps(quality)) {
        const Rgba v = tex.at(s + k.i * d, t + k.j * d);
        if (border && tex.onBorder(s + k.i * d, t + k.j * d))
            *border = true;
        for (size_t c = 0; c < 4; ++c)
            sum[c] += k.weight * v[c];
    }
    return sum;
}

// --- drawing --------------------------------------------------------------------------------

// The frame and the evaluated scene it was drawn from.
struct Drawn {
    Frame frame;
    render::EvaluatedScene scene;
};

inline Drawn drawScene(render::OffscreenRenderer &renderer, Session &s, const QString &scene, QSize size = {W, H})
{
    Drawn d;
    render::EvalOptions eo;
    eo.animate = false;
    eo.camera = s.scene(scene)->currentCamera;
    d.scene = render::SceneEvaluator::evaluate(s.mirror(scene).live(), eo);
    d.frame.approximations = d.scene.approximations;
    render::RenderOptions ro;
    ro.size = size;
    ro.classicSamples = 1;
    ro.keepAlpha = true;
    const render::RenderResult r = renderer.render(d.scene, ro);
    d.frame.ok = r.ok;
    if (!r.ok)
        qWarning("render: %s", qPrintable(r.error));
    d.frame.image = r.image.convertToFormat(QImage::Format_RGBA8888);
    return d;
}

// The texture coordinate (s, t from the top, as the texture is sampled) at the centre of frame
// pixel (x, y) of a textured item parallel to the frame, from the item's own mapping: object xy
// (LINEAR) through the texture's affine transform.
struct TexelMap {
    double ox = 0, oy = 0, exx = 1, exy = 0, eyx = 0, eyy = 1; // pixel = o + objx · ex + objy · ey
    std::array<double, 6> affine{1, 0, 0, 0, 1, 0};
    bool valid = false;

    std::array<double, 2> object(double px, double py) const
    {
        const double det = exx * eyy - eyx * exy;
        const double dx = px - ox, dy = py - oy;
        return {(dx * eyy - dy * eyx) / det, (dy * exx - dx * exy) / det};
    }
    std::array<double, 2> st(int x, int y) const
    {
        const std::array<double, 2> o = object(x + 0.5, y + 0.5);
        const double u = affine[0] * o[0] + affine[1] * o[1] + affine[2], v = affine[3] * o[0] + affine[4] * o[1] + affine[5];
        return {u, 1.0 - v};
    }
};

inline TexelMap texelMap(const render::DrawItem &item, const render::CameraParams &camera, QSize size = {W, H})
{
    TexelMap m;
    if (!item.texture || !item.texture->linearMapping)
        return m;
    auto pixel = [&](double x, double y) {
        const render::Vec3d w = item.world.mapPoint({x, y, 0});
        return render::CameraParams::ndcToPixel(camera.projectNdc(w), size.width(), size.height());
    };
    const auto p0 = pixel(0, 0), px = pixel(1, 0), py = pixel(0, 1);
    m.ox = p0[0];
    m.oy = p0[1];
    m.exx = px[0] - p0[0];
    m.exy = px[1] - p0[1];
    m.eyx = py[0] - p0[0];
    m.eyy = py[1] - p0[1];
    m.affine = item.texture->affine;
    m.valid = true;
    return m;
}

// The first drawn item with an image texture.
inline const render::DrawItem *texturedItem(const render::EvaluatedScene &e)
{
    for (const render::DrawItem &i : e.items)
        if (i.texture && !i.texture->stream && !i.texture->image.isNull())
            return &i;
    return nullptr;
}

inline Lookup lookupOf(const render::DrawItem &item)
{
    Lookup l;
    l.image = item.texture->image.convertToFormat(QImage::Format_RGBA8888);
    l.linear = item.texture->filter != render::TextureInfo::Nearest;
    l.clamp = item.texture->clampU;
    return l;
}

// --- scene helpers ----------------------------------------------------------------------------

inline void setBalance(Session &s, const QString &c, const Balance &p)
{
    s.run(c + QStringLiteral("*SHADER SET BUILT_IN*SHADER*FilterColorBalance"));
    const Balance d;
    auto set = [&](const char *name, double v, double def) {
        if (v != def)
            s.run(QStringLiteral("%1*SHADER*%2 SET %3").arg(c, QLatin1String(name)).arg(v, 0, 'g', 12));
    };
    set("Brightness", p.brightness, d.brightness);
    set("Contrast", p.contrast, d.contrast);
    set("Saturation", p.saturation, d.saturation);
    set("Hue", p.hue, d.hue);
    set("Mode", p.mode, d.mode);
}

inline void setBlur(Session &s, const QString &c, int quality, double range)
{
    s.run(c + QStringLiteral("*SHADER SET BUILT_IN*SHADER*FilterBlur"));
    s.run(QStringLiteral("%1*SHADER*Quality SET %2").arg(c).arg(quality));
    s.run(QStringLiteral("%1*SHADER*Range SET %2").arg(c).arg(range, 0, 'g', 12));
}

// An unlit classic material of the colour (r, g, b) exactly, by the measured recipe (PSH§1.1):
// MATERIAL*COLOR SET stores the colour (0603), which is what an unlit material shows
// (render/materials-lighting.md RM§3).
inline void unlitMaterial(Session &s, const QString &c, double r, double g, double b)
{
    s.run(c + QStringLiteral("*MATERIAL CREATE"));
    s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
    s.run(QStringLiteral("%1*MATERIAL*COLOR SET %2 %3 %4").arg(c).arg(r, 0, 'g', 9).arg(g, 0, 'g', 9).arg(b, 0, 'g', 9));
}

// A Rectangle 100 × 100 scaled (sx, sy) with `image` on it; quality PIXEL / LINEAR / MIPMAP.
// LINEAR mapping: the tile of a w × h image is 100 × 100·h/w units — square texels —
// (PB4G§2.1.1, render/textures.md RT§2.2).
inline QString texturedRect(Session &s, const QString &scene, const QString &name, const QString &image, double sx, double sy, const char *quality = "PIXEL",
                            const QString &parent = {})
{
    const QString c = s.rect(scene, name, 100, 100, 0, 0, 0, parent);
    s.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET %2 %3 1").arg(c).arg(sx, 0, 'g', 12).arg(sy, 0, 'g', 12));
    s.run(c + QStringLiteral("*IMAGE SET ") + image);
    s.run(c + QStringLiteral("*TEXTURE*QUALITY SET ") + QLatin1String(quality));
    return c;
}

} // namespace obc::filtertest
