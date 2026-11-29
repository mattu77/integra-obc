// Float environment pictures (asset-data.md §2.2, HDR images): an environment
// image stored as GL_RGB32F (0x8815), GL_RGBA32F or GL_RGB16F/RGBA16F must be
// prefiltered like an RGB8 one instead of being dropped ("not RGB"), with the
// HDR range kept. Synthetic assets only. No GPU needed.

#include "codec/AssetData.h"
#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"
#include "codec/ImageConvert.h"
#include "render/AssetLibrary.h"
#include "render/Environment.h"

#include <QTest>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <limits>

using namespace obc;
using namespace obc::codec;

namespace {

constexpr int W = 64, H = 32;

quint16 toHalf(float f) // normal range only (enough for the test values)
{
    if (f == 0)
        return 0;
    int e;
    const float m = std::frexp(f, &e); // f = m·2^e, m in [0.5, 1)
    const quint16 mant = quint16(std::lround((m * 2 - 1) * 1024)) & 0x3ff;
    return quint16(((e - 1 + 15) << 10) | mant);
}

// A uniform picture of colour rgb (alpha 1) in the given format; nanAt ≥ 0 puts a NaN texel there.
ImagePicture uniform(quint32 format, const float rgb[3], int nanAt = -1)
{
    ImagePicture p;
    p.width = W;
    p.height = H;
    p.glFormat = format;
    if (format == ImagePicture::GlLuminance) {
        p.pixels = QByteArray(W * H, char(255));
        return p;
    }
    const int n = format == ImagePicture::GlRgba32F || format == ImagePicture::GlRgba16F || format == ImagePicture::GlRgba ? 4 : 3;
    for (int i = 0; i < W * H; ++i)
        for (int c = 0; c < n; ++c) {
            float v = c < 3 ? rgb[c] : 1.f;
            if (i == nanAt)
                v = std::numeric_limits<float>::quiet_NaN();
            if (format == ImagePicture::GlRgb || format == ImagePicture::GlRgba) {
                p.pixels.append(char(quint8(std::lround(std::clamp(v, 0.f, 1.f) * 255))));
            } else if (format == ImagePicture::GlRgb16F || format == ImagePicture::GlRgba16F) {
                const quint16 h = qToLittleEndian(std::isnan(v) ? quint16(0x7e00) : toHalf(v));
                p.pixels.append(reinterpret_cast<const char *>(&h), 2);
            } else {
                const float le = qToLittleEndian(v);
                p.pixels.append(reinterpret_cast<const char *>(&le), 4);
            }
        }
    return p;
}

AssetId addImage(render::AssetLibrary &lib, const ImagePicture &pic)
{
    AssetItem item;
    item.id = AssetId::createRandom();
    item.name = "obc_env_float";
    item.type = 49;
    AssetUnit u;
    u.attributes = {"Data"};
    item.units.append(u);
    item.setUnitStream("Data", ImageAsset::encodeData(item.name, pic));
    lib.addItem(item);
    return item.id;
}

std::array<double, 3> irradianceOf(const ImagePicture &pic, QString *error = nullptr)
{
    render::AssetLibrary lib;
    const AssetId id = addImage(lib, pic);
    QString e;
    auto env = render::environmentForImage(lib, id, true, &e);
    if (error)
        *error = e;
    if (!env)
        return {-1, -1, -1};
    return env->irradiance({0, 1, 0});
}

} // namespace

class TestEnvFloat : public QObject
{
    Q_OBJECT
private slots:
    void pictureFormats()
    {
        const float rgb[3] = {2.f, 0.5f, 0.25f};
        for (quint32 f : {ImagePicture::GlRgb32F, ImagePicture::GlRgba32F, ImagePicture::GlRgb16F, ImagePicture::GlRgba16F}) {
            const ImagePicture p = uniform(f, rgb);
            QVERIFY(p.isValid());
            QVERIFY(p.isFloat());
            for (int c = 0; c < 3; ++c)
                QCOMPARE(p.channel(5, c), rgb[c]);
            // Round trip through the element stream.
            const ParseResult pr = ElementStream::parse(ImageAsset::encodeData("x", p));
            QVERIFY(pr.ok);
            const auto back = ImageAsset::decode(pr.root);
            QVERIFY(back && back->picture.isValid());
            QCOMPARE(back->picture.glFormat, f);
            // pictureToImage keeps the HDR values.
            const QImage img = pictureToImage(p);
            QCOMPARE(img.format(), QImage::Format_RGBA32FPx4);
            const auto *px = reinterpret_cast<const float *>(img.constScanLine(0));
            QCOMPARE(px[0], 2.f);
            QCOMPARE(px[3], 1.f);
        }
    }

    // The scene's RGB32F environment was rejected ("format 0x8815 not RGB")
    // and lit nothing; it must prefilter, matching RGB8 for LDR values and
    // keeping values above 1.
    void floatEnvironmentPrefilters()
    {
        const float ldr[3] = {128 / 255.f, 64 / 255.f, 32 / 255.f};
        const auto ref = irradianceOf(uniform(ImagePicture::GlRgb, ldr));
        QVERIFY(ref[0] > 0);
        for (quint32 f : {ImagePicture::GlRgb32F, ImagePicture::GlRgba32F, ImagePicture::GlRgb16F, ImagePicture::GlRgba16F}) {
            QString e;
            const auto got = irradianceOf(uniform(f, ldr), &e);
            QVERIFY2(e.isEmpty(), qPrintable(e));
            for (int c = 0; c < 3; ++c)
                QVERIFY2(std::abs(got[size_t(c)] - ref[size_t(c)]) < 2e-3 * ref[0] + 1e-4,
                         qPrintable(QStringLiteral("format %1 c%2: %3 vs %4").arg(f, 0, 16).arg(c).arg(got[size_t(c)]).arg(ref[size_t(c)])));
        }
        const float hdr[3] = {ldr[0] * 8, ldr[1] * 8, ldr[2] * 8};
        const auto bright = irradianceOf(uniform(ImagePicture::GlRgb32F, hdr));
        for (int c = 0; c < 3; ++c)
            QVERIFY(std::abs(bright[size_t(c)] / ref[size_t(c)] - 8) < 0.05);
    }

    void nonFiniteTexelsIgnored()
    {
        const float rgb[3] = {1.f, 1.f, 1.f};
        const auto got = irradianceOf(uniform(ImagePicture::GlRgb32F, rgb, W * H / 2));
        for (double v : got)
            QVERIFY(std::isfinite(v) && v > 0);
    }

    void luminanceStillRejected()
    {
        const float rgb[3] = {1.f, 1.f, 1.f};
        QString e;
        irradianceOf(uniform(ImagePicture::GlLuminance, rgb), &e);
        QVERIFY(e.contains(QStringLiteral("not RGB")));
    }
};

QTEST_MAIN(TestEnvFloat)
#include "tst_env_float.moc"
