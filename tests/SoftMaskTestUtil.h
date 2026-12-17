// Helpers of the SoftMask tests (specs/plugins/shaders.md PSH§2): a session on a memory store,
// classic (V3) scenes made by commands, frames of the interpreter's own scene mirror drawn at
// 640 × 360, and the measured law of PSH§2.2 on the CPU. No recorded data.
#pragma once

#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"
#include "codec/SceneData.h"
#include "native/AssetStore.h"
#include "native/Commands.h"
#include "native/Elements.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/SceneMirror.h"
#include "render/Camera.h"
#include "render/LiveScene.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include <QImage>
#include <QRegularExpression>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <optional>

namespace obc::softmask {

inline const QString kFolder = QStringLiteral("/softmask");
constexpr int W = 640, H = 360;

// The parameters of PSH§2.5 with their defaults; `centre`: the centre in force when a container
// is tracked (fractions of the frame, x from the left, y from the top).
struct Mask {
    double progress = 0, rotation = 0, centerX = 50, centerY = 50, gradientWidth = 5, blank = 0;
    bool keepAspect = true, invert = false, mirror = false;
    std::optional<std::array<double, 2>> centre;
};

// PSH§2.2: the mask factor at pixel (ix, iy) of a w × h frame (x right, y down, pixel centres).
inline double law(const Mask &m, int ix, int iy, double w = W, double h = H)
{
    const double pi = 3.14159265358979323846;
    const double t = std::fmod(m.rotation, 360.0) * pi / 180.0;
    const double nx = std::cos(t), ny = std::sin(t);
    double cx = m.centerX / 100.0 * w, cy = (1.0 - m.centerY / 100.0) * h;
    if (m.centre) {
        cx = (*m.centre)[0] * w;
        cy = (*m.centre)[1] * h;
    }
    cx += m.progress / 100.0 * w * nx;
    cy += m.progress / 100.0 * h * ny;
    double d = (ix + 0.5 - cx) * nx + (iy + 0.5 - cy) * ny;
    if (m.mirror)
        d = -std::abs(d);
    const double e = d + m.blank / 100.0 * w;
    const double g = m.gradientWidth / 100.0 * w;
    double a;
    if (g > 0) {
        const double s = std::clamp(e / g + 1.0, 0.0, 1.0);
        a = s * s * (3.0 - 2.0 * s);
    } else {
        a = e >= 0 ? 1.0 : 0.0;
    }
    return m.invert ? 1.0 - a : a;
}

// A pixel whose alpha changes by more than `lsb` levels within ±`reach` px of the edge distance
// (a hard step, the tip of a mirror band): the rasteriser's and the measured engine's float
// arithmetic may fall on either side there.
inline bool steep(const Mask &m, int ix, int iy, double lsb = 0.75)
{
    const double a = law(m, ix, iy);
    Mask n = m, p = m;
    // A shift of the centre by 0.02 px along the direction.
    const double t = std::fmod(m.rotation, 360.0) * 3.14159265358979323846 / 180.0;
    const std::array<double, 2> c = m.centre ? *m.centre : std::array<double, 2>{m.centerX / 100.0, 1.0 - m.centerY / 100.0};
    n.centre = std::array<double, 2>{c[0] + 0.02 * std::cos(t) / W, c[1] + 0.02 * std::sin(t) / H};
    p.centre = std::array<double, 2>{c[0] - 0.02 * std::cos(t) / W, c[1] - 0.02 * std::sin(t) / H};
    return std::abs(law(n, ix, iy) - a) * 255.0 > lsb || std::abs(law(p, ix, iy) - a) * 255.0 > lsb;
}

struct Frame {
    QImage image; // RGBA8888 as drawn over transparent black: colour premultiplied by the mask
    QStringList approximations;
    bool ok = false;
};

struct Session {
    std::shared_ptr<native::MemoryAssetStore> store = std::make_shared<native::MemoryAssetStore>();
    native::Interpreter in;
    native::ClientContext client;

    Session()
    {
        store->addFolder(kFolder);
        in.setAssetStore(store);
    }
    QString run(const QString &command) { return in.run(command, client).wire(command); }
    // A classic (V3) or V4 scene; its location "#h".
    QString newScene(bool v4 = false)
    {
        const QString s = run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        run(s + QStringLiteral("*RENDERENGINE_VERSION SET ") + (v4 ? QStringLiteral("V4") : QStringLiteral("V3")));
        return s;
    }
    QString container(const QString &scene, const QString &name, const QString &parent = {})
    {
        const QString c = run(scene + (parent.isEmpty() ? QStringLiteral("*TREE CREATE TOP") : QStringLiteral("*TREE CREATE DOWN ") + parent));
        run(c + QStringLiteral("*NAME SET ") + name);
        return c;
    }
    // A w × h Rectangle at (x, y, z); the classic pipeline draws it white without a material.
    QString rect(const QString &scene, const QString &name, double w, double h, double x = 0, double y = 0, double z = 0, const QString &parent = {})
    {
        const QString c = container(scene, name, parent);
        run(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        run(c + QStringLiteral("*GEOM*width SET %1").arg(w));
        run(c + QStringLiteral("*GEOM*height SET %1").arg(h));
        run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4").arg(c).arg(x).arg(y).arg(z));
        return c;
    }
    // The shader at its defaults, then `m` (a second SHADER SET replaces the first, PSH [V]).
    void mask(const QString &c, const Mask &m)
    {
        run(c + QStringLiteral("*SHADER SET BUILT_IN*SHADER*SoftMask"));
        const Mask d;
        auto set = [&](const char *name, double v, double def) {
            if (v != def)
                run(QStringLiteral("%1*SHADER*%2 SET %3").arg(c, QLatin1String(name)).arg(v, 0, 'g', 12));
        };
        set("Progress", m.progress, d.progress);
        set("Rotation", m.rotation, d.rotation);
        set("KeepAspect", m.keepAspect, d.keepAspect);
        set("CenterX", m.centerX, d.centerX);
        set("CenterY", m.centerY, d.centerY);
        set("GradientWidth", m.gradientWidth, d.gradientWidth);
        set("Invert", m.invert, d.invert);
        set("MirrorGradient", m.mirror, d.mirror);
        set("Blank", m.blank, d.blank);
    }
    // An image made here, stored as an image asset; its location for the commands.
    QString addImage(const QString &name, const QImage &picture)
    {
        auto item = native::importImageItem(in.runtime(), picture, name);
        if (!item)
            return {};
        item->id = codec::AssetId::createRandom();
        store->put(*item, kFolder);
        return item->id.toEngineString(true);
    }
    native::Scene *scene(const QString &location) { return in.runtime().scene(location.mid(1).toLongLong()); }
    native::SceneMirror &mirror(const QString &location) { return in.runtime().mirror(*scene(location)); }
    std::optional<codec::AssetItem> save(const QString &scene, const QString &name)
    {
        run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/%3\"").arg(scene, kFolder, name));
        const auto id = store->idOf(kFolder + u'/' + name);
        if (!id || !store->file(*id))
            return std::nullopt;
        return store->file(*id)->item;
    }
    QString load(const codec::AssetItem &item)
    {
        const QString r = run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(item.id.toEngineString(true)));
        return r.contains(u'*') ? r.section(u'*', 1) : r;
    }
    // "#handle" of the container named `name`.
    QString named(const QString &scene, const QString &name)
    {
        const QString tree = run(QStringLiteral("%1*TREE GET_EX 1 0 0 1").arg(scene));
        const QString h = QRegularExpression(QStringLiteral("\\{[\\d/]+ (\\d+) %1 ").arg(QRegularExpression::escape(name))).match(tree).captured(1);
        return h.isEmpty() ? QString() : u'#' + h;
    }
};

// The scene as the interpreter's mirror holds it, drawn at 640 × 360 without antialiasing.
inline Frame draw(render::OffscreenRenderer &renderer, Session &s, const QString &scene, QSize size = {W, H})
{
    Frame f;
    render::EvalOptions eo;
    eo.animate = false;
    eo.camera = s.scene(scene)->currentCamera;
    const render::EvaluatedScene e = render::SceneEvaluator::evaluate(s.mirror(scene).live(), eo);
    f.approximations = e.approximations;
    render::RenderOptions ro;
    ro.size = size;
    ro.classicSamples = 1;
    ro.keepAlpha = true;
    const render::RenderResult r = renderer.render(e, ro);
    f.ok = r.ok;
    if (!r.ok)
        qWarning("render: %s", qPrintable(r.error));
    f.image = r.image.convertToFormat(QImage::Format_RGBA8888);
    return f;
}

// The decoded Data unit of a saved scene and the element of the container named `name`.
inline codec::Element dataOf(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("Data");
    return u ? codec::ElementStream::parse(u->decoded().raw).root : codec::Element();
}
inline const codec::Element *containerNamed(const codec::Element *e, const QString &name)
{
    for (const codec::Element &k : e->children) {
        if (k.id == 0x0300 && native::el::getString(native::el::kid(&k, 0x0317)) == name)
            return &k;
        if (const codec::Element *f = containerNamed(&k, name))
            return f;
    }
    return nullptr;
}

} // namespace obc::softmask
