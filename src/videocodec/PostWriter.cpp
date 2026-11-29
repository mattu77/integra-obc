#include "PostWriter.h"

#include "VideoEncoder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <vector>

#if OBC_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}
#endif

namespace obc::videocodec {

const PostContainer *PostCaps::container(const QString &id) const
{
    for (const PostContainer &c : containers)
        if (c.id == id)
            return &c;
    return nullptr;
}

const PostCodec *PostCaps::codec(const QString &id) const
{
    for (const PostCodec &c : codecs)
        if (c.id == id)
            return &c;
    return nullptr;
}

namespace {

// PR§5.2: the containers (id, label, muxer, extension).
struct ContainerDef {
    const char *id, *label, *muxer, *ext;
};
constexpr ContainerDef kContainers[] = {
    {"mov", "QuickTime (.mov)", "mov", "mov"},   {"mkv", "Matroska (.mkv)", "matroska", "mkv"},
    {"mp4", "MPEG-4 (.mp4)", "mp4", "mp4"},      {"avi", "AVI (.avi)", "avi", "avi"},
    {"mxf", "MXF (.mxf)", "mxf", "mxf"},         {"webm", "WebM (.webm)", "webm", "webm"},
};

// PR§5.2: the curated codecs. `alphaFormat`: the pixel format with alpha OBC feeds the software encoder.
struct CodecDef {
    const char *id, *label;
    const char *software[3];
    const char *hardware[7];
};
constexpr CodecDef kCodecs[] = {
    {"prores", "Apple ProRes (422 HQ / 4444)", {"prores_ks"}, {"prores_videotoolbox"}},
    {"dnxhd", "Avid DNxHR HQ", {"dnxhd"}, {}},
    {"h264", "H.264 / AVC", {"libx264", "libopenh264"},
     {"h264_nvenc", "h264_vaapi", "h264_qsv", "h264_amf", "h264_videotoolbox", "h264_mf"}},
    {"hevc", "H.265 / HEVC", {"libx265"}, {"hevc_nvenc", "hevc_vaapi", "hevc_qsv", "hevc_amf", "hevc_videotoolbox", "hevc_mf"}},
    {"av1", "AV1", {"libsvtav1", "libaom-av1"}, {"av1_nvenc", "av1_vaapi", "av1_qsv", "av1_amf"}},
    {"vp9", "VP9", {"libvpx-vp9"}, {"vp9_vaapi", "vp9_qsv"}},
    {"mpeg2video", "MPEG-2", {"mpeg2video"}, {"mpeg2_vaapi", "mpeg2_qsv"}},
    {"mjpeg", "Motion JPEG", {"mjpeg"}, {"mjpeg_vaapi", "mjpeg_qsv"}},
    {"qtrle", "QuickTime Animation", {"qtrle"}, {}},
    {"png", "PNG (in a clip)", {"png"}, {}},
    {"ffv1", "FFV1 (lossless)", {"ffv1"}, {}},
    {"utvideo", "Ut Video (lossless)", {"utvideo"}, {}},
    {"huffyuv", "HuffYUV (lossless)", {"ffvhuff"}, {}},
    {"rawvideo", "Uncompressed", {"rawvideo"}, {}},
};

// Known-good pairs, always included (PR§5.2); webm takes only its own.
[[maybe_unused]] bool knownPair(const QString &container, const QString &codec)
{
    static const QStringList mov = {QStringLiteral("prores"), QStringLiteral("qtrle"), QStringLiteral("png"), QStringLiteral("h264"),
                                    QStringLiteral("hevc"),   QStringLiteral("mjpeg"), QStringLiteral("rawvideo")};
    if (container == QLatin1String("mov"))
        return mov.contains(codec);
    if (container == QLatin1String("mxf"))
        return codec == QLatin1String("dnxhd") || codec == QLatin1String("mpeg2video");
    if (container == QLatin1String("webm"))
        return codec == QLatin1String("vp9") || codec == QLatin1String("av1");
    return false;
}

// Pairs avformat_query_codec() accepts but the muxer refuses at write_header (FFmpeg 8).
[[maybe_unused]] bool knownBad(const QString &container, const QString &codec)
{
    return container == QLatin1String("mov") && (codec == QLatin1String("vp9") || codec == QLatin1String("av1"));
}

[[maybe_unused]] QString hardwareKind(const QString &name)
{
    if (name.endsWith(QLatin1String("_nvenc")))
        return QStringLiteral("nvenc");
    if (name.endsWith(QLatin1String("_vaapi")))
        return QStringLiteral("vaapi");
    if (name.endsWith(QLatin1String("_qsv")))
        return QStringLiteral("qsv");
    if (name.endsWith(QLatin1String("_amf")))
        return QStringLiteral("amf");
    if (name.endsWith(QLatin1String("_videotoolbox")))
        return QStringLiteral("videotoolbox");
    if (name.endsWith(QLatin1String("_mf")))
        return QStringLiteral("mediafoundation");
    return QStringLiteral("software");
}

[[maybe_unused]] QString kindLabel(const QString &kind)
{
    if (kind == QLatin1String("nvenc"))
        return QStringLiteral("NVIDIA NVENC");
    if (kind == QLatin1String("vaapi"))
        return QStringLiteral("VAAPI");
    if (kind == QLatin1String("qsv"))
        return QStringLiteral("Intel Quick Sync");
    if (kind == QLatin1String("amf"))
        return QStringLiteral("AMD AMF");
    if (kind == QLatin1String("videotoolbox"))
        return QStringLiteral("Apple VideoToolbox");
    if (kind == QLatin1String("mediafoundation"))
        return QStringLiteral("Media Foundation");
    return QStringLiteral("Software");
}

QString imageExtension(PostSettings::Kind k)
{
    switch (k) {
    case PostSettings::Kind::Png:
        return QStringLiteral("png");
    case PostSettings::Kind::Jpg:
        return QStringLiteral("jpg");
    case PostSettings::Kind::Tga:
        return QStringLiteral("tga");
    case PostSettings::Kind::Clip:
        break;
    }
    return {};
}

[[maybe_unused]] QString imagePath(const QString &base, int frame, const QString &ext)
{
    return QStringLiteral("%1_%2.%3").arg(base).arg(frame, 5, 10, QLatin1Char('0')).arg(ext);
}

// PR§5.3: RGBA straight from premultiplied: c = round(c_p · 255 / a), 0 where a = 0.
[[maybe_unused]] void unpremultiply(const uchar *src, uchar *dst, int pixels)
{
    for (int i = 0; i < pixels; ++i, src += 4, dst += 4) {
        const unsigned a = src[3];
        if (a == 255) {
            std::memcpy(dst, src, 4);
        } else if (a == 0) {
            dst[0] = dst[1] = dst[2] = dst[3] = 0;
        } else {
            for (int c = 0; c < 3; ++c)
                dst[c] = uchar(std::min(255u, (src[c] * 255u + a / 2) / a));
            dst[3] = uchar(a);
        }
    }
}

} // namespace

QString PostWriter::extension(const PostSettings &s)
{
    if (s.kind != PostSettings::Kind::Clip)
        return imageExtension(s.kind);
    for (const ContainerDef &c : kContainers)
        if (s.container == QLatin1String(c.id))
            return QString::fromLatin1(c.ext);
    return s.container;
}

#if !OBC_HAVE_FFMPEG

const PostCaps &postCaps()
{
    static const PostCaps empty;
    return empty;
}

struct PostWriter::Impl {
};

PostWriter::PostWriter() : d(std::make_unique<Impl>()) {}
PostWriter::~PostWriter() = default;
bool PostWriter::open(const PostSettings &, QString *error)
{
    if (error)
        *error = QStringLiteral("post rendering needs FFmpeg: %1").arg(libraryVersions());
    return false;
}
bool PostWriter::write(const QImage &, QString *error)
{
    if (error)
        *error = QStringLiteral("not open");
    return false;
}
bool PostWriter::close(QString *)
{
    return true;
}
QString PostWriter::path() const
{
    return {};
}
bool PostWriter::isOpen() const
{
    return false;
}
int PostWriter::framesWritten() const
{
    return 0;
}
QString PostWriter::encoderName() const
{
    return {};
}

#else

namespace {

const AVPixelFormat *pixelFormats(const AVCodec *codec)
{
    const void *list = nullptr;
    int n = 0;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_PIX_FORMAT, 0, &list, &n) < 0)
        return nullptr;
    return static_cast<const AVPixelFormat *>(list);
#else
    Q_UNUSED(list);
    Q_UNUSED(n);
    return codec->pix_fmts;
#endif
}

bool supports(const AVCodec *codec, AVPixelFormat f)
{
    const AVPixelFormat *p = pixelFormats(codec);
    if (!p)
        return true; // unknown: assume yes
    for (; *p != AV_PIX_FMT_NONE; ++p)
        if (*p == f)
            return true;
    return false;
}

// PR§5.3: the input format of a software encoder (NONE: not one OBC knows).
AVPixelFormat softwareFormat(const QString &enc, bool alpha)
{
    if (enc == QLatin1String("prores_ks"))
        return alpha ? AV_PIX_FMT_YUVA444P10LE : AV_PIX_FMT_YUV422P10LE;
    if (enc == QLatin1String("dnxhd"))
        return alpha ? AV_PIX_FMT_NONE : AV_PIX_FMT_YUV422P;
    if (enc == QLatin1String("libvpx-vp9"))
        return alpha ? AV_PIX_FMT_YUVA420P : AV_PIX_FMT_YUV420P;
    if (enc == QLatin1String("qtrle"))
        return alpha ? AV_PIX_FMT_ARGB : AV_PIX_FMT_RGB24;
    if (enc == QLatin1String("png") || enc == QLatin1String("rawvideo"))
        return alpha ? AV_PIX_FMT_RGBA : AV_PIX_FMT_RGB24;
    if (enc == QLatin1String("ffv1"))
        return alpha ? AV_PIX_FMT_BGRA : AV_PIX_FMT_YUV444P;
    if (enc == QLatin1String("utvideo"))
        return alpha ? AV_PIX_FMT_GBRAP : AV_PIX_FMT_GBRP;
    if (enc == QLatin1String("ffvhuff"))
        return alpha ? AV_PIX_FMT_BGRA : AV_PIX_FMT_YUV422P;
    if (enc == QLatin1String("mjpeg"))
        return alpha ? AV_PIX_FMT_NONE : AV_PIX_FMT_YUVJ422P;
    if (enc == QLatin1String("mpeg2video"))
        return alpha ? AV_PIX_FMT_NONE : AV_PIX_FMT_YUV422P;
    if (enc == QLatin1String("targa"))
        return alpha ? AV_PIX_FMT_BGRA : AV_PIX_FMT_BGR24;
    return alpha ? AV_PIX_FMT_NONE : AV_PIX_FMT_YUV420P; // x264, x265, openh264, svt-av1, aom
}

// The input format of a hardware encoder (VAAPI: the surfaces' sw_format).
AVPixelFormat hardwareFormat(const QString &kind, const AVCodec *codec)
{
    if (kind == QLatin1String("nvenc"))
        return AV_PIX_FMT_YUV420P;
    if (kind == QLatin1String("vaapi") || kind == QLatin1String("qsv") || kind == QLatin1String("amf") ||
        kind == QLatin1String("videotoolbox") || kind == QLatin1String("mediafoundation")) {
        if (supports(codec, AV_PIX_FMT_NV12) || kind == QLatin1String("vaapi"))
            return AV_PIX_FMT_NV12;
    }
    const AVPixelFormat *p = pixelFormats(codec);
    return p ? p[0] : AV_PIX_FMT_NV12;
}

bool isYuv(AVPixelFormat f)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f);
    return d && !(d->flags & AV_PIX_FMT_FLAG_RGB) && d->nb_components >= 3;
}

bool isJpegRange(AVPixelFormat f)
{
    return f == AV_PIX_FMT_YUVJ420P || f == AV_PIX_FMT_YUVJ422P || f == AV_PIX_FMT_YUVJ444P;
}

QStringList renderNodes()
{
    QStringList out;
    for (int i = 128; i < 136; ++i) {
        const QString p = QStringLiteral("/dev/dri/renderD%1").arg(i);
        if (QFileInfo::exists(p))
            out << p;
    }
    return out;
}

int clampInt(double v, int lo, int hi)
{
    return std::clamp(int(std::lround(v)), lo, hi);
}

// The encoder context of PR§5.3 for `enc` / `kind`; `hwFrames` for VAAPI.
struct EncoderSetup {
    AVCodecContext *ctx = nullptr;
    AVBufferRef *hwDevice = nullptr; // VAAPI
    AVPixelFormat input = AV_PIX_FMT_NONE; // what swscale produces (NV12 for VAAPI surfaces)
    QString device;
    void release()
    {
        avcodec_free_context(&ctx);
        av_buffer_unref(&hwDevice);
    }
};

struct OpenParams {
    QString name, kind;
    int width = 0, height = 0;
    int rateNum = 50, rateDen = 1;
    int quality = 90;
    double bitrateMbps = 0;
    bool alpha = false;
    PostSettings::Fields fields = PostSettings::Fields::Progressive;
    bool globalHeader = false;
    QString container; // Clip
};

bool openOnce(const OpenParams &p, const AVCodec *codec, AVBufferRef *hwDevice, bool lowPower, EncoderSetup *out, QString *why)
{
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        *why = QStringLiteral("encoder %1: out of memory").arg(p.name);
        return false;
    }
    const bool software = p.kind == QLatin1String("software");
    AVPixelFormat input = software ? softwareFormat(p.name, p.alpha) : hardwareFormat(p.kind, codec);
    if (p.name == QLatin1String("rawvideo") && !p.alpha) {
        // AVI's uncompressed RGB is BGR; Matroska has no raw 24-bit RGB tag (opaque RGBA instead).
        if (p.container == QLatin1String("avi"))
            input = AV_PIX_FMT_BGR24;
        else if (p.container == QLatin1String("mkv"))
            input = AV_PIX_FMT_RGBA;
    }
    if (input == AV_PIX_FMT_NONE) {
        *why = QStringLiteral("encoder %1: no pixel format for %2").arg(p.name, p.alpha ? QStringLiteral("RGBA") : QStringLiteral("RGB"));
        avcodec_free_context(&ctx);
        return false;
    }
    ctx->width = p.width;
    ctx->height = p.height;
    ctx->time_base = AVRational{p.rateDen, p.rateNum};
    ctx->framerate = AVRational{p.rateNum, p.rateDen};
    ctx->sample_aspect_ratio = AVRational{1, 1};
    ctx->gop_size = std::max(1, int(std::lround(double(p.rateNum) / std::max(1, p.rateDen)))); // one second
    ctx->pix_fmt = input;
    if (software)
        ctx->thread_count = 0; // auto
    if (p.globalHeader)
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (isJpegRange(input)) {
        // JFIF: BT.601 full range (what every JPEG decoder assumes).
        ctx->color_range = AVCOL_RANGE_JPEG;
        ctx->colorspace = AVCOL_SPC_BT470BG;
        ctx->color_primaries = AVCOL_PRI_BT709;
        ctx->color_trc = AVCOL_TRC_IEC61966_2_1;
    } else if (isYuv(input)) {
        ctx->color_range = AVCOL_RANGE_MPEG;
        ctx->colorspace = AVCOL_SPC_BT709;
        ctx->color_primaries = AVCOL_PRI_BT709;
        ctx->color_trc = AVCOL_TRC_BT709;
    } else {
        ctx->color_range = AVCOL_RANGE_JPEG;
        ctx->colorspace = AVCOL_SPC_RGB;
        ctx->color_primaries = AVCOL_PRI_BT709;
        ctx->color_trc = AVCOL_TRC_IEC61966_2_1;
    }
    if (p.fields != PostSettings::Fields::Progressive) {
        ctx->field_order = p.fields == PostSettings::Fields::TopFirst ? AV_FIELD_TT : AV_FIELD_BB;
        // PR§4.1: encoders with an interlaced mode get it (DNxHR has none: the flag only).
        if (p.name == QLatin1String("libx264") || p.name == QLatin1String("mpeg2video"))
            ctx->flags |= AV_CODEC_FLAG_INTERLACED_DCT | AV_CODEC_FLAG_INTERLACED_ME;
        else if (p.name == QLatin1String("prores_ks"))
            ctx->flags |= AV_CODEC_FLAG_INTERLACED_DCT;
    } else {
        ctx->field_order = AV_FIELD_PROGRESSIVE;
    }

    const int q = std::clamp(p.quality, 1, 100);
    const qint64 bitrate = p.bitrateMbps > 0 ? qint64(p.bitrateMbps * 1e6) : 0;
    const int crf51 = clampInt(51 - q * 0.5, 0, 51);
    const int crf63 = clampInt(63 - q * 0.6, 0, 63);
    const double qscale = 2 + (100 - q) * 0.3;
    auto useBitrate = [&] {
        ctx->bit_rate = bitrate;
        ctx->rc_max_rate = qint64(bitrate * 1.5);
        ctx->rc_buffer_size = int(std::min<qint64>(qint64(bitrate * 1.5), INT_MAX));
    };
    auto useQscale = [&] {
        ctx->flags |= AV_CODEC_FLAG_QSCALE;
        ctx->global_quality = int(std::lround(FF_QP2LAMBDA * qscale));
    };

    AVDictionary *opts = nullptr;
    const QString &n = p.name;
    if (n == QLatin1String("prores_ks")) {
        av_dict_set(&opts, "profile", p.alpha ? "4444" : "hq", 0);
    } else if (n == QLatin1String("dnxhd")) {
        av_dict_set(&opts, "profile", "dnxhr_hq", 0);
    } else if (n == QLatin1String("libx264") || n == QLatin1String("libx265")) {
        if (bitrate > 0)
            useBitrate();
        else
            av_dict_set_int(&opts, "crf", crf51, 0);
        if (n == QLatin1String("libx265"))
            av_dict_set(&opts, "x265-params", "log-level=error", 0);
    } else if (n == QLatin1String("libopenh264")) {
        // No constant-quality mode: QUALITY becomes a bitrate (bits per pixel 0.02 … 0.4).
        ctx->bit_rate = bitrate > 0 ? bitrate
                                    : qint64(double(p.width) * p.height * p.rateNum / std::max(1, p.rateDen) * (0.02 + 0.38 * q / 100.0));
        if (bitrate > 0)
            ctx->rc_max_rate = qint64(bitrate * 1.5);
    } else if (n == QLatin1String("libvpx-vp9") || n == QLatin1String("libaom-av1") || n == QLatin1String("libsvtav1")) {
        if (bitrate > 0) {
            useBitrate();
        } else {
            av_dict_set_int(&opts, "crf", crf63, 0);
            ctx->bit_rate = 0;
        }
        if (n == QLatin1String("libvpx-vp9")) {
            av_dict_set(&opts, "row-mt", "1", 0);
            av_dict_set(&opts, "cpu-used", "4", 0);
        } else if (n == QLatin1String("libaom-av1")) {
            av_dict_set(&opts, "row-mt", "1", 0);
            av_dict_set(&opts, "cpu-used", "6", 0);
        }
    } else if (n == QLatin1String("mpeg2video") || n == QLatin1String("mjpeg")) {
        if (bitrate > 0)
            useBitrate();
        else
            useQscale();
    } else if (p.kind == QLatin1String("nvenc")) {
        av_dict_set(&opts, "rc", "vbr", 0);
        if (bitrate > 0) {
            useBitrate();
        } else {
            ctx->bit_rate = 0;
            av_dict_set_int(&opts, "cq", std::max(1, crf51), 0);
        }
    } else if (p.kind == QLatin1String("vaapi")) {
        if (bitrate > 0) {
            useBitrate();
            av_dict_set(&opts, "rc_mode", "VBR", 0);
        } else {
            av_dict_set(&opts, "rc_mode", "CQP", 0);
            ctx->global_quality = n.startsWith(QLatin1String("mjpeg")) ? q : std::max(1, crf51);
        }
        av_dict_set(&opts, "low_power", lowPower ? "1" : "0", 0);
    } else if (p.kind == QLatin1String("qsv")) {
        if (bitrate > 0) {
            useBitrate();
        } else {
            ctx->flags |= AV_CODEC_FLAG_QSCALE;
            ctx->global_quality = n.startsWith(QLatin1String("mjpeg")) ? q : std::max(1, crf51);
        }
    } else if (p.kind == QLatin1String("amf")) {
        if (bitrate > 0) {
            useBitrate();
            av_dict_set(&opts, "rc", "vbr_peak", 0);
        } else {
            av_dict_set(&opts, "rc", "cqp", 0);
            av_dict_set_int(&opts, "qp_i", std::max(1, crf51), 0);
            av_dict_set_int(&opts, "qp_p", std::max(1, crf51), 0);
            av_dict_set_int(&opts, "qp_b", std::max(1, crf51), 0);
        }
    } else if (p.kind == QLatin1String("videotoolbox") || p.kind == QLatin1String("mediafoundation")) {
        if (bitrate > 0) {
            useBitrate();
        } else {
            ctx->flags |= AV_CODEC_FLAG_QSCALE;
            ctx->global_quality = FF_QP2LAMBDA * q;
        }
    } else if (n == QLatin1String("targa")) {
        av_dict_set(&opts, "rle", "0", 0); // uncompressed (PR§5.3)
    }
    // png / qtrle / ffv1 / utvideo / ffvhuff / rawvideo: lossless, QUALITY ignored.

    AVBufferRef *frames = nullptr;
    if (p.kind == QLatin1String("vaapi")) {
        ctx->pix_fmt = AV_PIX_FMT_VAAPI;
        frames = av_hwframe_ctx_alloc(hwDevice);
        auto *fc = reinterpret_cast<AVHWFramesContext *>(frames->data);
        fc->format = AV_PIX_FMT_VAAPI;
        fc->sw_format = AV_PIX_FMT_NV12;
        fc->width = ctx->width;
        fc->height = ctx->height;
        fc->initial_pool_size = 8;
        if (const int r = av_hwframe_ctx_init(frames); r < 0) {
            *why = QStringLiteral("encoder %1: VAAPI NV12 surfaces: %2").arg(n, averr(r));
            av_buffer_unref(&frames);
            av_dict_free(&opts);
            avcodec_free_context(&ctx);
            return false;
        }
        ctx->hw_frames_ctx = frames;
    }

    const int r = avcodec_open2(ctx, codec, &opts);
    av_dict_free(&opts);
    if (r < 0) {
        *why = QStringLiteral("encoder %1: %2").arg(n, averr(r));
        avcodec_free_context(&ctx);
        return false;
    }
    out->ctx = ctx;
    out->input = input;
    return true;
}

// Opens `p` (a VAAPI encoder tries every render node, low power first).
bool openEncoder(const OpenParams &p, EncoderSetup *out, QString *why)
{
    installFfmpegLog();
    const AVCodec *codec = avcodec_find_encoder_by_name(p.name.toLatin1().constData());
    if (!codec) {
        *why = QStringLiteral("encoder %1: not in this libavcodec").arg(p.name);
        return false;
    }
    if (p.kind != QLatin1String("vaapi"))
        return openOnce(p, codec, nullptr, false, out, why);
    QStringList tried;
    const QStringList devices = renderNodes();
    if (devices.isEmpty()) {
        *why = QStringLiteral("encoder %1: no DRM render node").arg(p.name);
        return false;
    }
    for (const QString &dev : devices) {
        AVBufferRef *hw = nullptr;
        const int r = av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, dev.toLatin1().constData(), nullptr, 0);
        if (r < 0) {
            tried << QStringLiteral("%1: VA driver does not initialise (%2)").arg(dev, averr(r));
            continue;
        }
        QString e;
        for (const bool lowPower : {true, false}) {
            if (openOnce(p, codec, hw, lowPower, out, &e)) {
                out->hwDevice = hw;
                out->device = dev;
                return true;
            }
        }
        tried << QStringLiteral("%1: %2").arg(dev, e);
        av_buffer_unref(&hw);
    }
    *why = QStringLiteral("encoder %1: %2").arg(p.name, tried.join(QStringLiteral("; ")));
    return false;
}

const AVOutputFormat *muxerFor(const QString &container)
{
    for (const ContainerDef &c : kContainers)
        if (container == QLatin1String(c.id))
            return av_guess_format(c.muxer, nullptr, nullptr);
    return nullptr;
}

PostCaps probeCaps()
{
    installFfmpegLog();
    PostCaps caps;
    for (const CodecDef &def : kCodecs) {
        PostCodec c;
        c.id = QString::fromLatin1(def.id);
        c.label = QString::fromLatin1(def.label);
        for (const char *sw : def.software) {
            if (!sw)
                break;
            const AVCodec *codec = avcodec_find_encoder_by_name(sw);
            if (!codec)
                continue;
            const QString name = QString::fromLatin1(sw);
            if (c.encoders.isEmpty()) {
                const AVPixelFormat af = softwareFormat(name, true);
                c.alpha = af != AV_PIX_FMT_NONE && supports(codec, af);
            }
            c.encoders << PostEncoder{name, QStringLiteral("software"), QStringLiteral("Software (%1)").arg(name)};
        }
        for (const char *hw : def.hardware) {
            if (!hw)
                break;
            if (!avcodec_find_encoder_by_name(hw))
                continue;
            const QString name = QString::fromLatin1(hw);
            OpenParams p;
            p.name = name;
            p.kind = hardwareKind(name);
            p.width = 256;
            p.height = 144;
            EncoderSetup e;
            QString why;
            if (openEncoder(p, &e, &why)) {
                e.release();
                c.encoders << PostEncoder{name, p.kind, QStringLiteral("%1 (%2)").arg(kindLabel(p.kind), name)};
                qCDebug(lcVideoCodec).noquote() << "post: hardware encoder" << name << "works";
            } else {
                qCDebug(lcVideoCodec).noquote() << "post: hardware encoder unavailable:" << why;
            }
        }
        if (!c.encoders.isEmpty())
            caps.codecs << c;
    }
    for (const ContainerDef &def : kContainers) {
        PostContainer pc;
        pc.id = QString::fromLatin1(def.id);
        pc.label = QString::fromLatin1(def.label);
        pc.extension = QString::fromLatin1(def.ext);
        const AVOutputFormat *of = av_guess_format(def.muxer, nullptr, nullptr);
        if (!of)
            continue;
        for (const PostCodec &c : std::as_const(caps.codecs)) {
            bool ok = knownPair(pc.id, c.id);
            if (!ok && pc.id != QLatin1String("webm") && !knownBad(pc.id, c.id)) {
                const AVCodec *enc = avcodec_find_encoder_by_name(c.encoders.first().name.toLatin1().constData());
                ok = enc && avformat_query_codec(of, enc->id, FF_COMPLIANCE_NORMAL) == 1;
            }
            if (ok)
                pc.codecs << c.id;
        }
        caps.containers << pc;
    }
    return caps;
}

} // namespace

const PostCaps &postCaps()
{
    static const PostCaps caps = probeCaps();
    return caps;
}

struct PostWriter::Impl {
    PostSettings s;
    bool open = false;
    QString error;   // sticky after a failure
    QString path;
    QString encoder;
    int frames = 0;

    AVFormatContext *fmt = nullptr;
    AVStream *stream = nullptr;
    EncoderSetup enc;
    SwsContext *sws = nullptr;
    AVFrame *frame = nullptr; // the encoder's input (sw)
    AVPacket *pkt = nullptr;
    std::vector<uchar> straight;
    bool opaque = false;
    QString ext;

    bool fail(const QString &e, QString *out)
    {
        error = e;
        if (out)
            *out = e;
        qCWarning(lcVideoCodec).noquote() << "post:" << e;
        return false;
    }
    bool drain(QString *err);
    void release();
};

void PostWriter::Impl::release()
{
    if (fmt) {
        if (!(fmt->oformat->flags & AVFMT_NOFILE))
            avio_closep(&fmt->pb);
        avformat_free_context(fmt);
        fmt = nullptr;
    }
    stream = nullptr;
    enc.release();
    sws_freeContext(sws);
    sws = nullptr;
    av_frame_free(&frame);
    av_packet_free(&pkt);
    straight.clear();
    straight.shrink_to_fit();
}

// Receives every packet the encoder has.
bool PostWriter::Impl::drain(QString *err)
{
    for (;;) {
        int r = avcodec_receive_packet(enc.ctx, pkt);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
            return true;
        if (r < 0)
            return fail(QStringLiteral("encoder %1: %2").arg(encoder, averr(r)), err);
        if (s.kind == PostSettings::Kind::Clip) {
            av_packet_rescale_ts(pkt, enc.ctx->time_base, stream->time_base);
            pkt->stream_index = stream->index;
            r = av_interleaved_write_frame(fmt, pkt);
            if (r < 0)
                return fail(QStringLiteral("muxer %1: %2").arg(s.container, averr(r)), err);
        } else {
            // One image per packet; the packet's pts is the frame index.
            const int f = s.firstFrame + int(pkt->pts == AV_NOPTS_VALUE ? frames : pkt->pts);
            const QString file = imagePath(s.path, f, ext);
            QFile out(file);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
                out.write(reinterpret_cast<const char *>(pkt->data), pkt->size) != pkt->size) {
                av_packet_unref(pkt);
                return fail(QStringLiteral("%1: %2").arg(file, out.errorString()), err);
            }
            av_packet_unref(pkt);
        }
    }
}

PostWriter::PostWriter() : d(std::make_unique<Impl>()) {}

PostWriter::~PostWriter()
{
    close(nullptr);
}

bool PostWriter::isOpen() const
{
    return d->open;
}
int PostWriter::framesWritten() const
{
    return d->frames;
}
QString PostWriter::encoderName() const
{
    return d->open ? d->encoder : QString();
}
QString PostWriter::path() const
{
    return d->path;
}

bool PostWriter::open(const PostSettings &settings, QString *error)
{
    if (d->open)
        close(nullptr);
    d->release();
    d->error.clear();
    d->frames = 0;
    d->s = settings;
    d->path.clear();
    d->encoder.clear();
    const PostSettings &s = d->s;
    installFfmpegLog();

    if (s.size.width() <= 0 || s.size.height() <= 0)
        return d->fail(QStringLiteral("invalid size %1 x %2").arg(s.size.width()).arg(s.size.height()), error);
    if (s.rateNum <= 0 || s.rateDen <= 0)
        return d->fail(QStringLiteral("invalid frame rate %1/%2").arg(s.rateNum).arg(s.rateDen), error);
    if (s.path.isEmpty())
        return d->fail(QStringLiteral("no output path"), error);

    OpenParams p;
    p.width = s.size.width();
    p.height = s.size.height();
    p.rateNum = s.rateNum;
    p.rateDen = s.rateDen;
    p.quality = s.quality;
    p.bitrateMbps = s.bitrateMbps;
    p.fields = s.fields;

    if (s.kind != PostSettings::Kind::Clip) {
        d->ext = imageExtension(s.kind);
        p.kind = QStringLiteral("software");
        p.name = s.kind == PostSettings::Kind::Png ? QStringLiteral("png")
               : s.kind == PostSettings::Kind::Jpg ? QStringLiteral("mjpeg")
                                                   : QStringLiteral("targa");
        if (s.kind == PostSettings::Kind::Jpg && s.alpha)
            return d->fail(QStringLiteral("JPG images have no alpha"), error);
        p.alpha = s.alpha;
        p.fields = PostSettings::Fields::Progressive; // images carry no field flag
        QString why;
        if (s.kind == PostSettings::Kind::Jpg) {
            // PR§5.3: JPG images are 4:4:4.
            const AVCodec *codec = avcodec_find_encoder_by_name("mjpeg");
            if (!codec)
                return d->fail(QStringLiteral("encoder mjpeg: not in this libavcodec"), error);
            AVCodecContext *ctx = avcodec_alloc_context3(codec);
            ctx->width = p.width;
            ctx->height = p.height;
            ctx->time_base = AVRational{s.rateDen, s.rateNum};
            ctx->pix_fmt = AV_PIX_FMT_YUVJ444P;
            ctx->color_range = AVCOL_RANGE_JPEG;
            ctx->colorspace = AVCOL_SPC_BT470BG;
            ctx->flags |= AV_CODEC_FLAG_QSCALE;
            ctx->global_quality = int(std::lround(FF_QP2LAMBDA * (2 + (100 - std::clamp(s.quality, 1, 100)) * 0.3)));
            if (const int r = avcodec_open2(ctx, codec, nullptr); r < 0) {
                avcodec_free_context(&ctx);
                return d->fail(QStringLiteral("encoder mjpeg: %1").arg(averr(r)), error);
            }
            d->enc.ctx = ctx;
            d->enc.input = AV_PIX_FMT_YUVJ444P;
        } else if (!openEncoder(p, &d->enc, &why)) {
            return d->fail(why, error);
        }
        d->encoder = p.name;
        d->path = imagePath(s.path, s.firstFrame, d->ext);
        const QDir dir = QFileInfo(d->path).absoluteDir();
        if (!dir.exists() && !QDir().mkpath(dir.absolutePath()))
            return d->fail(QStringLiteral("cannot create %1").arg(dir.absolutePath()), error);
    } else {
        const PostCaps &caps = postCaps();
        const PostContainer *container = caps.container(s.container);
        if (!container)
            return d->fail(QStringLiteral("unknown container %1").arg(s.container), error);
        const PostCodec *codec = caps.codec(s.codec);
        if (!codec || !container->codecs.contains(s.codec))
            return d->fail(QStringLiteral("codec %1 is not available in %2").arg(s.codec, s.container), error);
        const PostEncoder *encoder = nullptr;
        for (const PostEncoder &e : codec->encoders)
            if (s.encoder.isEmpty() ? &e == &codec->encoders.first() : e.name == s.encoder)
                encoder = &e;
        if (!encoder)
            return d->fail(QStringLiteral("encoder %1 is not available for %2").arg(s.encoder, s.codec), error);
        if (s.alpha && (!codec->alpha || encoder->kind != QLatin1String("software")))
            return d->fail(QStringLiteral("encoder %1 cannot store alpha").arg(encoder->name), error);
        // VP9's alpha is a second stream in Matroska's BlockAdditional: other containers drop it.
        if (s.alpha && s.codec == QLatin1String("vp9") && s.container != QLatin1String("mkv") && s.container != QLatin1String("webm"))
            return d->fail(QStringLiteral("VP9 with alpha needs mkv or webm (%1 drops the alpha)").arg(s.container), error);
        p.name = encoder->name;
        p.kind = encoder->kind;
        p.alpha = s.alpha;
        p.container = s.container;
        if (p.name == QLatin1String("libsvtav1") && qEnvironmentVariableIsEmpty("SVT_LOG"))
            qputenv("SVT_LOG", "2"); // SVT-AV1 prints its banner to stderr unless told otherwise (2: warnings)

        const AVOutputFormat *of = muxerFor(s.container);
        if (!of)
            return d->fail(QStringLiteral("muxer %1: not in this libavformat").arg(s.container), error);
        p.globalHeader = of->flags & AVFMT_GLOBALHEADER;
        d->path = s.path;
        const QDir dir = QFileInfo(d->path).absoluteDir();
        if (!dir.exists() && !QDir().mkpath(dir.absolutePath()))
            return d->fail(QStringLiteral("cannot create %1").arg(dir.absolutePath()), error);

        QString why;
        if (!openEncoder(p, &d->enc, &why))
            return d->fail(why, error);
        d->encoder = p.name;

        const QByteArray file = QFile::encodeName(d->path);
        int r = avformat_alloc_output_context2(&d->fmt, of, nullptr, file.constData());
        if (r < 0 || !d->fmt) {
            d->release();
            return d->fail(QStringLiteral("muxer %1: %2").arg(s.container, averr(r)), error);
        }
        d->stream = avformat_new_stream(d->fmt, nullptr);
        if (!d->stream) {
            d->release();
            return d->fail(QStringLiteral("muxer %1: cannot add a stream").arg(s.container), error);
        }
        r = avcodec_parameters_from_context(d->stream->codecpar, d->enc.ctx);
        if (r < 0) {
            d->release();
            return d->fail(QStringLiteral("muxer %1: %2").arg(s.container, averr(r)), error);
        }
        d->stream->time_base = d->enc.ctx->time_base;
        d->stream->avg_frame_rate = d->enc.ctx->framerate;
        d->stream->r_frame_rate = d->enc.ctx->framerate;
        if (!(of->flags & AVFMT_NOFILE)) {
            r = avio_open(&d->fmt->pb, file.constData(), AVIO_FLAG_WRITE);
            if (r < 0) {
                d->release();
                return d->fail(QStringLiteral("%1: %2").arg(d->path, averr(r)), error);
            }
        }
        r = avformat_write_header(d->fmt, nullptr);
        if (r < 0) {
            d->release();
            QFile::remove(d->path);
            return d->fail(QStringLiteral("muxer %1 (%2 in %3): %4").arg(s.container, p.name, s.container, averr(r)), error);
        }
    }

    // swscale: straight / premultiplied RGBA in, the encoder's format out (PR§5.3).
    const int w = s.size.width(), h = s.size.height();
    const AVPixelFormat out = d->enc.input;
    d->sws = sws_getContext(w, h, AV_PIX_FMT_RGBA, w, h, out,
                            SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INP | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr);
    if (!d->sws) {
        d->release();
        return d->fail(QStringLiteral("swscale: no conversion RGBA → %1").arg(QString::fromLatin1(av_get_pix_fmt_name(out))), error);
    }
    if (isYuv(out)) {
        const bool jpeg = isJpegRange(out);
        const int *dst = sws_getCoefficients(jpeg ? SWS_CS_ITU601 : SWS_CS_ITU709);
        sws_setColorspaceDetails(d->sws, sws_getCoefficients(SWS_CS_DEFAULT), 1, dst, jpeg ? 1 : 0, 0, 1 << 16, 1 << 16);
    }
    d->frame = av_frame_alloc();
    d->pkt = av_packet_alloc();
    d->frame->format = out;
    d->frame->width = w;
    d->frame->height = h;
    if (const int r = av_frame_get_buffer(d->frame, 0); r < 0) {
        d->release();
        return d->fail(QStringLiteral("frame buffer: %1").arg(averr(r)), error);
    }
    // RGBA straight: un-premultiplied first. RGB into a format with alpha (raw RGBA in mkv): opaque.
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(out);
    d->opaque = !s.alpha && desc && (desc->flags & AV_PIX_FMT_FLAG_ALPHA);
    if ((s.alpha && !s.premultiplied) || d->opaque)
        d->straight.resize(size_t(w) * h * 4);
    d->open = true;
    qCDebug(lcVideoCodec).noquote() << "post: writing" << d->path << "with" << d->encoder << av_get_pix_fmt_name(out)
                                    << (d->enc.device.isEmpty() ? QString() : d->enc.device);
    return true;
}

bool PostWriter::write(const QImage &image, QString *error)
{
    if (!d->error.isEmpty()) {
        if (error)
            *error = d->error;
        return false;
    }
    if (!d->open) {
        if (error)
            *error = QStringLiteral("not open");
        return false;
    }
    const PostSettings &s = d->s;
    if (image.size() != s.size)
        return d->fail(QStringLiteral("frame is %1 x %2, the clip %3 x %4")
                           .arg(image.width())
                           .arg(image.height())
                           .arg(s.size.width())
                           .arg(s.size.height()),
                       error);
    QImage converted;
    const QImage *src = &image;
    if (image.format() != QImage::Format_RGBA8888 && image.format() != QImage::Format_RGBA8888_Premultiplied) {
        converted = image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
        src = &converted;
    }
    const int w = s.size.width(), h = s.size.height();
    const uint8_t *planes[4] = {src->constBits(), nullptr, nullptr, nullptr};
    int strides[4] = {int(src->bytesPerLine()), 0, 0, 0};
    if (!d->straight.empty()) {
        for (int y = 0; y < h; ++y) {
            uchar *dst = d->straight.data() + size_t(y) * w * 4;
            if (d->opaque) {
                std::memcpy(dst, src->constScanLine(y), size_t(w) * 4);
                for (int x = 0; x < w; ++x)
                    dst[x * 4 + 3] = 255;
            } else {
                unpremultiply(src->constScanLine(y), dst, w);
            }
        }
        planes[0] = d->straight.data();
        strides[0] = w * 4;
    }

    if (int r = av_frame_make_writable(d->frame); r < 0)
        return d->fail(QStringLiteral("frame buffer: %1").arg(averr(r)), error);
    sws_scale(d->sws, planes, strides, 0, h, d->frame->data, d->frame->linesize);

    AVFrame *in = d->frame;
    AVFrame *hw = nullptr;
    if (d->enc.ctx->hw_frames_ctx) {
        hw = av_frame_alloc();
        int r = av_hwframe_get_buffer(d->enc.ctx->hw_frames_ctx, hw, 0);
        if (r >= 0)
            r = av_hwframe_transfer_data(hw, d->frame, 0);
        if (r < 0) {
            av_frame_free(&hw);
            return d->fail(QStringLiteral("encoder %1: upload: %2").arg(d->encoder, averr(r)), error);
        }
        in = hw;
    }
    in->pts = d->frames;
    in->color_range = d->enc.ctx->color_range;
    in->colorspace = d->enc.ctx->colorspace;
    in->color_primaries = d->enc.ctx->color_primaries;
    in->color_trc = d->enc.ctx->color_trc;
    in->sample_aspect_ratio = AVRational{1, 1};
    in->flags &= ~(AV_FRAME_FLAG_INTERLACED | AV_FRAME_FLAG_TOP_FIELD_FIRST);
    if (s.kind == PostSettings::Kind::Clip && s.fields != PostSettings::Fields::Progressive) {
        in->flags |= AV_FRAME_FLAG_INTERLACED;
        if (s.fields == PostSettings::Fields::TopFirst)
            in->flags |= AV_FRAME_FLAG_TOP_FIELD_FIRST;
    }
    if (d->enc.ctx->flags & AV_CODEC_FLAG_QSCALE)
        in->quality = d->enc.ctx->global_quality;
    const int r = avcodec_send_frame(d->enc.ctx, in);
    av_frame_free(&hw);
    if (r < 0)
        return d->fail(QStringLiteral("encoder %1: %2").arg(d->encoder, averr(r)), error);
    ++d->frames;
    return d->drain(error);
}

bool PostWriter::close(QString *error)
{
    if (!d->open) {
        d->release();
        return true;
    }
    d->open = false;
    bool ok = d->error.isEmpty();
    QString err = d->error;
    if (d->enc.ctx) {
        if (const int r = avcodec_send_frame(d->enc.ctx, nullptr); r < 0 && r != AVERROR_EOF) {
            if (ok)
                err = QStringLiteral("encoder %1: %2").arg(d->encoder, averr(r));
            ok = false;
        } else {
            QString e;
            if (!d->drain(&e)) {
                if (ok)
                    err = e;
                ok = false;
            }
        }
    }
    if (d->fmt) {
        // Always write the trailer: the clip stays playable with the frames written so far.
        if (const int r = av_write_trailer(d->fmt); r < 0) {
            if (ok)
                err = QStringLiteral("muxer %1: %2").arg(d->s.container, averr(r));
            ok = false;
        }
    }
    d->release();
    if (!ok) {
        d->error = err;
        if (error)
            *error = err;
    }
    return ok;
}

#endif // OBC_HAVE_FFMPEG

} // namespace obc::videocodec
