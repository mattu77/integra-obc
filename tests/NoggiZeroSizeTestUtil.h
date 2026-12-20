// Helpers of the Noggi tests with width or height 0 (render/geometry-plugins.md RP§1.2): a
// Noggi made by commands on a memory store with any of its parameters, its box and mesh counts
// as the scene mirror builds them, the box of its pixels. No recorded data.
#pragma once

#include "NoggiCropTestUtil.h"

#include <QMap>

namespace obc::noggizero {

using masks::Session;

struct Built {
    render::BoundingBox box;
    int vertices = 0, primitives = 0;
};

// A white unlit Noggi `n` with `params` (names as stored: width, bevel_0, geomType …; the rest at
// their defaults), scaled by `scale`, in a new scene; the scene's location (`container`: the
// Noggi's).
inline QString noggiScene(Session &s, bool v4, const QMap<QString, double> &params, double scale = 1, QString *container = nullptr)
{
    const QString sc = s.newScene(v4);
    const QString k = masks::container(s, sc, QStringLiteral("n"));
    if (container)
        *container = k;
    s.run(k + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Noggi"));
    for (auto it = params.cbegin(); it != params.cend(); ++it)
        s.run(QStringLiteral("%1*GEOM*%2 SET %3").arg(k, it.key()).arg(it.value(), 0, 'g', 12));
    if (scale != 1)
        s.run(QStringLiteral("%1*TRANSFORMATION*SCALING SET %2 %2 %2").arg(k).arg(scale));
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

inline Built built(Session &s, const QString &scene)
{
    Built b;
    render::LiveScene &live = s.mirror(scene).live();
    const render::LiveNode *n = live.findByName(QStringLiteral("n"));
    if (!n)
        return b;
    b.box = live.geometryBox(*n);
    if (const auto mesh = live.geometryMesh(*n)) {
        b.vertices = mesh->vertexCount();
        b.primitives = mesh->primitiveCount();
    }
    return b;
}

} // namespace obc::noggizero
