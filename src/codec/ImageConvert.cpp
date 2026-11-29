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
    QImage::Format fmt = QImage::Format_RGBA8888;
    if (p.glFormat == ImagePicture::GlRgb)
        fmt = QImage::Format_RGB888;
    else if (p.glFormat == ImagePicture::GlLuminance)
        fmt = QImage::Format_Grayscale8;
    QImage img(int(p.width), int(p.height), fmt);
    const qsizetype stride = qsizetype(p.width) * p.bytesPerPixel();
    for (quint32 y = 0; y < p.height; ++y)
        std::memcpy(img.scanLine(int(y)), p.pixels.constData() + qsizetype(p.height - 1 - y) * stride, size_t(stride));
    return img;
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
