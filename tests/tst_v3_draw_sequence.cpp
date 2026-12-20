// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The V3 draw sequence (specs/render/scene-graph.md RG§2, §2.1) [U: user report 2026-12-19]:
// a classic (V3) scene draws its opaque and blended items in ONE sequence sorted far → near,
// equal depths in tree order, so a coplanar opaque item later in the tree covers a blended one
// before it (no "opaque pass first"). The reverse tree order blends; a blended item in front of
// an opaque one gives the same blend in either tree order; a V4 scene keeps its opaque pass
// before the transparent one. Scenes made by commands, frames drawn at 640 × 360, also after
// the playback fast path. Uses only OBC's own data; the frame checks skip when no QRhi backend
// can be created.
#include "SoftMaskTestUtil.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

using namespace obc;
using namespace obc::softmask;

class TstV3DrawSequence : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    // An unlit classic material of colour (r, g, b) and alpha `alpha` % on container c.
    static void colour(Session &s, const QString &c, double r, double g, double b, double alpha = 100)
    {
        s.run(c + QStringLiteral("*MATERIAL CREATE"));
        s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(c + QStringLiteral("*MATERIAL*COLOR SET %1 %2 %3").arg(r).arg(g).arg(b));
        if (alpha < 100)
            s.run(c + QStringLiteral("*MATERIAL*ALPHA SET %1").arg(alpha));
    }

    struct Rect {
        QString name;
        double w, h, z;
        std::array<double, 3> rgb;
        double alpha;
    };

    // `first` before `second` in the tree (TREE CREATE TOP puts a new container first, so the
    // second one is made first).
    static QString pair(Session &s, bool v4, const Rect &first, const Rect &second)
    {
        const QString sc = s.newScene(v4);
        for (const Rect *r : {&second, &first}) {
            const QString c = s.rect(sc, r->name, r->w, r->h, 0, 0, r->z);
            colour(s, c, r->rgb[0], r->rgb[1], r->rgb[2], r->alpha);
        }
        const QString tree = s.run(sc + QStringLiteral("*TREE GET_EX 1 0 0 1"));
        const qsizetype a = tree.indexOf(u' ' + first.name + u' '), b = tree.indexOf(u' ' + second.name + u' ');
        if (a < 0 || b <= a) {
            qWarning("tree order: %s", qPrintable(tree));
            return {};
        }
        return sc;
    }

    // The centre pixel (where both rectangles are), drawn from a full evaluation and again after
    // the playback fast path (which sorts every frame).
    QRgb centre(Session &s, const QString &sc, QRgb *afterUpdate = nullptr)
    {
        if (sc.isEmpty())
            return 0;
        const Frame f = draw(*m_renderer, s, sc);
        if (!f.ok)
            return 0;
        if (afterUpdate) {
            render::EvalOptions eo;
            eo.animate = false;
            eo.camera = s.scene(sc)->currentCamera;
            render::LiveScene &live = s.mirror(sc).live();
            render::EvaluatedScene e = render::SceneEvaluator::evaluate(live, eo);
            *afterUpdate = 0;
            if (render::SceneEvaluator::update(live, eo, e)) {
                render::RenderOptions ro;
                ro.size = {W, H};
                ro.classicSamples = 1;
                ro.keepAlpha = true;
                const render::RenderResult r = m_renderer->render(e, ro);
                if (r.ok)
                    *afterUpdate = r.image.convertToFormat(QImage::Format_RGBA8888).pixel(W / 2, H / 2);
            }
        }
        return f.image.pixel(W / 2, H / 2);
    }

    static QString hex(QRgb p) { return QStringLiteral("%1").arg(p, 8, 16, QLatin1Char('0')); }

    static const Rect white() { return {QStringLiteral("panel"), 400, 300, 0, {1, 1, 1}, 82}; }
    static const Rect red() { return {QStringLiteral("text"), 200, 100, 0, {1, 0, 0}, 100}; }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
    }

    // The user's case: the blended white panel first in the tree, the opaque red one later at the
    // same depth: the red stays pure red (Viz draws it over the panel).
    void coplanarOpaqueLaterWins()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = pair(s, false, white(), red());
        QRgb fast = 0;
        const QRgb p = centre(s, sc, &fast);
        for (const QRgb q : {p, fast}) {
            QVERIFY2(qRed(q) >= 253 && qGreen(q) <= 2 && qBlue(q) <= 2 && qAlpha(q) >= 253, qPrintable(hex(q)));
        }
    }

    // The reverse tree order: the panel is drawn after the red one and blends over it.
    void coplanarBlendedLaterBlends()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        const QString sc = pair(s, false, red(), white());
        QRgb fast = 0;
        const QRgb p = centre(s, sc, &fast);
        const int g = int(std::lround(0.82 * 255));
        for (const QRgb q : {p, fast}) {
            QVERIFY2(qRed(q) >= 253 && std::abs(qGreen(q) - g) <= 3 && std::abs(qBlue(q) - g) <= 3, qPrintable(hex(q)));
        }
    }

    // The measured row (RG§2.2): red at 50 % in front, blue opaque behind — the same blend in
    // either tree order.
    void differentDepthSameBlend()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const Rect front{QStringLiteral("front"), 200, 100, 0, {1, 0, 0}, 50};
        const Rect back{QStringLiteral("back"), 400, 300, -100, {0, 0, 1}, 100};
        Session s, t;
        const QRgb a = centre(s, pair(s, false, front, back));
        const QRgb b = centre(t, pair(t, false, back, front));
        QVERIFY2(a == b, qPrintable(hex(a) + u' ' + hex(b)));
        QVERIFY2(std::abs(qRed(a) - 128) <= 3 && qGreen(a) <= 2 && std::abs(qBlue(a) - 128) <= 3 && qAlpha(a) >= 253, qPrintable(hex(a)));
    }

    // V4 keeps its passes: the blended panel is drawn after the opaque items, whatever the tree.
    void v4Unchanged()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s, t;
        const QRgb a = centre(s, pair(s, true, white(), red()));
        const QRgb b = centre(t, pair(t, true, red(), white()));
        QVERIFY2(a == b, qPrintable(hex(a) + u' ' + hex(b)));
        QVERIFY2(qGreen(a) > 100 && qBlue(a) > 100, qPrintable(hex(a))); // the panel over the red
    }
};

int main(int argc, char **argv)
{
    // Settings, data and the plugin host's state stay in a directory of this run.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.path().toLocal8Bit() + "/config");
    qputenv("XDG_DATA_HOME", home.path().toLocal8Bit() + "/data");
    qputenv("OBC_PLUGIN_STATE_DIR", home.path().toLocal8Bit() + "/state");
    QLoggingCategory::setFilterRules(QStringLiteral("obc.plugin*.info=false"));
    QGuiApplication app(argc, argv);
    TstV3DrawSequence test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_v3_draw_sequence.moc"
