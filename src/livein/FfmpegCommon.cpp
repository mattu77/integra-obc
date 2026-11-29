#include "FfmpegCommon.h"

#if OBC_HAVE_FFMPEG

extern "C" {
#include <libavutil/error.h>
#include <libavutil/log.h>
#if OBC_HAVE_AVDEVICE
#include <libavdevice/avdevice.h>
#endif
}

#include <mutex>

namespace obc::livein::ff {

void init()
{
    static std::once_flag once;
    std::call_once(once, [] {
        avformat_network_init();
#if OBC_HAVE_AVDEVICE
        avdevice_register_all();
#endif
        if (qEnvironmentVariableIsEmpty("OBC_LIVEIN_FFMPEG_LOG"))
            av_log_set_level(AV_LOG_ERROR);
    });
}

QString error(int e)
{
    char b[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, b, sizeof b);
    return QString::fromUtf8(b);
}

int swsColorspace(const AVFrame *f)
{
    switch (f->colorspace) {
    case AVCOL_SPC_BT709:
        return SWS_CS_ITU709;
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        return SWS_CS_ITU601;
    case AVCOL_SPC_SMPTE240M:
        return SWS_CS_SMPTE240M;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        return SWS_CS_BT2020;
    case AVCOL_SPC_FCC:
        return SWS_CS_FCC;
    default:
        return f->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    }
}

bool fullRange(const AVFrame *f)
{
    if (f->color_range == AVCOL_RANGE_JPEG)
        return true;
    switch (f->format) {
    case AV_PIX_FMT_YUVJ420P:
    case AV_PIX_FMT_YUVJ422P:
    case AV_PIX_FMT_YUVJ444P:
    case AV_PIX_FMT_YUVJ440P:
    case AV_PIX_FMT_YUVJ411P:
        return true;
    default:
        return false;
    }
}

bool isInterlaced(const AVFrame *f)
{
#ifdef AV_FRAME_FLAG_INTERLACED
    return (f->flags & AV_FRAME_FLAG_INTERLACED) != 0;
#else
    return f->interlaced_frame != 0;
#endif
}

QImage toRgba(SwsCloser &sws, const AVFrame *f, bool topField)
{
    const int w = f->width, h = f->height;
    if (w <= 0 || h <= 0)
        return {};
    const int srcH = topField ? h / 2 : h;
    // Same size (no field doubling): only the colour conversion, its fast path.
    const int flags = srcH == h ? SWS_FAST_BILINEAR : SWS_BILINEAR;
    sws.c = sws_getCachedContext(sws.c, w, srcH, AVPixelFormat(f->format), w, h, AV_PIX_FMT_RGBA, flags, nullptr, nullptr, nullptr);
    if (!sws.c)
        return {};
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(AVPixelFormat(f->format));
    if (desc && !(desc->flags & AV_PIX_FMT_FLAG_RGB)) {
        int *invTable = nullptr, *table = nullptr, srcRange = 0, dstRange = 0, brightness = 0, contrast = 0, saturation = 0;
        if (sws_getColorspaceDetails(sws.c, &invTable, &srcRange, &table, &dstRange, &brightness, &contrast, &saturation) >= 0) {
            const int *coeffs = sws_getCoefficients(swsColorspace(f));
            sws_setColorspaceDetails(sws.c, coeffs, fullRange(f) ? 1 : 0, sws_getCoefficients(SWS_CS_DEFAULT), 1, brightness, contrast, saturation);
        }
    }
    QImage img(w, h, QImage::Format_RGBA8888);
    if (img.isNull())
        return {};
    const uint8_t *src[4] = {f->data[0], f->data[1], f->data[2], f->data[3]};
    int stride[4] = {f->linesize[0], f->linesize[1], f->linesize[2], f->linesize[3]};
    if (topField)
        for (int &s : stride)
            s *= 2;
    uint8_t *dst[4] = {img.bits(), nullptr, nullptr, nullptr};
    const int dstStride[4] = {int(img.bytesPerLine()), 0, 0, 0};
    sws_scale(sws.c, src, stride, 0, srcH, dst, dstStride);
    return img;
}

QByteArray toLuma(SwsCloser &sws, const AVFrame *f, QSize size)
{
    const int w = f->width, h = f->height;
    if (w <= 0 || h <= 0 || size.isEmpty())
        return {};
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(AVPixelFormat(f->format));
    const bool rgb = desc && (desc->flags & AV_PIX_FMT_FLAG_RGB);
    QByteArray out(size.width() * size.height(), '\0');
    if (rgb) {
        // An RGB key (a PNG sequence): the green channel of the RGBA picture.
        SwsCloser tmp;
        const QImage img = toRgba(tmp, f).scaled(size);
        for (int y = 0; y < size.height(); ++y) {
            const uchar *line = img.constScanLine(y);
            for (int x = 0; x < size.width(); ++x)
                out[y * size.width() + x] = char(line[4 * x + 1]);
        }
        return out;
    }
    // Y' as stored: the luma plane scaled (8 bit), no range conversion (UPSCALE_LUMA decides).
    sws.c = sws_getCachedContext(sws.c, w, h, AVPixelFormat(f->format), size.width(), size.height(), AV_PIX_FMT_GRAY8, SWS_BILINEAR, nullptr,
                                 nullptr, nullptr);
    if (!sws.c)
        return {};
    int *invTable = nullptr, *table = nullptr, srcRange = 0, dstRange = 0, brightness = 0, contrast = 0, saturation = 0;
    if (sws_getColorspaceDetails(sws.c, &invTable, &srcRange, &table, &dstRange, &brightness, &contrast, &saturation) >= 0)
        sws_setColorspaceDetails(sws.c, invTable, 1, table, 1, brightness, contrast, saturation); // full → full: Y' unchanged
    const uint8_t *src[4] = {f->data[0], f->data[1], f->data[2], f->data[3]};
    const int stride[4] = {f->linesize[0], f->linesize[1], f->linesize[2], f->linesize[3]};
    uint8_t *dst[4] = {reinterpret_cast<uint8_t *>(out.data()), nullptr, nullptr, nullptr};
    const int dstStride[4] = {size.width(), 0, 0, 0};
    sws_scale(sws.c, src, stride, 0, h, dst, dstStride);
    return out;
}

} // namespace obc::livein::ff

#endif
