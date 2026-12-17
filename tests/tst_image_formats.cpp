// One- and two-channel images on a classic texture (render/textures.md RT§2.5.1, format/asset-data.md
// §2.2): pictures stored as 0x1906 (alpha), 0x190A (luminance-alpha) and 0x1909 (luminance) decode
// and combine with a red unlit material by the OpenGL environment table of their format — the
// alpha image never changes the colour, DECAL leaves the material unchanged for all three,
// REPLACE takes L and A. Pictures and scenes made here; no recorded data.
#include "MaskTestUtil.h"

#include "codec/AssetData.h"
#include "codec/ImageConvert.h"
#include "native/Commands.h"

#include <QGuiApplication>

using namespace obc;
using masks::Session;

namespace {

// A uniform 4 × 4 picture of `format` whose every texel holds `bytes`.
QString addPicture(Session &s, quint32 format, QList<int> bytes)
{
    codec::ImagePicture pic;
    pic.width = pic.height = 4;
    pic.glFormat = format;
    for (int i = 0; i < 16; ++i)
        for (int b : bytes)
            pic.pixels.append(char(b));
    QImage dummy(4, 4, QImage::Format_RGBA8888);
    dummy.fill(Qt::white);
    auto item = native::importImageItem(s.in.runtime(), dummy, QStringLiteral("pic"));
    if (!item)
        return {};
    item->setUnitStream("Data", codec::ImageAsset::encodeData("pic", pic));
    item->id = codec::AssetId::createRandom();
    s.store->put(*item, softmask::kFolder);
    return item->id.toEngineString(true);
}

} // namespace

class TstImageFormats : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
    }

    // The decoded picture: alpha → (255, 255, 255, A), luminance-alpha → (L, L, L, A), luminance
    // → (L, L, L, 255); the stored format is kept for the environment.
    void decode()
    {
        codec::ImagePicture pic;
        pic.width = pic.height = 1;
        pic.glFormat = codec::ImagePicture::GlAlpha;
        pic.pixels = QByteArray(1, char(77));
        QImage a = codec::pictureToImage(pic);
        QCOMPARE(a.pixelColor(0, 0), QColor(255, 255, 255, 77));
        QCOMPARE(codec::textureFormat(a), quint32(0x1906));
        pic.glFormat = codec::ImagePicture::GlLuminanceAlpha;
        pic.pixels = QByteArray("\x40\x80", 2);
        a = codec::pictureToImage(pic);
        QCOMPARE(a.pixelColor(0, 0), QColor(64, 64, 64, 128));
        QCOMPARE(codec::textureFormat(a.convertToFormat(QImage::Format_RGBA8888)), quint32(0x190A));
    }

    void environments_data()
    {
        QTest::addColumn<quint32>("format");
        QTest::addColumn<QList<int>>("bytes");
        QTest::addColumn<QString>("environment");
        QTest::addColumn<QList<int>>("icon"); // fill over black + key, as the icon stores it
        // a = 0.4 (102), L = 0.5 (128). Red unlit material, alpha 1.
        QTest::newRow("alpha MODULATE") << 0x1906u << QList<int>{102} << "MODULATE" << QList<int>{102, 0, 0, 102};
        QTest::newRow("alpha DECAL") << 0x1906u << QList<int>{102} << "DECAL" << QList<int>{255, 0, 0, 255};
        QTest::newRow("alpha BLEND") << 0x1906u << QList<int>{102} << "BLEND" << QList<int>{102, 0, 0, 102};
        QTest::newRow("alpha ADD") << 0x1906u << QList<int>{102} << "ADD" << QList<int>{102, 0, 0, 102};
        QTest::newRow("alpha REPLACE") << 0x1906u << QList<int>{102} << "REPLACE" << QList<int>{102, 0, 0, 102};
        QTest::newRow("LA MODULATE") << 0x190Au << QList<int>{128, 102} << "MODULATE" << QList<int>{51, 0, 0, 102};
        QTest::newRow("LA DECAL") << 0x190Au << QList<int>{128, 102} << "DECAL" << QList<int>{255, 0, 0, 255};
        QTest::newRow("LA BLEND") << 0x190Au << QList<int>{128, 102} << "BLEND" << QList<int>{51, 0, 0, 102};
        QTest::newRow("LA ADD") << 0x190Au << QList<int>{128, 102} << "ADD" << QList<int>{102, 51, 51, 102};
        QTest::newRow("LA REPLACE") << 0x190Au << QList<int>{128, 102} << "REPLACE" << QList<int>{51, 51, 51, 102};
        QTest::newRow("L MODULATE") << 0x1909u << QList<int>{128} << "MODULATE" << QList<int>{128, 0, 0, 255};
        QTest::newRow("L DECAL") << 0x1909u << QList<int>{128} << "DECAL" << QList<int>{255, 0, 0, 255};
        QTest::newRow("L REPLACE") << 0x1909u << QList<int>{128} << "REPLACE" << QList<int>{128, 128, 128, 255};
    }
    void environments()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(quint32, format);
        QFETCH(QList<int>, bytes);
        QFETCH(QString, environment);
        QFETCH(QList<int>, icon);
        Session s;
        const QString id = addPicture(s, format, bytes);
        QVERIFY(!id.isEmpty());
        const QString sc = s.newScene(false);
        const QString k = masks::colourRect(s, sc, false, QStringLiteral("t"), 100, 100, 0, 0, 0, QColor(255, 0, 0));
        s.run(k + QStringLiteral("*IMAGE SET ") + id);
        s.run(k + QStringLiteral("*TEXTURE*MAPPING SET VERTEX"));
        s.run(k + QStringLiteral("*TEXTURE*QUALITY SET PIXEL"));
        s.run(k + QStringLiteral("*TEXTURE*ENVIRONMENT SET ") + environment);
        const QImage f = masks::draw(*m_renderer, s, sc).image;
        const QRgb p = f.pixel(masks::pixelOf(0, 0));
        const QList<int> got{qRed(p), qGreen(p), qBlue(p), qAlpha(p)};
        for (int c = 0; c < 4; ++c)
            QVERIFY2(std::abs(got[c] - icon[c]) <= 1, qPrintable(QStringLiteral("%1 %2 %3 %4").arg(got[0]).arg(got[1]).arg(got[2]).arg(got[3])));
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    TstImageFormats t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_image_formats.moc"
