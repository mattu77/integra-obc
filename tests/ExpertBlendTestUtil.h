// Helpers of the Expert render mode and depth function tests (render/expert-blending.md XB,
// render/scene-graph.md RG§2.2): unlit rectangles made by commands on a memory store (V3 classic
// material, V4 unlit Phong or lit PBR), the icon's pixel of a 640 × 360 frame (fill + key, 0 0 0 0
// where the key is 0). No recorded data.
#pragma once

#include "MaskTestUtil.h"

#include <array>

namespace obc::xb {

using masks::Session;

struct Rect {
    QString name;
    double w = 100, h = 100;
    double x = 0, y = 0, z = 0;
    std::array<double, 3> rgb{1, 1, 1};
    double alpha = 1;
    enum Material { Unlit, Pbr, Classic } material = Unlit; // Unlit: V3 classic unlit / V4 unlit Phong; Classic: a classic material in V4
};

// The rectangle as a container placed by `place` (masks::container: empty the first root,
// "BOTTOM #h" after #h, "DOWN #h" the first child of #h); its location.
inline QString addRect(Session &s, const QString &scene, bool v4, const Rect &r, const QString &place = {})
{
    const QString c = masks::container(s, scene, r.name, place);
    s.run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
    s.run(QStringLiteral("%1*GEOM*width SET %2").arg(c).arg(r.w));
    s.run(QStringLiteral("%1*GEOM*height SET %2").arg(c).arg(r.h));
    s.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4").arg(c).arg(r.x).arg(r.y).arg(r.z));
    const QString rgb = QStringLiteral("%1 %2 %3").arg(r.rgb[0]).arg(r.rgb[1]).arg(r.rgb[2]);
    if (!v4 || r.material == Rect::Classic) {
        s.run(c + QStringLiteral("*MATERIAL CREATE"));
        s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(c + QStringLiteral("*MATERIAL*DIFFUSE SET ") + rgb + QStringLiteral(" 1"));
        s.run(c + QStringLiteral("*MATERIAL*COLOR SET ") + rgb);
        if (r.alpha != 1)
            s.run(QStringLiteral("%1*MATERIAL*ALPHA SET %2").arg(c).arg(r.alpha * 100));
    } else {
        s.run(c + (r.material == Rect::Pbr ? QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR")
                                           : QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong")));
        if (r.material == Rect::Unlit)
            s.run(c + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        s.run(QStringLiteral("%1*MATERIAL_DEFINITION*BASE_COLOR SET %2 %3").arg(c, rgb).arg(r.alpha));
    }
    return c;
}

// An Expert on `c` with these fields (`#c*EXPERT SET EXPERT*EXPERT`, then each field).
inline void expert(Session &s, const QString &c, const QList<std::pair<QString, QString>> &fields)
{
    s.run(c + QStringLiteral("*EXPERT SET EXPERT*EXPERT"));
    for (const auto &[k, v] : fields)
        s.run(QStringLiteral("%1*EXPERT*%2 SET %3").arg(c, k, v));
}

inline QImage frame(render::OffscreenRenderer &r, Session &s, const QString &scene, int samples = 1)
{
    masks::DrawOptions o;
    o.samples = samples;
    return masks::draw(r, s, scene, o).image;
}

// The icon's bytes at pixel (x, y): fill + key, 0 0 0 0 where the key is 0.
inline std::array<int, 4> iconPixel(const QImage &img, int x, int y)
{
    const QRgb p = img.pixel(x, y);
    if (qAlpha(p) == 0)
        return {0, 0, 0, 0};
    return {qRed(p), qGreen(p), qBlue(p), qAlpha(p)};
}

// The icon pixel of a point (X, Y, 0) of the default camera.
inline std::array<int, 4> iconAt(const QImage &img, double x, double y)
{
    return iconPixel(img, int(std::lround(320 + 0.8683 * x - 0.5)), int(std::lround(180 - 0.8683 * y - 0.5)));
}

inline int maxDiff(const std::array<int, 4> &a, const std::array<int, 4> &b)
{
    int d = 0;
    for (size_t k = 0; k < 4; ++k)
        d = std::max(d, std::abs(a[k] - b[k]));
    return d;
}

inline QString text(const std::array<int, 4> &p)
{
    return QStringLiteral("%1 %2 %3 %4").arg(p[0]).arg(p[1]).arg(p[2]).arg(p[3]);
}

} // namespace obc::xb
