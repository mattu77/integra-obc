#include "ImageConvert.h"

#include <cstring>

namespace obc::codec {

QImage pictureToImage(const ImagePicture &p)
{
    if (!p.isValid())
        return {};
    if (p.isFloat()) { // HDR picture: an RGBA32F image, alpha 1 when the picture has none
        QImage img(int(p.width), int(p.height), QImage::Format_RGBA32FPx4);
        const int n = p.channels();
        for (quint32 y = 0; y < p.height; ++y) {
            auto *row = reinterpret_cast<float *>(img.scanLine(int(y)));
            const qsizetype base = qsizetype(p.height - 1 - y) * p.width;
            for (quint32 x = 0; x < p.width; ++x)
                for (int c = 0; c < 4; ++c)
                    row[x * 4 + c] = c < n ? p.channel(base + x, c) : 1.f;
        }
        return img;
    }
    if (p.glFormat == ImagePicture::GlAlpha || p.glFormat == ImagePicture::GlLuminanceAlpha) {
        // RT§2.5.1: an alpha picture is white with its alpha (a pure mask), a luminance-alpha
        // one (L, L, L, A); the stored format stays in the text key "obc.gl" (textureFormat).
        const bool la = p.glFormat == ImagePicture::GlLuminanceAlpha;
        QImage img(int(p.width), int(p.height), QImage::Format_RGBA8888);
        const int bpp = la ? 2 : 1;
        for (quint32 y = 0; y < p.height; ++y) {
            uchar *out = img.scanLine(int(y));
            const uchar *in = reinterpret_cast<const uchar *>(p.pixels.constData()) + qsizetype(p.height - 1 - y) * p.width * bpp;
            for (quint32 x = 0; x < p.width; ++x, out += 4, in += bpp) {
                const uchar l = la ? in[0] : 255, a = la ? in[1] : in[0];
                out[0] = out[1] = out[2] = l;
                out[3] = a;
            }
        }
        img.setText(QStringLiteral("obc.gl"), QString::number(p.glFormat, 16));
        return img;
    }
    QImage::Format fmt = QImage::Format_RGBA8888;
    if (p.glFormat == ImagePicture::GlRgb)
        fmt = QImage::Format_RGB888;
    else if (p.glFormat == ImagePicture::GlLuminance)
        fmt = QImage::Format_Grayscale8;
    QImage img(int(p.width), int(p.height), fmt);
    const qsizetype stride = qsizetype(p.width) * p.bytesPerPixel();
    for (quint32 y = 0; y < p.height; ++y)
        std::memcpy(img.scanLine(int(y)), p.pixels.constData() + qsizetype(p.height - 1 - y) * stride, size_t(stride));
    if (p.glFormat == ImagePicture::GlLuminance)
        img.setText(QStringLiteral("obc.gl"), QString::number(p.glFormat, 16));
    return img;
}

quint32 textureFormat(const QImage &image)
{
    bool ok = false;
    const quint32 f = image.text(QStringLiteral("obc.gl")).toUInt(&ok, 16);
    return ok ? f : (image.format() == QImage::Format_Grayscale8 ? ImagePicture::GlLuminance : 0);
}

ImagePicture imageToPicture(const QImage &src)
{
    ImagePicture p;
    if (src.isNull())
        return p;
    QImage img;
    if (src.isGrayscale() && !src.hasAlphaChannel()) {
        img = src.convertToFormat(QImage::Format_Grayscale8);
        p.glFormat = ImagePicture::GlLuminance;
    } else if (src.hasAlphaChannel()) {
        img = src.convertToFormat(QImage::Format_RGBA8888);
        p.glFormat = ImagePicture::GlRgba;
    } else {
        img = src.convertToFormat(QImage::Format_RGB888);
        p.glFormat = ImagePicture::GlRgb;
    }
    p.width = quint32(img.width());
    p.height = quint32(img.height());
    const qsizetype stride = qsizetype(p.width) * p.bytesPerPixel();
    p.pixels.resize(stride * p.height);
    for (quint32 y = 0; y < p.height; ++y)
        std::memcpy(p.pixels.data() + qsizetype(p.height - 1 - y) * stride, img.constScanLine(int(y)), size_t(stride));
    return p;
}

} // namespace obc::codec
