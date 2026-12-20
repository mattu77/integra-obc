// V4 text, milestone M3 (specs/render/text-v4.md TV§4.3, §5.1, §7.1, §7.3, §11 items 11–14,
// §12 item 6): OpenType shaping (kerning from GPOS, ligatures, marks, clusters and the
// per-character records), the curve store and the coverage rule of the Sharp method, Sharp
// text on the renderer (size independence, edges against the outline, depth and key, the
// text colour with and without a V4 material), what is reported approximate, and uploads.
// Synthetic scenes on a memory store; the only font is the free DejaVu Sans.
//
// OBC_TV_GRAB_DIR=<dir> saves enlarged pictures of Sharp and Geometry edges (grabEdges).
// OBC_TV_BENCH=1 runs the benchmark of 200 Sharp texts at 1920 × 1080 (bench).
#include "TextV4TestUtil.h"

#include "render/Renderer.h"
#include "render/SceneEvaluator.h"
#include "render/SharpText.h"

#include <QDir>
#include <QElapsedTimer>
#include <QPainter>
#include <QPainterPath>

using namespace obc;
using namespace obc::tv4;
using namespace obc::render;

class TstTextV4Sharp : public QObject
{
    Q_OBJECT

    std::unique_ptr<OffscreenRenderer> m_renderer;
    QString m_rendererError;
    std::shared_ptr<Font> m_font;
    bool m_shaper = false;

    struct Frame {
        QImage image;
        EvaluatedScene scene;
    };
    // The scene as the renderer draws it now.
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
    // A text container: font size × 10, the method, at a place and scale.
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
    // The largest and the mean difference of two pictures over all channels.
    static std::pair<int, double> difference(const QImage &a, const QImage &b)
    {
        int worst = 0;
        double sum = 0;
        if (a.size() != b.size() || a.isNull())
            return {255, 255.0};
        for (int y = 0; y < a.height(); ++y) {
            const uchar *p = a.constScanLine(y), *q = b.constScanLine(y);
            for (int x = 0; x < a.width() * 4; ++x) {
                const int d = std::abs(int(p[x]) - int(q[x]));
                worst = std::max(worst, d);
                sum += d;
            }
        }
        return {worst, sum / (double(a.width()) * a.height() * 4)};
    }

    // The exact coverage of the text's outlines over a rectangle of the frame: the glyph
    // outlines through the item's world matrix and the camera, 256 samples per pixel.
    static QImage exactCoverage(const EvaluatedScene &e, const DrawItem &item, const TextGeometry &text, QSize frameSize, QRect crop)
    {
        const Mat4d m = e.camera.viewProjection() * item.world;
        const double W = frameSize.width(), H = frameSize.height();
        // (x, y, 0, 1) → the pixel's numerators and w.
        const auto row = [&](int r, int c) { return m.at(r, c); };
        const auto xn = [&](int c) { return (row(0, c) + row(3, c)) * W / 2; };
        const auto yn = [&](int c) { return (row(3, c) - row(1, c)) * H / 2; };
        const QTransform toPixels(xn(0), yn(0), row(3, 0), xn(1), yn(1), row(3, 1), xn(3), yn(3), row(3, 3));
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        for (const TextGlyph &g : text.glyphs) {
            QTransform t;
            t.translate(g.x, g.y);
            t.scale(g.scale * g.sx, g.scale);
            path.addPath(t.map(g.font->outline(g.index)));
        }
        const int S = 16;
        QImage fine(crop.width() * S, crop.height() * S, QImage::Format_Grayscale8);
        fine.fill(0);
        {
            QPainter p(&fine);
            p.setRenderHint(QPainter::Antialiasing, false);
            p.fillPath((toPixels * QTransform::fromTranslate(-crop.x(), -crop.y()) * QTransform::fromScale(S, S)).map(path), Qt::white);
        }
        QImage out(crop.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < crop.height(); ++y)
            for (int x = 0; x < crop.width(); ++x) {
                int inside = 0;
                for (int sy = 0; sy < S; ++sy) {
                    const uchar *r = fine.constScanLine(y * S + sy) + x * S;
                    for (int sx = 0; sx < S; ++sx)
                        inside += r[sx] ? 1 : 0;
                }
                out.scanLine(y)[x] = uchar(std::lround(inside * 255.0 / 256));
            }
        return out;
    }
    struct EdgeError {
        double rms = 0;
        int worst = 0;
        qsizetype pixels = 0; // pixels of the text (drawn or covered)
    };
    // The frame's alpha against the exact coverage over `crop`.
    static EdgeError edgeError(const QImage &frame, const QImage &exact, QRect crop)
    {
        EdgeError out;
        double sum2 = 0;
        for (int y = 0; y < crop.height(); ++y)
            for (int x = 0; x < crop.width(); ++x) {
                const int a = qAlpha(frame.pixel(crop.x() + x, crop.y() + y)), ex = exact.constScanLine(y)[x];
                if (!a && !ex)
                    continue;
                sum2 += double(a - ex) * (a - ex);
                out.worst = std::max(out.worst, std::abs(a - ex));
                ++out.pixels;
            }
        out.rms = out.pixels ? std::sqrt(sum2 / out.pixels) : 0;
        return out;
    }
    static QImage enlarged(const QImage &frame, QRect crop, int factor)
    {
        // On black, alpha as grey: what the key shows.
        QImage out(crop.size() * factor, QImage::Format_RGB32);
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x) {
                const int a = qAlpha(frame.pixel(crop.x() + x / factor, crop.y() + y / factor));
                out.setPixel(x, y, qRgb(a, a, a));
            }
        return out;
    }


private slots:
    void initTestCase()
    {
        if (dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        m_font = dejaVuFont();
        QVERIFY(m_font);
        m_shaper = Font::shaperAvailable();
        m_renderer = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &m_rendererError);
        qInfo("shaper: %s; renderer: %s", m_shaper ? "HarfBuzz" : "none (the fallback of TV§5.1)",
              m_renderer ? qPrintable(m_renderer->backendName() + QStringLiteral(" / ") + m_renderer->deviceName()) : qPrintable(m_rendererError));
    }

    // ---- shaping (TV§4.3, §5.1) ----------------------------------------------------------------

    // GPOS pair kerning, unrounded, part of the advance the letter spacing scales (TV§5.4).
    void kerning()
    {
        const double s = 60.0 / m_font->unitsPerEm();
        const auto adv = [&](char32_t c) { return m_font->glyph(m_font->glyphIndex(c)).advance * s; };
        const auto t = buildText(options(m_font, QStringLiteral("AV")));
        QVERIFY(t);
        const double plain = adv(U'A') + adv(U'V'), width = t->box.max[0] - t->box.min[0];
        if (!m_shaper) {
            // The fallback: advances and the `kern` table, unrounded; reported.
            QVERIFY(t->unshaped);
            QVERIFY(t->mesh.note.contains(QLatin1String("without OpenType shaping")));
            const int k = m_font->kerning(m_font->glyphIndex(U'A'), m_font->glyphIndex(U'V'));
            QVERIFY2(near(width, plain + k * s, 1e-6), qPrintable(QString::number(width, 'f', 6)));
            return;
        }
        QVERIFY(!t->unshaped);
        QVERIFY(t->mesh.note.isEmpty());
        QVERIFY2(width < plain - 1, qPrintable(QStringLiteral("AV is not kerned: %1 against %2").arg(width).arg(plain)));
        // Whole font units, not multiples of upem / 32 (the classic rounding does not apply).
        const double units = (width - plain) / s;
        QVERIFY2(std::abs(units - std::round(units)) < 1e-6, qPrintable(QString::number(units, 'f', 6)));
        QCOMPARE(int(t->chars.size()), 2);
        QVERIFY(near(t->chars[0].advance + t->chars[1].advance, width, 1e-9));
        QVERIFY(t->chars[0].advance < adv(U'A') - 1); // the pair's kerning is in the first glyph's advance
        // "Hello" has no kerned pair: the computed example of the vectors stays.
        const auto hello = buildText(options(m_font, QStringLiteral("Hello")));
        QVERIFY(near(hello->box.max[0] - hello->box.min[0], 152.0801, 0.001));
        // SCALE multiplies the kerned advance.
        TextLayoutOptions o = options(m_font, QStringLiteral("AV"));
        o.advanceScale = 0.95;
        const auto squeezed = buildText(o);
        QVERIFY(near(squeezed->chars[0].advance + squeezed->chars[1].advance, 0.95 * width, 1e-6));
    }

    // Ligatures: one glyph for several characters; the first character's record applies.
    void ligatures()
    {
        const auto t = buildText(options(m_font, QStringLiteral("fi")));
        QVERIFY(t);
        QCOMPARE(int(t->chars.size()), 2);
        if (!m_shaper) {
            QCOMPARE(int(t->glyphs.size()), 2);
            QVERIFY(t->unshaped);
            return;
        }
        QCOMPARE(int(t->glyphs.size()), 1);
        QCOMPARE(t->glyphs[0].ch, 0);
        QVERIFY(t->glyphs[0].index != m_font->glyphIndex(U'f'));
        const double width = t->box.max[0] - t->box.min[0];
        QVERIFY(near(t->chars[0].advance, width, 1e-9));
        QCOMPARE(t->chars[1].advance, 0.0);
        QVERIFY(near(t->chars[1].x, t->chars[0].x + width, 1e-9)); // the second character: at the cluster's end
        QVERIFY(t->chars[0].ink.valid && !t->chars[1].ink.valid);
        // "office": o, the ffi ligature, c, e — three characters in one cluster.
        const auto office = buildText(options(m_font, QStringLiteral("office")));
        QCOMPARE(int(office->glyphs.size()), 4);
        QCOMPARE(office->glyphs[1].ch, 1);
        QCOMPARE(office->glyphs[2].ch, 4);
        // Letter spacing (TV§5.4): the ligature takes the record of its first character — its
        // scale, and its extension once.
        TextLayoutOptions o = options(m_font, QStringLiteral("fi"));
        o.charAdvanceScale = {2.0, 1.0};
        o.charKerning = {3.0, 100.0};
        QVERIFY(near(measureText(o).max[0] - measureText(o).min[0], 2 * width + 3, 1e-6));
        // A line break between them: no ligature.
        const auto two = buildText(options(m_font, QStringLiteral("f\ni")));
        QCOMPARE(int(two->glyphs.size()), 2);
        // Wrapping anywhere does not break inside the cluster.
        TextLayoutOptions w = options(m_font, QStringLiteral("fififi"));
        w.wrap = 4;
        w.boxWidth = 1.5 * width;
        w.boxHeight = 1000;
        const auto wrapped = buildText(w);
        QCOMPARE(int(wrapped->glyphs.size()), 3);
        QCOMPARE(wrapped->chars.last().line, 2);
    }

    // Marks attach to their base: no advance of their own, the base's cluster.
    void marks()
    {
        if (!m_shaper)
            QSKIP("no shaper in this build");
        const quint32 acute = m_font->glyphIndex(0x0301);
        QVERIFY(acute);
        const QString text = QStringLiteral("q") + QChar(0x0301) + QStringLiteral("x");
        const auto t = buildText(options(m_font, text));
        QVERIFY(t);
        QCOMPARE(int(t->chars.size()), 3);
        QCOMPARE(int(t->glyphs.size()), 3);
        QCOMPARE(t->glyphs[0].ch, 0);
        QCOMPARE(t->glyphs[1].ch, 0); // the mark: the cluster of its base
        QCOMPARE(t->glyphs[1].index, acute);
        QCOMPARE(t->glyphs[2].ch, 2);
        const double s = 60.0 / m_font->unitsPerEm();
        const double q = m_font->glyph(m_font->glyphIndex(U'q')).advance * s, x = m_font->glyph(m_font->glyphIndex(U'x')).advance * s;
        QVERIFY(near(t->box.max[0] - t->box.min[0], q + x, 1e-6));
        // The mark sits over the base, not after it.
        QVERIFY(t->glyphs[1].x + m_font->glyph(acute).xMax * s < q + 1e-6);
        QVERIFY(t->glyphs[1].x + m_font->glyph(acute).xMin * s > -1e-6);
        // A precomposed letter and its decomposed form draw the same glyph.
        const auto composed = buildText(options(m_font, QString(QChar(0x00E9))));
        const auto decomposed = buildText(options(m_font, QStringLiteral("e") + QChar(0x0301)));
        QCOMPARE(int(decomposed->glyphs.size()), 1);
        QCOMPARE(decomposed->glyphs[0].index, composed->glyphs[0].index);
        // A character the face lacks is its .notdef, counted (TV§4.4).
        const auto missing = buildText(options(m_font, QStringLiteral("a") + QString::fromUcs4(U"\U00010400") + QStringLiteral("b")));
        QCOMPARE(missing->missingGlyphs, 1);
    }

    // Runs per script; the features that are always on.
    void scripts()
    {
        if (!m_shaper)
            QSKIP("no shaper in this build");
        const QList<uint> line = QStringLiteral("Ab Жд 12").toUcs4();
        const QList<ShapedGlyph> run = m_font->shape(line);
        QCOMPARE(run.size(), line.size());
        for (qsizetype i = 0; i < run.size(); ++i) {
            QCOMPARE(run[i].cluster, int(i));
            QCOMPARE(run[i].index, m_font->glyphIndex(line[i]));
        }
        // A right-to-left script: its run comes back in drawing order.
        if (m_font->glyphIndex(0x05D0) && m_font->glyphIndex(0x05D1)) {
            const QList<ShapedGlyph> rtl = m_font->shape(QList<uint>{0x05D0, 0x05D1});
            QCOMPARE(int(rtl.size()), 2);
            QCOMPARE(rtl[0].cluster, 1);
            QCOMPARE(rtl[1].cluster, 0);
        }
    }

    // ---- the curve store (TV§7.1) --------------------------------------------------------------

    // The coverage rule against the outline's exact coverage of a pixel, at three sizes, and
    // against what 16 samples per pixel give.
    void coverageRule()
    {
        SharpGlyphs &store = SharpGlyphs::instance();
        const QString chars = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789&@%$#?!ĄęŁßÆ§*/");
        const double upem = m_font->unitsPerEm();
        struct Grid {
            double ppem, degrees; // pixels per em; the pixel grid turned against the glyph
        };
        for (const Grid &grid : {Grid{9, 0}, Grid{24, 0}, Grid{96, 0}, Grid{9, 30}, Grid{24, 17}, Grid{24, 45}, Grid{96, 30}}) {
            const double ppem = grid.ppem;
            const QTransform turn = QTransform().rotate(grid.degrees);
            // One pixel step along the grid's x and y in em units.
            const QTransform back = turn.inverted();
            const QPointF stepX = back.map(QPointF(1, 0)) / ppem, stepY = back.map(QPointF(0, 1)) / ppem;
            double sum2 = 0, sum2Grid = 0, worst = 0, worstGrid = 0;
            qsizetype n = 0;
            for (const QChar ch : chars) {
                const quint32 gi = m_font->glyphIndex(ch.unicode());
                QVERIFY(gi);
                const quint32 loc = store.glyph(*m_font, gi);
                QVERIFY(loc);
                QCOMPARE(store.glyph(*m_font, gi), loc); // made once
                const GlyphInfo info = m_font->glyph(gi);
                // The outline drawn 16 × 16 times finer, without antialiasing: 256 samples per pixel.
                const int S = 16;
                const double phase = 0.37; // the pixel grid is not aligned to the outline
                QPainterPath path = m_font->outline(gi);
                path.setFillRule(Qt::WindingFill);
                const QRectF turned = (QTransform::fromScale(ppem / upem, ppem / upem) * turn).mapRect(QRectF(info.xMin, info.yMin, info.xMax - info.xMin, info.yMax - info.yMin));
                const int x0 = int(std::floor(turned.left())) - 2, y0 = int(std::floor(turned.top())) - 2;
                const int w = int(std::ceil(turned.right())) + 3 - x0, h = int(std::ceil(turned.bottom())) + 3 - y0;
                QImage fine(w * S, h * S, QImage::Format_Grayscale8);
                fine.fill(0);
                {
                    QPainter p(&fine);
                    p.setRenderHint(QPainter::Antialiasing, false);
                    // Font units → em pixels → the turned grid → the raster.
                    const QTransform t = QTransform::fromScale(ppem / upem, ppem / upem) * turn * QTransform::fromTranslate(-x0 + phase, -y0 + phase)
                                       * QTransform::fromScale(S, S);
                    p.fillPath(t.map(path), Qt::white);
                }
                for (int py = 0; py < h; ++py)
                    for (int px = 0; px < w; ++px) {
                        int inside = 0, insideGrid = 0;
                        for (int sy = 0; sy < S; ++sy) {
                            const uchar *row = fine.constScanLine(py * S + sy) + px * S;
                            for (int sx = 0; sx < S; ++sx) {
                                inside += row[sx] ? 1 : 0;
                                if (sx % 4 == 2 && sy % 4 == 2)
                                    insideGrid += row[sx] ? 1 : 0;
                            }
                        }
                        const double exact = inside / 256.0, grid = insideGrid / 16.0;
                        // The pixel's centre in em units.
                        const QPointF em = back.map(QPointF(px + 0.5 + x0 - phase, py + 0.5 + y0 - phase)) / ppem;
                        const double c = store.coverage(loc, em.x(), em.y(), stepX.x(), stepX.y(), stepY.x(), stepY.y());
                        if (exact == 0 && c == 0)
                            continue; // empty pixels do not dilute the error
                        sum2 += (c - exact) * (c - exact);
                        sum2Grid += (grid - exact) * (grid - exact);
                        worst = std::max(worst, std::abs(c - exact));
                        worstGrid = std::max(worstGrid, std::abs(grid - exact));
                        ++n;
                    }
            }
            const double rms = std::sqrt(sum2 / n), rmsGrid = std::sqrt(sum2Grid / n);
            qInfo("coverage at %.0f pixels per em, turned %.0f°: %lld pixels, error rms %.4f, worst %.3f; 16 samples per pixel (a 4 × 4 grid): rms %.4f, worst %.3f", ppem, grid.degrees, qlonglong(n),
                  rms, worst, rmsGrid, worstGrid);
            // TV§7.1: at least the quality of 16 coverage samples per pixel.
            QVERIFY2(rms <= 0.6 * rmsGrid, "the rule is not clearly better than 16 samples per pixel");
            QVERIFY2(worst <= worstGrid, "the rule's worst pixel is worse than that of 16 samples per pixel");
        }
        qInfo("curve store: %d glyphs, %lld texels", store.glyphCount(), qlonglong(store.texels()));
    }

    // ---- drawing (TV§7.1, §7.3) ----------------------------------------------------------------

    // TV§7.1, TV§12 item 6: Sharp edges against the outlines' exact coverage at container scale
    // 1 and 8 and under rotation — and the Geometry method on the same text for comparison.
    // OBC_TV_GRAB_DIR=<dir>: the pictures, enlarged 8 ×.
    void edges()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        const QString dir = qEnvironmentVariable("OBC_TV_GRAB_DIR");
        if (!dir.isEmpty())
            QDir().mkpath(dir);
        struct Case {
            const char *name;
            int size;         // font size × 10
            double scale;
            double rotation[3];
            QRect crop;
        };
        const Case cases[] = {
            {"scale1", 300, 1, {0, 0, 0}, QRect(250, 140, 150, 60)},
            {"scale8", 300, 8, {0, 0, 0}, QRect(260, 100, 150, 110)},
            {"rotated", 300, 3, {0, 0, 17}, QRect(240, 110, 160, 120)},
            {"tilted", 300, 3, {35, -40, 8}, QRect(240, 110, 160, 120)},
            {"small", 90, 1, {0, 0, 0}, QRect(300, 160, 60, 30)},
        };
        for (const Case &c : cases) {
            EdgeError errors[2];
            for (const bool sharp : {true, false}) {
                Session s;
                const QString scene = s.newV4Scene();
                const QString k = put(s, scene, QStringLiteral("t"), QStringLiteral("Sofa"), face(s), c.size, sharp, 0, 0, c.scale);
                s.run(k + QStringLiteral("*GEOM*LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL SET CENTER"));
                s.run(k + QStringLiteral("*GEOM*LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL SET MIDDLE"));
                s.run(k + QStringLiteral("*TRANSFORMATION*ROTATION SET %1 %2 %3").arg(c.rotation[0]).arg(c.rotation[1]).arg(c.rotation[2]));
                const Frame f = frame(s, scene);
                QVERIFY(!f.image.isNull());
                const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
                QVERIFY(item);
                QCOMPARE(bool(item->sharp), sharp);
                // Nothing is reported for a shaped text; without the shaper, that alone (TV§5.1).
                QVERIFY2(m_shaper ? f.scene.approximations.isEmpty()
                                  : f.scene.approximations.size() == 1 && f.scene.approximations[0].contains(QLatin1String("without OpenType shaping")),
                         qPrintable(f.scene.approximations.join(u'\n')));
                const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
                QVERIFY(text);
                const QImage exact = exactCoverage(f.scene, *item, *text, f.image.size(), c.crop);
                errors[sharp ? 0 : 1] = edgeError(f.image, exact, c.crop);
                QVERIFY(errors[sharp ? 0 : 1].pixels > 60);
                if (!dir.isEmpty()) {
                    QVERIFY(enlarged(f.image, c.crop, 8).save(QStringLiteral("%1/edges_%2_%3.png").arg(dir, QLatin1String(c.name), sharp ? QStringLiteral("sharp") : QStringLiteral("geometry"))));
                    if (sharp) {
                        QImage ex(c.crop.size() * 8, QImage::Format_RGB32);
                        for (int y = 0; y < ex.height(); ++y)
                            for (int x = 0; x < ex.width(); ++x) {
                                const int v = exact.constScanLine(y / 8)[x / 8];
                                ex.setPixel(x, y, qRgb(v, v, v));
                            }
                        QVERIFY(ex.save(QStringLiteral("%1/edges_%2_exact.png").arg(dir, QLatin1String(c.name))));
                    }
                }
            }
            qInfo("%s (%s): against the exact coverage — Sharp rms %.2f / 255, worst %d; Geometry rms %.2f / 255, worst %d (%lld pixels)", c.name,
                  qPrintable(m_renderer->backendName()), errors[0].rms, errors[0].worst, errors[1].rms, errors[1].worst, qlonglong(errors[0].pixels));
            // 16 coverage samples per pixel leave an rms error of 7 … 15 / 255 over a text's pixels
            // (coverageRule); Sharp has to be clearly better, and better than the triangles.
            QVERIFY2(errors[0].rms < 6.0, qPrintable(QString::number(errors[0].rms)));
            QVERIFY2(errors[0].rms <= errors[1].rms, "Sharp is worse than Geometry");
        }
    }

    // TV§12 item 6: font size 12 at container scale 10 and font size 120 at scale 1 are the same picture.
    void sizeIndependence()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        QImage pictures[2];
        for (int i = 0; i < 2; ++i) {
            Session s;
            const QString scene = s.newV4Scene();
            const QString k = put(s, scene, QStringLiteral("t"), QStringLiteral("Affix 12"), face(s), i ? 1200 : 120, true, -300, -40, i ? 1 : 10);
            s.run(k + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 0 5"));
            const Frame f = frame(s, scene);
            QVERIFY(itemOf(f.scene, QStringLiteral("t")) && itemOf(f.scene, QStringLiteral("t"))->sharp);
            pictures[i] = f.image;
        }
        const auto [worst, mean] = difference(pictures[0], pictures[1]);
        qInfo("font size 12 × scale 10 against font size 120 × scale 1: worst %d / 255, mean %.4f", worst, mean);
        QVERIFY(worst <= 2);
        // Something was drawn.
        int covered = 0;
        for (int y = 0; y < pictures[0].height(); ++y)
            for (int x = 0; x < pictures[0].width(); ++x)
                covered += qAlpha(pictures[0].pixel(x, y)) == 255 ? 1 : 0;
        QVERIFY(covered > 5000);
    }

    // TV§7.1: depth and key as a geometry of the container — hidden behind an opaque surface in
    // front of it, drawn over one behind it; the key is the coverage.
    void depthAndKey()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        for (const bool sharp : {true, false}) {
            for (const double z : {-20.0, 20.0}) {
                Session s;
                const QString scene = s.newV4Scene();
                // In tree order the rectangle comes after the text: only the depth decides.
                const QString k = put(s, scene, QStringLiteral("t"), QStringLiteral("HHH"), face(s), 1200, sharp, -150, -40);
                const QString r = s.container(scene, QStringLiteral("r"));
                s.run(r + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
                s.run(r + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
                s.run(r + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 0 0 1"));
                s.run(r + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
                s.run(r + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 %1").arg(z));
                s.run(r + QStringLiteral("*TRANSFORMATION*SCALING SET 3 1 1"));
                Q_UNUSED(k);
                const Frame f = frame(s, scene);
                const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
                QVERIFY(item);
                QCOMPARE(bool(item->sharp), sharp);
                if (sharp) {
                    QVERIFY(item->transparent && item->sharpOpaque && item->depthWithColour);
                }
                // A pixel inside a stem of the first H, and one beside the text on the rectangle.
                const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
                const QRect crop(0, 0, f.image.width(), f.image.height());
                const QImage exact = exactCoverage(f.scene, *item, *text, f.image.size(), crop);
                QPoint inside(-1, -1);
                for (int y = 2; y < exact.height() - 2 && inside.x() < 0; ++y)
                    for (int x = 2; x < exact.width() - 2 && inside.x() < 0; ++x) {
                        bool all = true;
                        for (int dy = -2; dy <= 2; ++dy)
                            for (int dx = -2; dx <= 2; ++dx)
                                all = all && exact.constScanLine(y + dy)[x + dx] == 255;
                        if (all)
                            inside = {x, y};
                    }
                QVERIFY(inside.x() >= 0);
                const QRgb px = f.image.pixel(inside);
                QCOMPARE(qAlpha(px), 255);
                if (z < 0) // the rectangle is behind: the text's white
                    QVERIFY2(qRed(px) > 250 && qGreen(px) > 250 && qBlue(px) > 250, qPrintable(QString::number(px, 16)));
                else       // in front: the rectangle's red, although it was drawn first or second
                    QVERIFY2(qRed(px) > 250 && qGreen(px) < 5 && qBlue(px) < 5, qPrintable(QString::number(px, 16)));
            }
        }
        // Coplanar with an opaque rectangle (2D graphics: everything at z = 0): the later one in
        // draw order wins, as for the text's triangles — whichever of the two is made first.
        int textWins = 0;
        for (const bool textFirst : {true, false}) {
            QRgb seen[2] = {0, 0};
            for (const bool sharp : {true, false}) {
                Session s;
                const QString scene = s.newV4Scene();
                const auto rectangle = [&] {
                    const QString r = s.container(scene, QStringLiteral("r"));
                    s.run(r + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
                    s.run(r + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
                    s.run(r + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 0 0 1"));
                    s.run(r + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
                    s.run(r + QStringLiteral("*TRANSFORMATION*SCALING SET 3 1 1"));
                };
                if (!textFirst)
                    rectangle();
                put(s, scene, QStringLiteral("t"), QStringLiteral("HHH"), face(s), 1200, sharp, -150, -40);
                if (textFirst)
                    rectangle();
                const Frame f = frame(s, scene);
                const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
                QVERIFY(item);
                QCOMPARE(bool(item->sharp), sharp);
                const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
                const QRect crop(0, 0, f.image.width(), f.image.height());
                const QImage exact = exactCoverage(f.scene, *item, *text, f.image.size(), crop);
                QPoint inside(-1, -1);
                for (int y = 2; y < exact.height() - 2 && inside.x() < 0; ++y)
                    for (int x = 2; x < exact.width() - 2 && inside.x() < 0; ++x) {
                        bool all = true;
                        for (int dy = -2; dy <= 2; ++dy)
                            for (int dx = -2; dx <= 2; ++dx)
                                all = all && exact.constScanLine(y + dy)[x + dx] == 255;
                        if (all)
                            inside = {x, y};
                    }
                QVERIFY(inside.x() >= 0);
                seen[sharp ? 0 : 1] = f.image.pixel(inside);
            }
            QVERIFY2(seen[0] == seen[1], qPrintable(QStringLiteral("coplanar, text made %1: Sharp %2, Geometry %3")
                                                        .arg(textFirst ? QStringLiteral("first") : QStringLiteral("last")).arg(seen[0], 0, 16).arg(seen[1], 0, 16)));
            textWins += qGreen(seen[0]) > 250;
        }
        QCOMPARE(textWins, 1); // one order shows the text, the other the rectangle
        // The key: without anything behind, the frame's alpha is the glyphs' coverage.
        Session s;
        const QString scene = s.newV4Scene();
        const QString container = put(s, scene, QStringLiteral("t"), QStringLiteral("HHH"), face(s), 1200, true, -150, -40);
        const Frame f = frame(s, scene);
        const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
        const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
        const QRect crop(0, 0, f.image.width(), f.image.height());
        const EdgeError e = edgeError(f.image, exactCoverage(f.scene, *item, *text, f.image.size(), crop), crop);
        QVERIFY2(e.rms < 5.0 && e.worst < 64, qPrintable(QStringLiteral("rms %1 worst %2").arg(e.rms).arg(e.worst)));
        // The container's alpha multiplies as for any geometry.
        QCOMPARE(s.run(container + QStringLiteral("*ALPHA SET ALPHA*ALPHA")), QString());
        QCOMPARE(s.run(container + QStringLiteral("*ALPHA*ALPHA SET 50")), QString());
        const Frame half = frame(s, scene);
        const DrawItem *halfItem = itemOf(half.scene, QStringLiteral("t"));
        QVERIFY(halfItem && halfItem->sharp && !halfItem->sharpOpaque);
        int most = 0;
        for (int y = 0; y < half.image.height(); ++y)
            for (int x = 0; x < half.image.width(); ++x)
                most = std::max(most, qAlpha(half.image.pixel(x, y)));
        QVERIFY2(std::abs(most - 128) <= 1, qPrintable(QString::number(most)));
    }

    // TV§7.3: the text colour — unlit without a material; multiplied with a V4 material's base
    // colour, RGBA by RGBA, and lit by it. Sharp and Geometry agree.
    void colourAndMaterial()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        // The colour of the middle of a wide stem: an "I" at a large size.
        const auto middle = [&](Session &s, const QString &scene, QRgb *out, const DrawItem **itemOut, Frame &f) {
            f = frame(s, scene);
            const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
            *itemOut = item;
            if (!item)
                return false;
            const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
            const QRect crop(0, 0, f.image.width(), f.image.height());
            const QImage exact = exactCoverage(f.scene, *item, *text, f.image.size(), crop);
            for (int y = 3; y < exact.height() - 3; ++y)
                for (int x = 3; x < exact.width() - 3; ++x) {
                    bool all = true;
                    for (int dy = -3; dy <= 3; ++dy)
                        for (int dx = -3; dx <= 3; ++dx)
                            all = all && exact.constScanLine(y + dy)[x + dx] == 255;
                    if (all) {
                        *out = f.image.pixel(x, y);
                        return true;
                    }
                }
            return false;
        };
        const auto build = [&](Session &s, bool sharp, bool material, const QString &textColour, const QString &base, bool lit) {
            const QString scene = s.newV4Scene();
            const QString k = put(s, scene, QStringLiteral("t"), QStringLiteral("I"), face(s), 3000, sharp, -40, -100);
            s.run(k + QStringLiteral("*GEOM*EDITOR*SELECT ALL"));
            s.run(k + QStringLiteral("*GEOM*EDITOR*COLOR SET ") + textColour);
            if (material) {
                s.run(k + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
                s.run(k + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET ") + base);
                s.run(k + QStringLiteral("*MATERIAL_DEFINITION*LIT SET ") + (lit ? QStringLiteral("1") : QStringLiteral("0")));
            }
            return scene;
        };
        // The same surface as a rectangle with a material of the expected colour.
        const auto rectangle = [&](const QString &base, bool lit, QRgb *out) {
            Session s;
            const QString scene = s.newV4Scene();
            const QString r = s.container(scene, QStringLiteral("r"));
            s.run(r + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            s.run(r + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
            s.run(r + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET ") + base);
            s.run(r + QStringLiteral("*MATERIAL_DEFINITION*LIT SET ") + (lit ? QStringLiteral("1") : QStringLiteral("0")));
            const Frame f = frame(s, scene);
            *out = f.image.pixel(f.image.width() / 2, f.image.height() / 2);
        };
        const auto close = [](QRgb a, QRgb b, int tolerance) {
            return std::abs(qRed(a) - qRed(b)) <= tolerance && std::abs(qGreen(a) - qGreen(b)) <= tolerance && std::abs(qBlue(a) - qBlue(b)) <= tolerance
                && std::abs(qAlpha(a) - qAlpha(b)) <= tolerance;
        };
        const auto hex = [](QRgb c) { return QString::number(c, 16); };
        for (const bool sharp : {true, false}) {
            const DrawItem *item = nullptr;
            Frame f;
            QRgb px = 0, expected = 0;
            // No material: the text colour, unlit.
            {
                Session s;
                const QString scene = build(s, sharp, false, QStringLiteral("0.25 0.5 1 1"), QString(), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QCOMPARE(bool(item->sharp), sharp);
                QCOMPARE(item->material.kind, MaterialInfo::White);
                expected = qRgba(64, 128, 255, 255); // as stored (TV§14.1 D), not through the output curve
                QVERIFY2(close(px, expected, 1), qPrintable(hex(px) + u' ' + hex(expected)));
                QCOMPARE(f.scene.approximations.isEmpty(), m_shaper);
            }
            // An unlit Phong material: base colour × text colour.
            {
                Session s;
                const QString scene = build(s, sharp, true, QStringLiteral("0.5 1 0.5 1"), QStringLiteral("1 0.5 0.5 1"), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QCOMPARE(item->material.kind, MaterialInfo::Phong);
                rectangle(QStringLiteral("0.5 0.5 0.25 1"), false, &expected);
                QVERIFY2(close(px, expected, 1), qPrintable(hex(px) + u' ' + hex(expected)));
            }
            // A lit Phong material: the product is what the material lights.
            {
                Session s;
                const QString scene = build(s, sharp, true, QStringLiteral("0.5 1 0.5 1"), QStringLiteral("1 0.5 0.5 1"), true);
                QVERIFY(middle(s, scene, &px, &item, f));
                rectangle(QStringLiteral("0.5 0.5 0.25 1"), true, &expected);
                QVERIFY2(close(px, expected, 2), qPrintable(hex(px) + u' ' + hex(expected)));
                QRgb unlit = 0;
                rectangle(QStringLiteral("0.5 0.5 0.25 1"), false, &unlit);
                QVERIFY2(!close(expected, unlit, 2), "the default light does not change the material: the case tests nothing");
            }
            // The text colour's alpha multiplies the alpha.
            {
                Session s;
                const QString scene = build(s, sharp, true, QStringLiteral("1 1 1 0.5"), QStringLiteral("1 1 1 1"), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QVERIFY2(std::abs(qAlpha(px) - 128) <= 1, qPrintable(hex(px)));
                QVERIFY(item->transparent);
                QVERIFY(!item->sharpOpaque);
            }
        }
        // The numbers measured on 2026-12-15 (TV§14.1 D, vectors `colour`), both methods: no
        // material, the text colour as stored; an unlit Phong material, base × text per channel
        // in linear light, shown through the output curve (exponent 1 / 2.2); the alpha of the
        // base colour multiplies the text's alpha; a text turned 180° about y is not drawn.
        for (const bool sharp : {true, false}) {
            const DrawItem *item = nullptr;
            Frame f;
            QRgb px = 0;
            const auto is = [&](int r, int g, int b, int a) {
                return std::abs(qRed(px) - r) <= 1 && std::abs(qGreen(px) - g) <= 1 && std::abs(qBlue(px) - b) <= 1 && std::abs(qAlpha(px) - a) <= 1;
            };
            {
                Session s;
                const QString scene = build(s, sharp, false, QStringLiteral("1 0.5 0.25 1"), QString(), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QVERIFY2(is(255, 127, 64, 255), qPrintable(hex(px)));
            }
            {
                Session s;
                const QString scene = build(s, sharp, true, QStringLiteral("1 0.5 0.25 1"), QStringLiteral("1 1 1 1"), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QVERIFY2(is(255, 186, 136, 255), qPrintable(hex(px)));
            }
            {
                Session s;
                const QString scene = build(s, sharp, true, QStringLiteral("1 0.5 0.25 1"), QStringLiteral("0.5 1 0.5 1"), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QVERIFY2(is(186, 186, 99, 255), qPrintable(hex(px)));
            }
            {
                Session s;
                const QString scene = build(s, sharp, true, QStringLiteral("1 1 1 1"), QStringLiteral("1 1 1 0.5"), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QVERIFY2(std::abs(qAlpha(px) - 127) <= 1, qPrintable(hex(px)));
                QVERIFY(item->transparent);
            }
            {
                Session s;
                const QString scene = build(s, sharp, false, QStringLiteral("1 1 1 1"), QString(), false);
                QVERIFY(middle(s, scene, &px, &item, f));
                QCOMPARE(qAlpha(px), 255);
                int drawn = 0;
                for (int y = 0; y < f.image.height(); ++y)
                    for (int x = 0; x < f.image.width(); ++x)
                        drawn += qAlpha(f.image.pixel(x, y)) > 0;
                QVERIFY(drawn > 100);
                // Turned about its own stem: the same place on the screen, the back towards the camera.
                const QString k = s.payload(scene + QStringLiteral("*TREE*$t GET")).isEmpty() ? QString() : scene + QStringLiteral("*TREE*$t");
                QVERIFY(!s.run(k + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 180 0")).startsWith(QLatin1String("ERROR")));
                const Frame back = frame(s, scene);
                drawn = 0;
                for (int y = 0; y < back.image.height(); ++y)
                    for (int x = 0; x < back.image.width(); ++x)
                        drawn += qAlpha(back.image.pixel(x, y)) > 0;
                QCOMPARE(drawn, 0);
            }
        }
        // A ligature takes the colour of its first character (TV§5.4's rule for records).
        if (m_shaper) {
            Session s;
            const QString scene = s.newV4Scene();
            put(s, scene, QStringLiteral("t"), QStringLiteral("fi"), face(s), 600, true);
            LiveNode *n = s.node(scene, QStringLiteral("t"));
            QVERIFY(n);
            n->geometry.v4CharColor = {{1, 0, 0, 1}, {0, 1, 0, 1}}; // before the text's first drawing: nothing is cached yet
            const auto sharp = s.live(scene).sharpText(*n);
            QVERIFY(sharp);
            QCOMPARE(sharp->quadCount(), 1);
            QVERIFY(sharp->vertexTint);
            for (const SharpVertex &v : sharp->vertices) {
                QCOMPARE(v.r, 1.0f);
                QCOMPARE(v.g, 0.0f);
            }
        }
    }

    // M7 (TV§6): a text with several sizes, colours and faces, a superscript, a subscript and
    // an underline, set by the commands and drawn by both methods: the same picture but for
    // the edges. OBC_TV_GRAB_DIR=<dir> saves both.
    void perCharacterPicture()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        QString boldPath = dejaVuPath();
        boldPath.replace(QLatin1String("DejaVuSans.ttf"), QLatin1String("DejaVuSans-Bold.ttf"));
        QImage pictures[2];
        for (const bool sharp : {true, false}) {
            Session s;
            const QString scene = s.newV4Scene();
            const QString bold = QFile::exists(boldPath) ? addFace(*s.store, "DejaVu Sans Bold", boldPath) : QString();
            //                            0123456789 1         2
            //                            M i x e d _ s i z e s ↵ E = m c 2 _ H 2 O _ u n d e r
            const QString k = put(s, scene, QStringLiteral("t"), QStringLiteral("Mixed sizes\nE=mc2 H2O under"), face(s), 600, sharp, -300, 40);
            const auto on = [&](int b, int e, const QString &command) {
                QCOMPARE(s.run(k + QStringLiteral("*GEOM*EDITOR*SELECT SET %1 %2").arg(b).arg(e)), QString());
                QCOMPARE(s.run(k + QStringLiteral("*GEOM*EDITOR*") + command), QString());
            };
            on(0, 5, QStringLiteral("FONT_SIZE SET 900"));
            on(0, 5, QStringLiteral("COLOR SET 1 0.3 0.2 1"));
            if (!bold.isEmpty())
                on(6, 11, QStringLiteral("FONT_FACE SET ") + bold);
            on(16, 17, QStringLiteral("MODIFIER SET SUPERSCRIPT"));
            on(19, 20, QStringLiteral("MODIFIER SET SUBSCRIPT"));
            on(22, 27, QStringLiteral("UNDERLINE SET 1"));
            on(22, 27, QStringLiteral("COLOR SET 0.3 1 0.4 1"));
            const Frame f = frame(s, scene);
            const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
            QVERIFY(item);
            QCOMPARE(bool(item->sharp), sharp);
            const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
            QCOMPARE(int(text->bars.size()), 1);
            QVERIFY(near(text->glyphs[0].scale, 1.5 * text->glyphs[5].scale, 1e-9));
            if (!bold.isEmpty())
                QVERIFY(text->glyphs[5].font != text->glyphs[0].font);
            if (sharp)
                QCOMPARE(item->sharp->quadCount(), int(text->glyphs.size()) + 1);
            pictures[sharp ? 0 : 1] = f.image;
            if (const QString dir = qEnvironmentVariable("OBC_TV_GRAB_DIR"); !dir.isEmpty()) {
                QImage shown(f.image.size(), QImage::Format_RGB32); // over a dark ground: white text shows
                shown.fill(qRgb(38, 40, 48));
                QPainter(&shown).drawImage(0, 0, f.image);
                QVERIFY(shown.save(dir + (sharp ? QStringLiteral("/text_v4_per_character_sharp.png") : QStringLiteral("/text_v4_per_character_geometry.png"))));
            }
        }
        // The colours of the three kinds of characters are there in both, in like amounts.
        const auto count = [](const QImage &image, int r, int g, int b) {
            int n = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x) {
                    const QRgb p = image.pixel(x, y);
                    n += qAlpha(p) == 255 && std::abs(qRed(p) - r) <= 2 && std::abs(qGreen(p) - g) <= 2 && std::abs(qBlue(p) - b) <= 2;
                }
            return n;
        };
        for (const auto &[r, g, b] : {std::tuple{255, 77, 51}, std::tuple{77, 255, 102}, std::tuple{255, 255, 255}}) {
            const int a = count(pictures[0], r, g, b), c = count(pictures[1], r, g, b);
            QVERIFY2(a > 200 && c > 200 && std::abs(a - c) < 0.1 * a, qPrintable(QStringLiteral("%1 %2").arg(a).arg(c)));
        }
        const auto [worst, mean] = difference(pictures[0], pictures[1]);
        Q_UNUSED(worst);
        QVERIFY2(mean < 1.0, qPrintable(QString::number(mean)));
    }

    // The other passes see a Sharp text as its glyph triangles: it casts a shadow of the glyphs'
    // shape, not of its quads, and is picked by its glyphs; with shadow maps in the frame the
    // text itself is drawn by the extended variant of the Sharp shader.
    void shadowsAndIds()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        Session s;
        const QString scene = s.newV4Scene();
        s.run(scene + QStringLiteral("*ENVIRONMENT_MAP*INTENSITY SET 0"));
        s.run(scene + QStringLiteral("*GLOBALS*SSR SET 0"));
        const QString ground = s.container(scene, QStringLiteral("ground"));
        s.run(ground + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        s.run(ground + QStringLiteral("*GEOM*width SET 900"));
        s.run(ground + QStringLiteral("*GEOM*height SET 600"));
        s.run(ground + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 -200"));
        s.run(ground + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"));
        s.run(ground + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 1 1 1"));
        s.run(ground + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS SET 1"));
        s.run(ground + QStringLiteral("*SHADOW_RECEIVER SET SHADOW_RECEIVER*SHADOW_RECEIVER"));
        const QString text = put(s, scene, QStringLiteral("t"), QStringLiteral("H"), face(s), 3000, true, -110, -110);
        s.run(text + QStringLiteral("*SHADOW_CASTER SET SHADOW_CASTER*SHADOW_CASTER"));
        const QString light = s.container(scene, QStringLiteral("light"));
        s.run(light + QStringLiteral("*LIGHT CREATE DirectionalLight"));
        s.run(light + QStringLiteral("*LIGHT*SHADOW_ENABLED SET 1"));

        EvalOptions eo;
        eo.animate = false;
        const EvaluatedScene e = SceneEvaluator::evaluate(s.live(scene), eo);
        RenderOptions ro;
        ro.size = {640, 360};
        ro.idPass = true;
        const RenderResult r = m_renderer->render(e, ro);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!m_renderer->sceneRenderer().shadowAtlasSize().isEmpty());
        const DrawItem *item = itemOf(e, QStringLiteral("t"));
        QVERIFY(item && item->sharp && item->castsShadow);
        const auto layout = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
        QVERIFY(layout);
        const QRect all(0, 0, r.image.width(), r.image.height());
        const QImage exact = exactCoverage(e, *item, *layout, r.image.size(), all);
        // The outline in world space (the container has no rotation or scale).
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        for (const TextGlyph &g : layout->glyphs)
            path.addPath((QTransform::fromScale(g.scale, g.scale) * QTransform::fromTranslate(g.x - 110, g.y - 110)).map(g.font->outline(g.index)));
        const QRectF box = path.boundingRect();
        const auto pixelOf = [&](double x, double y, double z) {
            const Vec3d n = e.camera.viewProjection().mapPoint({x, y, z});
            return QPoint(int(std::floor((n.x + 1) / 2 * r.image.width())), int(std::floor((1 - n.y) / 2 * r.image.height())));
        };
        const auto clearOfText = [&](QPoint p) {
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    const QPoint q = p + QPoint(dx, dy);
                    if (!all.contains(q) || exact.constScanLine(q.y())[q.x()] != 0)
                        return false;
                }
            return true;
        };
        // Ground points behind the glyph (in its shadow: the light travels along −z) and behind
        // the gaps of its box (lit), each well away from the outline, where the text does not hide them.
        int shadowed = 0, lit = 0, darkest = 255, brightestShadow = 0, dimmestLit = 255;
        for (double y = box.top() + 5; y < box.bottom(); y += 10)
            for (double x = box.left() + 5; x < box.right(); x += 10) {
                int inside = 0;
                for (const QPointF d : {QPointF(0, 0), QPointF(12, 0), QPointF(-12, 0), QPointF(0, 12), QPointF(0, -12)})
                    inside += path.contains(QPointF(x, y) + d) ? 1 : 0;
                if (inside != 0 && inside != 5)
                    continue; // near the outline
                const QPoint p = pixelOf(x, y, -200);
                if (!all.contains(p) || !clearOfText(p))
                    continue;
                const int v = qRed(r.image.pixel(p));
                if (inside) {
                    ++shadowed;
                    brightestShadow = std::max(brightestShadow, v);
                    darkest = std::min(darkest, v);
                } else {
                    ++lit;
                    dimmestLit = std::min(dimmestLit, v);
                }
            }
        qInfo("shadow of a Sharp text: %d ground points behind the glyph (%d … %d), %d behind the gaps of its box (from %d)", shadowed, darkest, brightestShadow, lit,
              dimmestLit);
        QVERIFY(shadowed >= 3 && lit >= 3);
        QVERIFY2(brightestShadow + 40 < dimmestLit, "the shadow does not have the glyph's shape");
        // The id picture: inside the glyph the text's id everywhere, which is not the ground's.
        QVERIFY(!r.ids.isNull());
        const QPoint onGround = pixelOf(0, -250, -200);
        QVERIFY(all.contains(onGround));
        const QRgb groundId = r.ids.pixel(onGround);
        QVERIFY((groundId & 0xffffff) != 0);
        QRgb textId = 0;
        int picked = 0, wrong = 0;
        for (int y = 0; y < exact.height(); ++y)
            for (int x = 0; x < exact.width(); ++x) {
                if (exact.constScanLine(y)[x] != 255)
                    continue;
                if (!picked)
                    textId = r.ids.pixel(x, y);
                ++picked;
                wrong += r.ids.pixel(x, y) != textId;
            }
        QVERIFY(picked > 1000);
        QCOMPARE(wrong, 0);
        QVERIFY((textId & 0xffffff) != 0 && textId != groundId);
    }

    // The per-character effects of the TFx plugins move a Sharp text's quads as they move the
    // triangles: a turned and shifted character is drawn in the same place by both methods.
    void characterEffects()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        QImage pictures[2];
        for (const bool sharp : {true, false}) {
            Session s;
            const QString scene = s.newV4Scene();
            put(s, scene, QStringLiteral("t"), QStringLiteral("HIH"), face(s), 1200, sharp, -150, -40);
            LiveNode *n = s.node(scene, QStringLiteral("t"));
            QVERIFY(n);
            CharFx fx;
            fx.rotation = {0, 35, 25};
            fx.position = {10, 30, 20};
            fx.used = CharFx::UseTransform;
            QVERIFY(s.live(scene).setCharFx(*n, 1, 0x2 | 0x4 | 0x200, fx)); // position, rotation, the channel bits
            const Frame f = frame(s, scene);
            const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
            QVERIFY(item);
            QCOMPARE(bool(item->sharp), sharp);
            if (sharp) {
                QCOMPARE(item->sharp->quadCount(), 3);
                // The first quad's axes are the text's; the second's are turned out of the plane.
                QCOMPARE(item->sharp->vertices[0].exY, 0.0f);
                QCOMPARE(item->sharp->vertices[0].exZ, 0.0f);
                QVERIFY(std::abs(item->sharp->vertices[4].exY) > 1 && std::abs(item->sharp->vertices[4].exZ) > 1);
                QVERIFY(std::abs(item->sharp->vertices[4].nz) < 0.99f);
            }
            pictures[sharp ? 0 : 1] = f.image;
        }
        // The same picture but for the edges' quality.
        double sum = 0;
        qsizetype n = 0, covered = 0;
        for (int y = 0; y < pictures[0].height(); ++y)
            for (int x = 0; x < pictures[0].width(); ++x) {
                const int a = qAlpha(pictures[0].pixel(x, y)), b = qAlpha(pictures[1].pixel(x, y));
                if (!a && !b)
                    continue;
                sum += std::abs(a - b);
                covered += a == 255 && b == 255;
                ++n;
            }
        qInfo("a turned character, Sharp against Geometry: %lld pixels, mean difference %.2f / 255, %lld fully covered by both", qlonglong(n), sum / n, qlonglong(covered));
        QVERIFY(n > 3000 && covered > 2000);
        QVERIFY2(sum / n < 6.0, qPrintable(QString::number(sum / n)));
    }

    // A V4 text in a scene of the classic pipeline: the same quads, classic blending.
    void classicPipeline()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        Session s;
        const QString scene = s.payload(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        s.run(scene + QStringLiteral("*RENDERENGINE_VERSION SET V3"));
        put(s, scene, QStringLiteral("t"), QStringLiteral("Sofa"), face(s), 600, true, -80, -20);
        Frame f;
        {
            EvalOptions eo;
            eo.animate = false;
            f.scene = SceneEvaluator::evaluate(s.live(scene), eo);
            RenderOptions ro;
            ro.size = {640, 360};
            ro.keepAlpha = true; // the key, as a GFX channel's picture keeps it
            const RenderResult r = m_renderer->render(f.scene, ro);
            QVERIFY2(r.ok, qPrintable(r.error));
            f.image = r.image;
        }
        QCOMPARE(f.scene.engine, RenderEngine::V3);
        const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
        QVERIFY(item && item->sharp);
        const auto text = s.live(scene).textGeometry(*s.node(scene, QStringLiteral("t")));
        const QRect all(0, 0, f.image.width(), f.image.height());
        const EdgeError e = edgeError(f.image, exactCoverage(f.scene, *item, *text, f.image.size(), all), all);
        qInfo("classic pipeline: Sharp against the exact coverage: rms %.2f / 255, worst %d (%lld pixels)", e.rms, e.worst, qlonglong(e.pixels));
        QVERIFY(e.pixels > 500);
        QVERIFY2(e.rms < 6.0, qPrintable(QString::number(e.rms)));
    }

    // TV§11 item 14: what is reported approximate — a stand-in font, a character the face
    // lacks, a text without the shaper, a font effect that is not drawn; nothing else.
    void approximateReports()
    {
        const auto reports = [&](Session &s, const QString &scene) {
            EvalOptions eo;
            eo.animate = false;
            return SceneEvaluator::evaluate(s.live(scene), eo).approximations;
        };
        {
            Session s;
            const QString scene = s.newV4Scene();
            put(s, scene, QStringLiteral("t"), QStringLiteral("Affix"), face(s), 600, true);
            put(s, scene, QStringLiteral("g"), QStringLiteral("Affix"), face(s), 600, false);
            const QStringList r = reports(s, scene);
            if (m_shaper)
                QVERIFY2(r.isEmpty(), qPrintable(r.join(u'\n')));
            else
                QVERIFY2(r.size() == 1 && r[0].contains(QLatin1String("without OpenType shaping")), qPrintable(r.join(u'\n')));
        }
        {
            // No face: the stand-in font (TV§4.4).
            Session s;
            const QString scene = s.newV4Scene();
            put(s, scene, QStringLiteral("t"), QStringLiteral("Affix"), QString(), 600, true);
            const QStringList r = reports(s, scene);
            QVERIFY2(r.size() == 1 && r[0].contains(QLatin1String("stand-in font")), qPrintable(r.join(u'\n')));
        }
        {
            // A character the face lacks.
            Session s;
            const QString scene = s.newV4Scene();
            put(s, scene, QStringLiteral("t"), QStringLiteral("A") + QString::fromUcs4(U"\U00010400"), face(s), 600, true);
            const QStringList r = reports(s, scene);
            QVERIFY2(r.filter(QStringLiteral(".notdef")).size() == 1, qPrintable(r.join(u'\n')));
        }
        {
            // TV§8: a font effect record that is not neutral is kept, not drawn, and reported.
            Session s;
            const QString scene = s.newV4Scene();
            put(s, scene, QStringLiteral("t"), QStringLiteral("Affix"), face(s), 600, true);
            LiveNode *n = s.node(scene, QStringLiteral("t"));
            QVERIFY(n && !n->geometry.v4UndrawnEffects);
            n->geometry.v4UndrawnEffects = true;
            const QStringList r = reports(s, scene);
            QVERIFY2(r.filter(QStringLiteral("variable-font coordinates")).size() == 1, qPrintable(r.join(u'\n')));
        }
    }

    // An unchanged text uploads nothing; a changed text uploads its own quads and nothing of
    // the other texts or of the glyph curves it shares with them.
    void uploads()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        Session s;
        const QString f = face(s);
        const QString scene = s.newV4Scene();
        QStringList texts;
        for (int i = 0; i < 6; ++i)
            texts << put(s, scene, QStringLiteral("t%1").arg(i), QStringLiteral("Text number %1").arg(i), f, 200, true, -300, 150 - 50 * i);
        const SceneRenderer &r = m_renderer->sceneRenderer();
        QVERIFY(!frame(s, scene).image.isNull());
        quint64 curves0 = 0, bytes0 = 0, meshes0 = 0;
        r.sharpUploads(&curves0, &bytes0, &meshes0);
        QVERIFY(meshes0 >= 6);
        for (int i = 0; i < 3; ++i)
            QVERIFY(!frame(s, scene).image.isNull());
        quint64 curves1 = 0, bytes1 = 0, meshes1 = 0;
        r.sharpUploads(&curves1, &bytes1, &meshes1);
        QCOMPARE(curves1, curves0);
        QCOMPARE(meshes1, meshes0);
        // Known characters in another order: one text's quads, no curves.
        s.run(texts[2] + QStringLiteral("*GEOM*UTF8_TEXT SET number Text 2"));
        QVERIFY(!frame(s, scene).image.isNull());
        quint64 curves2 = 0, bytes2 = 0, meshes2 = 0;
        r.sharpUploads(&curves2, &bytes2, &meshes2);
        QCOMPARE(curves2, curves1);
        QCOMPARE(bytes2, bytes1);
        QCOMPARE(meshes2, meshes1 + 1);
        // A character never drawn: its curves, as the rows they are in — not the store again.
        const qsizetype before = SharpGlyphs::instance().texels();
        s.run(texts[3] + QStringLiteral("*GEOM*UTF8_TEXT SET Text ") + QChar(0x0416) + QChar(0x042F));
        QVERIFY(!frame(s, scene).image.isNull());
        quint64 curves3 = 0, bytes3 = 0, meshes3 = 0;
        r.sharpUploads(&curves3, &bytes3, &meshes3);
        const qsizetype after = SharpGlyphs::instance().texels();
        QVERIFY(after > before);
        QCOMPARE(curves3, curves2 + 1);
        QCOMPARE(meshes3, meshes2 + 1);
        const qsizetype rows = (after + SharpGlyphs::Width - 1) / SharpGlyphs::Width - before / SharpGlyphs::Width;
        QCOMPARE(qsizetype(bytes3 - bytes2), rows * SharpGlyphs::Width * 16);
        QVERIFY(qsizetype(bytes3 - bytes2) < qsizetype(bytes0) || before < SharpGlyphs::Width);
    }

    // OBC_TV_BENCH=1: 200 Sharp texts of 14 characters at 1920 × 1080 (every third on a Phong
    // material): a still scene, and one text changed per frame. OBC_TV_BENCH_METHOD=GEOMETRY:
    // the same scene as triangles, to compare; OBC_TV_BENCH_TEXTS=n.
    void bench()
    {
        if (qgetenv("OBC_TV_BENCH").isEmpty())
            QSKIP("set OBC_TV_BENCH=1 to run the benchmark");
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        const int count = qEnvironmentVariableIntValue("OBC_TV_BENCH_TEXTS") > 0 ? qEnvironmentVariableIntValue("OBC_TV_BENCH_TEXTS") : 200;
        const bool sharp = qEnvironmentVariable("OBC_TV_BENCH_METHOD") != QLatin1String("GEOMETRY");
        Session s;
        const QString f = face(s);
        const QString scene = s.newV4Scene();
        const QString alphabet = QStringLiteral("ABCDEFGHIJKLMNOPRSTUWZabcdefghijklmnoprstuwzĄĆĘŁŃÓŚŹŻąćęłńóśźż0123456789");
        quint32 seed = 12345;
        const auto word = [&](int n) {
            QString w;
            for (int i = 0; i < n; ++i) {
                seed = seed * 1664525u + 1013904223u;
                w += alphabet[int((seed >> 8) % quint32(alphabet.size()))];
            }
            return w;
        };
        QStringList containers;
        const int columns = 10;
        for (int i = 0; i < count; ++i) {
            const QString c = put(s, scene, QStringLiteral("t%1").arg(i), word(14), f, 180, sharp, -520 + (i % columns) * 108, 270 - (i / columns) * 27, 0.62);
            containers << c;
            if (i % 3 == 0) {
                s.run(c + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
                s.run(c + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 1 0.8 0.3 1"));
            }
        }
        RenderOptions ro;
        ro.size = {1920, 1080};
        ro.readback = false;
        EvalOptions eo;
        eo.animate = false;
        const auto percentile = [](QList<double> v, double p) {
            std::sort(v.begin(), v.end());
            return v[std::min<qsizetype>(v.size() - 1, qsizetype(p * v.size()))];
        };
        QElapsedTimer timer;
        timer.start();
        EvaluatedScene e = SceneEvaluator::evaluate(s.live(scene), eo);
        const double firstEval = timer.nsecsElapsed() / 1e6;
        QVERIFY(m_renderer->render(e, ro).ok);
        const double firstFrame = timer.nsecsElapsed() / 1e6;
        int sharpItems = 0, quads = 0;
        for (const DrawItem &item : std::as_const(e.items))
            if (item.sharp) {
                ++sharpItems;
                quads += item.sharp->quadCount();
            }
        const SceneRenderer &r = m_renderer->sceneRenderer();
        quint64 curves0 = 0, bytes0 = 0, meshes0 = 0;
        r.sharpUploads(&curves0, &bytes0, &meshes0);
        QList<double> still, stillCpu, stillGpu;
        for (int i = 0; i < 330; ++i) {
            timer.restart();
            LiveScene &live = s.live(scene);
            if (!SceneEvaluator::update(live, eo, e))
                e = SceneEvaluator::evaluate(live, eo);
            const RenderResult rr = m_renderer->render(e, ro);
            QVERIFY(rr.ok);
            if (i >= 30) {
                still << timer.nsecsElapsed() / 1e6;
                stillCpu << rr.cpuMs;
                stillGpu << rr.gpuMs;
            }
        }
        quint64 curves1 = 0, bytes1 = 0, meshes1 = 0;
        r.sharpUploads(&curves1, &bytes1, &meshes1);
        QCOMPARE(curves1, curves0); // nothing uploaded for 330 unchanged frames
        QCOMPARE(meshes1, meshes0);
        QList<double> changed, changedCommand, changedEvaluate, changedRender;
        for (int i = 0; i < 200; ++i) {
            timer.restart();
            s.run(containers[i % count] + QStringLiteral("*GEOM*UTF8_TEXT SET ") + word(14));
            LiveScene &live = s.live(scene);
            const double t1 = timer.nsecsElapsed() / 1e6;
            e = SceneEvaluator::evaluate(live, eo);
            const double t2 = timer.nsecsElapsed() / 1e6;
            QVERIFY(m_renderer->render(e, ro).ok);
            const double t3 = timer.nsecsElapsed() / 1e6;
            changed << t3;
            changedCommand << t1;
            changedEvaluate << t2 - t1;
            changedRender << t3 - t2;
        }
        quint64 curves2 = 0, bytes2 = 0, meshes2 = 0;
        r.sharpUploads(&curves2, &bytes2, &meshes2);
        qInfo("bench: %s (%s), 1920 × 1080, %d V4 texts of 14 characters, method %s: %d draw items, %d Sharp items, %d glyph quads", qPrintable(m_renderer->backendName()),
              qPrintable(m_renderer->deviceName()), count, sharp ? "Sharp" : "Geometry", int(e.items.size()), sharpItems, quads);
        qInfo("bench: first frame %.1f ms (evaluation %.1f ms); curve store %d glyphs, %.1f kB uploaded in %llu parts; %llu text vertex buffers", firstFrame, firstEval,
              SharpGlyphs::instance().glyphCount(), bytes0 / 1024.0, static_cast<unsigned long long>(curves0), static_cast<unsigned long long>(meshes0));
        qInfo("bench: still scene, 300 frames: p50 %.2f ms, p99 %.2f ms, max %.2f ms (record p50 %.2f ms, GPU p50 %.2f ms, GPU p99 %.2f ms); uploads 0", percentile(still, 0.5),
              percentile(still, 0.99), percentile(still, 1.0), percentile(stillCpu, 0.5), percentile(stillGpu, 0.5), percentile(stillGpu, 0.99));
        qInfo("bench: one text changed per frame, 200 frames: p50 %.2f ms, p99 %.2f ms, max %.2f ms; text vertex buffers uploaded %llu (1 per frame), curve uploads %llu (%.1f kB)",
              percentile(changed, 0.5), percentile(changed, 0.99), percentile(changed, 1.0), static_cast<unsigned long long>(meshes2 - meshes1),
              static_cast<unsigned long long>(curves2 - curves1), (bytes2 - bytes1) / 1024.0);
        qInfo("bench:   of which p50: command and scene update %.2f ms, evaluation of the whole scene %.2f ms, frame %.2f ms", percentile(changedCommand, 0.5),
              percentile(changedEvaluate, 0.5), percentile(changedRender, 0.5));
        if (sharp) {
            QCOMPARE(sharpItems, count);
            QCOMPARE(meshes2 - meshes1, quint64(200)); // the changed text only
            QCOMPARE(curves2, curves1);                // every character was known
            QVERIFY2(percentile(still, 0.99) < 16.7, "a still frame of 200 Sharp texts takes longer than a frame period");
        }
    }
};

QTEST_MAIN(TstTextV4Sharp)
#include "tst_text_v4_sharp.moc"
