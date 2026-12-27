// The custom plugin pages (plugins/particles.md §6.2): the curve strings (§1.2.4), the layouts of the
// tabbed pages against the loaded classes' descriptors (every parameter placed once, nothing invented),
// and the curve / envelope / ramp editors driven with the mouse and the keyboard.
#include "model/PluginPageLayout.h"
#include "model/PluginParams.h"
#include "pluginhost/PluginHost.h"
#include "props/CurveEditors.h"
#include "render/Plugin.h"

#include <QApplication>
#include <QCheckBox>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <obc/plugin.h>

using namespace obc;
using props::ColorKey;
using props::CurveKey;

Q_DECLARE_METATYPE(QList<obc::props::CurveKey>)
Q_DECLARE_METATYPE(QList<obc::props::ColorKey>)

namespace {

uint32_t kindOf(const QString &id)
{
    const QString k = id.section(u'*', 1, 1);
    if (k == QLatin1String("GEOM"))
        return OBC_KIND_GEOMETRY;
    if (k == QLatin1String("FUNCTION"))
        return OBC_KIND_CONTAINER_FUNCTION;
    if (k == QLatin1String("RENDERER_SHADER"))
        return OBC_KIND_RENDERER_SHADER;
    return 0;
}

} // namespace

class TstPluginPages : public QObject
{
    Q_OBJECT
    QTemporaryDir m_home;

private slots:
    void initTestCase()
    {
        qRegisterMetaType<QList<CurveKey>>();
        qRegisterMetaType<QList<ColorKey>>();
        QVERIFY(m_home.isValid());
        for (const char *v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
            qputenv(v, m_home.filePath(QString::fromLatin1(v)).toUtf8());
        qputenv("OBC_PLUGIN_STATE_DIR", m_home.filePath(QStringLiteral("state")).toUtf8());
        render::pluginHost();
    }

    // §1.2.4: pairs, quotes of a quoted SET ignored, a trailing incomplete group dropped, sorted keys,
    // piecewise linear, constant outside; the canonical text is `%g` with single spaces.
    void curveStrings()
    {
        bool ok = false;
        QList<CurveKey> k = props::parseCurve(QStringLiteral("\"0.0 1.0 0.5 0.25 1.0 0.0\""), &ok);
        QVERIFY(ok);
        QCOMPARE(k.size(), 3);
        QCOMPARE(props::formatCurve(k), QStringLiteral("0 1 0.5 0.25 1 0"));
        QCOMPARE(props::evalCurve(k, 0.25), 0.625);
        QCOMPARE(props::evalCurve(k, -1), 1.0);
        QCOMPARE(props::evalCurve(k, 2), 0.0);
        QCOMPARE(props::parseCurve(QStringLiteral("1 0  0 1 0.5")).size(), 2); // the 0.5 alone is dropped
        QCOMPARE(props::parseCurve(QStringLiteral("1 0 0 1")).first().t, 0.0); // sorted
        props::parseCurve(QStringLiteral("0 x 1 1"), &ok);
        QVERIFY(!ok);
        // The defaults of the descriptors read back unchanged in value.
        QCOMPARE(props::evalCurve(props::parseCurve(QStringLiteral("0.0 0.33 1.0 1.0")), 0.5), 0.665);
    }

    // `t r g b` groups (§1.2.4); the spec's check: "0 1 0 0 1 0 0 1" at ½ → (0.5, 0, 0.5).
    void gradientStrings()
    {
        const QList<ColorKey> k = props::parseGradient(QStringLiteral("0 1 0 0 1 0 0 1"));
        QCOMPARE(k.size(), 2);
        const ColorKey m = props::evalGradient(k, 0.5);
        QCOMPARE(m.r, 0.5);
        QCOMPARE(m.g, 0.0);
        QCOMPARE(m.b, 0.5);
        QCOMPARE(props::formatGradient(props::parseGradient(QStringLiteral("0.0 1.0 1.0 1.0 1.0 1.0 1.0 1.0"))), QStringLiteral("0 1 1 1 1 1 1 1"));
    }

    // Every layout against its class: placed names exist, the tabbed pages place every parameter once,
    // the editors sit on STRING parameters, the rules name RADIO / BOOL controls.
    void layoutsMatchDescriptors_data()
    {
        QTest::addColumn<QString>("id");
        for (const QString &id : props::pageLayoutClasses())
            QTest::newRow(qPrintable(id)) << id;
    }
    void layoutsMatchDescriptors()
    {
        QFETCH(QString, id);
        const props::PageLayout *l = props::pageLayout(id);
        QVERIFY(l);
        const pluginhost::ClassRecord *c = render::pluginHost().findClass(kindOf(id), id.section(u'*', 2));
        QVERIFY2(c, qPrintable(id));
        const QList<plugin::ParamDescriptor> params = plugin::parseDescriptors(c->descriptorText());
        QVERIFY(!params.isEmpty());
        QHash<QString, plugin::ParamDescriptor> byName;
        for (const plugin::ParamDescriptor &d : params)
            byName.insert(d.name, d);
        const QStringList placed = l->placed();
        for (const QString &p : placed)
            QVERIFY2(byName.contains(p), qPrintable(id + u' ' + p));
        if (!l->tabs.isEmpty()) {
            for (const plugin::ParamDescriptor &d : params) {
                if (d.type == plugin::ParamType::Info)
                    continue;
                QVERIFY2(placed.count(d.name) == 1, qPrintable(QStringLiteral("%1 %2 placed %3 times").arg(id, d.name).arg(placed.count(d.name))));
            }
        }
        for (const QString &p : placed) {
            const props::Item *item = l->item(p);
            if (item->widget == props::Widget::Curve || item->widget == props::Widget::Gradient || item->widget == props::Widget::Envelope)
                QVERIFY2(byName[p].type == plugin::ParamType::String, qPrintable(id + u' ' + p));
            if (item->widget == props::Widget::Envelope)
                QVERIFY(byName.contains(item->lower) && byName.contains(item->timeParam));
            if (!item->axes.xSpanParam.isEmpty())
                QVERIFY(byName.contains(item->axes.xSpanParam));
        }
        for (const props::EnableRule &r : l->rules) {
            QVERIFY2(byName.contains(r.param), qPrintable(id + u' ' + r.param));
            QVERIFY2(byName.contains(r.control), qPrintable(id + u' ' + r.control));
            const plugin::ParamType t = byName[r.control].type;
            QVERIFY(t == plugin::ParamType::Radio || t == plugin::ParamType::Bool);
        }
    }

    // The rules grey the modes not chosen: Particle System's Cube / Sphere / Face dimensions, the tile curve.
    void rules()
    {
        const props::PageLayout *l = props::pageLayout(QStringLiteral("BUILT_IN*RENDERER_SHADER*ParticleSystem"));
        QVERIFY(l);
        QHash<QString, QVariant> v{{QStringLiteral("emitter_type"), 0}, {QStringLiteral("tile_linear"), true}};
        auto value = [&](const QString &p) { return v.value(p); };
        QVERIFY(!l->enabled(QStringLiteral("sphere_radius"), value));
        QVERIFY(l->enabled(QStringLiteral("cube_y"), value));
        QVERIFY(!l->enabled(QStringLiteral("tile_curve"), value));
        QVERIFY(l->enabled(QStringLiteral("gravity"), value));
        v[QStringLiteral("emitter_type")] = 2;
        v[QStringLiteral("tile_linear")] = false;
        QVERIFY(!l->enabled(QStringLiteral("cube_y"), value));
        QVERIFY(l->enabled(QStringLiteral("cube_x"), value));
        QVERIFY(l->enabled(QStringLiteral("tile_curve"), value));
    }

    // The curve editor: a click adds a key (one edit), a drag moves it with live edits and one commit at the
    // release, Delete removes it; the ends keep t 0 and 1 and cannot be deleted.
    void curveGraph()
    {
        ui::CurveGraph g;
        g.resize(420, 150);
        g.setTitle(QStringLiteral("Alpha"));
        g.setXSpan(3);
        g.setKeys(0, props::parseCurve(QStringLiteral("0 1 1 0")));
        g.show();
        QVERIFY(QTest::qWaitForWindowExposed(&g));
        QSignalSpy edited(&g, &ui::CurveGraph::edited);
        QSignalSpy editing(&g, &ui::CurveGraph::editing);

        QTest::mouseClick(&g, Qt::LeftButton, {}, g.toPixel(0.5, 0.25).toPoint());
        QCOMPARE(edited.size(), 1);
        QList<CurveKey> k = edited.last().at(1).value<QList<CurveKey>>();
        QCOMPARE(k.size(), 3);
        QVERIFY(std::abs(k[1].t - 0.5) < 0.01 && std::abs(k[1].v - 0.25) < 0.02);
        QCOMPARE(g.selectedKey(), 1);

        // Drag the new key up: live edits, one commit.
        editing.clear();
        QTest::mousePress(&g, Qt::LeftButton, {}, g.toPixel(k[1].t, k[1].v).toPoint());
        QTest::mouseMove(&g, g.toPixel(0.6, 0.5).toPoint());
        QTest::mouseMove(&g, g.toPixel(0.7, 0.75).toPoint());
        QTest::mouseRelease(&g, Qt::LeftButton, {}, g.toPixel(0.7, 0.75).toPoint());
        QVERIFY(editing.size() >= 2);
        QCOMPARE(edited.size(), 2);
        k = edited.last().at(1).value<QList<CurveKey>>();
        QVERIFY(std::abs(k[1].t - 0.7) < 0.01 && std::abs(k[1].v - 0.75) < 0.02);

        // An end moves up and down only.
        QTest::mousePress(&g, Qt::LeftButton, {}, g.toPixel(1, 0).toPoint());
        QTest::mouseMove(&g, g.toPixel(0.8, 0.5).toPoint());
        QTest::mouseRelease(&g, Qt::LeftButton, {}, g.toPixel(0.8, 0.5).toPoint());
        k = edited.last().at(1).value<QList<CurveKey>>();
        QCOMPARE(k.last().t, 1.0);
        QVERIFY(std::abs(k.last().v - 0.5) < 0.02);

        // A click that only selects a key is no edit.
        const qsizetype edits = edited.size();
        QTest::mouseClick(&g, Qt::LeftButton, {}, g.toPixel(k[1].t, k[1].v).toPoint());
        QCOMPARE(edited.size(), edits);
        QCOMPARE(g.selectedKey(), 1);
        g.select(0, 2);

        // Delete: the selected end stays; the middle key goes.
        QTest::keyClick(&g, Qt::Key_Delete);
        QCOMPARE(g.keys(0).size(), 3);
        g.select(0, 1);
        QTest::keyClick(&g, Qt::Key_Delete);
        QCOMPARE(g.keys(0).size(), 2);
        k = edited.last().at(1).value<QList<CurveKey>>();
        QCOMPARE(k.size(), 2);
        QVERIFY(std::abs(k[1].v - 0.5) < 0.02);
        // Mouse values are rounded to 0.001 (short strings).
        QVERIFY(!props::formatCurve(k).contains(QRegularExpression(QStringLiteral("\\.\\d{4}"))));
        // No key outside the ends.
        QVERIFY(!g.addKey(0, 1.5, 0.5));
    }

    // The Wave envelope: free x, upper ≥ 0, lower ≤ 0, Mirror adds and moves the lower key with the upper.
    void envelope()
    {
        ui::EnvelopeEditor env;
        env.resize(480, 210);
        ui::CurveGraph *g = env.graph();
        props::CurveAxes a;
        a.fixedEnds = false;
        a.yPercent = false;
        a.yMin = -100;
        a.yMax = 100;
        g->setAxes(a);
        g->setKeys(0, props::parseCurve(QStringLiteral("1 20 50 100 100 20 150 10")));
        g->setKeys(1, props::parseCurve(QStringLiteral("1 -20 50 -100 100 -20 150 -10")));
        env.mirrorBox()->setChecked(true);
        env.show();
        QVERIFY(QTest::qWaitForWindowExposed(&env));
        QSignalSpy edited(g, &ui::CurveGraph::edited);
        QVERIFY(g->addKey(0, 75, 60));
        QCOMPARE(props::formatCurve(g->keys(0)), QStringLiteral("1 20 50 100 75 60 100 20 150 10"));
        QCOMPARE(props::formatCurve(g->keys(1)), QStringLiteral("1 -20 50 -100 75 -60 100 -20 150 -10"));
        g->select(0, 2);
        g->moveSelected(std::nullopt, 80);
        QCOMPARE(g->keys(1)[2].v, -80.0);
        QCOMPARE(edited.size(), 2);
        // The upper envelope stays above the zero line.
        g->moveSelected(std::nullopt, -30);
        QCOMPARE(g->keys(0)[2].v, 0.0);
        // Without Mirror only the edited envelope changes.
        env.mirrorBox()->setChecked(false);
        g->select(1, 0);
        g->moveSelected(std::nullopt, -50);
        QCOMPARE(g->keys(1)[0].v, -50.0);
        QCOMPARE(g->keys(0)[0].v, 20.0);
    }

    // The colour ramp: a click adds a key with the ramp's colour there, the well sets its colour, Delete
    // removes it, the end keys stay.
    void gradient()
    {
        ui::GradientEditor ge;
        ge.resize(400, ge.sizeHint().height());
        ge.setKeys(props::parseGradient(QStringLiteral("0 1 0 0 1 0 0 1")));
        ge.show();
        QVERIFY(QTest::qWaitForWindowExposed(&ge));
        QSignalSpy edited(&ge, &ui::GradientEditor::edited);
        const QRectF r = ge.rampRect();
        QTest::mouseClick(&ge, Qt::LeftButton, {}, QPointF(r.left() + 0.5 * r.width(), r.center().y()).toPoint());
        QCOMPARE(edited.size(), 1);
        QList<ColorKey> k = edited.last().at(0).value<QList<ColorKey>>();
        QCOMPARE(k.size(), 3);
        QVERIFY(std::abs(k[1].t - 0.5) < 0.01 && std::abs(k[1].r - 0.5) < 0.02 && std::abs(k[1].b - 0.5) < 0.02);
        ge.setSelectedColor(0, 1, 0);
        k = edited.last().at(0).value<QList<ColorKey>>();
        QCOMPARE(k[1].g, 1.0);
        QTest::keyClick(&ge, Qt::Key_Delete);
        QCOMPARE(ge.keys().size(), 2);
        ge.select(0);
        QTest::keyClick(&ge, Qt::Key_Delete); // an end: stays
        QCOMPARE(ge.keys().size(), 2);
        QVERIFY(!ge.addKey(1.0));
    }
};

QTEST_MAIN(TstPluginPages)
#include "tst_plugin_pages.moc"
