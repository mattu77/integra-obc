// Dynamic texture (render/dynamic-texture.md): `IMAGE SET BUILT_IN*IMAGE*DYNAMIC_TEXTURE` /
// `…*DYNAMIC_SCENE` store the inline image "Dynamic" with the engine's defaults, the DYNAMIC*
// fields read and write it, a procedural source draws its stored pixel bytes (bytes written into
// a saved scene come back on screen after a load) and a sub-scene source draws the material
// alone. Scenes and pixels made here; no recorded data.
#include "MaskTestUtil.h"

#include <QGuiApplication>

using namespace obc;
using masks::Session;

namespace {

const codec::Element *inlineImage(const codec::Element &e)
{
    if (e.id == 0x078B)
        if (const codec::Element *x = e.child(0x0001); x && x->child(0x0590))
            return x->child(0x0590);
    for (const codec::Element &k : e.children)
        if (const codec::Element *f = inlineImage(k))
            return f;
    return nullptr;
}

codec::Element *inlineImage(codec::Element &e)
{
    return const_cast<codec::Element *>(inlineImage(const_cast<const codec::Element &>(e)));
}

QString hexOf(const codec::Element *e)
{
    return e ? QString::fromLatin1(e->payload().toHex(' ')) : QStringLiteral("-");
}

} // namespace

class TstDynamicTexture : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    // A scene with a 200 × 200 Rectangle "t" at the centre holding a dynamic texture.
    QString make(Session &s, bool scene, QString *t)
    {
        const QString sc = s.newScene(false);
        *t = s.rect(sc, QStringLiteral("t"), 200, 200);
        const QString r = s.run(*t + (scene ? QStringLiteral("*IMAGE SET BUILT_IN*IMAGE*DYNAMIC_SCENE") : QStringLiteral("*IMAGE SET BUILT_IN*IMAGE*DYNAMIC_TEXTURE")));
        [&] { QVERIFY2(!r.startsWith(QLatin1String("ERROR")), qPrintable(r)); }();
        return sc;
    }

    QRgb centre(Session &s, const QString &sc)
    {
        const QImage f = masks::draw(*m_renderer, s, sc).image;
        return f.pixel(320, 180);
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    }

    // DYNAMIC_TEXTURE: 64 × 64 RGB, procedural NOISE with its stored parameters, no 0B04.
    void proceduralDefaults()
    {
        Session s;
        QString t;
        const QString sc = make(s, false, &t);
        const QString p = t + QStringLiteral("*TEXTURE*IMAGE*DYNAMIC*");
        QCOMPARE(s.run(p + QStringLiteral("WIDTH GET")), QStringLiteral("64"));
        QCOMPARE(s.run(p + QStringLiteral("HEIGHT GET")), QStringLiteral("64"));
        QCOMPARE(s.run(p + QStringLiteral("FORMAT GET")), QStringLiteral("RGB"));
        QCOMPARE(s.run(p + QStringLiteral("TYPE GET")), QStringLiteral("RGB"));
        QCOMPARE(s.run(p + QStringLiteral("CUSTOM_WIDTH GET")), QStringLiteral("0 10"));
        QCOMPARE(s.run(p + QStringLiteral("PROCEDURAL*TYPE GET")), QStringLiteral("NOISE"));
        const auto item = s.save(sc, QStringLiteral("p"));
        QVERIFY(item);
        const codec::Element data = softmask::dataOf(*item);
        const codec::Element *img = inlineImage(data);
        QVERIFY(img);
        QCOMPARE(native::el::getString(img->child(0x0599)), QStringLiteral("Dynamic"));
        QCOMPARE(hexOf(img->path({0x0592, 0x0591, 0x0594})), QStringLiteral("40 00 00 00 40 00 00 00"));
        QCOMPARE(img->path({0x0592, 0x0591, 0x0593, 0x0005})->blob.size(), 64 * 64 * 3);
        QCOMPARE(hexOf(img->child(0x0B00)), QStringLiteral("02 00 00 00"));
        QCOMPARE(hexOf(img->child(0x0B01)), QStringLiteral("04 00 00 00 04 00 00 00"));
        QVERIFY(!img->child(0x0B04));
        QCOMPARE(hexOf(img->path({0x0B20, 0x0B20, 0x0B21})), QStringLiteral("00 00 00 00"));
        QCOMPARE(hexOf(img->path({0x0B20, 0x0B20, 0x0B22, 0x0B22, 0x0B3B})), QStringLiteral("9a 99 99 3e"));
        QCOMPARE(hexOf(img->child(0x0B60)), QStringLiteral("00 00"));
    }

    // Sizes, custom sizes, format and the procedural type rewrite the stored fields.
    void fields()
    {
        Session s;
        QString t;
        const QString sc = make(s, false, &t);
        const QString p = t + QStringLiteral("*TEXTURE*IMAGE*DYNAMIC*");
        s.run(p + QStringLiteral("FORMAT SET RGBA"));
        s.run(p + QStringLiteral("WIDTH SET 128"));
        QCOMPARE(s.run(p + QStringLiteral("WIDTH GET")), QStringLiteral("128"));
        QCOMPARE(s.run(p + QStringLiteral("TYPE GET")), QStringLiteral("RGBA"));
        s.run(p + QStringLiteral("HEIGHT SET CUSTOM"));
        s.run(p + QStringLiteral("CUSTOM_HEIGHT SET 50"));
        QCOMPARE(s.run(p + QStringLiteral("HEIGHT GET")), QStringLiteral("CUSTOM"));
        QCOMPARE(s.run(p + QStringLiteral("CUSTOM_HEIGHT GET")), QStringLiteral("50 10"));
        s.run(p + QStringLiteral("PROCEDURAL*TYPE SET LIGHTBLUR"));
        QCOMPARE(s.run(p + QStringLiteral("PROCEDURAL*TYPE GET")), QStringLiteral("LIGHTBLUR"));
        QCOMPARE(s.run(p + QStringLiteral("SUBSCENE*TYPE GET")), QStringLiteral("LOCAL"));
        const auto item = s.save(sc, QStringLiteral("f"));
        QVERIFY(item);
        const codec::Element data = softmask::dataOf(*item);
        const codec::Element *img = inlineImage(data);
        QVERIFY(img);
        QCOMPARE(hexOf(img->path({0x0592, 0x0591, 0x0594})), QStringLiteral("80 00 00 00 32 00 00 00"));
        QCOMPARE(hexOf(img->path({0x0592, 0x0591, 0x0597})), QStringLiteral("08 19 00 00"));
        QCOMPARE(hexOf(img->child(0x0B03)), QStringLiteral("08 19 00 00"));
        QCOMPARE(img->path({0x0592, 0x0591, 0x0593, 0x0005})->blob.size(), 128 * 50 * 4);
        QCOMPARE(hexOf(img->child(0x0B01)), QStringLiteral("05 00 00 00 0a 00 00 00"));
        QCOMPARE(hexOf(img->child(0x0B11)), QStringLiteral("00 00 00 00 32 00 00 00"));
        QCOMPARE(hexOf(img->path({0x0B20, 0x0B20, 0x0B22, 0x0B22, 0x0B54})), QStringLiteral("00 00 48 42"));
        QVERIFY(!img->path({0x0B20, 0x0B20, 0x0B22, 0x0B22, 0x0B30}));
        // The first SUBSCENE* property set makes the sub-scene record after 0B01.
        QVERIFY(!img->child(0x0B04));
        s.run(p + QStringLiteral("SUBSCENE*UPDATE_MODE SET ALWAYS"));
        QCOMPARE(s.run(p + QStringLiteral("SUBSCENE*UPDATE_MODE GET")), QStringLiteral("ALWAYS"));
        const auto item2 = s.save(sc, QStringLiteral("f2"));
        const codec::Element data2 = softmask::dataOf(*item2);
        const codec::Element *img2 = inlineImage(data2);
        QCOMPARE(img2->childIndex(0x0B04), img2->childIndex(0x0B01) + 1);
        QCOMPARE(hexOf(img2->path({0x0B04, 0x0B10, 0x0B09})), QStringLiteral("02 00 00 00"));
    }

    // DYNAMIC_SCENE: VIDEO (1920 × 1080), sub-scene source with its record, no procedural record;
    // drawn as the material alone (white, then the material colour).
    void subsceneDrawsMaterial()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString t;
        const QString sc = make(s, true, &t);
        const QString p = t + QStringLiteral("*TEXTURE*IMAGE*DYNAMIC*");
        QCOMPARE(s.run(p + QStringLiteral("WIDTH GET")), QStringLiteral("VIDEO"));
        QCOMPARE(s.run(p + QStringLiteral("SUBSCENE*CAMERA GET")), QStringLiteral("1"));
        const auto item = s.save(sc, QStringLiteral("d"));
        const codec::Element data = softmask::dataOf(*item);
        const codec::Element *img = inlineImage(data);
        QVERIFY(img);
        QCOMPARE(hexOf(img->child(0x0B00)), QStringLiteral("01 00 00 00"));
        QVERIFY(img->path({0x0B04, 0x0B10}));
        QVERIFY(!img->child(0x0B20));
        QCOMPARE(hexOf(img->path({0x0592, 0x0591, 0x0594})), QStringLiteral("80 07 00 00 38 04 00 00"));
        QCOMPARE(centre(s, sc), qRgba(255, 255, 255, 255));
        s.run(t + QStringLiteral("*MATERIAL CREATE"));
        s.run(t + QStringLiteral("*MATERIAL*ENLIGHTED SET 0"));
        s.run(t + QStringLiteral("*MATERIAL*COLOR SET 1 0.5 0"));
        const QRgb c = centre(s, sc);
        QVERIFY2(qRed(c) == 255 && std::abs(qGreen(c) - 127) <= 1 && qBlue(c) == 0, qPrintable(QString::number(c, 16)));
    }

    // A procedural source draws its stored bytes: written into the saved scene, loaded, drawn.
    void proceduralDrawsStoredBytes()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        Session s;
        QString t;
        const QString sc = make(s, false, &t);
        s.run(t + QStringLiteral("*TEXTURE*MAPPING SET VERTEX"));
        s.run(t + QStringLiteral("*TEXTURE*QUALITY SET PIXEL"));
        const QRgb before = centre(s, sc);
        QCOMPARE(qRed(before), 128); // OBC's placeholder (the generators are not implemented)
        auto item = s.save(sc, QStringLiteral("b"));
        QVERIFY(item);
        codec::ParseResult pr = codec::ElementStream::parse(item->unit("Data")->decoded().raw);
        codec::Element *img = inlineImage(pr.root);
        QVERIFY(img);
        QByteArray &px = img->path({0x0592, 0x0591, 0x0593, 0x0005})->blob;
        // Bottom-up rows: the lower half (rows 0..31) (40, 80, 120), the upper half (200, 10, 30).
        for (int i = 0; i < 64 * 64; ++i) {
            const bool upper = i / 64 >= 32;
            px[3 * i] = char(upper ? 200 : 40);
            px[3 * i + 1] = char(upper ? 10 : 80);
            px[3 * i + 2] = char(upper ? 30 : 120);
        }
        item->setUnitStream("Data", codec::ElementStream::serialize(pr.root));
        item->id = codec::AssetId::createRandom();
        s.store->put(*item, softmask::kFolder);
        const QString sc2 = s.load(*item);
        QVERIFY2(sc2.startsWith(u'#'), qPrintable(sc2));
        const QImage f = masks::draw(*m_renderer, s, sc2).image;
        const QRgb top = f.pixel(320, 180 - 40), bottom = f.pixel(320, 180 + 40);
        QCOMPARE(qRed(top), 200);
        QCOMPARE(qGreen(top), 10);
        QCOMPARE(qBlue(top), 30);
        QCOMPARE(qRed(bottom), 40);
        QCOMPARE(qGreen(bottom), 80);
        QCOMPARE(qBlue(bottom), 120);
        // Saved again unchanged: the bytes round-trip.
        const auto again = s.save(sc2, QStringLiteral("b2"));
        const codec::Element d2 = softmask::dataOf(*again);
        QCOMPARE(inlineImage(d2)->path({0x0592, 0x0591, 0x0593, 0x0005})->blob, px);
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstDynamicTexture t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_dynamic_texture.moc"
