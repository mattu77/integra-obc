// Expert render modes and the scene depth function by the laws of render/expert-blending.md
// (XB§2 – §4) and render/scene-graph.md RG§2.2: the commands and their replies, the stored fields
// (0469, table key 1, 06B0 › 06B0 › 06B8) through save and load, and pixels of 640 × 360 frames
// computed from the laws (not from measurements). Synthetic scenes only.
#include "ExpertBlendTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using namespace obc::xb;
using namespace obc::native::el;

namespace {

const QStringList kModes = {
    QStringLiteral("ADD"), QStringLiteral("BLEND"), QStringLiteral("REV_SUBTRACT"), QStringLiteral("SUBTRACT"),
    QStringLiteral("MULTIPLY"), QStringLiteral("REV_MULTIPLY"), QStringLiteral("MIN"), QStringLiteral("MAX"),
    QStringLiteral("BLEND_PMA"), QStringLiteral("ADV_MULTIPLY"), QStringLiteral("ADV_SCREEN"), QStringLiteral("ADV_OVERLAY"),
    QStringLiteral("ADV_DARKEN"), QStringLiteral("ADV_LIGHTEN"), QStringLiteral("ADV_COLORDODGE"), QStringLiteral("ADV_COLORBURN"),
    QStringLiteral("ADV_HARDLIGHT"), QStringLiteral("ADV_SOFTLIGHT"), QStringLiteral("ADV_DIFFERENCE"), QStringLiteral("ADV_EXCLUSION"),
    QStringLiteral("ADV_LINEARDODGE"), QStringLiteral("ADV_LINEARBURN"), QStringLiteral("ADV_VIVIDLIGHT"), QStringLiteral("ADV_LINEARLIGHT"),
    QStringLiteral("ADV_PINLIGHT"), QStringLiteral("ADV_HARDMIX"), QStringLiteral("ADV_SUBTRACT"), QStringLiteral("ADV_HSLHUE"),
    QStringLiteral("ADV_HSLSATURATION"), QStringLiteral("ADV_HSLCOLOR"), QStringLiteral("ADV_HSLLUMINOSITY")};

codec::Element dataOf(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("Data");
    return u ? codec::ElementStream::parse(u->decoded().raw).root : codec::Element();
}

QByteArray rawOf(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("Data");
    return u ? u->decoded().raw : QByteArray();
}

const codec::Element *containerNamed(const codec::Element *e, const QString &name)
{
    for (const codec::Element &k : e->children) {
        if (k.id == 0x0300 && getString(kid(&k, 0x0317)) == name)
            return &k;
        if (const codec::Element *f = containerNamed(&k, name))
            return f;
    }
    return nullptr;
}

const codec::Element *findId(const codec::Element *e, quint16 id)
{
    for (const codec::Element &k : e->children) {
        if (k.id == id)
            return &k;
        if (k.id == 0x0300)
            continue; // not into child containers
        if (const codec::Element *f = findId(&k, id))
            return f;
    }
    return nullptr;
}

// 06B0 › 06B0 › 06B8 anywhere in the document.
const codec::Element *depthFunctionField(const codec::Element *e)
{
    for (const codec::Element &k : e->children) {
        if (k.id == 0x06B0)
            if (const codec::Element *g = kid(&k, 0x06B0))
                if (const codec::Element *f = kid(g, 0x06B8))
                    return f;
        if (const codec::Element *f = depthFunctionField(&k))
            return f;
    }
    return nullptr;
}

double lin(int b) { return std::pow(b / 255.0, 2.2); }
int enc(double x) { return int(std::lround(std::pow(std::clamp(x, 0.0, 1.0), 1 / 2.2) * 255)); }
int byte(double x) { return int(std::lround(std::clamp(x, 0.0, 1.0) * 255)); }

// Background B (opaque 0.2 0.5 0.9) at x −150, T (0.8 0.4 0.2, alpha 0.6) across it and the empty
// right part, T drawn last; T carries an Expert with `fields` (none: no Expert).
struct Probe {
    std::array<int, 4> overB, overEmpty;
};

Probe drawT(render::OffscreenRenderer &r, bool v4, const QList<std::pair<QString, QString>> &fields, bool withExpert = true, int samples = 1)
{
    Session s;
    const QString sc = s.newScene(v4);
    const QString b = addRect(s, sc, v4, {QStringLiteral("B"), 150, 200, -150, 0, 0, {0.2, 0.5, 0.9}, 1});
    const QString t = addRect(s, sc, v4, {QStringLiteral("T"), 640, 100, 0, 50, 10, {0.8, 0.4, 0.2}, 0.6}, QStringLiteral("BOTTOM ") + b);
    if (withExpert)
        expert(s, t, fields);
    const QImage img = frame(r, s, sc, samples);
    return {iconAt(img, -150, 50), iconAt(img, 150, 50)};
}

} // namespace

class TstExpertRenderModes : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    void compare(const std::array<int, 4> &got, const std::array<int, 4> &want, int tolerance, const char *what)
    {
        QVERIFY2(maxDiff(got, want) <= tolerance, qPrintable(QStringLiteral("%1: %2, want %3").arg(QLatin1String(what), text(got), text(want))));
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    }

    // XB§2: names ↔ indices, anything else reads −1; BLENDING_ENABLED.
    void commands()
    {
        for (const bool v4 : {false, true}) {
            Session s;
            const QString sc = s.newScene(v4);
            const QString c = masks::container(s, sc, QStringLiteral("T"));
            s.run(c + QStringLiteral("*EXPERT SET EXPERT*EXPERT"));
            QCOMPARE(s.run(c + QStringLiteral("*EXPERT*RENDER_MODE GET")), QStringLiteral("BLEND"));
            QCOMPARE(s.run(c + QStringLiteral("*EXPERT*BLENDING_ENABLED GET")), QStringLiteral("1"));
            for (const QString &m : kModes) {
                QCOMPARE(s.run(c + QStringLiteral("*EXPERT*RENDER_MODE SET ") + m), QString());
                QCOMPARE(s.run(c + QStringLiteral("*EXPERT*RENDER_MODE GET")), m);
            }
            for (const char *bad : {"BOGUS", "2", "SCREEN", "blend"}) {
                QCOMPARE(s.run(c + QStringLiteral("*EXPERT*RENDER_MODE SET ") + QLatin1String(bad)), QString());
                QCOMPARE(s.run(c + QStringLiteral("*EXPERT*RENDER_MODE GET")), QStringLiteral("-1"));
            }
            QCOMPARE(s.run(c + QStringLiteral("*EXPERT*BLENDING_ENABLED SET 0")), QString());
            QCOMPARE(s.run(c + QStringLiteral("*EXPERT*BLENDING_ENABLED GET")), QStringLiteral("0"));
        }
    }

    // RG§2.2: LESS / LEQUAL, other text −1, empty SET an error; default LEQUAL.
    void depthFunctionCommands()
    {
        for (const bool v4 : {false, true}) {
            Session s;
            const QString sc = s.newScene(v4);
            const QString get = sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION GET");
            QCOMPARE(s.run(get), QStringLiteral("LEQUAL"));
            QCOMPARE(s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET LESS")), QString());
            QCOMPARE(s.run(get), QStringLiteral("LESS"));
            QCOMPARE(s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET LEQUAL")), QString());
            QCOMPARE(s.run(get), QStringLiteral("LEQUAL"));
            for (const char *bad : {"GREATER", "ALWAYS", "less", "515"}) {
                QCOMPARE(s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET ") + QLatin1String(bad)), QString());
                QCOMPARE(s.run(get), QStringLiteral("-1"));
            }
            const QString empty = s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET"));
            QVERIFY2(empty.startsWith(QLatin1String("ERROR")) && empty.contains(QLatin1String("provided arguments do not match command")), qPrintable(empty));
        }
    }

    // XB§2, RG§2.2: 0469 = the index (ff ff ff ff invalid), table key 1, 06B8 the GL enumerant;
    // a load and a second save give the same bytes.
    void storedFields()
    {
        struct Row { const char *mode; quint32 stored; const char *df; quint32 dfStored; };
        const Row rows[] = {{"ADD", 0, "LESS", 0x0201}, {"ADV_DARKEN", 12, "LEQUAL", 0x0203}, {"ADV_HSLLUMINOSITY", 30, "NEVER", 0xFFFFFFFF},
                            {"BOGUS", 0xFFFFFFFF, nullptr, 0x0203}};
        for (const bool v4 : {false, true}) {
            for (const Row &r : rows) {
                Session s;
                const QString sc = s.newScene(v4);
                const QString t = addRect(s, sc, v4, {QStringLiteral("T"), 100, 100});
                expert(s, t, {{QStringLiteral("RENDER_MODE"), QLatin1String(r.mode)}, {QStringLiteral("BLENDING_ENABLED"), QStringLiteral("0")}});
                if (r.df)
                    s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET ") + QLatin1String(r.df));
                const auto first = s.save(sc, QStringLiteral("xb_%1_%2").arg(v4).arg(QLatin1String(r.mode)));
                QVERIFY(first);
                const codec::Element root = dataOf(*first);
                const codec::Element *k = containerNamed(&root, QStringLiteral("T"));
                QVERIFY(k);
                const codec::Element *mode = findId(k, 0x0469);
                QVERIFY(mode);
                QCOMPARE(mode->payloadSize(), 4);
                QCOMPARE(getU32(mode), r.stored);
                const codec::Element *df = depthFunctionField(&root);
                QVERIFY(df);
                QCOMPARE(df->payloadSize(), 4);
                QCOMPARE(getU32(df), r.dfStored);
                const QString l = s.load(*first);
                QVERIFY2(l.startsWith(u'#'), qPrintable(l));
                const QString lt = s.named(l, QStringLiteral("T"));
                QCOMPARE(s.run(lt + QStringLiteral("*EXPERT*RENDER_MODE GET")), r.stored == 0xFFFFFFFF ? QStringLiteral("-1") : QLatin1String(r.mode));
                QCOMPARE(s.run(lt + QStringLiteral("*EXPERT*BLENDING_ENABLED GET")), QStringLiteral("0"));
                QCOMPARE(s.run(l + QStringLiteral("*GLOBALS*DEPTH_FUNCTION GET")),
                         r.dfStored == 0x0201 ? QStringLiteral("LESS") : r.dfStored == 0x0203 ? QStringLiteral("LEQUAL") : QStringLiteral("-1"));
                const auto second = s.save(l, QStringLiteral("xb2_%1_%2").arg(v4).arg(QLatin1String(r.mode)));
                QVERIFY(second);
                QCOMPARE(rawOf(*second), rawOf(*first));
            }
        }
    }

    // XB§4.1 / §4.3 by the laws: V3 linear bytes, V4 linear then encoded.
    void colourAndKey()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        const double s[3] = {0.8, 0.4, 0.2}, a = 0.6;
        // V3: d = B's bytes, key min(1, K + a).
        const double dV3[3] = {0.2, 0.5, 0.9};
        auto v3 = [&](auto law) {
            std::array<int, 4> p{};
            for (int i = 0; i < 3; ++i)
                p[size_t(i)] = byte(law(s[i], dV3[i]));
            p[3] = 255;
            return p;
        };
        compare(drawT(*m_renderer, false, {}, false).overB, v3([&](double x, double d) { return a * x + (1 - a) * d; }), 1, "V3 BLEND");
        compare(drawT(*m_renderer, false, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}}).overB,
                v3([&](double x, double d) { return d + a * x; }), 1, "V3 ADD");
        compare(drawT(*m_renderer, false, {{QStringLiteral("RENDER_MODE"), QStringLiteral("MULTIPLY")}}).overB,
                v3([&](double x, double d) { return x * d; }), 1, "V3 MULTIPLY");
        compare(drawT(*m_renderer, false, {{QStringLiteral("RENDER_MODE"), QStringLiteral("REV_SUBTRACT")}}).overB,
                v3([&](double x, double d) { return d - a * x; }), 1, "V3 REV_SUBTRACT");
        compare(drawT(*m_renderer, false, {{QStringLiteral("RENDER_MODE"), QStringLiteral("MAX")}}).overB,
                v3([&](double x, double d) { return std::max(x, d); }), 1, "V3 MAX");
        // V3: BLEND_PMA, ADV_* and invalid write black colour, the key as always.
        for (const char *m : {"BLEND_PMA", "ADV_SCREEN", "BOGUS"}) {
            const Probe p = drawT(*m_renderer, false, {{QStringLiteral("RENDER_MODE"), QLatin1String(m)}});
            compare(p.overB, {0, 0, 0, 255}, 1, m);
            QCOMPARE(p.overEmpty[3], byte(a));
        }
        // V3: BLENDING_ENABLED is ignored.
        compare(drawT(*m_renderer, false, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}, {QStringLiteral("BLENDING_ENABLED"), QStringLiteral("0")}}).overB,
                v3([&](double x, double d) { return d + a * x; }), 1, "V3 ADD, BLENDING_ENABLED 0");

        // V4: linear d, key a + K(1 − a) for modes 0 – 8.
        const double dV4[3] = {lin(enc(0.2)), lin(enc(0.5)), lin(enc(0.9))};
        auto v4 = [&](auto law, double key) {
            std::array<int, 4> p{};
            for (int i = 0; i < 3; ++i)
                p[size_t(i)] = enc(law(s[i], dV4[i]));
            p[3] = byte(key);
            return p;
        };
        const Probe none = drawT(*m_renderer, true, {}, false);
        compare(none.overB, v4([&](double x, double d) { return a * x + (1 - a) * d; }, 1), 1, "V4 BLEND");
        compare(drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}}).overB,
                v4([&](double x, double d) { return d + a * x; }, 1), 1, "V4 ADD");
        compare(drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("MULTIPLY")}}).overB,
                v4([&](double x, double d) { return x * d; }, 1), 1, "V4 MULTIPLY");
        const Probe pma = drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("BLEND_PMA")}});
        compare(pma.overB, v4([&](double x, double d) { return x + (1 - a) * d; }, 1), 1, "V4 BLEND_PMA");
        compare(pma.overEmpty, {enc(0.8), enc(0.4), enc(0.2), byte(a)}, 1, "V4 BLEND_PMA over nothing");
        // V4 ADV over an opaque item: F = 1, so RGB = f(s/a, d)·a + d·(1 − a); the key is not written.
        const Probe screen = drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADV_SCREEN")}});
        compare(screen.overB, v4([&](double x, double d) { const double S = x / a; return (S + d - S * d) * a + d * (1 - a); }, 1), 1, "V4 ADV_SCREEN");
        QCOMPARE(screen.overEmpty, (std::array<int, 4>{0, 0, 0, 0}));
        // The same through a multisampled target (the destination resolved before the item).
        const Probe screen4 = drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADV_SCREEN")}}, true, 4);
        compare(screen4.overB, screen.overB, 1, "V4 ADV_SCREEN, 4 samples");
        compare(screen4.overEmpty, screen.overEmpty, 0, "V4 ADV_SCREEN over nothing, 4 samples");
        compare(drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADV_DIFFERENCE")}}).overB,
                v4([&](double x, double d) { return std::abs(d - x / a) * a + d * (1 - a); }, 1), 1, "V4 ADV_DIFFERENCE");
        compare(drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADV_SUBTRACT")}}).overB,
                v4([&](double x, double d) { return d - x; }, 1), 1, "V4 ADV_SUBTRACT");
        // V4 invalid: replace, key a.
        const Probe bogus = drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("BOGUS")}});
        compare(bogus.overB, {enc(0.8), enc(0.4), enc(0.2), byte(a)}, 1, "V4 invalid");
        // V4 BLENDING_ENABLED 0: as without an Expert.
        const Probe off = drawT(*m_renderer, true, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADV_SCREEN")}, {QStringLiteral("BLENDING_ENABLED"), QStringLiteral("0")}});
        compare(off.overB, none.overB, 0, "V4 BLENDING_ENABLED 0");
        compare(off.overEmpty, none.overEmpty, 0, "V4 BLENDING_ENABLED 0 over nothing");
    }

    // XB§3: the nearest Expert wins, ACTIVE ignored.
    void nearestExpert()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        for (const bool v4 : {false, true}) {
            auto draw = [&](const QList<std::pair<QString, QString>> &parent, const QList<std::pair<QString, QString>> *child) {
                Session s;
                const QString sc = s.newScene(v4);
                const QString b = addRect(s, sc, v4, {QStringLiteral("B"), 150, 200, -150, 0, 0, {0.2, 0.5, 0.9}, 1});
                const QString p = masks::container(s, sc, QStringLiteral("P"), QStringLiteral("BOTTOM ") + b);
                expert(s, p, parent);
                const QString t = addRect(s, sc, v4, {QStringLiteral("T"), 640, 100, 0, 50, 10, {0.8, 0.4, 0.2}, 0.6}, QStringLiteral("DOWN ") + p);
                if (child)
                    expert(s, t, *child);
                return iconAt(frame(*m_renderer, s, sc), -150, 50);
            };
            const Probe add = drawT(*m_renderer, v4, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}});
            const Probe mul = drawT(*m_renderer, v4, {{QStringLiteral("RENDER_MODE"), QStringLiteral("MULTIPLY")}});
            const Probe blend = drawT(*m_renderer, v4, {}, false);
            const QList<std::pair<QString, QString>> parentAdd{{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}, {QStringLiteral("ACTIVE"), QStringLiteral("0")}};
            const QList<std::pair<QString, QString>> defaults, childMul{{QStringLiteral("RENDER_MODE"), QStringLiteral("MULTIPLY")}};
            compare(draw(parentAdd, nullptr), add.overB, 0, "parent ADD (ACTIVE 0)");
            compare(draw(parentAdd, &defaults), blend.overB, 0, "parent ADD, child defaults");
            compare(draw(parentAdd, &childMul), mul.overB, 0, "parent ADD, child MULTIPLY");
        }
    }

    // A mode set on a drawn scene reaches the next frame (the live scene follows the command).
    void liveChange()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        for (const bool v4 : {false, true}) {
            const Probe add = drawT(*m_renderer, v4, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}});
            const Probe mul = drawT(*m_renderer, v4, {{QStringLiteral("RENDER_MODE"), QStringLiteral("MULTIPLY")}});
            Session s;
            const QString sc = s.newScene(v4);
            const QString b = addRect(s, sc, v4, {QStringLiteral("B"), 150, 200, -150, 0, 0, {0.2, 0.5, 0.9}, 1});
            const QString t = addRect(s, sc, v4, {QStringLiteral("T"), 640, 100, 0, 50, 10, {0.8, 0.4, 0.2}, 0.6}, QStringLiteral("BOTTOM ") + b);
            expert(s, t, {{QStringLiteral("RENDER_MODE"), QStringLiteral("ADD")}});
            compare(iconAt(frame(*m_renderer, s, sc), -150, 50), add.overB, 0, "ADD");
            s.run(t + QStringLiteral("*EXPERT*RENDER_MODE SET MULTIPLY"));
            compare(iconAt(frame(*m_renderer, s, sc), -150, 50), mul.overB, 0, "then MULTIPLY");
        }
    }

    // RG§2.2: coplanar opaque rectangles, red first, green second.
    void depthFunction()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        struct Row { bool v4; const char *df; bool greenWins; };
        const Row rows[] = {{false, nullptr, true}, {false, "LESS", false}, {false, "GREATER", true},
                            {true, nullptr, true}, {true, "LESS", false}, {true, "GREATER", false}};
        for (const Row &r : rows) {
            Session s;
            const QString sc = s.newScene(r.v4);
            if (r.df)
                s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET ") + QLatin1String(r.df));
            const QString red = addRect(s, sc, r.v4, {QStringLiteral("red"), 120, 120, 0, 0, 0, {1, 0, 0}, 1});
            addRect(s, sc, r.v4, {QStringLiteral("green"), 120, 120, 0, 0, 0, {0, 1, 0}, 1}, QStringLiteral("BOTTOM ") + red);
            const auto p = iconAt(frame(*m_renderer, s, sc), 0, 0);
            const std::array<int, 4> want = r.greenWins ? std::array<int, 4>{0, 255, 0, 255} : std::array<int, 4>{255, 0, 0, 255};
            compare(p, want, 1, r.df ? r.df : "default");
            // The function takes effect at once (the live scene follows the command).
            if (r.df && !r.v4 && QLatin1String(r.df) == QLatin1String("LESS")) {
                s.run(sc + QStringLiteral("*GLOBALS*DEPTH_FUNCTION SET LEQUAL"));
                compare(iconAt(frame(*m_renderer, s, sc), 0, 0), {0, 255, 0, 255}, 1, "back to LEQUAL");
            }
        }
    }

    // An item faded out to alpha 0 (its container's Alpha, or its material alpha) draws no
    // depth either: a later half-transparent item behind it stays whole (transparent items
    // write depth, RG§2.2 r2; a faded-out subtitle must not cut the next one's background).
    void alphaZeroWritesNoDepth()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        for (const bool v4 : {false, true}) {
            for (const bool byContainer : {true, false}) {
                Session s;
                const QString sc = s.newScene(v4);
                const QString red = addRect(s, sc, v4, {QStringLiteral("red"), 120, 120, 0, 0, 10, {1, 0, 0}, byContainer ? 1.0 : 0.0});
                if (byContainer) {
                    s.run(red + QStringLiteral("*ALPHA SET ALPHA*ALPHA"));
                    s.run(red + QStringLiteral("*ALPHA*ALPHA SET 0"));
                }
                addRect(s, sc, v4, {QStringLiteral("green"), 120, 120, 0, 0, 0, {0, 1, 0}, 0.5}, QStringLiteral("BOTTOM ") + red);
                const auto p = iconAt(frame(*m_renderer, s, sc), 0, 0);
                const QByteArray what = QByteArray(v4 ? "V4" : "V3") + (byContainer ? " container alpha 0" : " material alpha 0");
                QVERIFY2(p[3] > 64 && p[1] > 64 && p[0] < 16, qPrintable(what + ": " + text(p)));
            }
        }
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstExpertRenderModes t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_expert_render_modes.moc"
