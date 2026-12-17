// Helpers of the Noggi crop tests (render/geometry-plugins.md RP§1.1): a Noggi made by commands
// on a memory store, its box as the scene mirror measures it, and the box of its pixels in a
// 640 × 360 frame of the default camera in units at z = 0 (sub-pixel by the edge coverage).
// No recorded data.
#pragma once

#include "MaskTestUtil.h"

namespace obc::noggicrop {

using masks::Session;

struct Params {
    double width = 100, height = 100, bevel[4] = {10, 10, 10, 10}, stretch = 10;
    int hAlignment = 1, vAlignment = 1;
    bool doCrop = false;
    double cropLeft = -50, cropRight = 50, cropBottom = -50, cropTop = 50;
};

// A white unlit Noggi `n` in a new scene; the scene's location.
inline QString noggiScene(Session &s, bool v4, const Params &p)
{
    const QString sc = s.newScene(v4);
    const QString k = masks::container(s, sc, QStringLiteral("n"));
    s.run(k + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Noggi"));
    auto set = [&](const char *name, double v) { s.run(QStringLiteral("%1*GEOM*%2 SET %3").arg(k, QLatin1String(name)).arg(v, 0, 'g', 12)); };
    set("width", p.width);
    set("height", p.height);
    for (int i = 0; i < 4; ++i)
        set(QStringLiteral("bevel_%1").arg(i).toLatin1().constData(), p.bevel[i]);
    set("stretch", p.stretch);
    set("hAlignment", p.hAlignment);
    set("vAlignment", p.vAlignment);
    set("doCrop", p.doCrop ? 1 : 0);
    set("crop_left", p.cropLeft);
    set("crop_right", p.cropRight);
    set("crop_bottom", p.cropBottom);
    set("crop_top", p.cropTop);
    if (v4) {
        s.run(k + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        s.run(k + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        s.run(k + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 1 1 1"));
    } else {
        s.run(k + QStringLiteral("*MATERIAL CREATE"));
        s.run(k + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
    }
    return sc;
}

inline render::BoundingBox noggiBox(Session &s, const QString &scene)
{
    render::LiveScene &live = s.mirror(scene).live();
    const render::LiveNode *n = live.findByName(QStringLiteral("n"));
    return n ? live.geometryBox(*n) : render::BoundingBox{};
}

// x0, x1, y0, y1 of the pixels (alpha > 0) in units at z = 0; empty when nothing is drawn.
inline QList<double> frameBox(const QImage &img)
{
    const double k = 0.8683 * img.width() / masks::W;
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    bool any = false;
    for (int y = 0; y < img.height(); ++y) {
        int first = -1, last = -1;
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(img.pixel(x, y)) > 0) {
                if (first < 0)
                    first = x;
                last = x;
            }
        if (first < 0)
            continue;
        any = true;
        x0 = std::min(x0, first + 1 - qAlpha(img.pixel(first, y)) / 255.0);
        x1 = std::max(x1, last + qAlpha(img.pixel(last, y)) / 255.0);
    }
    for (int x = 0; x < img.width(); ++x) {
        int first = -1, last = -1;
        for (int y = 0; y < img.height(); ++y)
            if (qAlpha(img.pixel(x, y)) > 0) {
                if (first < 0)
                    first = y;
                last = y;
            }
        if (first < 0)
            continue;
        y0 = std::min(y0, first + 1 - qAlpha(img.pixel(x, first)) / 255.0);
        y1 = std::max(y1, last + qAlpha(img.pixel(x, last)) / 255.0);
    }
    if (!any)
        return {};
    const double cx = img.width() / 2.0, cy = img.height() / 2.0;
    return {(x0 - cx) / k, (x1 - cx) / k, (cy - y1) / k, (cy - y0) / k};
}

} // namespace obc::noggicrop
