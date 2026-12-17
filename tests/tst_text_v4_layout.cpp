// V4 text (specs/render/text-v4.md, cited TV§n), milestones M5 and M6: automatic font size
// (TV§5.6), tabs (TV§5.7), vertical orientation with column progression and script direction
// with bidirectional text (TV§5.8), their commands (TV§3.3), and both rendering methods
// drawing these layouts. Everything is made here with the free DejaVu Sans (it has Hebrew and
// Arabic glyphs). The expected numbers follow from the rules of the specification and that
// font's metrics: they check that the rules are implemented as written, not that the rules
// are the engine's.
// OBC_TV_GRAB_DIR=<dir> saves pictures of the layouts (pictures).
#include "TextV4TestUtil.h"

#include "render/Bidi.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"
#include "render/SharpText.h"

#include <QDir>
#include <QPainter>

using namespace obc;
using namespace obc::native;
using namespace obc::native::el;
using namespace obc::tv4;
using namespace obc::render;

class TstTextV4Layout : public QObject
{
    Q_OBJECT

    std::unique_ptr<OffscreenRenderer> m_renderer;
    QString m_rendererError;
    std::shared_ptr<Font> m_font;
    bool m_shaper = false;
    double m_s = 0;      // object units per font unit at em 60
    double m_ascent = 0; // A, D and the pitch at em 60 (TV§5.2)
    double m_descent = 0, m_pitch = 0;

    double adv(char32_t c) const { return m_font->glyph(m_font->glyphIndex(c)).advance * m_s; }
    static QString face(Session &s) { return addFace(*s.store, "DejaVu Sans", dejaVuPath()); }
    static QList<quint8> levels(const QString &text, bool rtl) { return bidiLevels(text.toUcs4(), rtl); }
    static QList<quint8> bytes(std::initializer_list<int> v)
    {
        QList<quint8> out;
        for (const int x : v)
            out.append(quint8(x));
        return out;
    }
    static const Element *tableOf(Session &s, const QString &scene)
    {
        native::Container *k = s.in.runtime().preorder(*s.scene(scene)).value(0);
        return k ? v4text::table(native::model::geometryObject(const_cast<Element *>(&k->get().el))) : nullptr;
    }
    static bool boxIs(const BoundingBox &b, double x0, double y0, double x1, double y1, double tolerance = 0.001)
    {
        return b.valid && near(b.min[0], x0, tolerance) && near(b.min[1], y0, tolerance) && near(b.max[0], x1, tolerance) && near(b.max[1], y1, tolerance);
    }
    static QByteArray boxText(const BoundingBox &b)
    {
        return QStringLiteral("x %1 … %2, y %3 … %4").arg(b.min[0]).arg(b.max[0]).arg(b.min[1]).arg(b.max[1]).toUtf8();
    }
    // A V4 text's options as the renderer makes them for a fresh text: tab mode TAB_STOP, 240.
    TextLayoutOptions fresh(const QString &text) const
    {
        TextLayoutOptions o = options(m_font, text);
        o.v4TabMode = 3;
        o.v4TabStop = 240;
        return o;
    }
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
    static const DrawItem *itemOf(const EvaluatedScene &e, const QString &path)
    {
        for (const DrawItem &i : e.items)
            if (i.path == path)
                return &i;
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        if (dejaVuPath().isEmpty())
            QSKIP("DejaVu Sans not installed");
        m_font = dejaVuFont();
        QVERIFY(m_font);
        m_shaper = Font::shaperAvailable();
        m_s = 60.0 / m_font->unitsPerEm();
        const V4VerticalMetrics vm = v4VerticalMetrics(*m_font);
        m_ascent = vm.ascent * m_s;
        m_descent = vm.descent * m_s;
        m_pitch = (vm.ascent + vm.descent + vm.lineGap) * m_s;
        QVERIFY(near(m_pitch, 69.8438));
        m_renderer = OffscreenRenderer::create(OffscreenRenderer::Backend::Auto, &m_rendererError);
        qInfo("shaper: %s; renderer: %s", m_shaper ? "HarfBuzz" : "none (the fallback of TV§5.1)",
              m_renderer ? qPrintable(m_renderer->backendName() + QStringLiteral(" / ") + m_renderer->deviceName()) : qPrintable(m_rendererError));
    }

    // ---- TV§3.3: the commands -------------------------------------------------------------------

    void commands()
    {
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face(s));
        const auto get = [&](const char *p) { return s.payload(c + QStringLiteral("*GEOM*%1 GET").arg(QLatin1String(p))); };
        const auto set = [&](const char *p, const char *args) { return s.run(c + QStringLiteral("*GEOM*%1 SET %2").arg(QLatin1String(p), QLatin1String(args))); };
        const auto key = [&](quint32 k) { return tableValue(tableOf(s, sc), k)->payload(); };
        // The live scene follows at its next reading.
        struct Live {
            Session &s;
            const QString sc;
            const LiveGeometry *operator->() const { return &s.node(sc, QStringLiteral("t"))->geometry; }
        };
        QVERIFY(s.node(sc, QStringLiteral("t")));
        const Live geo{s, sc};

        // AUTO_FONT_SIZE (RTS§5.2 [V]): defaults 0, 100, 600; each SET changes its key only.
        QCOMPARE(get("AUTO_FONT_SIZE*ACTIVE"), QStringLiteral("0"));
        QCOMPARE(get("AUTO_FONT_SIZE*MIN_SIZE"), QStringLiteral("100"));
        QCOMPARE(get("AUTO_FONT_SIZE*MAX_SIZE"), QStringLiteral("600"));
        QCOMPARE(set("AUTO_FONT_SIZE*ACTIVE", "1"), QString());
        QCOMPARE(set("AUTO_FONT_SIZE*MIN_SIZE", "200"), QString());
        QCOMPARE(set("AUTO_FONT_SIZE*MAX_SIZE", "400"), QString());
        QCOMPARE(get("AUTO_FONT_SIZE*ACTIVE"), QStringLiteral("1"));
        QCOMPARE(get("AUTO_FONT_SIZE*MIN_SIZE"), QStringLiteral("200"));
        QCOMPARE(get("AUTO_FONT_SIZE*MAX_SIZE"), QStringLiteral("400"));
        QCOMPARE(key(0x1201), hex("01"));
        QCOMPARE(key(0x1202), hex("c8 00 00 00"));
        QCOMPARE(key(0x1203), hex("90 01 00 00"));
        QVERIFY(geo->v4AutoSize);
        QCOMPARE(geo->v4AutoMin, 200);
        QCOMPARE(geo->v4AutoMax, 400);
        QCOMPARE(get("EDITOR*FONT_SIZE"), QStringLiteral("600")); // the stored size is not the fitted one
        QVERIFY(set("AUTO_FONT_SIZE*MIN_SIZE", "").startsWith(QLatin1String("ERROR")));
        QVERIFY(s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*ACTIVE TOGGLE")).contains(QLatin1String("invalid command TOGGLE")));
        QCOMPARE(set("AUTO_FONT_SIZE*ACTIVE", "0"), QString());
        QCOMPARE(key(0x1201), hex("00"));

        // WHITESPACE (RTS§5.2 [V]): TAB_STOP and 240; GLYPH 1, SPACE 2, TAB_STOP 3.
        QCOMPARE(get("WHITESPACE*TAB_MODE"), QStringLiteral("TAB_STOP"));
        QCOMPARE(get("WHITESPACE*TAB_STOP_WIDTH"), QStringLiteral("240"));
        QCOMPARE(set("WHITESPACE*TAB_MODE", "GLYPH"), QString());
        QCOMPARE(key(0x1301), hex("01"));
        QCOMPARE(geo->v4TabMode, 1);
        QCOMPARE(set("WHITESPACE*TAB_MODE", "SPACE"), QString());
        QCOMPARE(get("WHITESPACE*TAB_MODE"), QStringLiteral("SPACE"));
        QCOMPARE(key(0x1301), hex("02"));
        QVERIFY(set("WHITESPACE*TAB_MODE", "COMMA").contains(QLatin1String("provided arguments invalid")));
        QCOMPARE(set("WHITESPACE*TAB_MODE", "TAB_STOP"), QString());
        QCOMPARE(key(0x1301), hex("03"));
        QCOMPARE(set("WHITESPACE*TAB_STOP_WIDTH", "99"), QString());
        QCOMPARE(get("WHITESPACE*TAB_STOP_WIDTH"), QStringLiteral("99"));
        QCOMPARE(key(0x1302), f32Bytes({99}));
        QCOMPARE(geo->v4TabStop, 99.0);
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*FUSION_TEXT*WHITESPACE*TAB_MODE GET")), QStringLiteral("TAB_STOP"));

        // The sizes hold each other (TV§14.1 A): a maximum below the minimum becomes the minimum,
        // a minimum above the maximum the maximum; the minimum takes 0 and negative numbers.
        QCOMPARE(set("AUTO_FONT_SIZE*MAX_SIZE", "150"), QString());
        QCOMPARE(get("AUTO_FONT_SIZE*MAX_SIZE"), QStringLiteral("200"));
        QCOMPARE(set("AUTO_FONT_SIZE*MAX_SIZE", "400"), QString());
        QCOMPARE(set("AUTO_FONT_SIZE*MIN_SIZE", "900"), QString());
        QCOMPARE(get("AUTO_FONT_SIZE*MIN_SIZE"), QStringLiteral("400"));
        QCOMPARE(set("AUTO_FONT_SIZE*MIN_SIZE", "0"), QString());
        QCOMPARE(get("AUTO_FONT_SIZE*MIN_SIZE"), QStringLiteral("0"));
        QCOMPARE(set("AUTO_FONT_SIZE*MIN_SIZE", "-20"), QString());
        QCOMPARE(get("AUTO_FONT_SIZE*MIN_SIZE"), QStringLiteral("-20"));
        QCOMPARE(geo->v4AutoMin, -20);
        QCOMPARE(set("AUTO_FONT_SIZE*MIN_SIZE", "200"), QString());
        // Clamps of the line height (TV§14.1 A): a negative term becomes 0; the tab stop width
        // and the box keep negative values.
        for (const char *p : {"LINE_HEIGHT*SCALE", "LINE_HEIGHT*EXTEND_REL", "LINE_HEIGHT*EXTEND_ABS"}) {
            QCOMPARE(set(p, "-2"), QString());
            QCOMPARE(get(p), QStringLiteral("0"));
        }
        QCOMPARE(set("LINE_HEIGHT*SCALE", "1"), QString());
        QCOMPARE(set("TEXT_BOX*WIDTH", "-5"), QString());
        QCOMPARE(get("TEXT_BOX*WIDTH"), QStringLiteral("-5"));
        QCOMPARE(set("TEXT_BOX*WIDTH", "0"), QString());

        // SCRIPT_DIRECTION is key 0x2001 of a horizontal text, COLUMN_PROGRESSION key 0x2002 of a
        // vertical one (TV§2.1 [V 14.1]). Each orientation keeps its direction and its alignment
        // pair; fresh: horizontal LEFT_TO_RIGHT, LEFT / TOP; vertical RIGHT_TO_LEFT, RIGHT / TOP.
        QCOMPARE(get("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"), QStringLiteral("LEFT_TO_RIGHT"));
        QCOMPARE(get("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QStringLiteral("RIGHT_TO_LEFT"));
        QCOMPARE(get("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL"), QStringLiteral("LEFT"));
        QCOMPARE(get("LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL"), QStringLiteral("RIGHT"));
        QCOMPARE(get("LAYOUT*VERTICAL*ALIGNMENT*VERTICAL"), QStringLiteral("TOP"));
        QCOMPARE(set("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", "RIGHT_TO_LEFT"), QString());
        QCOMPARE(get("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"), QStringLiteral("RIGHT_TO_LEFT"));
        QCOMPARE(key(0x2001), hex("02"));
        QCOMPARE(key(0x2002), hex("03"));
        QCOMPARE(get("LAYOUT"), QStringLiteral("HORIZONTAL"));
        QVERIFY(geo->v4Rtl && !geo->v4Columns);
        // The properties of the other orientation store nothing; their values are remembered,
        // answered by GET and written at the next LAYOUT SET.
        QCOMPARE(set("LAYOUT*VERTICAL*COLUMN_PROGRESSION", "LEFT_TO_RIGHT"), QString());
        QCOMPARE(set("LAYOUT*VERTICAL*ALIGNMENT*VERTICAL", "MIDDLE"), QString());
        QCOMPARE(key(0x2002), hex("03"));
        QCOMPARE(key(0x2004), hex("01"));
        QCOMPARE(get("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QStringLiteral("LEFT_TO_RIGHT"));
        QCOMPARE(get("LAYOUT*VERTICAL*ALIGNMENT*VERTICAL"), QStringLiteral("MIDDLE"));
        QCOMPARE(get("LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL"), QStringLiteral("TOP"));
        QCOMPARE(set("LAYOUT*VERTICAL*COLUMN_PROGRESSION", "RIGHT_TO_LEFT"), QString());
        QCOMPARE(set("LAYOUT*VERTICAL*ALIGNMENT*VERTICAL", "TOP"), QString());
        // LAYOUT SET of the orientation the text already has keeps the direction.
        QCOMPARE(set("LAYOUT", "HORIZONTAL"), QString());
        QCOMPARE(key(0x2001), hex("02"));
        QVERIFY(set("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", "UPWARDS").contains(QLatin1String("provided arguments invalid")));
        QVERIFY(set("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", "").startsWith(QLatin1String("ERROR")));
        QCOMPARE(set("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", "LEFT_TO_RIGHT"), QString());
        QCOMPARE(key(0x2001), hex("01"));

        // LAYOUT SET VERTICAL: 3, 2 and the vertical text's own alignment pair, RIGHT / TOP fresh.
        QCOMPARE(set("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL", "CENTER"), QString());
        QCOMPARE(set("LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL", "BOTTOM"), QString());
        QCOMPARE(set("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", "RIGHT_TO_LEFT"), QString());
        QCOMPARE(set("LAYOUT", "VERTICAL"), QString());
        QCOMPARE(key(0x2004), hex("01"));
        QCOMPARE(get("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL"), QStringLiteral("CENTER")); // remembered
        QCOMPARE(get("LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL"), QStringLiteral("BOTTOM"));
        QCOMPARE(get("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"), QStringLiteral("RIGHT_TO_LEFT"));
        QCOMPARE(key(0x2001), hex("03"));
        QCOMPARE(key(0x2002), hex("02"));
        QCOMPARE(key(0x2003), hex("03"));
        QCOMPARE(get("LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL"), QStringLiteral("RIGHT"));
        QCOMPARE(get("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QStringLiteral("RIGHT_TO_LEFT"));
        QVERIFY(geo->v4Columns && geo->v4ColumnsRtl && !geo->v4Rtl);
        QCOMPARE(set("LAYOUT*VERTICAL*COLUMN_PROGRESSION", "LEFT_TO_RIGHT"), QString());
        QCOMPARE(key(0x2002), hex("01"));
        QCOMPARE(get("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QStringLiteral("LEFT_TO_RIGHT"));
        QVERIFY(geo->v4Columns && !geo->v4ColumnsRtl);
        QCOMPARE(set("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION", "LEFT_TO_RIGHT"), QString()); // stores nothing, remembered
        QCOMPARE(key(0x2001), hex("03"));
        QCOMPARE(set("LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL", "LEFT"), QString());
        QCOMPARE(key(0x2003), hex("01"));
        QCOMPARE(set("LAYOUT", "VERTICAL"), QString()); // already vertical: nothing changes
        QCOMPARE(key(0x2002), hex("01"));
        QCOMPARE(key(0x2003), hex("01"));
        // Back to horizontal: its remembered values into the four keys.
        QCOMPARE(set("LAYOUT", "HORIZONTAL"), QString());
        QCOMPARE(key(0x2001), hex("01"));
        QCOMPARE(key(0x2002), hex("03"));
        QCOMPARE(key(0x2003), hex("02")); // CENTER
        QCOMPARE(key(0x2004), hex("03")); // BOTTOM
        QVERIFY(!geo->v4Columns && !geo->v4Rtl);
        // And vertical again: LEFT and LEFT_TO_RIGHT as they were left there.
        QCOMPARE(set("LAYOUT", "VERTICAL"), QString());
        QCOMPARE(key(0x2002), hex("01"));
        QCOMPARE(key(0x2003), hex("01"));
        QCOMPARE(key(0x2004), hex("01"));
        QCOMPARE(set("LAYOUT", "HORIZONTAL"), QString());
        QCOMPARE(set("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL", "LEFT"), QString());
        QCOMPARE(set("LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL", "TOP"), QString());

        // The keys named on 2026-12-15 (TV§2.1, vectors `stored_keys_by_set`): one SET each.
        QCOMPARE(get("RENDERING*RAZOR*FONT_COLOR"), QStringLiteral("1"));
        QCOMPARE(get("RENDERING*RAZOR*COLOR_BLENDING"), QStringLiteral("FONT_COLOR"));
        QCOMPARE(get("RENDERING*RAZOR*OFFSCREEN*ENABLE"), QStringLiteral("0"));
        QCOMPARE(get("RENDERING*RAZOR*OFFSCREEN*LOD"), QStringLiteral("4"));
        QCOMPARE(get("RENDERING*RAZOR*OFFSCREEN*BLUR"), QStringLiteral("0"));
        QCOMPARE(set("RENDERING*RAZOR*FONT_COLOR", "0"), QString());
        QCOMPARE(key(0x3201), hex("00"));
        QCOMPARE(set("RENDERING*RAZOR*COLOR_BLENDING", "MULTIPLY"), QString());
        QCOMPARE(key(0x3202), hex("01"));
        QCOMPARE(set("RENDERING*RAZOR*COLOR_BLENDING", "TEXT_COLOR"), QString());
        QCOMPARE(key(0x3202), hex("02"));
        QCOMPARE(get("RENDERING*RAZOR*COLOR_BLENDING"), QStringLiteral("TEXT_COLOR"));
        QCOMPARE(set("RENDERING*RAZOR*OFFSCREEN*ENABLE", "1"), QString());
        QCOMPARE(key(0x3203), hex("01"));
        QCOMPARE(set("RENDERING*RAZOR*OFFSCREEN*LOD", "0.5"), QString());
        QCOMPARE(key(0x3204), f32Bytes({0.5f}));
        QCOMPARE(set("RENDERING*RAZOR*OFFSCREEN*BLUR", "5"), QString());
        QCOMPARE(key(0x3205), f32Bytes({5}));
        QCOMPARE(get("TEXGEN*MODE"), QStringLiteral("OFF"));
        QCOMPARE(get("TEXGEN*CUBIC*SCALING"), QStringLiteral("1 1 1"));
        QCOMPARE(get("TEXGEN*CUBIC*TRANSLATION"), QStringLiteral("0 0 0"));
        QCOMPARE(get("TEXGEN*CUBIC*ROTATION"), QStringLiteral("0 0 0"));
        QCOMPARE(set("TEXGEN*MODE", "CUBIC"), QString());
        QCOMPARE(key(0x3301), hex("01"));
        QCOMPARE(set("TEXGEN*CUBIC*SCALING", "2 3 4"), QString());
        QCOMPARE(key(0x3302), f32Bytes({2, 3, 4}));
        QCOMPARE(set("TEXGEN*CUBIC*TRANSLATION", "0.5 0 1"), QString());
        QCOMPARE(key(0x3303), f32Bytes({0.5f, 0, 1}));
        QCOMPARE(set("TEXGEN*CUBIC*ROTATION", "10 20 30"), QString());
        QCOMPARE(get("TEXGEN*CUBIC*ROTATION"), QStringLiteral("10 20 30"));
        QVERIFY(set("TEXGEN*CUBIC*ROTATION", "1 2").startsWith(QLatin1String("ERROR")));
        QVERIFY(set("TEXGEN*MODE", "PLANAR").contains(QLatin1String("provided arguments invalid")));
        QCOMPARE(get("UNDERLINE*POSITIONING"), QStringLiteral("HALF_DESCENDER"));
        QCOMPARE(get("UNDERLINE*SKIP_MODE"), QStringLiteral("LEAD_TRAIL_SPACES"));
        QCOMPARE(get("UNDERLINE*SPLIT"), QStringLiteral("JOIN"));
        QCOMPARE(set("UNDERLINE*POSITIONING", "BASELINE"), QString());
        QCOMPARE(key(0x5002), hex("04"));
        QCOMPARE(set("UNDERLINE*POSITIONING", "DESCENDER"), QString());
        QCOMPARE(key(0x5002), hex("01"));
        QVERIFY(set("UNDERLINE*POSITIONING", "-").contains(QLatin1String("provided arguments invalid")));
        QCOMPARE(set("UNDERLINE*SKIP_MODE", "ALL_SPACES"), QString());
        QCOMPARE(key(0x5001), hex("03"));
        QCOMPARE(set("UNDERLINE*SPLIT", "SPLIT"), QString());
        QCOMPARE(key(0x5003), hex("02"));
        // The text's own extrusion (keys 0x3101–0x3107): ACTIVE 1 writes DEPTH 10, SHADING_ANGLE
        // 30, BCLOSENESS 2; the other properties answer only while it is on; ACTIVE 0 zeroes them.
        QCOMPARE(get("RENDERING*GEOMETRY*EXTRUSION*ACTIVE"), QStringLiteral("0"));
        QVERIFY(s.run(c + QStringLiteral("*GEOM*RENDERING*GEOMETRY*EXTRUSION*DEPTH GET")).contains(QLatin1String("invalid sublocation")));
        QCOMPARE(set("RENDERING*GEOMETRY*EXTRUSION*ACTIVE", "1"), QString());
        QCOMPARE(key(0x3101), hex("01"));
        QCOMPARE(key(0x3102), f32Bytes({10}));
        QCOMPARE(key(0x3103), f32Bytes({30}));
        QCOMPARE(key(0x3106), f32Bytes({2}));
        QCOMPARE(key(0x3105), f32Bytes({0}));
        QCOMPARE(key(0x3104), hex("00"));
        QCOMPARE(key(0x3107), hex("01"));
        QCOMPARE(get("RENDERING*GEOMETRY*EXTRUSION*DEPTH"), QStringLiteral("10"));
        QCOMPARE(get("RENDERING*GEOMETRY*EXTRUSION*BTYPE"), QStringLiteral("TYPE1"));
        QCOMPARE(get("RENDERING*GEOMETRY*EXTRUSION*BACKFACE"), QStringLiteral("1"));
        QCOMPARE(set("RENDERING*GEOMETRY*EXTRUSION*BTYPE", "TYPE3"), QString());
        QCOMPARE(key(0x3104), hex("02")); // vectors: TYPE3 = 2
        QCOMPARE(set("RENDERING*GEOMETRY*EXTRUSION*DEPTH", "25"), QString());
        QCOMPARE(set("RENDERING*GEOMETRY*EXTRUSION*BSIZE", "1.5"), QString());
        QCOMPARE(set("RENDERING*GEOMETRY*EXTRUSION*BACKFACE", "0"), QString());
        QCOMPARE(key(0x3107), hex("00"));
        QVERIFY(set("RENDERING*GEOMETRY*EXTRUSION*BTYPE", "TYPE10").contains(QLatin1String("provided arguments invalid")));
        // Nothing is written to the container, and the text draws extruded in the Geometry
        // method only (Sharp is flat, TV§7.1).
        {
            native::Container *k = nullptr;
            for (native::Container *x : s.in.runtime().preorder(*s.scene(sc)))
                k = x;
            QVERIFY(k && !kid(&k->get().el, 0x030A));
        }
        QVERIFY(!geo->extrusion && geo->v4Extrusion);
        QCOMPARE(set("RENDERING*METHOD", "GEOMETRY"), QString());
        QVERIFY(geo->extrusion && geo->v4OwnExtrusion);
        QCOMPARE(geo->extrusion->depth, 25.0);
        QCOMPARE(geo->extrusion->bevelType, 2);
        QCOMPARE(geo->extrusion->bevelSize, 1.5);
        QVERIFY(!geo->extrusion->backface);
        {
            LiveNode *n = s.node(sc, QStringLiteral("t"));
            const auto mesh = s.live(sc).textMesh(*n);
            QVERIFY(mesh);
            BoundingBox b;
            for (const MeshVertex &v : mesh->vertices)
                b.add(v.px, v.py, v.pz);
            QVERIFY2(near(b.min[2], -25) && near(b.max[2], 0), boxText(b));
        }
        QCOMPARE(set("RENDERING*METHOD", "RAZOR"), QString());
        QCOMPARE(set("RENDERING*GEOMETRY*EXTRUSION*ACTIVE", "0"), QString());
        for (const quint32 k : {0x3102u, 0x3103u, 0x3106u, 0x3105u})
            QCOMPARE(key(k), f32Bytes({0}));
        QCOMPARE(key(0x3104), hex("00"));
        QCOMPARE(key(0x3107), hex("01"));
        QVERIFY(s.run(c + QStringLiteral("*GEOM*RENDERING*GEOMETRY*EXTRUSION*BSIZE GET")).contains(QLatin1String("invalid sublocation")));
        QCOMPARE(key(0x3301), hex("01")); // the texture coordinates stay stored

        // The table stays complete and in the engine's order.
        const auto saved = s.save(sc, QStringLiteral("commands"));
        QVERIFY(saved);
        const Element root = dataOf(*saved);
        QCOMPARE(keysOf(*textOf(root, QStringLiteral("t"))), engineOrder());
    }

    // ---- TV§5.2, §5.3: line metrics as measured on 2026-12-15 (TV§14.1 B) -------------------------

    // The rules of the vectors' `line_metrics`, on DejaVu Sans read once with its `OS/2` win
    // numbers (G = 0, as faces A and B) and once with USE_TYPO_METRICS set (A 1556, D 492,
    // G 410, as faces D and F):
    //   p = S · (A + D + G) + L, block top = first baseline + A, block height = n · p − S · G.
    void lineMetrics()
    {
        const QByteArray ttf = dejaVu();
        const double u = 60.0 / 2048;
        struct Case {
            std::shared_ptr<Font> font;
            double A, D, G;
        };
        const QList<Case> cases{{Font::fromData(withOs2(ttf, 2100, 600, false)), 2100, 600, 0}, {Font::fromData(withOs2(ttf, 2100, 600, true)), 1556, 492, 410}};
        for (const Case &f : cases) {
            QVERIFY(f.font);
            const double A = f.A * u, D = f.D * u, G = f.G * u;
            const auto baselines = [&](const QString &text, int vertical, int adjustment, double S, double L) {
                TextLayoutOptions o = options(f.font, text);
                o.v4Vertical = vertical;
                o.v4Adjustment = adjustment;
                o.lineScale = S;
                o.lineSpacing = L;
                const auto t = buildText(o);
                QList<double> out;
                for (const TextChar &c : t->chars)
                    if (c.code == U'H')
                        out.append(c.y);
                out.append(t->box.max[1]);
                out.append(t->box.min[1]);
                return out; // the baselines, then the block's top and bottom
            };
            const QString two = QStringLiteral("H\nH"), one = QStringLiteral("H"), three = QStringLiteral("H\nH\nH");
            for (const double S : {1.0, 0.85, 0.6})
                for (const double L : {0.0, 20.0, 0.25 * 60 + 12}) {
                    const double p = S * (A + D + G) + L;
                    // ALIGNMENT + TOP: the first baseline A below the origin, the pitch p.
                    QList<double> b = baselines(two, 1, 2, S, L);
                    QVERIFY(near(b[0], -A) && near(b[1], -A - p));
                    QVERIFY(near(b[2], 0) && near(b[3], -(2 * p - S * G)));
                    // ALIGNMENT + BOTTOM: the last baseline at S · (A + D) − A + L (face D: +288
                    // at S = 1, +138 at S = 0.85; face B with EXTEND_ABS 20: D + L).
                    b = baselines(two, 3, 2, S, L);
                    QVERIFY(near(b[1], S * (A + D) - A + L) && near(b[0], b[1] + p) && near(b[3], 0));
                    // ALIGNMENT + MIDDLE: the block of n · p − S · G centred.
                    b = baselines(two, 2, 2, S, L);
                    QVERIFY(near(b[2], (2 * p - S * G) / 2) && near(b[3], -(2 * p - S * G) / 2) && near(b[0], b[2] - A));
                    b = baselines(three, 2, 2, S, L);
                    QVERIFY(near(b[3], (3 * p - S * G) / 2) && near(b[0] - b[1], p) && near(b[1] - b[2], p));
                    // One line: S · (A + D) + L high, without the gap.
                    b = baselines(one, 3, 2, S, L);
                    QVERIFY(near(b[0], S * (A + D) - A + L) && near(b[1] - b[2], S * (A + D) + L));
                    b = baselines(one, 2, 2, S, L);
                    QVERIFY(near(b[0], (S * (A + D) + L) / 2 - A));
                    // FIRST_LINE: TOP the first baseline at 0, BOTTOM the last baseline at 0,
                    // MIDDLE as ALIGNMENT + MIDDLE.
                    b = baselines(two, 1, 3, S, L);
                    QVERIFY(near(b[0], 0) && near(b[1], -p));
                    b = baselines(two, 3, 3, S, L);
                    QVERIFY(near(b[1], 0) && near(b[0], p));
                    QCOMPARE(baselines(two, 2, 3, S, L), baselines(two, 2, 2, S, L));
                }
        }
    }

    // ---- TV§6, §14.1 G: per-character formatting (M7) ----------------------------------------------

    // The records of the characters in the layout: sizes on one baseline with the line metrics
    // of the largest (the vectors' `mixed_sizes` in the numbers of DejaVu Sans), subscript and
    // superscript, the underline bar, several faces, runs for shaping, and the records of a
    // wrapped text by the characters' places in the text.
    void perCharacter()
    {
        const auto build = [](const TextLayoutOptions &o) { return std::make_shared<const TextGeometry>(*buildText(o)); };
        const double A = m_ascent, D = m_descent, H = adv(U'H');
        const auto sizes = [](std::initializer_list<double> v) {
            QList<V4CharStyle> out;
            for (const double x : v)
                out.append({nullptr, x});
            return out;
        };
        // Sizes: one baseline, each character advances by its own size.
        TextLayoutOptions o = fresh(QStringLiteral("HHH\nHHH"));
        o.v4Adjustment = 3; // FIRST_LINE + TOP: the first baseline at 0
        o.v4Chars = sizes({1, 1, 1, 1, 2, 1, 1});
        {
            const auto t = build(o);
            QVERIFY(near(t->chars[0].y, 0) && near(t->chars[1].y, 0));
            // baseline(2) = baseline(1) + A_1 − (S · (A_1 + D_1) + L) − A_2 = −(D + 2 A): 237 + 2082 on face B.
            QVERIFY(near(t->chars[4].y, -(D + 2 * A)) && near(t->chars[5].y, -(D + 2 * A)));
            QVERIFY(near(t->chars[5].x, 2 * H) && near(t->chars[6].x, 3 * H));
            QVERIFY(near(t->glyphs[3].scale, 2 * m_s, 1e-12) && near(t->glyphs[4].scale, m_s, 1e-12));
            QVERIFY(near(t->chars[4].ink.max[1], 2 * m_font->glyph(m_font->glyphIndex(U'H')).yMax * m_s));
            // The block: from the first baseline + A_1 to the last baseline − D_n (S = 1, L = 0).
            QVERIFY(near(t->box.max[1], A) && near(t->box.min[1], -(D + 2 * A) - 2 * D));
            QCOMPARE(t->chars[4].source, 4);
        }
        // The line-break character's record counts in its line: small characters, a break of the
        // text's size — the line is as high as the break.
        o.v4Chars = sizes({0.5, 0.5, 0.5, 1, 2, 1, 1});
        QVERIFY(near(build(o)->chars[4].y, -(D + 2 * A)));
        o.v4Chars = sizes({0.5, 0.5, 0.5, 1, 1, 1, 1});
        QVERIFY(near(build(o)->chars[4].y, -(D + A)));
        o.v4Chars = sizes({0.5, 0.5, 0.5, 0.5, 1, 1, 1});
        QVERIFY(near(build(o)->chars[4].y, -(0.5 * D + A)));
        // The large character in the first line: 2 D + A (474 + 1041); with S = 0.5: −D.
        o.v4Chars = sizes({1, 2, 1, 1, 1, 1, 1});
        QVERIFY(near(build(o)->chars[4].y, -(2 * D + A)));
        o.lineScale = 0.5;
        QVERIFY(near(build(o)->chars[4].y, 2 * A - 0.5 * (2 * A + 2 * D) - A));
        o.lineScale = 1;
        // ALIGNMENT + TOP: the first baseline A_1 below the origin; BOTTOM: the block's bottom on it.
        o.v4Adjustment = 2;
        QVERIFY(near(build(o)->chars[0].y, -2 * A));
        o.v4Vertical = 3;
        QVERIFY(near(build(o)->box.min[1], 0) && near(build(o)->chars[4].y, D));
        o.v4Vertical = 1;
        // L is added below every line; the automatic font size counts the lines' own pitches.
        o.lineSpacing = 7;
        o.v4Adjustment = 3;
        QVERIFY(near(build(o)->chars[4].y, -(2 * D + A) - 7));
        o.lineSpacing = 0;
        // A text whose records are all alike is laid out as without them, to the last bit.
        {
            TextLayoutOptions plain = fresh(QStringLiteral("Hello\nWorld To AV"));
            const auto a = build(plain);
            plain.v4Chars = sizes({1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1});
            const auto b = build(plain);
            QCOMPARE(a->glyphs.size(), b->glyphs.size());
            for (qsizetype i = 0; i < a->glyphs.size(); ++i)
                QVERIFY(a->glyphs[i].x == b->glyphs[i].x && near(a->glyphs[i].y, b->glyphs[i].y, 1e-9) && a->glyphs[i].index == b->glyphs[i].index);
            QVERIFY(near(a->box.min[1], b->box.min[1], 1e-9) && a->box.max[0] == b->box.max[0]);
        }

        // Subscript and superscript (TV§14.1 G): the glyph and its advance × 0.58, raised 0.435 em
        // or lowered 0.098 em, em of the character's own size.
        o = fresh(QStringLiteral("HHHH"));
        o.v4Adjustment = 3;
        o.v4Chars = {{nullptr, 1, 0}, {nullptr, 1, 2}, {nullptr, 1, 1}, {nullptr, 2, 2}};
        {
            const auto t = build(o);
            QVERIFY(near(t->chars[1].x, H) && near(t->chars[1].advance, 0.58 * H) && near(t->chars[2].x, 1.58 * H) && near(t->chars[3].x, 2.16 * H));
            QVERIFY(near(t->chars[0].y, 0) && near(t->chars[1].y, 0.435 * 60) && near(t->chars[2].y, -0.098 * 60) && near(t->chars[3].y, 0.435 * 120));
            QVERIFY(near(t->glyphs[1].scale, 0.58 * m_s, 1e-12) && near(t->glyphs[3].scale, 2 * 0.58 * m_s, 1e-12));
            QVERIFY(near(t->glyphs[1].y, 0.435 * 60) && near(t->glyphs[2].y, -0.098 * 60));
            QVERIFY(near(t->chars[3].advance, 2 * 0.58 * H));
        }

        // Underline (TV§14.1 G): one bar from the pen of the first underlined character to the
        // advance end of the last; its top edge at the base position, growing downward.
        V4CharStyle plain, under;
        under.underline = true;
        under.underlineThickness = 0.08 * 60;
        o = fresh(QStringLiteral("HHHH"));
        o.v4Adjustment = 3;
        o.v4Chars = {plain, under, under, plain};
        const auto bar = [&](const TextLayoutOptions &x) {
            const auto t = build(x);
            return t->bars.size() == 1 ? t->bars[0] : TextBar{};
        };
        QVERIFY(near(bar(o).x0, H) && near(bar(o).x1, 3 * H));
        QVERIFY(near(bar(o).y1, -D / 2) && near(bar(o).y0, -D / 2 - 4.8)); // HALF_DESCENDER, 0.08 em
        QCOMPARE(bar(o).ch, 1);
        o.v4UnderlinePosition = 4;
        QVERIFY(near(bar(o).y1, 0) && near(bar(o).y0, -4.8)); // BASELINE
        o.v4UnderlinePosition = 1;
        QVERIFY(near(bar(o).y1, -D) && near(bar(o).y0, -D - 4.8)); // DESCENDER
        o.v4Chars[1].underlineThickness = o.v4Chars[2].underlineThickness = 0.2 * 60 + 3;
        QVERIFY(near(bar(o).y1, -D) && near(bar(o).y0, -D - 15));
        o.v4Chars[1].underlineOffset = o.v4Chars[2].underlineOffset = 0.1 * 60; // positive moves the bar up
        QVERIFY(near(bar(o).y1, -D + 6) && near(bar(o).y0, -D - 9));
        o.v4Chars[1].underlineOffset = o.v4Chars[2].underlineOffset = 0.1 * 60 - 6;
        QVERIFY(near(bar(o).y1, -D));
        {
            // Both methods draw it: two triangles more, one quad more, and it is ink.
            const auto t = build(o);
            const auto bare = build(fresh(QStringLiteral("HHHH")));
            QCOMPARE(t->mesh.vertexCount(), bare->mesh.vertexCount() + 6);
            for (int i = 0; i < 6; ++i)
                QCOMPARE(t->vertexChar[t->vertexChar.size() - 1 - i], 1);
            bool complete = false;
            const SharpMesh sharp = sharpQuads(*t, &complete);
            QVERIFY(complete);
            QCOMPARE(sharp.quadCount(), 5);
            const SharpVertex &corner = sharp.vertices[16], &opposite = sharp.vertices[19];
            QVERIFY(near(corner.px, H) && near(corner.py, -D - 15) && near(opposite.px, 3 * H) && near(opposite.py, -D));
            QVERIFY(near(corner.exX, 2 * H, 1e-4) && near(corner.eyY, 15, 1e-4));
            QCOMPARE(sharp.vertexChar[16], 1);
            // The unit square's coverage: 1 inside, 0 outside, a half on its edge.
            const quint32 location = quint32(corner.row) * quint32(SharpGlyphs::Width) + quint32(corner.column);
            QVERIFY(near(SharpGlyphs::instance().coverage(location, 0.5, 0.5, 0.01, 0, 0, 0.01), 1, 0.02));
            QVERIFY(near(SharpGlyphs::instance().coverage(location, 0.5, 1.2, 0.01, 0, 0, 0.01), 0, 0.02));
            QVERIFY(near(SharpGlyphs::instance().coverage(location, 0.5, 1.0, 0.01, 0, 0, 0.01), 0.5, 0.05));
            o.v4BoxType = 1;
            QVERIFY(near(measureTextBox(o).min[1], -D - 15));
            o.v4BoxType = 0;
        }
        // Bars are not joined across another thickness, another colour or a line break.
        o.v4Chars[2].underlineThickness = 2;
        QCOMPARE(int(build(o)->bars.size()), 2);
        o.v4Chars[2].underlineThickness = o.v4Chars[1].underlineThickness;
        o.v4Chars[2].underlineGroup = 7;
        QCOMPARE(int(build(o)->bars.size()), 2);
        o.v4Chars[2].underlineGroup = 0;
        o.text = QStringLiteral("HH\nH");
        {
            const auto t = build(o); // H0 H1 \n2 H3: the characters 1 and 3 underlined (the break is index 2)
            o.v4Chars = {plain, under, under, under};
            const auto t2 = build(o);
            QCOMPARE(int(t2->bars.size()), 2);
            QVERIFY(near(t2->bars[1].x0, 0) && near(t2->bars[1].x1, H) && t2->bars[1].y1 < t2->bars[0].y0);
        }
        // The underline of a larger character lies by its own descender and em.
        o = fresh(QStringLiteral("HH"));
        o.v4Adjustment = 3;
        under.underlineThickness = 0.08 * 120;
        under.size = 2;
        o.v4Chars = {plain, under};
        QVERIFY(near(bar(o).y1, -D) && near(bar(o).y0, -D - 9.6) && near(bar(o).x0, H) && near(bar(o).x1, 3 * H));

        // Shaping runs (TV§5.1 step 1): a ligature and a kerning pair are formed inside a run of
        // one face and size, not across two.
        if (m_shaper) {
            o = fresh(QStringLiteral("fi"));
            QCOMPARE(int(build(o)->glyphs.size()), 1);
            o.v4Chars = sizes({1, 1});
            QCOMPARE(int(build(o)->glyphs.size()), 1);
            o.v4Chars = sizes({1, 2});
            QCOMPARE(int(build(o)->glyphs.size()), 2);
            o = fresh(QStringLiteral("AV"));
            const double kerned = build(o)->chars[1].x;
            QVERIFY(kerned < adv(U'A') - 0.5);
            o.v4Chars = {{nullptr, 1, 0}, {nullptr, 1, 2}};
            QVERIFY(near(build(o)->chars[1].x, adv(U'A')));
        }
        // Several faces in one line: each character's glyph, advance and metrics from its own face.
        {
            QString boldPath = dejaVuPath();
            boldPath.replace(QLatin1String("DejaVuSans.ttf"), QLatin1String("DejaVuSans-Bold.ttf"));
            const std::shared_ptr<Font> bold = QFile::exists(boldPath) ? Font::fromFile(boldPath) : nullptr;
            if (bold) {
                o = fresh(QStringLiteral("HHH"));
                o.v4Adjustment = 3;
                o.v4Chars = {{nullptr, 1}, {bold, 1}, {nullptr, 1}};
                const auto t = build(o);
                const double boldH = bold->glyph(bold->glyphIndex(U'H')).advance * 60.0 / bold->unitsPerEm();
                QVERIFY(boldH > H + 1);
                QCOMPARE(int(t->glyphs.size()), 3);
                QVERIFY(t->glyphs[0].font == m_font.get() && t->glyphs[1].font == bold.get() && t->glyphs[2].font == m_font.get());
                QCOMPARE(t->glyphs[1].index, bold->glyphIndex(U'H'));
                QVERIFY(near(t->chars[1].advance, boldH) && near(t->chars[2].x, H + boldH));
                // Both methods take the glyph from its font.
                bool complete = false;
                const SharpMesh sharp = sharpQuads(*t, &complete);
                QVERIFY(complete);
                QCOMPARE(sharp.quadCount(), 3);
                QVERIFY(sharp.vertices[4].column != sharp.vertices[0].column || sharp.vertices[4].row != sharp.vertices[0].row);
                QVERIFY(sharp.vertices[8].column == sharp.vertices[0].column && sharp.vertices[8].row == sharp.vertices[0].row);
                BoundingBox second;
                for (qsizetype v = 0; v < t->mesh.vertices.size(); ++v)
                    if (t->vertexChar[v] == 1)
                        second.add(t->mesh.vertices[v].px, t->mesh.vertices[v].py, 0);
                const GlyphInfo gb = bold->glyph(bold->glyphIndex(U'H'));
                QVERIFY(near(second.min[0], H + gb.xMin * 60.0 / bold->unitsPerEm(), 0.05) && near(second.max[0], H + gb.xMax * 60.0 / bold->unitsPerEm(), 0.05));
                // The line is as high as its tallest face makes it.
                const V4VerticalMetrics bm = v4VerticalMetrics(*bold);
                o.text = QStringLiteral("HHH\nH");
                o.v4Chars = {{nullptr, 1}, {bold, 1}, {nullptr, 1}, {nullptr, 1}, {nullptr, 1}};
                const double bd = bm.descent * 60.0 / bold->unitsPerEm();
                QVERIFY(near(build(o)->chars[4].y, -(std::max(D, bd) + A)));
            } else {
                qInfo("DejaVu Sans Bold is not installed: several faces in one line are not tested");
            }
        }
        // Wrapping: the records follow the characters, whose places in the list change — a space
        // dropped at a break, a break added inside a word (TextChar::source).
        o = fresh(QStringLiteral("HH HH"));
        o.wrap = 3;
        o.boxWidth = 2.5 * H;
        o.boxHeight = 1000;
        o.v4Chars = sizes({1, 1, 1, 2, 1});
        {
            const auto t = build(o); // H H ↵ H H: the break stands for the space
            QCOMPARE(int(t->chars.size()), 5);
            QCOMPARE(t->chars[2].code, U'\n');
            QCOMPARE(t->chars[2].source, 2);
            QCOMPARE(t->chars[3].source, 3);
            QVERIFY(near(t->glyphs[2].scale, 2 * m_s, 1e-12) && near(t->glyphs[3].scale, m_s, 1e-12));
        }
        o = fresh(QStringLiteral("HHHH"));
        o.wrap = 4;
        o.boxWidth = 2.5 * H;
        o.boxHeight = 1000;
        o.v4Chars = sizes({1, 1, 0.5, 1});
        o.charSpacing = {0, 0, 9, 0};
        {
            const auto t = build(o); // H H ↵ H H: a break more than the text has characters
            QCOMPARE(int(t->chars.size()), 5);
            QCOMPARE(t->chars[2].source, -1);
            QCOMPARE(t->chars[3].source, 2);
            QCOMPARE(t->chars[4].source, 3);
            QVERIFY(near(t->glyphs[2].scale, 0.5 * m_s, 1e-12) && near(t->glyphs[3].scale, m_s, 1e-12));
            QVERIFY(near(t->chars[4].x, 0.5 * H + 9)); // the letter spacing of the third character of the text
        }
        // Vertical text: the cell follows the character's size.
        o = fresh(QStringLiteral("HH"));
        o.v4Columns = true;
        o.v4Chars = sizes({2, 1});
        {
            const auto t = build(o);
            QVERIFY(near(t->glyphs[0].scale, 2 * m_s, 1e-12));
            QVERIFY(near(t->box.max[1] - t->box.min[1], 180)); // cells of 2 em and 1 em
        }
    }

    // ---- TV§5.6: automatic font size --------------------------------------------------------------

    void autoFontSize()
    {
        const auto sizedOf = [](const TextLayoutOptions &base) {
            return [base](int size) {
                TextLayoutOptions o = base;
                o.emUnits = size / 10.0;
                return o;
            };
        };
        // The largest size that fits, found one size after the other.
        const auto scan = [](int lo, int hi, const std::function<TextLayoutOptions(int)> &sized) {
            for (int size = hi; size >= lo; --size)
                if (v4TextFits(sized(size)))
                    return size;
            return lo;
        };
        const double pitchPerEm = m_pitch / 60, helloPerEm = 152.0801 / 60;
        TextLayoutOptions o = fresh(QStringLiteral("Hello"));
        // [V 14.1 F] A box side of 0 fits nothing: MIN, whatever the other side.
        for (const auto &[w, h] : {std::pair{0.0, 0.0}, std::pair{100.0, 0.0}, std::pair{0.0, 30.0}, std::pair{0.0, 1000.0}}) {
            o.boxWidth = w;
            o.boxHeight = h;
            QVERIFY(!v4TextFits(sizedOf(o)(100)));
            QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 100);
            QCOMPARE(v4AutoFontSize(250, 600, sizedOf(o)), 250);
        }
        // Without wrapping: the line's advance within W and n · p within H.
        // One line in a wide box of height 50: the pitch decides. 50 / 1.1640625 = 42.95 → 429.
        o.boxWidth = 1000;
        o.boxHeight = 50;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), int(std::floor(50 / pitchPerEm * 10)));
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 429);
        QVERIFY(v4TextFits(sizedOf(o)(429)) && !v4TextFits(sizedOf(o)(430)));
        // A box nothing fits: MIN; a box everything fits: MAX.
        o.boxHeight = 5;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 100);
        o.boxWidth = 20000;
        o.boxHeight = 1000;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 600);
        QCOMPARE(v4AutoFontSize(100, 9000, sizedOf(o)), int(std::floor(1000 / pitchPerEm * 10)));
        // MIN at or above MAX: MIN.
        QCOMPARE(v4AutoFontSize(300, 300, sizedOf(o)), 300);
        QCOMPARE(v4AutoFontSize(400, 300, sizedOf(o)), 400);
        // The width decides: 100 / 2.5347 = 39.45 → 394; both sides: the smaller.
        o.boxWidth = 100;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), int(std::floor(100 / helloPerEm * 10)));
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 394);
        o.boxHeight = 30;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), int(std::floor(30 / pitchPerEm * 10)));
        // Two lines, no wrapping: 2 · p within H, the wider line within W.
        o = fresh(QStringLiteral("Hello\nHe"));
        o.boxWidth = 1000;
        o.boxHeight = 100;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), int(std::floor(50 / pitchPerEm * 10)));
        o.boxWidth = 50;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), int(std::floor(50 / helloPerEm * 10)));
        // The measured table (vectors `auto_font_size`) in the proportions of DejaVu Sans: a text
        // of four `H` is 4 · 1540 / 2048 em wide, the pitch 1.1640625 em.
        {
            const double h4 = 4 * 1540.0 / 2048, space = 651.0 / 2048;
            const auto expect = [&](int wrap, const QString &text, double w, double h, int size) {
                TextLayoutOptions x = fresh(text);
                x.wrap = wrap;
                x.boxWidth = w;
                x.boxHeight = h;
                const int got = v4AutoFontSize(100, 600, sizedOf(x));
                if (got != size)
                    qWarning("wrap %d, %s, %g × %g: %d, expected %d", wrap, qPrintable(text), w, h, got, size);
                return got == size && got == scan(100, 600, sizedOf(x));
            };
            const QString hhhh = QStringLiteral("HHHH"), two = QStringLiteral("HHHH\nHH"), words = QStringLiteral("HH HH"), eight = QStringLiteral("HHHHHHHH");
            QVERIFY(expect(1, hhhh, 100, 1000, int(std::floor(100 / h4 * 10))));               // the width
            QVERIFY(expect(1, hhhh, 100, 30, int(std::floor(30 / pitchPerEm * 10))));          // the height
            QVERIFY(expect(1, hhhh, 50, 30, int(std::floor(50 / h4 * 10))));
            QVERIFY(expect(1, two, 50, 30, int(std::floor(15 / pitchPerEm * 10))));            // two lines
            QVERIFY(expect(1, two, 1000, 70, int(std::floor(35 / pitchPerEm * 10))));
            QVERIFY(expect(1, hhhh, 20, 1000, 100));                                           // nothing fits
            QVERIFY(expect(1, hhhh, 500, 1000, 600));                                          // MAX
            // Wrap by space: one line while it fits the width, else two — and then only the
            // height counts, each line wider than W or not.
            QVERIFY(expect(3, words, 100, 60, int(std::floor(100 / (h4 + space) * 10))));       // one line
            QVERIFY(expect(3, words, 40, 100, int(std::floor(50 / pitchPerEm * 10))));          // two lines, each wider than W
            QVERIFY(expect(3, words, 60, 1000, 600));
            // Wrap anywhere: two `H` per line while two fit the width.
            QVERIFY(expect(4, words, 40, 100, int(std::floor(40 / (h4 / 2) * 10))));
            QVERIFY(expect(4, eight, 40, 100, int(std::floor(25 / pitchPerEm * 10))));          // four lines of two
        }
        // The fit of a wrapped text is not a threshold in the size: a text whose relative letter
        // spacing is negative gets narrower as it grows, and fits again above a size that does
        // not. The largest fitting size is found all the same.
        {
            TextLayoutOptions x = fresh(QStringLiteral("HH HH"));
            x.wrap = 3;
            x.boxWidth = 40;
            x.boxHeight = 100;
            const auto shrinking = [x](int size) {
                TextLayoutOptions at = x;
                at.emUnits = size / 10.0;
                at.tracking = -0.2 * at.emUnits;
                return at;
            };
            QCOMPARE(v4AutoFontSize(100, 600, shrinking), scan(100, 600, shrinking));
        }
        // Every wrapping mode against the scan of every size.
        for (const int wrap : {2, 3, 4}) {
            o = fresh(QStringLiteral("Hello Hello Hello"));
            o.wrap = wrap;
            for (const auto &[w, h] : {std::pair{160.0, 150.0}, std::pair{90.0, 300.0}, std::pair{400.0, 60.0}, std::pair{60.0, 45.0}}) {
                o.boxWidth = w;
                o.boxHeight = h;
                const int fitted = v4AutoFontSize(100, 600, sizedOf(o));
                QCOMPARE(fitted, scan(100, 600, sizedOf(o)));
                QVERIFY(fitted == 100 || v4TextFits(sizedOf(o)(fitted)));
            }
        }
        // A vertical text (TV§5.8, not measured): the columns' widths within W, the longest
        // column (cells of 1 em) within H; a side of 0 fits nothing.
        o = fresh(QStringLiteral("AB\nCD"));
        o.v4Columns = true;
        o.boxWidth = 100; // two columns: 50 each
        o.boxHeight = 1000;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 429);
        o.boxHeight = 60; // two characters down a column: 30 each
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 300);
        o.boxWidth = 0;
        QCOMPARE(v4AutoFontSize(100, 600, sizedOf(o)), 100);

        // Through the commands: the fitted size draws, the stored size stays.
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("Hello"), face(s));
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*ADJUSTMENT SET ALIGNMENT"));
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*SIZE SET 1000 50"));
        LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        QVERIFY(near(s.live(sc).textGeometry(*n)->emUnits, 60));
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*ACTIVE SET 1"));
        QVERIFY(near(s.live(sc).textGeometry(*n)->emUnits, 42.9));
        BoundingBox b = s.live(sc).geometryBox(*n);
        QVERIFY2(boxIs(b, 0, -42.9 * pitchPerEm, 42.9 * helloPerEm, 0), boxText(b));
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*MAX_SIZE SET 300"));
        QVERIFY(near(s.live(sc).textGeometry(*n)->emUnits, 30));
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*MAX_SIZE SET 600"));
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*MIN_SIZE SET 500"));
        QVERIFY(near(s.live(sc).textGeometry(*n)->emUnits, 50)); // nothing fits: MIN
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*SIZE SET 0 50"));
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*MIN_SIZE SET 150"));
        QVERIFY(near(s.live(sc).textGeometry(*n)->emUnits, 15)); // a side of 0: MIN
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*MIN_SIZE SET 100"));
        // The letter spacing's relative part follows the fitted size (EXTEND_REL · em).
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*SIZE SET 100 1000"));
        s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL"));
        s.run(c + QStringLiteral("*GEOM*EDITOR*LETTER_SPACING*EXTEND_REL SET 0.1"));
        s.run(c + QStringLiteral("*GEOM*UTF8_TEXT SET Hello")); // every record from the style
        {
            // width = em · (2.5347 + 5 · 0.1) ≤ 100 → em ≤ 32.95 → 329
            QVERIFY2(near(s.live(sc).textGeometry(*n)->emUnits, std::floor(100 / (helloPerEm + 0.5) * 10) / 10), qPrintable(QString::number(s.live(sc).textGeometry(*n)->emUnits)));
            b = s.live(sc).geometryBox(*n);
            QVERIFY(b.max[0] - b.min[0] <= 100 && b.max[0] - b.min[0] > 99.5);
        }
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*EDITOR*FONT_SIZE GET")), QStringLiteral("600"));
        s.run(c + QStringLiteral("*GEOM*AUTO_FONT_SIZE*ACTIVE SET 0"));
        QVERIFY(near(s.live(sc).textGeometry(*n)->emUnits, 60));
    }

    // ---- TV§5.7: tabs --------------------------------------------------------------------------------

    void tabs()
    {
        const auto xs = [](const std::shared_ptr<const TextGeometry> &t) {
            QList<double> out;
            for (const TextChar &c : t->chars)
                out.append(c.x);
            return out;
        };
        const auto build = [](const TextLayoutOptions &o) { return std::make_shared<const TextGeometry>(*buildText(o)); };
        // TAB_STOP: the next multiple of the width from the line's start.
        TextLayoutOptions o = fresh(QStringLiteral("a\tb"));
        QVERIFY(near(xs(build(o))[2], 240));
        o.v4TabStop = 50;
        QVERIFY(adv(U'a') < 50);
        QVERIFY(near(xs(build(o))[2], 50));
        QVERIFY(near(build(o)->box.max[0] - build(o)->box.min[0], 50 + adv(U'b')));
        QCOMPARE(int(build(o)->glyphs.size()), 2); // the tab draws nothing
        QCOMPARE(build(o)->missingGlyphs, 0);
        o.text = QStringLiteral("ab\t\tc");
        QVERIFY(adv(U'a') + adv(U'b') > 50 && adv(U'a') + adv(U'b') < 100);
        QVERIFY(near(xs(build(o))[3], 100) && near(xs(build(o))[4], 150));
        // A pen on a stop goes to the next one.
        o.text = QStringLiteral("\t\tb");
        QVERIFY(near(xs(build(o))[1], 50) && near(xs(build(o))[2], 100));
        // Every line starts anew.
        o.text = QStringLiteral("ab\td\nx\ty");
        QVERIFY(near(xs(build(o))[3], 100) && near(xs(build(o))[7], 50));
        // A tab at the end of the line is white space: it counts in the block, not in alignment.
        o.text = QStringLiteral("a\t");
        o.horizontal = 2; // RIGHT
        QVERIFY(near(xs(build(o))[0], -adv(U'a')));
        QVERIFY(near(build(o)->box.max[0], 50 - adv(U'a')));
        o.horizontal = 1;
        // A stop width of 0: the tab has no advance.
        o.text = QStringLiteral("a\tb");
        o.v4TabStop = 0;
        QVERIFY(near(xs(build(o))[2], adv(U'a')));
        // [V 14.1 F] A negative width moves the pen back: the second character 50 left of the first.
        o.v4TabStop = -50;
        QVERIFY(near(xs(build(o))[2], -50));
        // A width equal to the pen: the pen is on a stop and goes to the next (41.1 → 82.2).
        o.v4TabStop = adv(U'a');
        QVERIFY(near(xs(build(o))[2], 2 * adv(U'a')));
        o.v4TabStop = adv(U'a') / 2;
        QVERIFY(near(xs(build(o))[2], 1.5 * adv(U'a')));
        // The letter spacing's terms do not move a stop.
        o.v4TabStop = 100;
        o.tracking = 7;
        o.advanceScale = 1.5;
        QVERIFY(near(xs(build(o))[2], 100));
        o.tracking = 0;
        o.advanceScale = 1;

        // SPACE: a tab is a space, for width …
        o = fresh(QStringLiteral("a\tb"));
        o.v4TabMode = 2;
        TextLayoutOptions spaced = fresh(QStringLiteral("a b"));
        spaced.v4TabMode = 2;
        QCOMPARE(xs(build(o)), xs(build(spaced)));
        QVERIFY(near(xs(build(o))[2], adv(U'a') + adv(U' ')));
        // … and for wrapping: the line breaks at it; a tab stop is no place to break.
        const auto lineCount = [&](const TextLayoutOptions &x) {
            int lines = 0;
            for (const TextChar &c : build(x)->chars)
                lines = std::max(lines, c.line + 1);
            return lines;
        };
        o = fresh(QStringLiteral("aaa\tbbb"));
        o.wrap = 3;
        o.boxWidth = 150;
        o.boxHeight = 1000;
        o.v4TabStop = 10;
        QVERIFY(3 * adv(U'a') < 150 && 3 * adv(U'a') + 3 * adv(U'b') > 150);
        o.v4TabMode = 2;
        QCOMPARE(lineCount(o), 2);
        o.v4TabMode = 3;
        QCOMPARE(lineCount(o), 1);
        // Wrap any measures a tab stop from the start of the wrapped line.
        o = fresh(QStringLiteral("aaaa\tb"));
        o.wrap = 4;
        o.boxHeight = 1000;
        o.boxWidth = 3.5 * adv(U'a');
        o.v4TabStop = 30;
        {
            const auto t = build(o); // aaa / a⇥b : the tab from 36.8 to 60 (the line break is a character too)
            QCOMPARE(t->chars[4].line, 1);
            QVERIFY(adv(U'a') > 30 && adv(U'a') < 60);
            QCOMPARE(t->chars[6].code, U'b');
            QVERIFY(near(t->chars[6].x, 60));
        }

        // GLYPH: the font's own glyph for the tab character, whatever it is.
        o = fresh(QStringLiteral("a\tb"));
        o.v4TabMode = 1;
        {
            const auto t = build(o);
            const GlyphInfo tab = m_font->glyph(m_font->glyphIndex(U'\t'));
            QVERIFY(near(t->chars[1].advance, tab.advance * m_s));
            QVERIFY(near(xs(t)[2], adv(U'a') + tab.advance * m_s));
            QCOMPARE(int(t->glyphs.size()), tab.hasOutline ? 3 : 2);
            QCOMPARE(t->missingGlyphs, 0); // not a character the face is said to lack
        }

        // A right-to-left paragraph (TV§5.8): the stops count from the line's start, at the right.
        if (m_shaper) {
            o = fresh(QStringLiteral("a\tb"));
            o.v4TabStop = 50;
            o.v4Rtl = true;
            const auto t = build(o);
            QVERIFY(near(xs(t)[2], 0));                       // b, last in reading order, at the left
            QVERIFY(near(xs(t)[0], adv(U'b') + 50 - adv(U'a'))); // a ends 50 + b from the left: it began at the start
            QVERIFY(near(t->box.max[0] - t->box.min[0], 50 + adv(U'b')));
        }
        // Down a column of a vertical text.
        o = fresh(QStringLiteral("a\tb"));
        o.v4Columns = true;
        o.v4TabStop = 100;
        {
            const auto t = build(o); // the cell of `b` starts at the stop, its ink centred in it
            QVERIFY(near(t->chars[2].y + (t->chars[2].ink.min[1] + t->chars[2].ink.max[1]) / 2, -100 - 30));
        }

        // Through the commands and the stored keys.
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("a\tb"), face(s));
        QCOMPARE(s.payload(c + QStringLiteral("*GEOM*UTF8_TEXT GET")), QStringLiteral("a\tb"));
        LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        const auto width = [&] {
            const BoundingBox b = s.live(sc).geometryBox(*n);
            return b.max[0] - b.min[0];
        };
        QVERIFY2(near(width(), 240 + adv(U'b')), qPrintable(QString::number(width()))); // the fresh text: TAB_STOP, 240
        s.run(c + QStringLiteral("*GEOM*WHITESPACE*TAB_STOP_WIDTH SET 80"));
        QVERIFY(near(width(), 80 + adv(U'b')));
        s.run(c + QStringLiteral("*GEOM*WHITESPACE*TAB_MODE SET SPACE"));
        QVERIFY(near(width(), adv(U'a') + adv(U' ') + adv(U'b')));
        s.run(c + QStringLiteral("*GEOM*WHITESPACE*TAB_MODE SET GLYPH"));
        QVERIFY(near(width(), adv(U'a') + m_font->glyph(m_font->glyphIndex(U'\t')).advance * m_s + adv(U'b')));
        QVERIFY(m_shaper ? s.live(sc).textNote(*n).isEmpty() : s.live(sc).textNote(*n).contains(QLatin1String("without OpenType shaping")));
    }

    // ---- TV§5.8: bidirectional text ---------------------------------------------------------------

    // The levels of UAX #9 for the paragraph direction given.
    void bidiLevelsOfLines()
    {
        const QString heb = QString::fromUtf8("\xd7\x90\xd7\x91\xd7\x92"); // alef bet gimel
        const QString arab = QString::fromUtf8("\xd8\xa8\xd9\x8a\xd8\xaa"); // beh yeh teh
        // Plain Latin: level 0; in a right-to-left paragraph level 2 (not reversed).
        QCOMPARE(levels(QStringLiteral("abc"), false), bytes({0, 0, 0}));
        QCOMPARE(levels(QStringLiteral("abc"), true), bytes({2, 2, 2}));
        QVERIFY(!bidiNeeded(QStringLiteral("abc, 123 (x) żółw").toUcs4()));
        QVERIFY(bidiNeeded((QStringLiteral("abc ") + heb).toUcs4()));
        QVERIFY(bidiNeeded((QStringLiteral("a") + QChar(0x202e) + QStringLiteral("b")).toUcs4()));
        // Hebrew inside Latin and the reverse; the space between two directions takes the paragraph's.
        QCOMPARE(levels(QStringLiteral("abc ") + heb + QStringLiteral(" def"), false), bytes({0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0}));
        QCOMPARE(levels(QStringLiteral("abc ") + heb + QStringLiteral(" def"), true), bytes({2, 2, 2, 1, 1, 1, 1, 1, 2, 2, 2}));
        QCOMPARE(levels(heb, false), bytes({1, 1, 1}));
        QCOMPARE(levels(heb, true), bytes({1, 1, 1}));
        // W2, W7, I1, I2: numbers. European digits after Hebrew stay a left-to-right number at
        // level 2; after Arabic letters they are Arabic numbers (level 2); after Latin, level 0.
        QCOMPARE(levels(heb + QStringLiteral(" 123"), false), bytes({1, 1, 1, 1, 2, 2, 2}));
        QCOMPARE(levels(arab + QStringLiteral(" 123"), false), bytes({1, 1, 1, 1, 2, 2, 2}));
        QCOMPARE(levels(QStringLiteral("abc 123"), true), bytes({2, 2, 2, 2, 2, 2, 2}));
        QCOMPARE(levels(QStringLiteral("123"), true), bytes({2, 2, 2}));
        // W4: a separator between digits belongs to the number.
        QCOMPARE(levels(heb + QStringLiteral(" 1,5"), false), bytes({1, 1, 1, 1, 2, 2, 2}));
        // W5: a currency sign beside a number.
        QCOMPARE(levels(heb + QStringLiteral(" $5"), false), bytes({1, 1, 1, 1, 2, 2}));
        // N1, N2: punctuation between two right-to-left words joins them; at the paragraph's end
        // it takes the paragraph direction.
        QCOMPARE(levels(heb + QStringLiteral(", ") + heb + QStringLiteral("."), false), bytes({1, 1, 1, 1, 1, 1, 1, 1, 0}));
        QCOMPARE(levels(QStringLiteral("Hello."), true), bytes({2, 2, 2, 2, 2, 1}));
        // L1: white space at the end of the line at the paragraph level.
        QCOMPARE(levels(QStringLiteral("abc "), true), bytes({2, 2, 2, 1}));
        QCOMPARE(levels(heb + QStringLiteral(" "), false), bytes({1, 1, 1, 0}));
        // L1: a tab is a segment separator: itself and the white space before it.
        QCOMPARE(levels(heb + QStringLiteral(" \t") + heb, false), bytes({1, 1, 1, 0, 0, 1, 1, 1}));
        QCOMPARE(levels(QStringLiteral("a\tb"), true), bytes({2, 1, 2}));
        // N0: brackets. Right-to-left content in a left-to-right context: the brackets stay
        // left to right; in a right-to-left paragraph, brackets around Latin after Hebrew are
        // right to left.
        QCOMPARE(levels(QStringLiteral("a (") + heb + QStringLiteral(") b"), false), bytes({0, 0, 0, 1, 1, 1, 0, 0, 0}));
        QCOMPARE(levels(heb + QStringLiteral(" (ab) ") + heb, true), bytes({1, 1, 1, 1, 1, 2, 2, 1, 1, 1, 1, 1}));
        QCOMPARE(levels(heb + QStringLiteral(" (ab) ") + heb, false), bytes({1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 1, 1}));
        QCOMPARE(levels(QStringLiteral("(") + heb + QStringLiteral(")"), false), bytes({0, 1, 1, 1, 0}));
        QCOMPARE(levels(QStringLiteral("(") + heb + QStringLiteral(")"), true), bytes({1, 1, 1, 1, 1}));
        // W1: a combining mark takes the type of its base.
        QCOMPARE(levels(heb + QStringLiteral("\u05b0 a\u0301"), false), bytes({1, 1, 1, 1, 0, 0, 0}));
        // X: an embedding, an override and an isolate; the controls are not drawn and take the
        // level of the character before them.
        QCOMPARE(levels(QStringLiteral("a") + QChar(0x202b) + QStringLiteral("b") + QChar(0x202c) + QStringLiteral("c"), false), bytes({0, 0, 2, 2, 0}));   // RLE b PDF
        QCOMPARE(levels(QStringLiteral("a") + QChar(0x202e) + QStringLiteral("bc") + QChar(0x202c) + QStringLiteral("d"), false), bytes({0, 0, 1, 1, 1, 0})); // RLO bc PDF
        QCOMPARE(levels(QStringLiteral("a") + QChar(0x2067) + heb + QString() + QChar(0x2069) + QStringLiteral("b"), false), bytes({0, 0, 1, 1, 1, 0, 0})); // RLI … PDI
        QCOMPARE(levels(QStringLiteral("a") + QChar(0x2068) + heb + QString() + QChar(0x2069) + QStringLiteral("b"), false), bytes({0, 0, 1, 1, 1, 0, 0})); // FSI … PDI
        QCOMPARE(levels(heb + QString() + QChar(0x2066) + QStringLiteral("a") + QString() + QChar(0x2069) + heb, true), bytes({1, 1, 1, 1, 2, 1, 1, 1, 1})); // LRI a PDI
        // An empty line.
        QVERIFY(levels(QString(), true).isEmpty());

        // L2: the visual order.
        QCOMPARE(bidiVisualOrder(bytes({0, 0, 0})), (QList<int>{0, 1, 2}));
        QCOMPARE(bidiVisualOrder(bytes({1, 1, 1})), (QList<int>{2, 1, 0}));
        QCOMPARE(bidiVisualOrder(bytes({0, 1, 1, 0})), (QList<int>{0, 2, 1, 3}));
        QCOMPARE(bidiVisualOrder(bytes({1, 1, 2, 2, 1})), (QList<int>{4, 2, 3, 1, 0}));
        QCOMPARE(bidiVisualOrder(bytes({2, 2, 2, 1, 1, 1, 1, 1, 2, 2, 2})), (QList<int>{8, 9, 10, 7, 6, 5, 4, 3, 0, 1, 2}));
        QVERIFY(bidiVisualOrder({}).isEmpty());
    }

    // SCRIPT_DIRECTION: the base direction of the paragraph. Text of the other direction keeps
    // its own; plain Latin text is not reversed. With the shaper and without it.
    void scriptDirection()
    {
        const QString heb = QString::fromUtf8("\xd7\x90\xd7\x91\xd7\x92");
        const auto build = [](const TextLayoutOptions &o) { return std::make_shared<const TextGeometry>(*buildText(o)); };
        const auto rising = [](const std::shared_ptr<const TextGeometry> &t, std::initializer_list<int> order) {
            double last = -1e9;
            for (const int i : order) {
                if (!(t->chars[i].x > last - 1e-9) || (t->chars[i].advance > 0 && !(t->chars[i].x > last + 1e-6)))
                    return false;
                last = t->chars[i].x;
            }
            return true;
        };
        // a0 b1 c2 ␣3 א4 ב5 ג6 ␣7 d8 e9 f10
        TextLayoutOptions o = fresh(QStringLiteral("abc ") + heb + QStringLiteral(" def"));
        const auto ltr = build(o);
        QCOMPARE(ltr->missingGlyphs, 0);
        QVERIFY(rising(ltr, {0, 1, 2, 3, 6, 5, 4, 7, 8, 9, 10}));
        QVERIFY(near(ltr->chars[0].x, 0));
        o.v4Rtl = true;
        const auto rtl = build(o);
        QVERIFY(rising(rtl, {8, 9, 10, 7, 6, 5, 4, 3, 0, 1, 2}));
        QVERIFY(near(rtl->chars[8].x, 0));
        // The same glyphs, the same width, another order.
        const auto penEnd = [](const std::shared_ptr<const TextGeometry> &t) {
            double end = 0;
            for (const TextChar &c : t->chars)
                end = std::max(end, c.x + c.advance);
            return end;
        };
        QVERIFY(near(penEnd(ltr), penEnd(rtl), 1e-6));
        QCOMPARE(ltr->glyphs.size(), rtl->glyphs.size());
        {
            QList<quint32> a, b;
            for (const TextGlyph &g : ltr->glyphs)
                a.append(g.index);
            for (const TextGlyph &g : rtl->glyphs)
                b.append(g.index);
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            QCOMPARE(a, b);
        }
        // The Hebrew word reads from the right in both.
        QVERIFY(ltr->chars[4].x > ltr->chars[5].x && ltr->chars[5].x > ltr->chars[6].x);
        QVERIFY(rtl->chars[4].x > rtl->chars[5].x && rtl->chars[5].x > rtl->chars[6].x);

        // Plain Latin text is the same in a right-to-left paragraph …
        o = fresh(QStringLiteral("Hello World"));
        const auto plain = build(o);
        o.v4Rtl = true;
        const auto plainRtl = build(o);
        QCOMPARE(plain->chars.size(), plainRtl->chars.size());
        for (qsizetype i = 0; i < plain->chars.size(); ++i)
            QVERIFY(near(plain->chars[i].x, plainRtl->chars[i].x, 1e-9));
        // … but for the punctuation at its end, which follows the paragraph: to the left.
        o.text = QStringLiteral("Hello.");
        {
            const auto t = build(o);
            QVERIFY(near(t->chars[5].x, 0));
            QVERIFY(near(t->chars[0].x, adv(U'.')));
            QVERIFY(rising(t, {5, 0, 1, 2, 3, 4}));
        }
        // A Hebrew line is the same in both paragraph directions; it reads from the right.
        o = fresh(heb);
        const auto hebLtr = build(o);
        o.v4Rtl = true;
        const auto hebRtl = build(o);
        for (qsizetype i = 0; i < 3; ++i)
            QVERIFY(near(hebLtr->chars[i].x, hebRtl->chars[i].x, 1e-9));
        QVERIFY(rising(hebLtr, {2, 1, 0}));
        QVERIFY(near(hebLtr->chars[2].x, 0));
        // A number after Hebrew stays readable from the left, and stands to the left of the word.
        o = fresh(heb + QStringLiteral(" 12"));
        {
            const auto t = build(o);
            QVERIFY(rising(t, {4, 5, 3, 2, 1, 0}));
        }
        // Brackets of a right-to-left run are mirrored: the opening bracket, first in reading
        // order, stands at the right and opens to the left.
        o = fresh(QStringLiteral("(") + heb + QStringLiteral(")"));
        o.v4Rtl = true;
        {
            const auto t = build(o);
            QVERIFY(rising(t, {4, 3, 2, 1, 0}));
            quint32 first = 0, last = 0;
            for (const TextGlyph &g : t->glyphs) {
                if (g.ch == 0)
                    first = g.index;
                if (g.ch == 4)
                    last = g.index;
            }
            QCOMPARE(first, m_font->glyphIndex(U')'));
            QCOMPARE(last, m_font->glyphIndex(U'('));
        }
        // Arabic letters join (the shaper): none of the three is drawn with its isolated form.
        if (m_shaper) {
            const QString arab = QString::fromUtf8("\xd8\xa8\xd9\x8a\xd8\xaa");
            const auto t = build(fresh(arab));
            QCOMPARE(t->missingGlyphs, 0);
            QVERIFY(rising(t, {2, 1, 0}));
            QVERIFY(!t->glyphs.isEmpty());
            const QList<uint> cs = arab.toUcs4();
            for (const TextGlyph &g : t->glyphs)
                QVERIFY2(g.index != m_font->glyphIndex(cs[g.ch]), "an Arabic letter in its isolated form");
        }
        // Wrapping breaks the line in reading order, then each line is put in visual order:
        // the first words of a right-to-left paragraph stay on the first line.
        o = fresh(QStringLiteral("abc ") + heb + QStringLiteral(" def"));
        o.v4Rtl = true;
        o.wrap = 3;
        o.boxHeight = 1000;
        {
            TextLayoutOptions two = fresh(QStringLiteral("abc ") + heb);
            const BoundingBox b = measureText(two);
            o.boxWidth = b.max[0] - b.min[0] + 1; // room for two of the three words
        }
        {
            const auto t = build(o);
            int lines = 0;
            for (const TextChar &c : t->chars)
                lines = std::max(lines, c.line + 1);
            QCOMPARE(lines, 2);
            QCOMPARE(t->chars[0].code, U'a');
            QCOMPARE(t->chars[0].line, 0);
            QCOMPARE(t->chars[4].line, 0);
            QVERIFY(t->chars[4].x < t->chars[0].x); // Hebrew to the left of abc
        }

        // Through the command; the box follows; the alignment is its own property.
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("abc ") + heb + QStringLiteral(" def"), face(s));
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*ADJUSTMENT SET ALIGNMENT"));
        LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        const BoundingBox before = s.live(sc).geometryBox(*n);
        QVERIFY(near(s.live(sc).textGeometry(*n)->chars[0].x, 0));
        QCOMPARE(s.run(c + QStringLiteral("*GEOM*LAYOUT*HORIZONTAL*SCRIPT_DIRECTION SET RIGHT_TO_LEFT")), QString());
        const auto live = s.live(sc).textGeometry(*n);
        QVERIFY(near(live->chars[8].x, 0));
        QVERIFY(live->chars[0].x > live->chars[4].x);
        const BoundingBox after = s.live(sc).geometryBox(*n);
        QVERIFY(boxIs(after, before.min[0], before.min[1], before.max[0], before.max[1], 3.0)); // but for the ink past the pen at the line's end
        QVERIFY(m_shaper ? s.live(sc).textNote(*n).isEmpty() : s.live(sc).textNote(*n).contains(QLatin1String("without OpenType shaping")));
    }

    // ---- TV§5.8: vertical orientation --------------------------------------------------------------

    void verticalLayout()
    {
        const auto build = [](const TextLayoutOptions &o) { return std::make_shared<const TextGeometry>(*buildText(o)); };
        const double P = m_pitch, E = 60;
        // The centre line of a character's glyph, and the top of its cell: the ink box is
        // centred in a cell of 1 em (TV§14.1 E).
        const auto centre = [](const TextChar &c) { return c.x + c.advance / 2; };
        const auto cellTop = [](const TextChar &c) { return c.y + (c.ink.min[1] + c.ink.max[1]) / 2 + 30; };
        // A0 B1 \n2 C3 D4, as LAYOUT SET VERTICAL leaves a text: columns right to left, alignment RIGHT.
        TextLayoutOptions o = fresh(QStringLiteral("AB\nCD"));
        o.v4Columns = true;
        o.v4ColumnsRtl = true;
        o.horizontal = 2;
        {
            const auto t = build(o);
            QCOMPARE(int(t->chars.size()), 5);
            // Two columns of one pitch each, ending at x = 0; two cells of 1 em each, from y = 0.
            QVERIFY2(boxIs(t->box, -2 * P, -2 * E, 0, 0), boxText(t->box));
            QVERIFY(near(centre(t->chars[0]), -P / 2) && near(centre(t->chars[1]), -P / 2));
            QVERIFY(near(centre(t->chars[3]), -1.5 * P) && near(centre(t->chars[4]), -1.5 * P));
            // Upright glyphs, the ink box centred in its cell: no baseline.
            QVERIFY(near(cellTop(t->chars[0]), 0) && near(cellTop(t->chars[1]), -E));
            QVERIFY(near(cellTop(t->chars[3]), 0) && near(cellTop(t->chars[4]), -E));
            {
                const GlyphInfo gA = m_font->glyph(m_font->glyphIndex(U'A'));
                QVERIFY(near(t->chars[0].y + gA.yMax * m_s, -(E - (gA.yMax - gA.yMin) * m_s) / 2)); // as `H` 144 below the cell top
            }
            QCOMPARE(int(t->glyphs.size()), 4);
            for (const TextGlyph &g : t->glyphs) {
                QVERIFY(near(g.scale, m_s, 1e-12) && g.sx == 1.0);
                QVERIFY(near(g.x, t->chars[g.ch].x) && near(g.y, t->chars[g.ch].y));
            }
            QCOMPARE(t->glyphs[0].index, m_font->glyphIndex(U'A'));
            QVERIFY(!t->mesh.note.contains(QLatin1String("vertical"))); // measured rules: no report
            QCOMPARE(t->chars[1].line, 0);
            QCOMPARE(t->chars[3].line, 1);
        }
        // Columns left to right, alignment LEFT: from x = 0 to the right.
        o.v4ColumnsRtl = false;
        o.horizontal = 1;
        {
            const auto t = build(o);
            QVERIFY2(boxIs(t->box, 0, -2 * E, 2 * P, 0), boxText(t->box));
            QVERIFY(near(centre(t->chars[0]), P / 2) && near(centre(t->chars[3]), 1.5 * P));
        }
        // The progression alone changes the order of the columns, not the block.
        o.horizontal = 2;
        {
            const auto t = build(o);
            QVERIFY(boxIs(t->box, -2 * P, -2 * E, 0, 0));
            QVERIFY(near(centre(t->chars[0]), -1.5 * P) && near(centre(t->chars[3]), -P / 2));
        }
        // CENTER.
        o.horizontal = 3;
        QVERIFY(boxIs(build(o)->box, -P, -2 * E, P, 0));
        // The line height terms are the column width: scale 0.5 and 11 units more. The first
        // column's centre line stays (A + D) / 2 from the block's starting edge (TV§14.1 E).
        o.horizontal = 1;
        o.lineScale = 0.5;
        o.lineSpacing = 11;
        {
            const auto t = build(o);
            const double cw = 0.5 * P + 11;
            QVERIFY2(boxIs(t->box, 0, -2 * E, 2 * cw, 0), boxText(t->box));
            QVERIFY(near(centre(t->chars[0]), P / 2) && near(centre(t->chars[3]), P / 2 + cw));
            QVERIFY(near(cellTop(t->chars[1]), -E)); // the characters' advance does not follow it
        }
        o.v4ColumnsRtl = true;
        o.horizontal = 2;
        o.lineSpacing = 0;
        {
            const auto t = build(o); // vectors: S = 0.5, RIGHT: centres at −639 and −1278 of a pitch of 1278
            QVERIFY(near(centre(t->chars[0]), -P / 2) && near(centre(t->chars[3]), -P));
        }
        o.v4ColumnsRtl = false;
        o.horizontal = 1;
        o.lineScale = 1;
        // The letter spacing terms act on the cell: SCALE · 1 em + the extension.
        o.advanceScale = 0.5;
        o.tracking = 10;
        {
            const auto t = build(o);
            QVERIFY(near(cellTop(t->chars[1]), -(0.5 * E + 10)));
            QVERIFY(boxIs(t->box, 0, -2 * (0.5 * E + 10), 2 * P, 0));
        }
        o.advanceScale = 1;
        o.tracking = 0;
        // The vertical alignment places each column: TOP, MIDDLE, BOTTOM about y = 0.
        o.text = QStringLiteral("AB\nC");
        o.v4Vertical = 2;
        {
            const auto t = build(o);
            QVERIFY2(boxIs(t->box, 0, -E, 2 * P, E), boxText(t->box));
            QVERIFY(near(cellTop(t->chars[0]), E) && near(cellTop(t->chars[3]), E / 2));
        }
        o.v4Vertical = 3;
        {
            const auto t = build(o);
            QVERIFY(boxIs(t->box, 0, 0, 2 * P, 2 * E));
            QVERIFY(near(cellTop(t->chars[0]), 2 * E) && near(cellTop(t->chars[3]), E));
        }
        // A space at a column's end hangs: it is in the block, not in the alignment.
        o.text = QStringLiteral("A ");
        {
            const auto t = build(o);
            QVERIFY(near(cellTop(t->chars[0]), E));
            QVERIFY(boxIs(t->box, 0, -E, P, E));
        }
        // Adjustment NONE: inside the text box.
        o = fresh(QStringLiteral("AB\nCD"));
        o.v4Columns = true;
        o.horizontal = 2;
        o.v4Adjustment = 1;
        o.boxWidth = 300;
        o.boxHeight = 200;
        QVERIFY(boxIs(build(o)->box, 300 - 2 * P, -2 * E, 300, 0));
        o.v4Vertical = 3;
        o.horizontal = 3;
        QVERIFY(boxIs(build(o)->box, 150 - P, -200, 150 + P, -200 + 2 * E));
        // FIRST_LINE places as ALIGNMENT does.
        o.v4Adjustment = 3;
        o.v4Vertical = 1;
        o.horizontal = 2;
        QVERIFY(boxIs(build(o)->box, -2 * P, -2 * E, 0, 0));

        // The three bounding boxes (TV§5.9).
        o.v4Adjustment = 2;
        o.v4BoxType = 0;
        QVERIFY(boxIs(measureTextBox(o), -2 * P, -2 * E, 0, 0));
        o.v4BoxType = 2;
        QVERIFY(boxIs(measureTextBox(o), -300, -200, 0, 0));
        o.v4BoxType = 1;
        const BoundingBox ink = measureTextBox(o);
        {
            QVERIFY(ink.valid);
            QVERIFY(ink.min[0] > -2 * P && ink.max[0] < 0 && ink.max[1] < 0 && ink.min[1] > -2 * E);
            const GlyphInfo gA = m_font->glyph(m_font->glyphIndex(U'A')), gD = m_font->glyph(m_font->glyphIndex(U'D'));
            const GlyphInfo gC = m_font->glyph(m_font->glyphIndex(U'C')), gB = m_font->glyph(m_font->glyphIndex(U'B'));
            // Each ink box centred in its cell.
            QVERIFY(near(ink.max[1], -(E - std::max(gA.yMax - gA.yMin, gC.yMax - gC.yMin) * m_s) / 2));
            QVERIFY(near(ink.min[1], -E - (E + std::max(gB.yMax - gB.yMin, gD.yMax - gD.yMin) * m_s) / 2));
            QVERIFY(near(ink.max[0], -P / 2 - gA.advance * m_s / 2 + gA.xMax * m_s, 0.5));
        }
        // Both methods draw where the layout says: the triangles of Geometry and the quads of
        // Sharp cover the ink box.
        {
            const auto t = build(o);
            QVERIFY(t->mesh.vertexCount() > 0);
            BoundingBox mesh, quads;
            for (const MeshVertex &v : t->mesh.vertices)
                mesh.add(v.px, v.py, v.pz);
            QVERIFY2(boxIs(mesh, ink.min[0], ink.min[1], ink.max[0], ink.max[1], 0.05), boxText(mesh));
            bool complete = false;
            const SharpMesh sharp = sharpQuads(*t, &complete);
            QVERIFY(complete);
            QCOMPARE(sharp.quadCount(), 4);
            for (const SharpVertex &v : sharp.vertices)
                quads.add(v.px, v.py, v.pz);
            QVERIFY2(boxIs(quads, ink.min[0], ink.min[1], ink.max[0], ink.max[1], 0.05), boxText(quads));
        }

        // Wrapping breaks a column at the box height; whole columns of one pitch fit the width.
        o = fresh(QStringLiteral("ABCDE"));
        o.v4Columns = true;
        o.v4ColumnsRtl = false;
        o.wrap = 4;
        o.boxHeight = 2.5 * E;
        o.boxWidth = 3.5 * P;
        {
            const auto t = build(o); // AB / CD / E, the line breaks are characters too
            QCOMPARE(int(t->chars.size()), 7);
            QCOMPARE(t->chars[1].line, 0);
            QCOMPARE(t->chars[3].code, U'C');
            QCOMPARE(t->chars[3].line, 1);
            QCOMPARE(t->chars.last().line, 2);
            QVERIFY(boxIs(t->box, 0, -2 * E, 3 * P, 0));
        }
        o.boxWidth = 2.5 * P; // the third column does not fit
        {
            const auto t = build(o);
            int lines = 0;
            for (const TextChar &c : t->chars)
                lines = std::max(lines, c.line + 1);
            QCOMPARE(lines, 2);
        }
        o.wrap = 3; // by space
        o.text = QStringLiteral("AB CD");
        o.boxWidth = 3.5 * P;
        {
            const auto t = build(o);
            QCOMPARE(t->chars[1].line, 0);
            QCOMPARE(t->chars.last().line, 1);
            QCOMPARE(t->chars.last().code, U'D');
        }
        o.wrap = 1; // no wrapping: nothing breaks or is trimmed
        o.text = QStringLiteral("ABCDE\nF\nG");
        o.boxWidth = P;
        QVERIFY(boxIs(build(o)->box, 0, -5 * E, 3 * P, 0));

        // A combining mark stays in the cell of its base.
        o = fresh(QStringLiteral("e\u0301x"));
        o.v4Columns = true;
        o.v4ColumnsRtl = false;
        {
            const auto t = build(o);
            QVERIFY(near(t->chars[1].y, t->chars[0].y));
            QVERIFY(near(cellTop(t->chars[2]), -E));
            QVERIFY(boxIs(t->box, 0, -2 * E, P, 0));
        }
        // A character the face lacks: its `.notdef`, reported (TV§4.4).
        o.text = QStringLiteral("A\u4e2d");
        QCOMPARE(build(o)->missingGlyphs, 1);
        // The script direction is a property of horizontal text: it does nothing here.
        o.text = QStringLiteral("AB");
        {
            const auto a = build(o);
            o.v4Rtl = true;
            const auto b = build(o);
            QVERIFY(near(a->chars[1].y, b->chars[1].y) && near(a->chars[1].x, b->chars[1].x));
        }

        // Through the commands: LAYOUT SET VERTICAL writes the vertical text's alignment pair
        // (RIGHT / TOP fresh) and the column progression right to left; the container's box follows.
        Session s;
        const QString sc = s.newV4Scene();
        const QString c = s.text(sc, QStringLiteral("t"), QStringLiteral("AB\nCD"), face(s));
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*ADJUSTMENT SET ALIGNMENT"));
        LiveNode *n = s.node(sc, QStringLiteral("t"));
        QVERIFY(n);
        QVERIFY(near(s.live(sc).geometryBox(*n).min[0], 0) && near(s.live(sc).geometryBox(*n).min[1], -2 * P));
        s.run(c + QStringLiteral("*GEOM*LAYOUT SET VERTICAL"));
        BoundingBox b = s.live(sc).geometryBox(*n);
        QVERIFY2(boxIs(b, -2 * P, -2 * E, 0, 0), boxText(b));
        QVERIFY(near(centre(s.live(sc).textGeometry(*n)->chars[0]), -P / 2));
        s.run(c + QStringLiteral("*GEOM*LAYOUT*VERTICAL*COLUMN_PROGRESSION SET LEFT_TO_RIGHT"));
        QVERIFY(boxIs(s.live(sc).geometryBox(*n), -2 * P, -2 * E, 0, 0));
        QVERIFY(near(centre(s.live(sc).textGeometry(*n)->chars[0]), -1.5 * P));
        s.run(c + QStringLiteral("*GEOM*LINE_HEIGHT*SCALE SET 2"));
        QVERIFY(boxIs(s.live(sc).geometryBox(*n), -4 * P, -2 * E, 0, 0));
        s.run(c + QStringLiteral("*GEOM*RENDERING*BOUNDING_BOX*TYPE SET TEXT_BOX"));
        s.run(c + QStringLiteral("*GEOM*TEXT_BOX*SIZE SET 120 80"));
        QVERIFY(boxIs(s.live(sc).geometryBox(*n), -120, -80, 0, 0));
        QVERIFY(!s.live(sc).textNote(*n).contains(QLatin1String("vertical")));
        // Both methods have something to draw.
        QVERIFY(s.live(sc).sharpText(*n) && s.live(sc).sharpText(*n)->quadCount() == 4);
        s.run(c + QStringLiteral("*GEOM*RENDERING*METHOD SET GEOMETRY"));
        QVERIFY(!s.live(sc).sharpText(*n));
        QVERIFY(s.live(sc).textMesh(*n) && s.live(sc).textMesh(*n)->vertexCount() > 0);
        s.run(c + QStringLiteral("*GEOM*LAYOUT SET HORIZONTAL"));
        QVERIFY(!s.live(sc).textNote(*n).contains(QLatin1String("vertical")));
    }

    // The vertical metrics of a font that has them (a system font with a `vmtx` table, when the
    // machine has one; DejaVu Sans has none and advances by cells of 1 em).
    void verticalMetricsOfTheFont()
    {
        double a = 0, x = 0, y = 0;
        QVERIFY(!m_font->verticalMetrics(m_font->glyphIndex(U'A'), &a, &x, &y));
        if (!m_shaper)
            QSKIP("no shaper in this build: the font's vertical metrics are not read");
        std::shared_ptr<Font> cjk;
        for (const char *family : {"Noto Sans CJK JP", "Noto Sans CJK SC", "Noto Serif CJK JP", "Droid Sans Fallback", "VL Gothic", "IPAGothic", "Source Han Sans"})
            if (auto f = Font::system(QLatin1String(family)); f && f->glyphIndex(U'日') && f->verticalMetrics(f->glyphIndex(U'日'), &a, &x, &y)) {
                cjk = f;
                break;
            }
        if (!cjk)
            QSKIP("no system font with vertical metrics");
        const quint32 g = cjk->glyphIndex(U'日');
        QVERIFY(cjk->verticalMetrics(g, &a, &x, &y));
        qInfo("%s: advance height %.0f, vertical origin %.0f %.0f of %d units per em", qPrintable(cjk->family()), a, x, y, cjk->unitsPerEm());
        QVERIFY(a > 0.5 * cjk->unitsPerEm() && a < 2.0 * cjk->unitsPerEm());
        QVERIFY(near(x, cjk->glyph(g).advance / 2.0, 1.0));
        QVERIFY(y > 0);
        // The column advances by the font's own heights.
        TextLayoutOptions o = options(cjk, QString::fromUcs4(U"日本"));
        o.v4Columns = true;
        const auto t = buildText(o);
        QVERIFY(t);
        const double s = 60.0 / cjk->unitsPerEm();
        QVERIFY(near(t->chars[0].y, -y * s));
        QVERIFY(near(t->chars[0].y - t->chars[1].y, a * s, 0.01 * 60));
        QVERIFY(near(t->box.min[1], -2 * a * s, 0.02 * 60));
    }

    // ---- both methods draw the new layouts ----------------------------------------------------------

    // Sharp and Geometry draw the same picture of each layout but for the edges' quality.
    // OBC_TV_GRAB_DIR=<dir>: the Sharp pictures.
    void pictures()
    {
        if (!m_renderer)
            QSKIP(qPrintable(QStringLiteral("no QRhi backend: ") + m_rendererError));
        const QString heb = QString::fromUtf8("\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d"); // shin lamed vav final-mem
        struct Case {
            const char *name;
            QString text;
            QStringList commands;
            int size;
            double x, y;
        };
        const QString mixed = QStringLiteral("OBC ") + heb + QStringLiteral(" 12, text.");
        const QString tabbed = QStringLiteral("a\tbb\tccc\n1234\t5\t6");
        const QList<Case> cases{
            {"vertical_columns_right_to_left", QStringLiteral("OBC\nTEXT"), {QStringLiteral("LAYOUT SET VERTICAL")}, 600, 100, 150},
            {"vertical_columns_left_to_right", QStringLiteral("OBC\nTEXT"), {QStringLiteral("LAYOUT SET VERTICAL"), QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION SET LEFT_TO_RIGHT")}, 600, 100, 150},
            {"script_left_to_right", mixed, {}, 600, -280, -20},
            {"script_right_to_left", mixed, {QStringLiteral("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION SET RIGHT_TO_LEFT")}, 600, -280, -20},
            {"tabs_tab_stop", tabbed, {QStringLiteral("WHITESPACE*TAB_STOP_WIDTH SET 150")}, 600, -280, 40},
            {"tabs_space", tabbed, {QStringLiteral("WHITESPACE*TAB_MODE SET SPACE")}, 600, -280, 40},
            {"tabs_glyph", tabbed, {QStringLiteral("WHITESPACE*TAB_MODE SET GLYPH")}, 600, -280, 40},
            {"auto_font_size", QStringLiteral("Automatic font size"), {QStringLiteral("WRAPPING*MODE SET SPACE"), QStringLiteral("TEXT_BOX*SIZE SET 300 200"), QStringLiteral("AUTO_FONT_SIZE*ACTIVE SET 1")}, 600, -150, 100},
        };
        const QString dir = qEnvironmentVariable("OBC_TV_GRAB_DIR");
        if (!dir.isEmpty())
            QDir().mkpath(dir);
        for (const Case &k : cases) {
            QImage pictures[2];
            for (const bool sharp : {true, false}) {
                Session s;
                const QString scene = s.newV4Scene();
                const QString c = s.text(scene, QStringLiteral("t"), k.text, face(s));
                s.run(c + QStringLiteral("*GEOM*EDITOR*SELECT ALL"));
                s.run(c + QStringLiteral("*GEOM*EDITOR*FONT_SIZE SET %1").arg(k.size));
                s.run(c + QStringLiteral("*GEOM*RENDERING*METHOD SET ") + (sharp ? QStringLiteral("RAZOR") : QStringLiteral("GEOMETRY")));
                s.run(c + QStringLiteral("*TRANSFORMATION*POSITION SET %1 %2 0").arg(k.x).arg(k.y));
                for (const QString &cmd : k.commands)
                    QCOMPARE(s.run(c + QStringLiteral("*GEOM*") + cmd), QString());
                const Frame f = frame(s, scene);
                const DrawItem *item = itemOf(f.scene, QStringLiteral("t"));
                QVERIFY2(item, k.name);
                QCOMPARE(bool(item->sharp), sharp);
                pictures[sharp ? 0 : 1] = f.image;
            }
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
            qInfo("%s: %lld pixels touched, %lld covered by both, mean difference %.2f / 255", k.name, static_cast<long long>(n), static_cast<long long>(covered),
                  n ? sum / n : 0.0);
            QVERIFY2(covered > 1500, k.name);
            QVERIFY2(sum / n < 12, k.name); // edges only
            if (!dir.isEmpty()) {
                QImage out(pictures[0].size(), QImage::Format_RGB32);
                out.fill(QColor(24, 28, 36));
                QPainter p(&out);
                p.drawImage(0, 0, pictures[0]);
                p.end();
                QVERIFY(out.save(QDir(dir).filePath(QLatin1String(k.name) + QStringLiteral(".png"))));
            }
        }
    }
};

QTEST_MAIN(TstTextV4Layout)
#include "tst_text_v4_layout.moc"
