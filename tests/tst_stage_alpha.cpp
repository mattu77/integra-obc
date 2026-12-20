// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// A classic shader stage that lowers alpha (plugin ABI 1.20, OBC_CLASS_STAGE_ALPHA,
// specs/plugins/sdk/api.md SKA§32; specs/render/scene-graph.md RG§2.1) [I]: a drawing shaded by
// SoftMask goes with the blended items, so a transparent item behind it (later in tree) shows
// through its masked part instead of failing the depth test there. Classic (V3) scenes made by
// commands, frames drawn at 640 × 360; a colour-only filter (FilterColorBalance) stays opaque;
// the playback fast path keeps the same placement. Uses only OBC's own data; the frame checks skip
// when no QRhi backend can be created.
#include "SoftMaskTestUtil.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

using namespace obc;
using namespace obc::softmask;

namespace {

const render::DrawItem *itemWithStage(const render::EvaluatedScene &e, const QString &cls, int *index = nullptr)
{
    for (int i = 0; i < e.items.size(); ++i) {
        const render::DrawItem &it = e.items[i];
        if (it.shader && it.shader->stageClass && it.shader->stageClass->name == cls) {
            if (index)
                *index = i;
            return &it;
        }
    }
    return nullptr;
}

} // namespace

class TstStageAlpha : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    // An unlit classic material of colour (r, g, b) on container c.
    static void colour(Session &s, const QString &c, double r, double g, double b)
    {
        s.run(c + QStringLiteral("*MATERIAL CREATE"));
        s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(c + QStringLiteral("*MATERIAL*COLOR SET %1 %2 %3").arg(r).arg(g).arg(b));
    }

    // The user's case: a red front rectangle at z 0 whose left half SoftMask makes transparent,
    // first in tree; a larger blue one at z −100 with Alpha `backAlpha` %, second in tree.
    static QString pair(Session &s, double backAlpha, QString *front = nullptr, QString *back = nullptr)
    {
        const QString sc = s.newScene();
        // TREE CREATE TOP puts the new container first: the back one is made first.
        const QString b = s.rect(sc, QStringLiteral("back"), 2400, 1400, 0, 0, -100);
        colour(s, b, 0, 0, 1);
        const QString f = s.rect(sc, QStringLiteral("front"), 1600, 900, 0, 0, 0);
        colour(s, f, 1, 0, 0);
        Mask m;
        m.gradientWidth = 2; // right of x = 320 opaque, left of about x = 307 transparent
        s.mask(f, m);
        if (backAlpha < 100) {
            s.run(b + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
            s.run(b + QStringLiteral("*ALPHA*ALPHA SET %1").arg(backAlpha));
        }
        if (front)
            *front = f;
        if (back)
            *back = b;
        return sc;
    }

    static render::EvaluatedScene evaluate(Session &s, const QString &sc)
    {
        render::EvalOptions eo;
        eo.animate = false;
        eo.camera = s.scene(sc)->currentCamera;
        return render::SceneEvaluator::evaluate(s.mirror(sc).live(), eo);
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
    }

    // The tree order of the case: front first, back second.
    void treeOrder()
    {
        Session s;
        const QString sc = pair(s, 70);
        const QString tree = s.run(sc + QStringLiteral("*TREE GET_EX 1 0 0 1"));
        const qsizetype f = tree.indexOf(QStringLiteral(" front ")), b = tree.indexOf(QStringLiteral(" back "));
        QVERIFY2(f >= 0 && b > f, qPrintable(tree));
    }

    // The SoftMask drawing is placed with the blended items; FilterColorBalance and FilterBlur
    // (colour / texel filters) leave an opaque drawing in the opaque pass.
    void placement()
    {
        Session s;
        const QString sc = pair(s, 70);
        int at = -1;
        render::EvaluatedScene e = evaluate(s, sc);
        const render::DrawItem *masked = itemWithStage(e, QStringLiteral("SoftMask"), &at);
        QVERIFY(masked);
        QVERIFY(masked->transparent);
        QVERIFY(at >= e.opaqueCount);

        Session t;
        const QString sc2 = t.newScene();
        const QString c = t.rect(sc2, QStringLiteral("cb"), 1600, 900);
        colour(t, c, 1, 0.5, 0.25);
        t.run(c + QStringLiteral("*SHADER SET BUILT_IN*SHADER*FilterColorBalance"));
        t.run(c + QStringLiteral("*SHADER*Brightness SET 20"));
        const QString d = t.rect(sc2, QStringLiteral("blur"), 400, 300, 0, 0, -50);
        colour(t, d, 0, 1, 0);
        t.run(d + QStringLiteral("*SHADER SET BUILT_IN*SHADER*FilterBlur"));
        e = evaluate(t, sc2);
        for (const char *cls : {"FilterColorBalance", "FilterBlur"}) {
            const render::DrawItem *item = itemWithStage(e, QLatin1String(cls), &at);
            QVERIFY2(item, cls);
            QVERIFY2(!item->transparent, cls);
            QVERIFY2(at < e.opaqueCount, cls);
        }
    }

    // The masked half shows the transparent back rectangle (blue at 70 %), the other half the
    // front; with the back opaque the same, at full alpha.
    void backShowsThrough_data()
    {
        QTest::addColumn<double>("backAlpha");
        QTest::newRow("back alpha 70") << 70.0;
        QTest::newRow("back alpha 100") << 100.0;
    }
    void backShowsThrough()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(double, backAlpha);
        Session s;
        const QString sc = pair(s, backAlpha);
        const Frame f = draw(*m_renderer, s, sc);
        QVERIFY(f.ok);
        const int a = int(std::lround(backAlpha / 100.0 * 255.0));
        for (int y : {40, 180, 320}) {
            for (int x : {20, 150, 280}) {
                const QRgb p = f.image.pixel(x, y); // premultiplied over transparent black
                const QString at = QStringLiteral("(%1, %2): %3").arg(x).arg(y).arg(p, 8, 16, QLatin1Char('0'));
                QVERIFY2(qRed(p) <= 2 && qGreen(p) <= 2, qPrintable(at));
                QVERIFY2(std::abs(qBlue(p) - a) <= 2 && std::abs(qAlpha(p) - a) <= 2, qPrintable(at));
            }
            for (int x : {360, 500, 620}) {
                const QRgb p = f.image.pixel(x, y);
                const QString at = QStringLiteral("(%1, %2): %3").arg(x).arg(y).arg(p, 8, 16, QLatin1Char('0'));
                QVERIFY2(qRed(p) >= 253 && qGreen(p) <= 2 && qBlue(p) <= 2 && qAlpha(p) >= 253, qPrintable(at));
            }
        }
    }

    // The playback fast path (NF§1) recomputes the placement with the stage: unchanged, the
    // SoftMask drawing stays blended and updates in place; with the shader off its transparency
    // class changes, so the caller evaluates again and gets it opaque.
    void fastPath()
    {
        Session s;
        QString front;
        const QString sc = pair(s, 70, &front);
        render::EvalOptions eo;
        eo.animate = false;
        eo.camera = s.scene(sc)->currentCamera;
        render::LiveScene &live = s.mirror(sc).live();
        render::EvaluatedScene e = render::SceneEvaluator::evaluate(live, eo);
        QCOMPARE(e.opaqueCount, 0);
        QVERIFY(render::SceneEvaluator::update(live, eo, e));
        const render::DrawItem *masked = itemWithStage(e, QStringLiteral("SoftMask"));
        QVERIFY(masked && masked->transparent);
        render::LiveNode *n = s.mirror(sc).node(front.mid(1).toLongLong());
        QVERIFY(n);
        n->shaderOn = false;
        QVERIFY(!render::SceneEvaluator::update(live, eo, e));
        e = render::SceneEvaluator::evaluate(live, eo);
        QVERIFY(!itemWithStage(e, QStringLiteral("SoftMask")));
        QCOMPARE(e.opaqueCount, 1); // the front, opaque again; the back at 70 % stays blended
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
    TstStageAlpha test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_stage_alpha.moc"
