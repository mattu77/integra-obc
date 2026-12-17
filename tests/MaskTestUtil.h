// Helpers of the mask tests (Mask Source / Mask Target, the V4 Masking built-in): scenes made by
// commands on a memory store (SoftMaskTestUtil.h's session), frames of the interpreter's own
// scene mirror at 640 × 360 with the default camera, the rule of the layers evaluated on the CPU.
// No recorded data.
#pragma once

#include "SoftMaskTestUtil.h"

#include "native/V4Scene.h"

#include <QColor>
#include <QImage>

namespace obc::masks {

using softmask::Session;
constexpr int W = 640, H = 360;

struct DrawOptions {
    QSize size{W, H};
    int samples = 1;      // per pixel, V3 and V4 alike
    bool editor = false;  // a scene editor's view (Force Visible, the selection)
    QStringList selected; // container locations ("#h") selected in that view
    bool readback = true;
};

struct Frame {
    QImage image; // RGBA8888, premultiplied, over transparent black
    render::EvaluatedScene scene;
    render::RenderResult result;
};

inline render::EvaluatedScene evaluate(Session &s, const QString &scene, const DrawOptions &o = {})
{
    render::EvalOptions eo;
    eo.animate = false;
    eo.camera = s.scene(scene)->currentCamera;
    native::SceneMirror &m = s.mirror(scene);
    render::LiveScene &live = m.live();
    eo.v4 = native::v4Settings(*s.scene(scene)); // the scene's settings as the interpreter holds them now
    eo.v4->ssr = false; // one still frame
    eo.editor = o.editor;
    for (const QString &c : o.selected)
        if (const render::LiveNode *n = m.node(c.mid(1).toLongLong()))
            eo.selectedNodes.append(n);
    return render::SceneEvaluator::evaluate(live, eo);
}

inline Frame draw(render::OffscreenRenderer &renderer, Session &s, const QString &scene, const DrawOptions &o = {})
{
    Frame f;
    f.scene = evaluate(s, scene, o);
    render::RenderOptions ro;
    ro.size = o.size;
    ro.samples = o.samples;
    ro.keepAlpha = true;
    ro.readback = o.readback;
    f.result = renderer.render(f.scene, ro);
    if (!f.result.ok)
        qWarning("render: %s", qPrintable(f.result.error));
    f.image = f.result.image.convertToFormat(QImage::Format_RGBA8888);
    return f;
}

// The pixel of a point (X, Y, 0) in a 640 × 360 frame of the default camera.
inline QPoint pixelOf(double x, double y, QSize size = {W, H})
{
    const double k = 0.8683 * size.width() / W;
    return QPoint(int(std::floor(size.width() / 2.0 + k * x)), int(std::floor(size.height() / 2.0 - k * y)));
}

// A container named `name`: the first root, or placed by `place` = "BOTTOM #h" (the next sibling
// after #h) / "DOWN #h" (the first child of #h).
inline QString container(Session &s, const QString &scene, const QString &name, const QString &place = {})
{
    const QString c = s.run(scene + QStringLiteral("*TREE CREATE ") + (place.isEmpty() ? QStringLiteral("TOP") : place));
    s.run(c + QStringLiteral("*NAME SET ") + name);
    return c;
}

// An unlit w × h rectangle of one colour at (x, y, z): a classic material in a V3 scene, a Phong
// material definition in a V4 one.
inline QString colourRect(Session &s, const QString &scene, bool v4, const QString &name, double w, double h, double x, double y, double z,
                          const QColor &c, const QString &place = {})
{
    const QString k = container(s, scene, name, place);
    s.run(k + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
    s.run(k + QStringLiteral("*GEOM*width SET %1").arg(w));
    s.run(k + QStringLiteral("*GEOM*height SET %1").arg(h));
    s.run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4").arg(k).arg(x).arg(y).arg(z));
    if (v4) {
        s.run(k + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        s.run(k + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        s.run(QStringLiteral("%1*MATERIAL_DEFINITION*BASE_COLOR SET %2 %3 %4 %5").arg(k).arg(c.redF()).arg(c.greenF()).arg(c.blueF()).arg(c.alphaF()));
    } else {
        s.run(k + QStringLiteral("*MATERIAL CREATE"));
        s.run(k + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(QStringLiteral("%1*MATERIAL*DIFFUSE SET %2 %3 %4 1").arg(k).arg(c.redF()).arg(c.greenF()).arg(c.blueF()));
        s.run(QStringLiteral("%1*MATERIAL*COLOR SET %2 %3 %4").arg(k).arg(c.redF()).arg(c.greenF()).arg(c.blueF()));
        if (c.alphaF() < 1)
            s.run(QStringLiteral("%1*MATERIAL*ALPHA SET %2").arg(k).arg(c.alphaF() * 100.0, 0, 'g', 9));
    }
    return k;
}

// The alpha of the item's material: MATERIAL*ALPHA in % (V3), the base colour's alpha (V4).
inline void setAlpha(Session &s, const QString &k, bool v4, const QColor &c, double alpha)
{
    if (v4)
        s.run(QStringLiteral("%1*MATERIAL_DEFINITION*BASE_COLOR SET %2 %3 %4 %5").arg(k).arg(c.redF()).arg(c.greenF()).arg(c.blueF()).arg(alpha, 0, 'g', 9));
    else
        s.run(QStringLiteral("%1*MATERIAL*ALPHA SET %2").arg(k).arg(alpha * 100.0, 0, 'g', 9));
}

// The rule of the layers: a target on the layers `target` is drawn at a sample where the
// layers `covered` are covered by sources, with the scene's inverted layers `inverted`, iff
// every plain layer of the target is uncovered and every inverted one covered.
inline bool visible(unsigned covered, unsigned target, unsigned inverted)
{
    return (covered & target) == (inverted & target);
}

inline unsigned layerBits(const QString &set)
{
    unsigned bits = 0;
    for (const QString &t : set.split(u' ', Qt::SkipEmptyParts))
        bits |= 1u << (t.toInt() - 1);
    return bits;
}

} // namespace obc::masks
