// Classic multitexturing (render/multitexture.md MTX): the commands TEXTURE_UNIT / UNIT,
// INHERITABLE, BLEND_FACTOR and SOURCE_UNIT with their replies, their stored fields 0783 – 0786
// and a byte-identical round trip; frames of V3 scenes against the law evaluated on the CPU —
// which textures reach a drawing (Inheritable, per unit, nearer wins), the combination in unit
// order with every environment, INTERPOLATE's factor and source unit, MultiTextureBlend; V4
// scenes draw none of it. Generated 4 × 4 images only; no recorded data.
#include "MaskTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using masks::Session;

namespace {

using Texel = std::array<double, 4>; // straight rgba 0 … 1

// A 4 × 4 image whose four columns fade from `c` to a quarter of it, alpha constant.
struct Picture {
    std::array<int, 4> rgba;
    QImage image() const
    {
        QImage img(4, 4, QImage::Format_RGBA8888);
        for (int x = 0; x < 4; ++x)
            for (int y = 0; y < 4; ++y)
                img.setPixelColor(x, y, QColor(rgba[0] * (4 - x) / 4, rgba[1] * (4 - x) / 4, rgba[2] * (4 - x) / 4, rgba[3]));
        return img;
    }
    Texel texel(int col) const
    {
        return {double(rgba[0] * (4 - col) / 4) / 255, double(rgba[1] * (4 - col) / 4) / 255, double(rgba[2] * (4 - col) / 4) / 255,
                rgba[3] / 255.0};
    }
};
const Picture kA{{255, 128, 64, 204}}, kB{{64, 192, 255, 255}}, kC{{128, 255, 32, 102}}, kD{{255, 255, 255, 153}};

enum Env { Modulate, Decal, Blend, Add, AddSigned, Replace, Interpolate };
const char *const kEnvNames[] = {"MODULATE", "DECAL", "BLEND", "ADD", "ADD_SIGNED", "REPLACE", "INTERPOLATE"};

// One unit of a drawing's stack for the CPU law (MTX§5).
struct Unit {
    int unit = 1; // 1 … 4
    Texel t;
    Env env = Modulate;
    double f = 0;    // INTERPOLATE factor 0 … 1
    int source = 0;  // 0 ALL, else a unit
};

// MTX§4, §5: the units in ascending order from the material (colour m, alpha ma).
Texel combine(Texel p, QList<Unit> units)
{
    std::sort(units.begin(), units.end(), [](const Unit &a, const Unit &b) { return a.unit < b.unit; });
    auto texelOf = [&](int unit) -> Texel {
        for (const Unit &u : units)
            if (u.unit == unit)
                return u.t;
        return {1, 1, 1, 1};
    };
    for (const Unit &u : units) {
        const Texel &t = u.t;
        Texel r = p;
        switch (u.env) {
        case Modulate: r = {p[0] * t[0], p[1] * t[1], p[2] * t[2], p[3] * t[3]}; break;
        case Decal:
            for (int k = 0; k < 3; ++k)
                r[size_t(k)] = p[size_t(k)] * (1 - t[3]) + t[size_t(k)] * t[3];
            break;
        case Blend:
            for (int k = 0; k < 3; ++k)
                r[size_t(k)] = p[size_t(k)] * (1 - t[size_t(k)]);
            r[3] = p[3] * t[3];
            break;
        case Add:
            for (int k = 0; k < 3; ++k)
                r[size_t(k)] = std::min(1.0, p[size_t(k)] + t[size_t(k)]);
            r[3] = p[3] * t[3];
            break;
        case AddSigned:
            for (int k = 0; k < 3; ++k)
                r[size_t(k)] = std::clamp(p[size_t(k)] + t[size_t(k)] - 0.5, 0.0, 1.0);
            r[3] = p[3] * t[3];
            break;
        case Replace: r = t; break;
        case Interpolate: {
            const Texel o = u.source == 0 ? p : texelOf(u.source);
            for (int k = 0; k < 4; ++k)
                r[size_t(k)] = (1 - u.f) * t[size_t(k)] + u.f * o[size_t(k)];
            break;
        }
        }
        p = r;
    }
    return p;
}

// The premultiplied 8-bit pixel of a straight colour drawn over transparent black.
std::array<int, 4> premultiplied(const Texel &c)
{
    const double a = std::clamp(c[3], 0.0, 1.0);
    return {int(std::lround(std::clamp(c[0], 0.0, 1.0) * a * 255)), int(std::lround(std::clamp(c[1], 0.0, 1.0) * a * 255)),
            int(std::lround(std::clamp(c[2], 0.0, 1.0) * a * 255)), int(std::lround(a * 255))};
}

struct Scene {
    Session s;
    QString scene;
    QHash<QString, QString> images;
    explicit Scene(bool v4 = false)
    {
        scene = s.newScene(v4);
        images.insert(QStringLiteral("a"), s.addImage(QStringLiteral("mt_a"), kA.image()));
        images.insert(QStringLiteral("b"), s.addImage(QStringLiteral("mt_b"), kB.image()));
        images.insert(QStringLiteral("c"), s.addImage(QStringLiteral("mt_c"), kC.image()));
        images.insert(QStringLiteral("d"), s.addImage(QStringLiteral("mt_d"), kD.image()));
    }
    // An unlit w × h rectangle at world (x, y) of the material colour `m` (alpha %), optionally
    // under `parent` (whose world position is `px`, `py`).
    QString rect(const QString &name, double w, double h, double x, double y, const QString &parent = {}, double px = 0, double py = 0,
                 const QString &m = QStringLiteral("1 1 1"), double alpha = 100)
    {
        const QString c = s.rect(scene, name, w, h, x - px, y - py, 0, parent);
        s.run(c + QStringLiteral("*MATERIAL CREATE"));
        s.run(c + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(c + QStringLiteral("*MATERIAL*DIFFUSE SET ") + m + QStringLiteral(" 1"));
        s.run(c + QStringLiteral("*MATERIAL*COLOR SET ") + m);
        if (alpha < 100)
            s.run(c + QStringLiteral("*MATERIAL*ALPHA SET %1").arg(alpha));
        return c;
    }
    void texture(const QString &c, const QString &image, int unit = 1, bool inheritable = false, Env env = Modulate, double factor = 0,
                 const QString &source = QStringLiteral("ALL"))
    {
        QCOMPARE(s.run(c + QStringLiteral("*IMAGE SET ") + images.value(image)), QString());
        s.run(c + QStringLiteral("*TEXTURE*QUALITY SET PIXEL"));
        if (unit != 1)
            s.run(c + QStringLiteral("*TEXTURE*TEXTURE_UNIT SET %1").arg(unit));
        if (inheritable)
            s.run(c + QStringLiteral("*TEXTURE*INHERITABLE SET 1"));
        if (env != Modulate)
            s.run(c + QStringLiteral("*TEXTURE*ENVIRONMENT SET ") + QLatin1String(kEnvNames[env]));
        if (factor != 0)
            s.run(c + QStringLiteral("*TEXTURE*BLEND_FACTOR SET %1").arg(factor));
        if (source != QLatin1String("ALL"))
            s.run(c + QStringLiteral("*TEXTURE*SOURCE_UNIT SET ") + source);
    }
};

Texel texelOf(const Picture &p, int col) { return p.texel(col); }

} // namespace

class TstMultitexture : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    // Compares the four band centres of a w-wide rectangle at world (x, y) — LINEAR, period 100,
    // bands of 25 units — with `law(column)`.
    void probe(const QImage &img, double x, double y, double w, const std::function<Texel(int)> &law, const char *what)
    {
        for (int i = 0; i < int(w / 25); ++i) {
            const double ox = -w / 2 + 12.5 + 25 * i; // object x of the band centre
            const int col = int(std::floor(std::fmod(ox / 100 + 0.5 + 100, 1.0) * 4));
            const QPoint p = masks::pixelOf(x + ox, y);
            const QRgb px = img.pixel(p);
            const std::array<int, 4> got{qRed(px), qGreen(px), qBlue(px), qAlpha(px)};
            const std::array<int, 4> want = premultiplied(law(col));
            int d = 0;
            for (int k = 0; k < 4; ++k)
                d = std::max(d, std::abs(got[size_t(k)] - want[size_t(k)]));
            QVERIFY2(d <= 1, qPrintable(QStringLiteral("%1 band %2: %3 %4 %5 %6, want %7 %8 %9 %10")
                                            .arg(QLatin1String(what)).arg(i)
                                            .arg(got[0]).arg(got[1]).arg(got[2]).arg(got[3])
                                            .arg(want[0]).arg(want[1]).arg(want[2]).arg(want[3])));
        }
    }
    QImage draw(Scene &sc) { return masks::draw(*m_renderer, sc.s, sc.scene).image; }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    }

    // MTX§2: parsing and replies.
    void commands()
    {
        Scene sc;
        const QString c = sc.rect(QStringLiteral("c"), 100, 100, 0, 0);
        sc.texture(c, QStringLiteral("a"));
        auto set = [&](const QString &prop, const QString &v) { return sc.s.run(QStringLiteral("%1*TEXTURE*%2 SET %3").arg(c, prop, v)); };
        auto get = [&](const QString &prop) { return sc.s.run(QStringLiteral("%1*TEXTURE*%2 GET").arg(c, prop)); };
        QCOMPARE(get(QStringLiteral("TEXTURE_UNIT")), QStringLiteral("1"));
        QCOMPARE(get(QStringLiteral("INHERITABLE")), QStringLiteral("0"));
        QCOMPARE(get(QStringLiteral("BLEND_FACTOR")), QStringLiteral("0"));
        QCOMPARE(get(QStringLiteral("SOURCE_UNIT")), QStringLiteral("ALL"));
        const struct {
            const char *prop, *value, *reply, *get;
        } table[] = {
            {"TEXTURE_UNIT", "3", "", "3"},       {"TEXTURE_UNIT", "0", "", "3"},     {"TEXTURE_UNIT", "5", "", "3"},
            {"TEXTURE_UNIT", "-1", "", "3"},      {"TEXTURE_UNIT", "2.7", "", "2"},   {"TEXTURE_UNIT", "3e0", "", "3"},
            {"TEXTURE_UNIT", "abc", "internal error", "3"},                          {"UNIT", "4", "", "4"},
            {"TEXTURE_UNIT", "1", "", "1"},       {"INHERITABLE", "1", "", "1"},      {"INHERITABLE", "2", "", "0"},
            {"INHERITABLE", "ON", "", "1"},       {"INHERITABLE", "OFF", "", "0"},    {"INHERITABLE", "TRUE", "", "1"},
            {"INHERITABLE", "0.5", "", "0"},      {"INHERITABLE", "on", "", "1"},     {"INHERITABLE", "YES", "", "0"},
            {"BLEND_FACTOR", "50", "", "50"},     {"BLEND_FACTOR", "33.3", "", "33.30000042915344"},
            {"BLEND_FACTOR", "150", "", "100"},   {"BLEND_FACTOR", "-5", "", "0"},    {"BLEND_FACTOR", "12.75", "", "12.749999761581421"},
            {"BLEND_FACTOR", "abc", "internal error", "12.749999761581421"},         {"SOURCE_UNIT", "2", "", "2"},
            {"SOURCE_UNIT", "0", "", "2"},        {"SOURCE_UNIT", "5", "", "2"},      {"SOURCE_UNIT", "all", "", "2"},
            {"SOURCE_UNIT", "3.5", "", "3"},      {"SOURCE_UNIT", "ALL", "", "ALL"},
        };
        for (const auto &r : table) {
            const QString reply = set(QLatin1String(r.prop), QLatin1String(r.value));
            QVERIFY2(QLatin1String(r.reply).isEmpty() ? reply.isEmpty() : reply.endsWith(QLatin1String(r.reply)),
                     qPrintable(QStringLiteral("%1 SET %2: %3").arg(QLatin1String(r.prop), QLatin1String(r.value), reply)));
            QCOMPARE(get(QLatin1String(r.prop)), QLatin1String(r.get));
        }
        for (const char *p : {"TEXTURE_UNIT", "INHERITABLE", "SOURCE_UNIT", "BLEND_FACTOR"})
            QVERIFY(sc.s.run(QStringLiteral("%1*TEXTURE*%2 SET").arg(c, QLatin1String(p))).endsWith(QLatin1String("provided arguments do not match command")));
    }

    // S§9.2: 0783 unit − 1, 0784, 0785 factor / 100, 0786 source − 1 (−1 ALL); a change touches
    // only its own field; load → save keeps the bytes.
    void stored()
    {
        Scene sc;
        const QString c = sc.rect(QStringLiteral("c"), 100, 100, 0, 0);
        sc.texture(c, QStringLiteral("a"), 3, true, Interpolate, 25, QStringLiteral("2"));
        const auto first = sc.s.save(sc.scene, QStringLiteral("mt_stored"));
        QVERIFY(first);
        const codec::Element data = softmask::dataOf(*first);
        const codec::Element *t = native::el::path(softmask::containerNamed(&data, QStringLiteral("c")), {0x0322, 0x0770});
        QVERIFY(t);
        using namespace native::el;
        QCOMPARE(getU32(kid(t, 0x0783)), 2u);
        QCOMPARE(getU8(kid(t, 0x0784)), quint8(1));
        QCOMPARE(getF32(kid(t, 0x0785)), 0.25f);
        QCOMPARE(qint32(getU32(kid(t, 0x0786))), 1);
        QCOMPARE(getU32(kid(t, 0x0776)), 0x0001u);
        sc.s.run(c + QStringLiteral("*TEXTURE*SOURCE_UNIT SET ALL"));
        sc.s.run(c + QStringLiteral("*TEXTURE*INHERITABLE SET 0"));
        const auto second = sc.s.save(sc.scene, QStringLiteral("mt_stored2"));
        QVERIFY(second);
        const codec::Element data2 = softmask::dataOf(*second);
        const codec::Element *t2 = path(softmask::containerNamed(&data2, QStringLiteral("c")), {0x0322, 0x0770});
        QVERIFY(t2);
        QCOMPARE(getU32(kid(t2, 0x0786)), 0xFFFFFFFFu);
        QCOMPARE(getU8(kid(t2, 0x0784)), quint8(0));
        QCOMPARE(t2->children.size(), t->children.size());
        for (size_t i = 0; i < t->children.size(); ++i)
            if (t->children[i].id != 0x0784 && t->children[i].id != 0x0786)
                QVERIFY2(t->children[i].payload() == t2->children[i].payload(), qPrintable(codec::idHex(t->children[i].id)));
        // Round trip: load the saved scene and save it again, the same bytes.
        Session &s = sc.s;
        const QString loaded = s.load(*second);
        QVERIFY(loaded.startsWith(u'#'));
        const auto third = s.save(loaded, QStringLiteral("mt_stored3"));
        QVERIFY(third);
        QCOMPARE(third->unit("Data")->decoded().raw, second->unit("Data")->decoded().raw);
        const QString lc = s.named(loaded, QStringLiteral("c"));
        QCOMPARE(s.run(lc + QStringLiteral("*TEXTURE*TEXTURE_UNIT GET")), QStringLiteral("3"));
        QCOMPARE(s.run(lc + QStringLiteral("*TEXTURE*BLEND_FACTOR GET")), QStringLiteral("25"));
    }

    // MTX§3: an Inheritable 0 texture reaches no descendant; Inheritable 1 does, on its unit, the
    // nearer replacing the farther; the material is inherited regardless.
    void inheritance()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Scene sc;
        // P (unit 1, Inheritable 0) › D (no texture): untextured, D's own material.
        const QString p0 = sc.rect(QStringLiteral("P0"), 100, 100, -320, 100, {}, 0, 0, QStringLiteral("1 0.5 0.25"));
        sc.texture(p0, QStringLiteral("a"));
        sc.rect(QStringLiteral("D0"), 100, 100, -190, 100, p0, -320, 100, QStringLiteral("0.4 0.7 1"));
        // P (unit 1, Inheritable 1) › D (no texture): P's texture on D's material.
        const QString p1 = sc.rect(QStringLiteral("P1"), 100, 100, -320, -100);
        sc.texture(p1, QStringLiteral("a"), 1, true);
        sc.rect(QStringLiteral("D1"), 100, 100, -190, -100, p1, -320, -100, QStringLiteral("0.4 0.7 1"));
        // P (unit 1, Inheritable 1) › C (unit 1, Inheritable 0) › F: P's texture on F (C's does not pass).
        const QString p2 = sc.rect(QStringLiteral("P2"), 100, 100, -60, 100);
        sc.texture(p2, QStringLiteral("a"), 1, true);
        const QString c2 = sc.rect(QStringLiteral("C2"), 100, 100, 70, 100, p2, -60, 100);
        sc.texture(c2, QStringLiteral("b"));
        sc.rect(QStringLiteral("F2"), 100, 100, 200, 100, c2, 70, 100);
        // P (unit 1, Inheritable 1) › C (unit 2, Inheritable 1) › F: both units on F.
        const QString p3 = sc.rect(QStringLiteral("P3"), 100, 100, -60, -100);
        sc.texture(p3, QStringLiteral("a"), 1, true);
        const QString c3 = sc.rect(QStringLiteral("C3"), 100, 100, 70, -100, p3, -60, -100);
        sc.texture(c3, QStringLiteral("c"), 2, true);
        sc.rect(QStringLiteral("F3"), 100, 100, 200, -100, c3, 70, -100);
        const QImage img = draw(sc);
        const Texel white{1, 1, 1, 1};
        probe(img, -190, 100, 100, [](int) { return Texel{0.4, 0.7, 1, 1}; }, "Inheritable 0: child untextured");
        probe(img, -320, 100, 100, [](int col) { return combine({1, 0.5, 0.25, 1}, {Unit{1, texelOf(kA, col)}}); }, "P0 own texture");
        probe(img, -190, -100, 100, [](int col) { return combine({0.4, 0.7, 1, 1}, {Unit{1, texelOf(kA, col)}}); }, "Inheritable 1: inherited");
        probe(img, 70, 100, 100, [&](int col) { return combine(white, {Unit{1, texelOf(kB, col)}}); }, "C replaces unit 1");
        probe(img, 200, 100, 100, [&](int col) { return combine(white, {Unit{1, texelOf(kA, col)}}); }, "the grandchild gets P's");
        probe(img, 200, -100, 100, [&](int col) { return combine(white, {Unit{1, texelOf(kA, col)}, Unit{2, texelOf(kC, col)}}); }, "units 1 and 2");
    }

    // MTX§4, §5: every environment on unit 2 over unit 1 MODULATE, a stack with a gap, the unit
    // order rather than the hierarchy order, INTERPOLATE's operands.
    void combination_data()
    {
        QTest::addColumn<int>("env");
        QTest::addColumn<double>("factor");
        QTest::addColumn<QString>("source");
        for (int e = Modulate; e <= Replace; ++e)
            QTest::newRow(kEnvNames[e]) << e << 0.0 << QStringLiteral("ALL");
        QTest::newRow("interpolate 0") << int(Interpolate) << 0.0 << QStringLiteral("ALL");
        QTest::newRow("interpolate 25 all") << int(Interpolate) << 25.0 << QStringLiteral("ALL");
        QTest::newRow("interpolate 50 unit 1") << int(Interpolate) << 50.0 << QStringLiteral("1");
        QTest::newRow("interpolate 100 own") << int(Interpolate) << 100.0 << QStringLiteral("2");
        QTest::newRow("interpolate 50 empty unit") << int(Interpolate) << 50.0 << QStringLiteral("3");
        QTest::newRow("interpolate 75 unit 4") << int(Interpolate) << 75.0 << QStringLiteral("4");
    }
    void combination()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(int, env);
        QFETCH(double, factor);
        QFETCH(QString, source);
        Scene sc;
        const Texel m{0.4, 0.7, 1, 0.9};
        // Unit 1 on the parent (Inheritable), unit 2 with the environment on the child.
        const QString p = sc.rect(QStringLiteral("P"), 100, 100, -300, 0, {}, 0, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(p, QStringLiteral("a"), 1, true);
        const QString c = sc.rect(QStringLiteral("C"), 100, 100, -175, 0, p, -300, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(c, QStringLiteral("c"), 2, false, Env(env), factor, source);
        // Unit 4 under unit 1 and unit 2 (hierarchy 4 › 2 › 1): combined as 1, 2, 4.
        const QString q = sc.rect(QStringLiteral("Q"), 100, 100, -50, 0, {}, 0, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(q, QStringLiteral("d"), 4, true);
        const QString r = sc.rect(QStringLiteral("R"), 100, 100, 75, 0, q, -50, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(r, QStringLiteral("c"), 2, true, Env(env), factor, source);
        const QString t = sc.rect(QStringLiteral("T"), 100, 100, 200, 0, r, 75, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(t, QStringLiteral("a"), 1);
        const QImage img = draw(sc);
        const int src = source == QLatin1String("ALL") ? 0 : source.toInt();
        probe(img, -175, 0, 100, [&](int col) {
            return combine(m, {Unit{1, texelOf(kA, col)}, Unit{2, texelOf(kC, col), Env(env), factor / 100, src}});
        }, "units 1 and 2");
        probe(img, 200, 0, 100, [&](int col) {
            return combine(m, {Unit{4, texelOf(kD, col)}, Unit{2, texelOf(kC, col), Env(env), factor / 100, src}, Unit{1, texelOf(kA, col)}});
        }, "units 1, 2 and 4");
        probe(img, 75, 0, 100, [&](int col) {
            return combine(m, {Unit{4, texelOf(kD, col)}, Unit{2, texelOf(kC, col), Env(env), factor / 100, src}});
        }, "units 2 and 4");
    }

    // MTX§6.1: MultiTextureBlend on units 1 and 2 (fBlend 0 unit 2, 100 unit 1), the material
    // applied; with unit 2 empty unit 1's texel unchanged.
    void multiTextureBlend_data()
    {
        QTest::addColumn<double>("blend");
        QTest::newRow("0") << 0.0;
        QTest::newRow("50") << 50.0;
        QTest::newRow("100") << 100.0;
    }
    void multiTextureBlend()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(double, blend);
        Scene sc;
        const Texel m{0.4, 0.7, 1, 0.9};
        const QString p = sc.rect(QStringLiteral("P"), 100, 100, -250, 0, {}, 0, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(p, QStringLiteral("a"), 1, true);
        const QString c = sc.rect(QStringLiteral("C"), 100, 100, -50, 0, p, -250, 0, QStringLiteral("0.4 0.7 1"), 90);
        sc.texture(c, QStringLiteral("c"), 2, false, Decal);
        QCOMPARE(sc.s.run(c + QStringLiteral("*SHADER SET BUILT_IN*SHADER*MultiTextureBlend")), QString());
        sc.s.run(c + QStringLiteral("*SHADER*DATA*fBlend SET %1").arg(blend));
        // A child without a texture: only unit 1 (C's does not pass) — unit 1's texel unchanged.
        sc.rect(QStringLiteral("F"), 100, 100, 150, 0, c, -50, 0, QStringLiteral("0.4 0.7 1"), 90);
        const QImage img = draw(sc);
        const double f = blend / 100;
        probe(img, -50, 0, 100, [&](int col) {
            const Texel a = texelOf(kA, col), b = texelOf(kC, col);
            Texel r;
            for (int k = 0; k < 4; ++k)
                r[size_t(k)] = m[size_t(k)] * ((1 - f) * b[size_t(k)] + f * a[size_t(k)]);
            return r;
        }, "blend of units 1 and 2");
        probe(img, 150, 0, 100, [&](int col) { return texelOf(kA, col); }, "unit 2 empty");
        probe(img, -250, 0, 100, [&](int col) { return combine(m, {Unit{1, texelOf(kA, col)}}); }, "no shader on the parent");
    }

    // MTX§7: a V4 scene keeps the fields and draws no classic texture.
    void v4()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Scene sc(true);
        const QString p = sc.s.rect(sc.scene, QStringLiteral("P"), 100, 100, -250, 0);
        sc.s.run(p + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        sc.s.run(p + QStringLiteral("*MATERIAL_DEFINITION*LIT SET 0"));
        sc.texture(p, QStringLiteral("a"), 1, true);
        QCOMPARE(sc.s.run(p + QStringLiteral("*TEXTURE*INHERITABLE GET")), QStringLiteral("1"));
        const QImage img = draw(sc);
        const QRgb a = img.pixel(masks::pixelOf(-287.5, 0)), b = img.pixel(masks::pixelOf(-212.5, 0));
        QCOMPARE(a, b); // one colour: no bands
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstMultitexture t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_multitexture.moc"
