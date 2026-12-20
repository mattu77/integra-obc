// V4 text, milestones M8 and the rest of M4 (specs/render/text-v4.md TV§7.1, §7.2, §8, §11
// items 15 and 20, §14.1 A and H): the font effects of a face — Bold, Scale, Shear, Offset —
// by command, in the stored keys, in the layout's ink, in the triangles of the Geometry method
// and the quads of the Sharp method, and in rendered frames; "Draw as Texture" of the Sharp
// method with its level of detail and blur; the Cubic texture coordinates of the Geometry
// method. Synthetic scenes on a memory store; the only font is the free DejaVu Sans.
//
// OBC_TV_GRAB_DIR=<dir> saves pictures of each part there.
#include "TextV4TestUtil.h"

#include "render/OffscreenText.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"
#include "render/SharpText.h"

#include <QDir>
#include <QPainter>

using namespace obc;
using namespace obc::tv4;
using namespace obc::render;
using obc::native::v4text::table;

class TstTextV4Effects : public QObject
{
    Q_OBJECT

    std::unique_ptr<OffscreenRenderer> m_renderer;
    QString m_rendererError;
    std::shared_ptr<Font> m_font;
    double m_s = 0; // object units per font unit at font size 600
    GlyphInfo m_h;  // the glyph of `H`

    struct Frame {
        QImage image;
        EvaluatedScene scene;
    };
    Frame frame(Session &s, const QString &scene, QSize size = {640, 360})
    {
        Frame f;
        EvalOptions eo;
        eo.animate = false;
        f.scene = SceneEvaluator::evaluate(s.live(scene), eo);
        RenderOptions ro;
        ro.size = size;
        const RenderResult r = m_renderer->render(f.scene, ro);
        if (!r.ok)
            qWarning("render: %s", qPrintable(r.error));
        f.image = r.image;
        return f;
    }
    static QString face(Session &s) { return addFace(*s.store, "DejaVu Sans", dejaVuPath()); }
    static QString put(Session &s, const QString &scene, const QString &name, const QString &string, const QString &faceId, int size, bool sharp,
                       double x = 0, double y = 0, double scale = 1)
    {
        const QString c = s.text(scene, name, string, faceId);
        s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL"));
        s.run(c + QStringLiteral("*GEOM*EDITOR*FONT_SIZE SET %1").arg(size));
        s.run(c + QStringLiteral("*GEOM*RENDERING*METHOD SET ") + (sharp ? QStringLiteral("RAZOR") : QStringLiteral("GEOMETRY")));
        s.run(c + QStringLiteral("*TRANSFORMATION*POSITION SET %1 %2 0").arg(x).arg(y));
        s.run(c + QStringLiteral("*TRANSFORMATION*SCALING SET %1 %1 1").arg(scale));
        return c;
    }
    static const DrawItem *itemOf(const EvaluatedScene &e, const QString &path)
    {
        for (const DrawItem &i : e.items)
            if (i.path == path)
                return &i;
        return nullptr;
    }
    static const Element *tableOf(Session &s, const QString &scene, const QString &name)
    {
        for (native::Container *k : s.in.runtime().preorder(*s.scene(scene)))
            if (getString(kid(&k->get().el, 0x0317)) == name)
                return table(native::model::geometryObject(const_cast<Element *>(&k->get().el)));
        return nullptr;
    }
    // The pixels of a frame with an alpha above `level`, as a rectangle.
    static QRect drawn(const QImage &image, int level = 127)
    {
        QRect r;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qAlpha(image.pixel(x, y)) > level)
                    r = r.isNull() ? QRect(x, y, 1, 1) : r.united(QRect(x, y, 1, 1));
        return r;
    }
    static double meanDifference(const QImage &a, const QImage &b)
    {
        if (a.size() != b.size() || a.isNull())
            return 255;
        double sum = 0;
        for (int y = 0; y < a.height(); ++y) {
            const uchar *p = a.constScanLine(y), *q = b.constScanLine(y);
            for (int x = 0; x < a.width() * 4; ++x)
                sum += std::abs(int(p[x]) - int(q[x]));
        }
        return sum / (double(a.width()) * a.height() * 4);
    }
    // Pixels whose alpha is neither none nor full: the soft part of the edges.
    static int softPixels(const QImage &image)
    {
        int n = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const int a = qAlpha(image.pixel(x, y));
                n += a > 8 && a < 247;
            }
        return n;
    }
    static int largestAlpha(const QImage &image)
    {
        int a = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                a = std::max(a, qAlpha(image.pixel(x, y)));
        return a;
    }
    static void save(const QImage &image, const char *name)
    {
        const QString dir = qEnvironmentVariable("OBC_TV_GRAB_DIR");
        if (dir.isEmpty())
            return;
        QImage shown(image.size(), QImage::Format_RGB32); // over a dark ground: white text shows
        shown.fill(qRgb(38, 40, 48));
        QPainter(&shown).drawImage(0, 0, image);
        QVERIFY(shown.save(dir + u'/' + QLatin1String(name) + QStringLiteral(".png")));
    }
    // The extent of the vertices of character `ch` in a text's triangles.
    static BoundingBox extent(const TextGeometry &t, int ch)
    {
        BoundingBox b;
        for (qsizetype v = 0; v < t.mesh.vertices.size(); ++v)
            if (t.vertexChar[v] == ch)
                b.add(t.mesh.vertices[v].px, t.mesh.vertices[v].py, 0);
        return b;
    }
    static BoundingBox extent(const SharpMesh &m, int ch)
    {
        BoundingBox b;
        for (qsizetype v = 0; v < m.vertices.size(); ++v)
            if (m.vertexChar[v] == ch)
                b.add(m.vertices[v].px, m.vertices[v].py, 0);
        return b;
    }
    TextLayoutOptions withEffect(const QString &text, const V4FontEffect &fx) const
    {
        TextLayoutOptions o = options(m_font, text);
        o.v4TabMode = 3;
        if (!fx.neutral())
            o.v4Effects.append({nullptr, fx});
        return o;
    }

private slots:
    void initTestCase()
    {
        if (dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        m_font = dejaVuFont();
        QVERIFY(m_font);
        m_s = 60.0 / m_font->unitsPerEm();
        m_h = m_font->glyph(m_font->glyphIndex(U'H'));
        QVERIFY(m_h.hasOutline && m_h.yMin == 0);
        m_renderer = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &m_rendererError);
        qInfo("renderer: %s", m_renderer ? qPrintable(m_renderer->backendName() + QStringLiteral(" / ") + m_renderer->deviceName()) : qPrintable(m_rendererError));
    }

    // ---- TV§8, §14.1 A: the commands and the stored record ---------------------------------------

    void fontEffectCommands()
    {
        Session s;
        const QString f = face(s);
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("H"), f);
        const QString g = c + QStringLiteral("*GEOM*");
        // Fresh [V]: BOLD `0 0`, SCALE `1 1`; the two keys are empty lists.
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0 0"));
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*SCALE GET 0")), QStringLiteral("1 1"));
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*SHEAR GET 0")), QStringLiteral("0 0"));
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*OFFSET GET 0")), QStringLiteral("0 0"));
        const auto blobs = [&](quint32 key) {
            QList<QByteArray> out;
            const Element *v = tableValue(tableOf(s, sc, QStringLiteral("t")), key);
            if (const Element *items = v ? v->path({0x2003, 0x2005}) : nullptr)
                for (const Element &e : items->children)
                    out.append(e.hasBlob ? e.blob : e.payload());
            return out;
        };
        const auto count = [&](quint32 key) {
            const Element *v = tableValue(tableOf(s, sc, QStringLiteral("t")), key);
            const Element *n = v ? v->path({0x2003, 0x2004}) : nullptr;
            return n ? getU32(n, 99) : 99u;
        };
        QVERIFY(blobs(0x5201).isEmpty() && blobs(0x5202).isEmpty());
        QCOMPARE(count(0x5201), 0u);
        // [V]: the form without the `/` is `invalid command`; a face the text does not have `internal error`.
        QVERIFY(s.run(g + QStringLiteral("FONT_EFFECT*0*BOLD GET 0")).contains(QLatin1String("invalid command GET")));
        QVERIFY(s.run(g + QStringLiteral("FONT_EFFECT*BOLD GET 0")).contains(QLatin1String("invalid command GET")));
        QVERIFY(s.run(g + QStringLiteral("FONT_EFFECT*/0*WIDE GET 0")).contains(QLatin1String("invalid command GET")));
        QVERIFY(s.run(g + QStringLiteral("FONT_EFFECT*/1*BOLD GET 1")).contains(QLatin1String("internal error")));
        QVERIFY(s.run(g + QStringLiteral("FONT_EFFECT*/0*BOLD SET 0.1 0 3")).contains(QLatin1String("internal error")));
        QVERIFY(blobs(0x5202).isEmpty()); // nothing stored by a refused SET
        // SET `<x> <y> <face index>` replies empty; the first one writes both keys [V 14.1 H]:
        // one 2-byte entry with the face index, one blob of eight floats under a count of 8.
        QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/0*BOLD SET 0.1 0.05 0")), QString());
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0.1 0.05"));
        QCOMPARE(blobs(0x5201), QList<QByteArray>{hex("00 00")});
        QCOMPARE(count(0x5201), 1u);
        QCOMPARE(count(0x5202), 8u);
        QCOMPARE(int(blobs(0x5202).size()), 1);
        const auto floats = [&] {
            QList<float> v(8);
            std::memcpy(v.data(), blobs(0x5202).constFirst().constData(), 32);
            return v;
        };
        QCOMPARE(floats(), (QList<float>{0.1f, 0.05f, 1, 0, 0, 1, 0, 0}));
        // The order in the record: bold x, bold y, scale x, shear x, shear y, scale y, offset x, offset y.
        QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/0*SCALE SET 1.5 2 0")), QString());
        QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/0*SHEAR SET 0.3 0.25 0")), QString());
        QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/0*OFFSET SET 0.5 -0.25 0")), QString());
        QCOMPARE(floats(), (QList<float>{0.1f, 0.05f, 1.5f, 0.3f, 0.25f, 2, 0.5f, -0.25f}));
        QCOMPARE(int(blobs(0x5202).size()), 1);
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*SCALE GET 0")), QStringLiteral("1.5 2"));
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*SHEAR GET 0")), QStringLiteral("0.3 0.25"));
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*OFFSET GET 0")), QStringLiteral("0.5 -0.25"));
        // Arguments: two numbers and the face.
        QVERIFY(!s.run(g + QStringLiteral("FONT_EFFECT*/0*BOLD SET 1")).isEmpty());
        QVERIFY(!s.run(g + QStringLiteral("FONT_EFFECT*/0*BOLD SET a b 0")).isEmpty());
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*BOLD GET 0")), QStringLiteral("0.1 0.05"));
        // The same under FUSION_TEXT (TV§3).
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*FUSION_TEXT*FONT_EFFECT*/0*SCALE GET 0")), QStringLiteral("1.5 2"));
        // The renderer has it, and a save and a load keep it.
        const LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        QCOMPARE(int(n->geometry.v4Effects.size()), 1);
        QCOMPARE(n->geometry.v4Effects[0].ref, n->geometry.fontRef);
        QCOMPARE(n->geometry.v4Effects[0].fx.scaleY, 2.0);
        QVERIFY(!n->geometry.v4UndrawnEffects);
        const auto saved = s.save(sc, QStringLiteral("effects"));
        QVERIFY(saved);
        Session again(s.store);
        const QString loaded = again.load(*saved);
        const QString k = again.handleOf(loaded, QStringLiteral("t"));
        QCOMPARE(again.payload(k + QStringLiteral("*GEOM*FONT_EFFECT*/0*SHEAR GET 0")), QStringLiteral("0.3 0.25"));
        QCOMPARE(int(again.node(loaded, QStringLiteral("t"))->geometry.v4Effects.size()), 1);
        // Back to the neutral values: the record stays, nothing special is drawn.
        for (const char *reset : {"BOLD SET 0 0 0", "SCALE SET 1 1 0", "SHEAR SET 0 0 0", "OFFSET SET 0 0 0"})
            QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/0*") + QLatin1String(reset)), QString());
        QCOMPARE(floats(), (QList<float>{0, 0, 1, 0, 0, 1, 0, 0}));
        QVERIFY(s.node(sc, QStringLiteral("t"))->geometry.v4Effects.isEmpty());
        // A text without a face has no face 0.
        const QString bare = s.text(sc, QStringLiteral("u"), QStringLiteral("H"));
        QVERIFY(s.run(bare + QStringLiteral("*GEOM*FONT_EFFECT*/0*BOLD GET 0")).contains(QLatin1String("internal error")));
        // Variable fonts (TV§14.1 A [V]): the lists of a text without variation axes are empty.
        QCOMPARE(s.run(g + QStringLiteral("VARIABLE*AXES LIST")), QString());
        QCOMPARE(s.run(g + QStringLiteral("VARIABLE*COORDINATES LIST")), QString());
        // Not implemented (no reply form in the spec): as before.
        QVERIFY(s.run(g + QStringLiteral("DEBUG*DATA GET")).contains(QLatin1String("invalid command GET")));
        QVERIFY(s.run(g + QStringLiteral("FONT_FACE CREATE_INSTANCE 0 x")).contains(QLatin1String("invalid command")));
        QVERIFY(!s.run(g + QStringLiteral("VARIABLE*0*wght GET")).isEmpty());
    }

    // ---- TV§14.1 H: the measured rules, in the ink, the triangles and the quads -----------------

    void fontEffectRules_data()
    {
        QTest::addColumn<QList<double>>("effect"); // in the stored order
        QTest::addColumn<QList<double>>("ink");    // x min, x max, y min, y max in font units of the H: factors of (xMin, xMax, yMax, em)
        // Each expected edge = a · xMin + b · xMax + c · yMax + d · em.
        QTest::newRow("bold x 0.1") << QList<double>{0.1, 0, 1, 0, 0, 1, 0, 0} << QList<double>{1, 0, 0, 0, /**/ 0, 1, 0, 0.1, /**/ 0, 0, 0, 0, /**/ 0, 0, 1, 0};
        QTest::newRow("bold y 0.1") << QList<double>{0, 0.1, 1, 0, 0, 1, 0, 0} << QList<double>{1, 0, 0, 0, /**/ 0, 1, 0, 0, /**/ 0, 0, 0, 0, /**/ 0, 0, 1, 0.1};
        QTest::newRow("offset 0.5 0.25") << QList<double>{0, 0, 1, 0, 0, 1, 0.5, 0.25}
                                         << QList<double>{1, 0, 0, 0.5, /**/ 0, 1, 0, 0.5, /**/ 0, 0, 0, 0.25, /**/ 0, 0, 1, 0.25};
        QTest::newRow("scale 1.5 2") << QList<double>{0, 0, 1.5, 0, 0, 2, 0, 0} << QList<double>{1.5, 0, 0, 0, /**/ 0, 1.5, 0, 0, /**/ 0, 0, 0, 0, /**/ 0, 0, 2, 0};
        // x' = x + 0.3 · y: the left edge stays at the foot, the right edge leans out at the top.
        QTest::newRow("shear x 0.3") << QList<double>{0, 0, 1, 0.3, 0, 1, 0, 0} << QList<double>{1, 0, 0, 0, /**/ 0, 1, 0.3, 0, /**/ 0, 0, 0, 0, /**/ 0, 0, 1, 0};
        // y' = y + 0.3 · x.
        QTest::newRow("shear y 0.3") << QList<double>{0, 0, 1, 0, 0.3, 1, 0, 0} << QList<double>{1, 0, 0, 0, /**/ 0, 1, 0, 0, /**/ 0.3, 0, 0, 0, /**/ 0, 0.3, 1, 0};
        QTest::newRow("bold x -0.02") << QList<double>{-0.02, 0, 1, 0, 0, 1, 0, 0} << QList<double>{1, 0, 0, 0, /**/ 0, 1, 0, -0.02, /**/ 0, 0, 0, 0, /**/ 0, 0, 1, 0};
    }

    void fontEffectRules()
    {
        QFETCH(QList<double>, effect);
        QFETCH(QList<double>, ink);
        const V4FontEffect fx{effect[0], effect[1], effect[2], effect[3], effect[4], effect[5], effect[6], effect[7]};
        const double upem = m_font->unitsPerEm();
        const auto edge = [&](int i) { return (ink[4 * i] * m_h.xMin + ink[4 * i + 1] * m_h.xMax + ink[4 * i + 2] * m_h.yMax + ink[4 * i + 3] * upem) * m_s; };
        const double x0 = edge(0), x1 = edge(1), y0 = edge(2), y1 = edge(3);
        const auto plain = buildText(withEffect(QStringLiteral("HH"), {}));
        const auto text = buildText(withEffect(QStringLiteral("HH"), fx));
        QVERIFY(plain && text);
        // The advance, the pens and the typographic box do not change [V: bold and scale; the others OBC's rule].
        QCOMPARE(text->chars[1].x, plain->chars[1].x);
        QCOMPARE(text->chars[0].advance, plain->chars[0].advance);
        QVERIFY(text->box.min == plain->box.min && text->box.max == plain->box.max);
        QCOMPARE(text->glyphs[0].x, plain->glyphs[0].x);
        QCOMPARE(text->glyphs[0].fx, 0);
        QCOMPARE(plain->glyphs[0].fx, -1);
        const double px = text->chars[0].x, py = text->chars[0].y;
        // The ink box of the character (what the GEOMETRIC box is made of).
        const BoundingBox &box = text->chars[0].ink;
        QVERIFY2(near(box.min[0], x0, 1e-6) && near(box.max[0], x1, 1e-6) && near(box.min[1], y0, 1e-6) && near(box.max[1], y1, 1e-6),
                 qPrintable(QStringLiteral("%1 %2 %3 %4 / %5 %6 %7 %8").arg(box.min[0]).arg(box.max[0]).arg(box.min[1]).arg(box.max[1]).arg(x0).arg(x1).arg(y0).arg(y1)));
        TextLayoutOptions geometric = withEffect(QStringLiteral("H"), fx);
        geometric.v4BoxType = 1;
        const BoundingBox gb = measureTextBox(geometric);
        QVERIFY(near(gb.min[0], px + x0, 1e-6) && near(gb.max[0], px + x1, 1e-6) && near(gb.max[1], py + y1, 1e-6));
        // The Geometry method: the triangles of the first H.
        const BoundingBox tri = extent(*text, 0);
        QVERIFY2(near(tri.min[0], px + x0, 0.01) && near(tri.max[0], px + x1, 0.01) && near(tri.min[1], py + y0, 0.01) && near(tri.max[1], py + y1, 0.01),
                 qPrintable(QStringLiteral("%1 %2 %3 %4 / %5 %6 %7 %8").arg(tri.min[0] - px).arg(tri.max[0] - px).arg(tri.min[1] - py).arg(tri.max[1] - py).arg(x0).arg(x1).arg(y0).arg(y1)));
        // Seen from +z like every glyph.
        for (qsizetype v = 0; v + 2 < text->mesh.vertices.size(); v += 3) {
            const MeshVertex &a = text->mesh.vertices[v], &b = text->mesh.vertices[v + 1], &c = text->mesh.vertices[v + 2];
            QVERIFY((double(b.px) - a.px) * (double(c.py) - a.py) - (double(c.px) - a.px) * (double(b.py) - a.py) >= 0);
        }
        // The Sharp method: the quad of the first H covers the same box, and the coverage of
        // its record is the outline's.
        bool complete = false;
        const SharpMesh quads = sharpQuads(*text, &complete);
        QVERIFY(complete);
        QCOMPARE(quads.quadCount(), 2);
        const BoundingBox quad = extent(quads, 0);
        QVERIFY2(near(quad.min[0], px + x0, 0.01) && near(quad.max[0], px + x1, 0.01) && near(quad.min[1], py + y0, 0.01) && near(quad.max[1], py + y1, 0.01),
                 qPrintable(QStringLiteral("%1 %2 %3 %4").arg(quad.min[0] - px).arg(quad.max[0] - px).arg(quad.min[1] - py).arg(quad.max[1] - py)));
        const SharpVertex &v0 = quads.vertices[0];
        const quint32 location = quint32(v0.row) * quint32(SharpGlyphs::Width) + quint32(v0.column);
        const quint32 plainLocation = SharpGlyphs::instance().glyph(*m_font, m_font->glyphIndex(U'H'));
        QCOMPARE(location != plainLocation, fx.bold());
        // The axes of the quad: one em along x and along y through scale and shear.
        QVERIFY(near(v0.exX, 60 * fx.scaleX, 1e-4) && near(v0.exY, 60 * fx.shearY, 1e-4) && near(v0.eyX, 60 * fx.shearX, 1e-4) && near(v0.eyY, 60 * fx.scaleY, 1e-4));
        if (fx.bold()) {
            // Inside the left stem as before; the right stem's outer edge moved by the amount.
            const double emRight = m_h.xMax / upem, mid = 0.25 * m_h.yMax / upem, tiny = 1e-3;
            const auto cover = [&](double x, double y) { return SharpGlyphs::instance().coverage(location, x, y, tiny, 0, 0, tiny); };
            QVERIFY(cover(m_h.xMin / upem + 0.02, mid) > 0.99);
            QVERIFY(cover(m_h.xMin / upem - 0.01, mid) < 0.01);
            QVERIFY(cover(emRight + fx.boldX - 0.005, mid + (fx.boldY > 0 ? 0 : 0)) > 0.99);
            QVERIFY(cover(emRight + fx.boldX + 0.005, mid) < 0.01);
            const double top = m_h.yMax / upem + fx.boldY;
            QVERIFY(cover(m_h.xMin / upem + 0.02, top - 0.005) > 0.99);
            QVERIFY(cover(m_h.xMin / upem + 0.02, top + 0.005) < 0.01);
        }
    }

    // A round glyph under Bold: every edge of its box but the left and the bottom moves, the
    // counter (the hole of an `O`) shrinks, and the triangles cover what the Sharp record covers.
    void boldOutline()
    {
        const quint32 o = m_font->glyphIndex(U'O');
        const GlyphInfo info = m_font->glyph(o);
        const double upem = m_font->unitsPerEm(), bx = 0.08 * upem, by = 0.04 * upem;
        const QPainterPath plain = m_font->outline(o), bold = m_font->boldOutline(o, bx, by);
        QCOMPARE(bold.elementCount(), plain.elementCount());
        const QRectF pb = plain.controlPointRect(), bb = bold.controlPointRect();
        QVERIFY(near(bb.left(), pb.left(), 0.5) && near(bb.top(), pb.top(), 0.5));
        QVERIFY(near(bb.right(), pb.right() + bx, 0.5) && near(bb.bottom(), pb.bottom() + by, 0.5));
        // The centre of the O is still a hole; a point just inside the old inner edge is ink now.
        QPainterPath filled = bold;
        filled.setFillRule(Qt::WindingFill);
        const QPointF centre((info.xMin + info.xMax + bx) / 2.0, (info.yMin + info.yMax + by) / 2.0);
        QVERIFY(!filled.contains(centre));
        const auto mesh = m_font->boldMesh(o, bx, by);
        QVERIFY(mesh->triangles.size() > 30);
        double area = 0;
        for (qsizetype i = 0; i + 2 < mesh->triangles.size(); i += 3) {
            const auto p = [&](quint32 k) { return QPointF(mesh->xy[2 * k], mesh->xy[2 * k + 1]); };
            const QPointF a = p(mesh->triangles[i]), b = p(mesh->triangles[i + 1]), c = p(mesh->triangles[i + 2]);
            area += std::abs((b.x() - a.x()) * (c.y() - a.y()) - (c.x() - a.x()) * (b.y() - a.y())) / 2;
        }
        const auto plainMesh = m_font->mesh(o);
        double plainArea = 0;
        for (qsizetype i = 0; i + 2 < plainMesh->triangles.size(); i += 3) {
            const auto p = [&](quint32 k) { return QPointF(plainMesh->xy[2 * k], plainMesh->xy[2 * k + 1]); };
            const QPointF a = p(plainMesh->triangles[i]), b = p(plainMesh->triangles[i + 1]), c = p(plainMesh->triangles[i + 2]);
            plainArea += std::abs((b.x() - a.x()) * (c.y() - a.y()) - (c.x() - a.x()) * (b.y() - a.y())) / 2;
        }
        QVERIFY2(area > plainArea * 1.2, qPrintable(QStringLiteral("%1 %2").arg(area).arg(plainArea)));
        // The same shape in the curve store: its coverage over the box against the triangles' area.
        const quint32 location = SharpGlyphs::instance().boldGlyph(*m_font, o, bx, by);
        QVERIFY(location);
        const std::array<float, 4> box = SharpGlyphs::instance().box(location);
        QVERIFY(near(box[0], bb.left() / upem, 1e-3) && near(box[2], bb.right() / upem, 1e-3));
        double covered = 0;
        const int N = 64;
        const double dx = (double(box[2]) - box[0]) / N, dy = (double(box[3]) - box[1]) / N;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                covered += SharpGlyphs::instance().coverage(location, box[0] + (x + 0.5) * dx, box[1] + (y + 0.5) * dy, dx, 0, 0, dy) * dx * dy;
        QVERIFY2(near(covered * upem * upem, area, 0.02 * area), qPrintable(QStringLiteral("%1 %2").arg(covered * upem * upem).arg(area)));
        // No amount: the glyph itself.
        QCOMPARE(SharpGlyphs::instance().boldGlyph(*m_font, o, 0, 0), SharpGlyphs::instance().glyph(*m_font, o));
    }

    // An effect belongs to one face (TV§8): the characters of another face keep their shapes.
    void effectsPerFace()
    {
        QString boldPath = dejaVuPath();
        boldPath.replace(QLatin1String("DejaVuSans.ttf"), QLatin1String("DejaVuSans-Bold.ttf"));
        if (!QFile::exists(boldPath))
            QSKIP("DejaVu Sans Bold not installed");
        Session s;
        const QString sc = s.newV4Scene();
        const QString second = addFace(*s.store, "DejaVu Sans Bold", boldPath);
        const QString c = put(s, sc, QStringLiteral("t"), QStringLiteral("HH"), face(s), 600, false);
        const QString g = c + QStringLiteral("*GEOM*");
        QCOMPARE(s.run(g + QStringLiteral("EDITOR*SELECT SET 1 2")), QString());
        QCOMPARE(s.run(g + QStringLiteral("EDITOR*FONT_FACE SET ") + second), QString());
        LiveNode *n = s.node(sc, QStringLiteral("t"));
        const auto before = s.live(sc).textGeometry(*n);
        const BoundingBox first = extent(*before, 0), other = extent(*before, 1);
        // The second face has a record of its own, after the first one's.
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/1*SCALE GET 1")), QStringLiteral("1 1"));
        QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/1*SCALE SET 1 2 1")), QString());
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/0*SCALE GET 0")), QStringLiteral("1 1"));
        QCOMPARE(s.payload(g + QStringLiteral("FONT_EFFECT*/1*SCALE GET 1")), QStringLiteral("1 2"));
        {
            const auto t = s.live(sc).textGeometry(*s.node(sc, QStringLiteral("t")));
            const BoundingBox a = extent(*t, 0), b = extent(*t, 1);
            QVERIFY(near(a.max[1], first.max[1], 1e-4) && near(a.max[0], first.max[0], 1e-4));
            QVERIFY(near(b.max[1] - t->chars[1].y, 2 * (other.max[1] - before->chars[1].y), 1e-3));
        }
        QCOMPARE(s.run(g + QStringLiteral("FONT_EFFECT*/0*OFFSET SET 0 0.5 0")), QString());
        QCOMPARE(int(s.node(sc, QStringLiteral("t"))->geometry.v4Effects.size()), 2);
        {
            const auto t = s.live(sc).textGeometry(*s.node(sc, QStringLiteral("t")));
            const BoundingBox a = extent(*t, 0);
            QVERIFY(near(a.min[1], first.min[1] + 30, 1e-3));
        }
        // Stored: two entries in 0x5201 (faces 1 and 0, in the order they were set), two records.
        const Element *v = tableValue(tableOf(s, sc, QStringLiteral("t")), 0x5201);
        const Element *items = v ? v->path({0x2003, 0x2005}) : nullptr;
        QVERIFY(items);
        QCOMPARE(int(items->children.size()), 2);
        QCOMPARE(items->children[0].blob, hex("01 00"));
        QCOMPARE(items->children[1].blob, hex("00 00"));
    }

    // Both methods draw the effects alike, and the frame shows the measured rules: the ink of an
    // `H` grows to the right by Bold x, is moved by Offset, and so on.
    void fontEffectPictures()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        struct Case {
            const char *name;
            const char *commands[4];
        };
        const Case cases[] = {
            {"plain", {nullptr, nullptr, nullptr, nullptr}},
            {"bold", {"BOLD SET 0.1 0", nullptr, nullptr, nullptr}},
            {"bold_y", {"BOLD SET 0 0.1", nullptr, nullptr, nullptr}},
            {"offset", {"OFFSET SET 0.5 0.25", nullptr, nullptr, nullptr}},
            {"scale", {"SCALE SET 1.5 0.5", nullptr, nullptr, nullptr}},
            {"shear", {"SHEAR SET 0.3 0", nullptr, nullptr, nullptr}},
            {"mirror", {"SCALE SET -1 1", "OFFSET SET 1 0", nullptr, nullptr}},
            {"all", {"BOLD SET 0.05 0.02", "SHEAR SET 0.25 0.05", "SCALE SET 1.2 0.9", "OFFSET SET 0.1 -0.1"}},
        };
        const double scale = 3; // the frame's own scale is read from the plain picture
        QHash<QString, QRect> ink[2];
        QList<QImage> row[2];
        for (const Case &c : cases) {
            QImage pictures[2];
            for (const bool sharp : {true, false}) {
                Session s;
                const QString sc = s.newV4Scene();
                const QString k = put(s, sc, QStringLiteral("t"), QStringLiteral("H"), face(s), 600, sharp, -100, -40, scale);
                for (const char *command : c.commands)
                    if (command)
                        QCOMPARE(s.run(k + QStringLiteral("*GEOM*FONT_EFFECT*/0*") + QLatin1String(command) + QStringLiteral(" 0")), QString());
                const Frame f = frame(s, sc);
                const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
                QVERIFY(item);
                QCOMPARE(bool(item->sharp), sharp);
                QVERIFY2(f.scene.approximations.filter(QStringLiteral("variable-font coordinates")).isEmpty(), qPrintable(f.scene.approximations.join(u'\n')));
                pictures[sharp ? 0 : 1] = f.image;
                ink[sharp ? 0 : 1].insert(QLatin1String(c.name), drawn(f.image));
                row[sharp ? 0 : 1].append(f.image);
            }
            const double mean = meanDifference(pictures[0], pictures[1]);
            QVERIFY2(mean < 0.35, qPrintable(QStringLiteral("%1: %2").arg(QLatin1String(c.name)).arg(mean)));
            QVERIFY2(!ink[0].value(QLatin1String(c.name)).isNull(), c.name);
        }
        // The frame against the rules, in pixels of the plain H: its ink is xMax − xMin wide.
        for (int method = 0; method < 2; ++method) {
            const QRect plain = ink[method].value(QStringLiteral("plain"));
            const double px = plain.width() / double(m_h.xMax - m_h.xMin); // pixels per font unit
            const double em = m_font->unitsPerEm() * px;
            const auto check = [&](const char *name, double left, double right, double top, double bottom) {
                const QRect r = ink[method].value(QLatin1String(name));
                const QString what = QStringLiteral("%1 (%2): %3 %4 %5 %6 against %7 %8 %9 %10")
                                         .arg(QLatin1String(name))
                                         .arg(method)
                                         .arg(r.left() - plain.left())
                                         .arg(r.right() - plain.right())
                                         .arg(r.top() - plain.top())
                                         .arg(r.bottom() - plain.bottom())
                                         .arg(left)
                                         .arg(right)
                                         .arg(top)
                                         .arg(bottom);
                QVERIFY2(std::abs(r.left() - plain.left() - left) <= 1.5 && std::abs(r.right() - plain.right() - right) <= 1.5
                             && std::abs(r.top() - plain.top() - top) <= 1.5 && std::abs(r.bottom() - plain.bottom() - bottom) <= 1.5,
                         qPrintable(what));
            };
            // Pixel rows grow downwards: "top" moves by −dy.
            check("bold", 0, 0.1 * em, 0, 0);
            check("bold_y", 0, 0, -0.1 * em, 0);
            check("offset", 0.5 * em, 0.5 * em, -0.25 * em, -0.25 * em);
            check("scale", 0.5 * m_h.xMin * px, 0.5 * m_h.xMax * px, 0.5 * m_h.yMax * px, 0);
            check("shear", 0, 0.3 * m_h.yMax * px, 0, 0);
            // Mirrored about the glyph's origin and moved back by one em: still drawn, facing the viewer.
            check("mirror", em - m_h.xMax * px - m_h.xMin * px, em - m_h.xMax * px - m_h.xMin * px, 0, 0);
        }
        if (!qEnvironmentVariable("OBC_TV_GRAB_DIR").isEmpty()) {
            // One sheet: the cases side by side, Sharp above Geometry.
            const QRect cut(110, 0, 300, 340);
            QImage sheet(cut.width() * int(row[0].size()), cut.height() * 2, QImage::Format_ARGB32_Premultiplied);
            sheet.fill(Qt::transparent);
            QPainter p(&sheet);
            for (int m = 0; m < 2; ++m)
                for (int i = 0; i < int(row[m].size()); ++i)
                    p.drawImage(QPoint(i * cut.width(), m * cut.height()), row[m][i], cut);
            p.end();
            save(sheet, "text_v4_font_effects");
        }
    }

    // ---- TV§7.1: Draw as Texture ---------------------------------------------------------------

    // The picture itself: its density, its border, the Gaussian of the blur.
    void offscreenPicture()
    {
        const auto text = buildText(withEffect(QStringLiteral("H"), {}));
        QVERIFY(text);
        const double px = text->chars[0].x, py = text->chars[0].y;
        const double left = px + m_h.xMin * m_s, right = px + m_h.xMax * m_s, bottom = py, top = py + m_h.yMax * m_s;
        {
            const OffscreenTextPicture p = drawOffscreenText(*text, 4, 0, {});
            QVERIFY(!p.image.isNull());
            QCOMPARE(p.texelsPerUnit, 4.0);
            QVERIFY(!p.coloured);
            // LOD texels per object unit; the ink inside with a border of under a unit.
            QVERIFY(near(p.image.width() / (p.x1 - p.x0), 4, 1e-9) && near(p.image.height() / (p.y1 - p.y0), 4, 1e-9));
            QVERIFY(p.x0 < left && p.x0 > left - 1 && p.x1 > right && p.x1 < right + 1 && p.y0 < bottom && p.y1 > top);
            const auto alpha = [&](double x, double y) { return qAlpha(p.image.pixel(int((x - p.x0) * 4), int((p.y1 - y) * 4))); };
            QCOMPARE(alpha(left + 1, bottom + 5), 255);   // the left stem
            QCOMPARE(alpha(left - 0.3, bottom + 5), 0);
            QCOMPARE(alpha((left + right) / 2, bottom + 5), 0); // between the stems, below the bar
            QCOMPARE(qRed(p.image.pixel(0, 0)), 255);     // white where nothing is drawn
            const Mesh quad = offscreenTextQuad(p);
            QCOMPARE(quad.vertexCount(), 6);
            QVERIFY(near(quad.bounds().min[0], p.x0, 1e-4) && near(quad.bounds().max[1], p.y1, 1e-4));
        }
        {
            // A lower level of detail: fewer texels for the same text.
            const OffscreenTextPicture p = drawOffscreenText(*text, 0.5, 0, {});
            QCOMPARE(p.texelsPerUnit, 0.5);
            QVERIFY(p.image.width() < 40 && p.image.width() >= int((right - left) * 0.5));
        }
        {
            // Blur: a Gaussian of that standard deviation in object units. Across the left edge
            // of the left stem, far from the stem's ends: the profile of a blurred step pair.
            const double sigma = 1.0;
            const OffscreenTextPicture p = drawOffscreenText(*text, 8, sigma, {});
            QVERIFY(p.x0 < left - 3 * sigma);
            const double stem = [&] { // the stem's width: where the plain picture's row is covered
                const OffscreenTextPicture q = drawOffscreenText(*text, 8, 0, {});
                int n = 0;
                const int y = int((q.y1 - (bottom + 5)) * 8);
                for (int x = 0; x < int((left + (right - left) / 2 - q.x0) * 8); ++x)
                    n += qAlpha(q.image.pixel(x, y)) > 127;
                return n / 8.0;
            }();
            const int y = int((p.y1 - (bottom + 8)) * 8);
            double worst = 0;
            for (double d = -3; d <= 3; d += 0.25) {
                const double x = left + d;
                const double expected = 0.5 * (std::erf(d / (sigma * M_SQRT2)) - std::erf((d - stem) / (sigma * M_SQRT2)));
                const int col = int(std::floor((x - p.x0) * 8));
                // The texel's centre is not on x: take the two around it.
                const double tx = (x - p.x0) * 8 - 0.5;
                const int c0 = int(std::floor(tx));
                const double f = tx - c0;
                Q_UNUSED(col);
                const double got = ((1 - f) * qAlpha(p.image.pixel(c0, y)) + f * qAlpha(p.image.pixel(c0 + 1, y))) / 255.0;
                worst = std::max(worst, std::abs(got - expected));
            }
            QVERIFY2(worst < 0.04, qPrintable(QString::number(worst)));
        }
        {
            // The characters' colours: one for all → a white picture; several → in the picture.
            const auto two = buildText(withEffect(QStringLiteral("HH"), {}));
            const std::array<float, 4> red{1, 0, 0, 1}, green{0, 1, 0, 0.5f};
            QVERIFY(!drawOffscreenText(*two, 4, 0, {red, red}).coloured);
            const OffscreenTextPicture p = drawOffscreenText(*two, 4, 0, {red, green});
            QVERIFY(p.coloured);
            const auto pixel = [&](int ch) {
                const double x = two->chars[ch].x + m_h.xMin * m_s + 1, y = two->chars[ch].y + 5;
                return p.image.pixel(int((x - p.x0) * 4), int((p.y1 - y) * 4));
            };
            QCOMPARE(pixel(0), qRgba(255, 0, 0, 255));
            QVERIFY(qGreen(pixel(1)) == 255 && qRed(pixel(1)) == 0 && std::abs(qAlpha(pixel(1)) - 128) <= 1);
        }
        {
            // A picture never grows past its limits: the density gives way.
            TextLayoutOptions o = withEffect(QStringLiteral("HHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHHH"), {});
            o.emUnits = 600;
            const auto large = buildText(o);
            const OffscreenTextPicture p = drawOffscreenText(*large, 4, 0, {});
            QVERIFY(p.image.width() <= kOffscreenTextMaxSide && p.image.height() <= kOffscreenTextMaxSide);
            QVERIFY(qint64(p.image.width()) * p.image.height() <= kOffscreenTextMaxTexels);
            QVERIFY(p.texelsPerUnit < 4 && p.texelsPerUnit > 0.05);
            QVERIFY(near(p.image.width() / (p.x1 - p.x0), p.texelsPerUnit, 1e-6));
        }
    }

    void drawAsTexture()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        Session s;
        const QString sc = s.newV4Scene();
        const QString k = put(s, sc, QStringLiteral("t"), QStringLiteral("Hafgix"), face(s), 600, true, -250, -40, 2.5);
        const QString g = k + QStringLiteral("*GEOM*RENDERING*RAZOR*OFFSCREEN*");
        const Frame sharp = frame(s, sc);
        QVERIFY(itemOf(sharp.scene, QStringLiteral("t"))->sharp);
        QVERIFY(!itemOf(sharp.scene, QStringLiteral("t"))->texture);
        // On: one rectangle with the picture, for every pass; no quads of the Sharp method.
        QCOMPARE(s.run(g + QStringLiteral("ENABLE SET 1")), QString());
        const Frame lod4 = frame(s, sc);
        {
            const DrawItem *item = itemOf(lod4.scene, QStringLiteral("t"));
            QVERIFY(item && !item->sharp && item->texture && item->transparent);
            QCOMPARE(item->mesh->vertexCount(), 6);
            QVERIFY(item->texture->hasAlpha && item->texture->clampU && item->texture->clampV);
            const LiveScene::OffscreenText *off = s.live(sc).offscreenText(*s.node(sc, QStringLiteral("t")));
            QVERIFY(off);
            QCOMPARE(off->texelsPerUnit, 4.0);
            QVERIFY2(!lod4.scene.approximations.filter(QStringLiteral("V4 text drawn as a texture")).isEmpty(), qPrintable(lod4.scene.approximations.join(u'\n')));
            // The same picture next frame: nothing is drawn anew.
            const QImage first = off->image;
            const Frame again = frame(s, sc);
            QCOMPARE(s.live(sc).offscreenText(*s.node(sc, QStringLiteral("t")))->image.cacheKey(), first.cacheKey());
            QVERIFY(meanDifference(again.image, lod4.image) < 0.01);
        }
        {
            // The playback fast path (SceneEvaluator::update) keeps the rectangle of a text that
            // only moves, and never keeps a picture that is no longer the text's.
            EvalOptions eo;
            eo.animate = false;
            EvaluatedScene e = SceneEvaluator::evaluate(s.live(sc), eo);
            QVERIFY(itemOf(e, QStringLiteral("t"))->textPicture);
            s.run(k + QStringLiteral("*TRANSFORMATION*POSITION SET -240 -30 0"));
            int fast = 0;
            if (SceneEvaluator::update(s.live(sc), eo, e)) {
                ++fast;
                const DrawItem *item = itemOf(e, QStringLiteral("t"));
                QVERIFY(item && item->textPicture && item->texture && !item->sharp);
                QCOMPARE(item->mesh->vertexCount(), 6);
            }
            QCOMPARE(s.run(g + QStringLiteral("BLUR SET 1")), QString());
            if (SceneEvaluator::update(s.live(sc), eo, e)) {
                ++fast;
                const DrawItem *item = itemOf(e, QStringLiteral("t"));
                QCOMPARE(item->texture->image.cacheKey(), s.live(sc).offscreenText(*s.node(sc, QStringLiteral("t")))->image.cacheKey());
            }
            QCOMPARE(s.run(g + QStringLiteral("ENABLE SET 0")), QString());
            if (SceneEvaluator::update(s.live(sc), eo, e)) {
                ++fast;
                QVERIFY(!itemOf(e, QStringLiteral("t"))->textPicture && itemOf(e, QStringLiteral("t"))->sharp);
            }
            qInfo("the fast path took %d of 3 changes", fast);
            QCOMPARE(s.run(g + QStringLiteral("ENABLE SET 1")), QString());
            QCOMPARE(s.run(g + QStringLiteral("BLUR SET 0")), QString());
            s.run(k + QStringLiteral("*TRANSFORMATION*POSITION SET -250 -40 0"));
        }
        // The text is where the Sharp text is, with softer edges [V 14.1 H: "softer edges"].
        QVERIFY2(meanDifference(sharp.image, lod4.image) < 1.2, qPrintable(QString::number(meanDifference(sharp.image, lod4.image))));
        const QRect a = drawn(sharp.image), b = drawn(lod4.image);
        QVERIFY(std::abs(a.left() - b.left()) <= 1 && std::abs(a.right() - b.right()) <= 1 && std::abs(a.top() - b.top()) <= 1 && std::abs(a.bottom() - b.bottom()) <= 1);
        QVERIFY2(softPixels(lod4.image) > softPixels(sharp.image), qPrintable(QStringLiteral("%1 %2").arg(softPixels(lod4.image)).arg(softPixels(sharp.image))));
        QCOMPARE(largestAlpha(lod4.image), 255);
        // [V 14.1 H]: LOD 0.5 is blurrier than 4.
        QCOMPARE(s.run(g + QStringLiteral("LOD SET 0.5")), QString());
        const Frame lodHalf = frame(s, sc);
        QCOMPARE(s.live(sc).offscreenText(*s.node(sc, QStringLiteral("t")))->texelsPerUnit, 0.5);
        QVERIFY2(softPixels(lodHalf.image) > 2 * softPixels(lod4.image), qPrintable(QStringLiteral("%1 %2").arg(softPixels(lodHalf.image)).arg(softPixels(lod4.image))));
        // Blur spreads the text and takes its full coverage away.
        QCOMPARE(s.run(g + QStringLiteral("LOD SET 4")), QString());
        QCOMPARE(s.run(g + QStringLiteral("BLUR SET 2")), QString());
        const Frame blurred = frame(s, sc);
        QVERIFY(softPixels(blurred.image) > 3 * softPixels(lod4.image));
        QVERIFY(drawn(blurred.image, 8).width() > drawn(lod4.image, 8).width() + 8);
        QCOMPARE(s.run(g + QStringLiteral("BLUR SET 5")), QString());
        const Frame blur5 = frame(s, sc);
        QVERIFY2(largestAlpha(blur5.image) < 235, qPrintable(QString::number(largestAlpha(blur5.image))));
        QVERIFY(largestAlpha(blur5.image) > 20);
        // The text's colour as stored (TV§7.3 [V 14.1 D]), as the Sharp text shows it.
        QCOMPARE(s.run(g + QStringLiteral("BLUR SET 0")), QString());
        QCOMPARE(s.run(k + QStringLiteral("*GEOM*EDITOR*SELECT ALL")), QString());
        QCOMPARE(s.run(k + QStringLiteral("*GEOM*EDITOR*COLOR SET 1 0.5 0.25 1")), QString());
        const auto fullPixel = [](const QImage &image) {
            for (int y = 0; y < image.height(); ++y)
                for (int x = 1; x + 1 < image.width(); ++x)
                    if (qAlpha(image.pixel(x, y)) == 255 && qAlpha(image.pixel(x - 1, y)) == 255 && qAlpha(image.pixel(x + 1, y)) == 255)
                        return image.pixel(x, y);
            return QRgb(0);
        };
        {
            const Frame f = frame(s, sc);
            const QRgb p = fullPixel(f.image);
            QVERIFY2(std::abs(qRed(p) - 255) <= 1 && std::abs(qGreen(p) - 127) <= 2 && std::abs(qBlue(p) - 64) <= 2, qPrintable(QString::number(p, 16)));
            QVERIFY(itemOf(f.scene, QStringLiteral("t"))->mesh->vertexTint);
        }
        // Two colours in one text: in the picture.
        QCOMPARE(s.run(k + QStringLiteral("*GEOM*EDITOR*SELECT SET 0 1")), QString());
        QCOMPARE(s.run(k + QStringLiteral("*GEOM*EDITOR*COLOR SET 0 1 0 1")), QString());
        {
            const Frame f = frame(s, sc);
            QVERIFY(!itemOf(f.scene, QStringLiteral("t"))->mesh->vertexTint);
            int green = 0, orange = 0;
            for (int y = 0; y < f.image.height(); ++y)
                for (int x = 0; x < f.image.width(); ++x) {
                    const QRgb p = f.image.pixel(x, y);
                    if (qAlpha(p) < 255)
                        continue;
                    green += qRed(p) <= 2 && qGreen(p) >= 253 && qBlue(p) <= 2;
                    orange += qRed(p) >= 253 && std::abs(qGreen(p) - 127) <= 2 && std::abs(qBlue(p) - 64) <= 2;
                }
            QVERIFY2(green > 300 && orange > 300, qPrintable(QStringLiteral("%1 %2").arg(green).arg(orange)));
        }
        // With a font effect: the picture has the effect's shapes.
        QCOMPARE(s.run(k + QStringLiteral("*GEOM*FONT_EFFECT*/0*SHEAR SET 0.3 0 0")), QString());
        {
            const Frame f = frame(s, sc);
            QVERIFY(itemOf(f.scene, QStringLiteral("t"))->texture);
            QCOMPARE(s.run(g + QStringLiteral("ENABLE SET 0")), QString());
            const Frame direct = frame(s, sc);
            QVERIFY(itemOf(direct.scene, QStringLiteral("t"))->sharp);
            QVERIFY2(meanDifference(direct.image, f.image) < 1.2, qPrintable(QString::number(meanDifference(direct.image, f.image))));
        }
        // The Geometry method has no such mode: the switch is stored and nothing else happens.
        QCOMPARE(s.run(g + QStringLiteral("ENABLE SET 1")), QString());
        QCOMPARE(s.run(k + QStringLiteral("*GEOM*RENDERING*METHOD SET GEOMETRY")), QString());
        {
            const Frame f = frame(s, sc);
            QVERIFY(!itemOf(f.scene, QStringLiteral("t"))->texture && !itemOf(f.scene, QStringLiteral("t"))->sharp);
            QVERIFY(!s.live(sc).offscreenText(*s.node(sc, QStringLiteral("t"))));
        }
        if (!qEnvironmentVariable("OBC_TV_GRAB_DIR").isEmpty()) {
            const QRect cut(40, 110, 560, 150);
            QImage sheet(cut.width(), cut.height() * 5, QImage::Format_ARGB32_Premultiplied);
            sheet.fill(Qt::transparent);
            QPainter p(&sheet);
            int rowAt = 0;
            for (const QImage *image : {&sharp.image, &lod4.image, &lodHalf.image, &blurred.image, &blur5.image})
                p.drawImage(QPoint(0, cut.height() * rowAt++), *image, cut);
            p.end();
            save(sheet, "text_v4_draw_as_texture"); // Sharp; texture LOD 4; LOD 0.5; LOD 4 blur 2; blur 5
        }
    }

    // A V4 material multiplies the picture like the Sharp text (TV§7.3), base alpha included.
    void drawAsTextureWithMaterial()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        QImage pictures[2];
        for (const bool offscreen : {false, true}) {
            Session s;
            const QString sc = s.newV4Scene();
            const QString k = put(s, sc, QStringLiteral("t"), QStringLiteral("HH"), face(s), 600, true, -100, -40, 3);
            s.run(k + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
            s.run(k + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 0.5 1 0.5 0.5"));
            s.run(k + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
            s.run(k + QStringLiteral("*GEOM*EDITOR*SELECT ALL"));
            s.run(k + QStringLiteral("*GEOM*EDITOR*COLOR SET 1 0.5 0.25 1"));
            if (offscreen)
                QCOMPARE(s.run(k + QStringLiteral("*GEOM*RENDERING*RAZOR*OFFSCREEN*ENABLE SET 1")), QString());
            const Frame f = frame(s, sc);
            QCOMPARE(bool(itemOf(f.scene, QStringLiteral("t"))->sharp), !offscreen);
            pictures[offscreen ? 1 : 0] = f.image;
        }
        QVERIFY2(meanDifference(pictures[0], pictures[1]) < 1.0, qPrintable(QString::number(meanDifference(pictures[0], pictures[1]))));
        // The inside of the stems (full coverage in both: the base colour's alpha): the same
        // colour and alpha.
        const QRect r = drawn(pictures[0], 100);
        QVERIFY(!r.isNull());
        const int full = largestAlpha(pictures[0]);
        QVERIFY2(std::abs(full - 127) <= 2 && std::abs(largestAlpha(pictures[1]) - full) <= 2, qPrintable(QString::number(full)));
        int same = 0, inside = 0;
        for (int y = r.top(); y <= r.bottom(); ++y)
            for (int x = r.left(); x <= r.right(); ++x) {
                const QRgb p = pictures[0].pixel(x, y), q = pictures[1].pixel(x, y);
                if (qAlpha(p) < full - 2 || qAlpha(q) < full - 2)
                    continue;
                ++inside;
                same += std::abs(qRed(p) - qRed(q)) <= 2 && std::abs(qGreen(p) - qGreen(q)) <= 2 && std::abs(qBlue(p) - qBlue(q)) <= 2 && std::abs(qAlpha(p) - qAlpha(q)) <= 2;
            }
        QVERIFY2(inside > 500 && same > 0.99 * inside, qPrintable(QStringLiteral("%1 of %2").arg(same).arg(inside)));
    }

    // ---- TV§7.2: Cubic texture coordinates ------------------------------------------------------

    void cubicCoordinates()
    {
        Session s;
        const QString sc = s.newV4Scene();
        const QString k = put(s, sc, QStringLiteral("t"), QStringLiteral("HO"), face(s), 600, false);
        const QString g = k + QStringLiteral("*GEOM*");
        QCOMPARE(s.run(g + QStringLiteral("RENDERING*GEOMETRY*EXTRUSION*ACTIVE SET 1")), QString());
        QCOMPARE(s.run(g + QStringLiteral("RENDERING*GEOMETRY*EXTRUSION*DEPTH SET 20")), QString());
        const auto meshNow = [&] { return s.live(sc).textMesh(*s.node(sc, QStringLiteral("t"))); };
        const auto planar = meshNow();
        QVERIFY(planar && planar->vertexCount() > 100);
        const BoundingBox box = s.live(sc).textGeometry(*s.node(sc, QStringLiteral("t")))->box;
        const double W = box.max[0] - box.min[0], H = box.max[1] - box.min[1];
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*MODE SET CUBIC")), QString());
        const auto cubic = meshNow();
        // One list of triangles, each with the coordinates of the plane it faces: towards +z
        // the planar coordinates; towards ±x and ±y the depth takes the place of the axis the
        // face looks along.
        int front = 0, back = 0, sideX = 0, sideY = 0, movedWall = 0;
        QCOMPARE(int(cubic->primitives.size()), 1);
        for (const MeshPrimitive &p : cubic->primitives) {
            QCOMPARE(p.type, MeshPrimitive::Triangles);
            for (int i = p.first; i + 2 < p.first + p.count; i += 3) {
                const MeshVertex *v[3] = {&cubic->vertices[i], &cubic->vertices[i + 1], &cubic->vertices[i + 2]};
                const double ux = double(v[1]->px) - v[0]->px, uy = double(v[1]->py) - v[0]->py, uz = double(v[1]->pz) - v[0]->pz;
                const double vx = double(v[2]->px) - v[0]->px, vy = double(v[2]->py) - v[0]->py, vz = double(v[2]->pz) - v[0]->pz;
                const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
                const double ax = std::abs(nx), ay = std::abs(ny), az = std::abs(nz);
                if (ax == 0 && ay == 0 && az == 0)
                    continue;
                const bool wall = !(az >= ax && az >= ay);
                for (const MeshVertex *x : v) {
                    const double X = (x->px - box.min[0]) / W, Y = (x->py - box.min[1]) / H;
                    double eu = 0, ev = 0;
                    if (!wall) {
                        eu = nz >= 0 ? X : 1 - X;
                        ev = Y;
                    } else if (ax >= ay) {
                        const double Z = -x->pz / W;
                        eu = nx >= 0 ? Z : 1 - Z;
                        ev = Y;
                    } else {
                        const double Z = -x->pz / H;
                        eu = X;
                        ev = ny >= 0 ? Z : 1 - Z;
                    }
                    QVERIFY2(near(x->u, eu, 1e-4) && near(x->v, ev, 1e-4), qPrintable(QStringLiteral("%1 %2 / %3 %4").arg(x->u).arg(x->v).arg(eu).arg(ev)));
                    // What the planar mode gives a wall: the place across the text, whatever the depth.
                    movedWall += wall && (!near(x->u, X, 1e-3) || !near(x->v, Y, 1e-3));
                }
                if (!wall)
                    ++(nz >= 0 ? front : back);
                else
                    ++(ax >= ay ? sideX : sideY);
            }
        }
        QVERIFY2(front > 10 && back > 10 && sideX > 4 && sideY > 4 && movedWall > 30,
                 qPrintable(QStringLiteral("%1 %2 %3 %4 %5").arg(front).arg(back).arg(sideX).arg(sideY).arg(movedWall)));
        // The planar mode: front and walls by the place across the text.
        for (const MeshVertex &x : planar->vertices)
            if (x.pz == 0 && x.nz > 0.99)
                QVERIFY(near(x.u, (x.px - box.min[0]) / W, 1e-4) && near(x.v, (x.py - box.min[1]) / H, 1e-4));
        // Scaling, translation and the UV rotation of the axis a face looks along.
        const auto frontUv = [&](const std::shared_ptr<const Mesh> &m) {
            for (qsizetype i = 0; i < m->vertices.size(); ++i)
                if (m->vertices[i].pz == 0 && m->vertices[i].nz > 0.99 && m->vertices[i].px > box.min[0] + 0.3 * W)
                    return std::tuple{int(i), double(m->vertices[i].u), double(m->vertices[i].v)};
            return std::tuple{-1, 0.0, 0.0};
        };
        const auto [index, u0, v0] = frontUv(cubic);
        QVERIFY(index >= 0);
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*SCALING SET 2 3 1")), QString());
        QVERIFY(near(meshNow()->vertices[index].u, 2 * u0, 1e-4) && near(meshNow()->vertices[index].v, 3 * v0, 1e-4));
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*TRANSLATION SET 0.25 -0.5 0")), QString());
        QVERIFY(near(meshNow()->vertices[index].u, 2 * u0 + 0.25, 1e-4) && near(meshNow()->vertices[index].v, 3 * v0 - 0.5, 1e-4));
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*SCALING SET 1 1 1")), QString());
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*TRANSLATION SET 0 0 0")), QString());
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*ROTATION SET 0 0 90")), QString());
        QVERIFY(near(meshNow()->vertices[index].u, 0.5 - (v0 - 0.5), 1e-4) && near(meshNow()->vertices[index].v, 0.5 + (u0 - 0.5), 1e-4));
        // The rotation of another axis leaves the front alone.
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*ROTATION SET 45 30 0")), QString());
        QVERIFY(near(meshNow()->vertices[index].u, u0, 1e-5) && near(meshNow()->vertices[index].v, v0, 1e-5));
        // The depth's scaling moves the walls only.
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*ROTATION SET 0 0 0")), QString());
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*CUBIC*SCALING SET 1 1 4")), QString());
        {
            const auto m = meshNow();
            int changed = 0;
            for (qsizetype i = 0; i < m->vertices.size(); ++i) {
                const bool same = near(m->vertices[i].u, cubic->vertices[i].u, 1e-5) && near(m->vertices[i].v, cubic->vertices[i].v, 1e-5);
                if (m->vertices[i].pz == 0)
                    QVERIFY(same);
                changed += !same;
            }
            QVERIFY(changed > 30);
        }
        // Reported: the mapping is OBC's own.
        EvalOptions eo;
        eo.animate = false;
        const EvaluatedScene e = SceneEvaluator::evaluate(s.live(sc), eo);
        QVERIFY2(!e.approximations.filter(QStringLiteral("Cubic texture coordinates")).isEmpty(), qPrintable(e.approximations.join(u'\n')));
        // The Sharp method is flat and keeps the planar coordinates; the mode stays stored [V 14.1 A].
        QCOMPARE(s.run(g + QStringLiteral("RENDERING*METHOD SET RAZOR")), QString());
        QCOMPARE(s.payload(g + QStringLiteral("TEXGEN*MODE GET")), QStringLiteral("CUBIC"));
        {
            const auto m = meshNow();
            for (const MeshVertex &x : m->vertices) {
                QCOMPARE(x.pz, 0.0f);
                QVERIFY(near(x.u, (x.px - box.min[0]) / W, 1e-4));
            }
        }
        QCOMPARE(s.run(g + QStringLiteral("TEXGEN*MODE SET OFF")), QString());
        QCOMPARE(s.run(g + QStringLiteral("RENDERING*METHOD SET GEOMETRY")), QString());
        QCOMPARE(meshNow()->vertexCount(), planar->vertexCount());
    }

    // An extruded text with a picture on its material, planar and Cubic: the front is the same,
    // the walls carry the picture along the depth.
    void cubicPicture()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        QImage pictures[2];
        for (const bool cubic : {false, true}) {
            Session s;
            const QString sc = s.newV4Scene();
            // A picture of stripes and squares, so that stretched coordinates show.
            QImage checker(64, 64, QImage::Format_RGBA8888);
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 64; ++x)
                    checker.setPixelColor(x, y, ((x / 8) + (y / 8)) % 2 ? QColor(250, 200, 40) : QColor(40, 90, 220));
            auto item = native::importImageItem(s.in.runtime(), checker, QStringLiteral("checker"));
            QVERIFY(item);
            item->id = codec::AssetId::createRandom();
            s.store->put(*item, kFolder);
            const QString k = put(s, sc, QStringLiteral("t"), QStringLiteral("OBC"), face(s), 600, false, -150, -40, 2.2);
            s.run(k + QStringLiteral("*TRANSFORMATION*ROTATION SET 20 -40 0"));
            s.run(k + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
            s.run(k + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
            QCOMPARE(s.run(k + QStringLiteral("*MATERIAL_DEFINITION*COLOR SET ") + item->id.toEngineString(true)), QString());
            s.run(k + QStringLiteral("*GEOM*RENDERING*GEOMETRY*EXTRUSION*ACTIVE SET 1"));
            s.run(k + QStringLiteral("*GEOM*RENDERING*GEOMETRY*EXTRUSION*DEPTH SET 40"));
            if (cubic)
                QCOMPARE(s.run(k + QStringLiteral("*GEOM*TEXGEN*MODE SET CUBIC")), QString());
            const Frame f = frame(s, sc);
            const DrawItem *drawnItem = itemOf(f.scene, QStringLiteral("t"));
            QVERIFY(drawnItem && drawnItem->texture);
            pictures[cubic ? 1 : 0] = f.image;
            save(f.image, cubic ? "text_v4_texgen_cubic" : "text_v4_texgen_off");
        }
        // The same silhouette, other colours on the walls.
        int differing = 0, covered = 0;
        for (int y = 0; y < pictures[0].height(); ++y)
            for (int x = 0; x < pictures[0].width(); ++x) {
                const QRgb a = pictures[0].pixel(x, y), b = pictures[1].pixel(x, y);
                QVERIFY(std::abs(qAlpha(a) - qAlpha(b)) <= 2);
                if (qAlpha(a) < 250)
                    continue;
                ++covered;
                differing += std::abs(qRed(a) - qRed(b)) > 60;
            }
        QVERIFY2(covered > 5000 && differing > 0.03 * covered && differing < 0.8 * covered, qPrintable(QStringLiteral("%1 of %2").arg(differing).arg(covered)));
    }
};

QTEST_MAIN(TstTextV4Effects)
#include "tst_text_v4_effects.moc"
