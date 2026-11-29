#include "VideoEncoder.h"

#include <QFileInfo>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <climits>
#include <mutex>

#if OBC_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/opt.h>
#include <libavutil/error.h>
}
#endif

namespace obc::videocodec {

Q_LOGGING_CATEGORY(lcVideoCodec, "obc.videocodec")

QList<EncoderCandidate> encoderCandidates(const QString &codec, const QString &encoder)
{
    // OO§5.2: NVENC → VAAPI → software.
    QList<EncoderCandidate> all;
    if (codec == QLatin1String("hevc"))
        all = {{QStringLiteral("nvenc"), QStringLiteral("hevc_nvenc")},
               {QStringLiteral("vaapi"), QStringLiteral("hevc_vaapi")},
               {QStringLiteral("software"), QStringLiteral("libx265")}};
    else if (codec == QLatin1String("av1"))
        all = {{QStringLiteral("nvenc"), QStringLiteral("av1_nvenc")},
               {QStringLiteral("vaapi"), QStringLiteral("av1_vaapi")},
               {QStringLiteral("software"), QStringLiteral("libsvtav1")}};
    else
        all = {{QStringLiteral("nvenc"), QStringLiteral("h264_nvenc")},
               {QStringLiteral("vaapi"), QStringLiteral("h264_vaapi")},
               {QStringLiteral("software"), QStringLiteral("libx264")}};
    if (encoder.isEmpty() || encoder == QLatin1String("auto"))
        return all;
    QList<EncoderCandidate> one;
    for (const EncoderCandidate &c : all)
        if (c.kind == encoder)
            one << c;
    return one;
}

#if !OBC_HAVE_FFMPEG

bool available()
{
    return false;
}
QString libraryVersions()
{
    return QStringLiteral("built without FFmpeg");
}
void installFfmpegLog() {}
QString averr(int code)
{
    return QString::number(code);
}
void VideoEncoder::release() {}
bool openVideoEncoder(const EncoderCandidate &, const EncoderSettings &, VideoEncoder *, QString *why)
{
    if (why)
        *why = libraryVersions();
    return false;
}

#else

bool available()
{
    return true;
}

QString libraryVersions()
{
    auto v = [](unsigned x) { return QStringLiteral("%1.%2.%3").arg(x >> 16).arg((x >> 8) & 0xff).arg(x & 0xff); };
    return QStringLiteral("libavcodec %1, libavutil %2").arg(v(avcodec_version()), v(avutil_version()));
}

QString averr(int e)
{
    char b[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(e, b, sizeof b);
    return QString::fromUtf8(b);
}

void installFfmpegLog()
{
    static std::once_flag once;
    std::call_once(once, [] {
        av_log_set_callback([](void *avcl, int level, const char *fmt, va_list vl) {
            if (level > AV_LOG_WARNING)
                return;
            char line[1024];
            int prefix = 1;
            av_log_format_line2(avcl, level, fmt, vl, line, sizeof line, &prefix);
            const QString s = QString::fromUtf8(line).trimmed();
            if (!s.isEmpty())
                qCDebug(lcVideoCodec).noquote() << "ffmpeg:" << s;
        });
    });
}

void VideoEncoder::release()
{
    avcodec_free_context(&ctx);
    av_buffer_unref(&hwDevice);
}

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

QStringList vaapiDevices(const EncoderSettings &s)
{
    if (!s.vaapiDevice.isEmpty())
        return {s.vaapiDevice};
    QStringList out;
    for (int i = 128; i < 136; ++i) {
        const QString p = QStringLiteral("/dev/dri/renderD%1").arg(i);
        if (QFileInfo::exists(p))
            out << p;
    }
    return out;
}

QByteArray latin(const QString &s)
{
    return s.toLatin1();
}

bool openOnce(const EncoderCandidate &cand, const EncoderSettings &s, bool lowPower, AVBufferRef *hwDevice, VideoEncoder *out, QString *why)
{
    const AVCodec *codec = avcodec_find_encoder_by_name(latin(cand.name).constData());
    if (!codec) {
        *why = QStringLiteral("%1 is not in this libavcodec").arg(cand.name);
        return false;
    }
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    const int gop = std::max(1, s.gopFrames);
    const qint64 br = s.bitrate;
    ctx->width = s.width;
    ctx->height = s.height;
    ctx->time_base = AVRational{s.rateDen, s.rateNum};
    ctx->framerate = AVRational{s.rateNum, s.rateDen};
    ctx->sample_aspect_ratio = AVRational{1, 1};
    ctx->bit_rate = br;
    ctx->rc_max_rate = br;
    ctx->rc_buffer_size = int(std::min<qint64>(br, INT_MAX)); // 1 s (OO§5.1)
    ctx->gop_size = gop;
    ctx->keyint_min = gop;
    ctx->max_b_frames = std::clamp(s.bframes, 0, 2);
    ctx->flags |= AV_CODEC_FLAG_CLOSED_GOP;
    if (s.globalHeader)
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    ctx->color_range = AVCOL_RANGE_MPEG; // OO§2.3: BT.709 limited range, chroma left
    ctx->colorspace = AVCOL_SPC_BT709;
    ctx->color_primaries = AVCOL_PRI_BT709;
    ctx->color_trc = AVCOL_TRC_BT709;
    ctx->chroma_sample_location = AVCHROMA_LOC_LEFT;

    AVDictionary *opts = nullptr;
    bool planar = false, sei = false, vaapi = false;
    const QByteArray preset = latin(s.preset);
    if (cand.kind == QLatin1String("nvenc")) {
        ctx->pix_fmt = AV_PIX_FMT_NV12;
        av_dict_set(&opts, "preset", s.preset.isEmpty() ? latin(s.nvencPreset).constData() : preset.constData(), 0);
        av_dict_set(&opts, "tune", latin(s.nvencTune).constData(), 0);
        av_dict_set(&opts, "rc", s.constantBitrate ? "cbr" : "vbr", 0);
        av_dict_set(&opts, "zerolatency", "1", 0);
        av_dict_set(&opts, "delay", "0", 0);
        av_dict_set(&opts, "forced-idr", "1", 0);
        av_dict_set(&opts, "no-scenecut", "1", 0);
        av_dict_set(&opts, "strict_gop", "1", 0);
        if (s.codec != QLatin1String("av1") && s.frameTag) {
            av_dict_set(&opts, "udu_sei", "1", 0);
            sei = true;
        }
    } else if (cand.kind == QLatin1String("vaapi")) {
        vaapi = true;
        ctx->pix_fmt = AV_PIX_FMT_VAAPI;
        AVBufferRef *frames = av_hwframe_ctx_alloc(hwDevice);
        auto *fc = reinterpret_cast<AVHWFramesContext *>(frames->data);
        fc->format = AV_PIX_FMT_VAAPI;
        fc->sw_format = AV_PIX_FMT_NV12;
        fc->width = ctx->width;
        fc->height = ctx->height;
        fc->initial_pool_size = 8;
        if (const int r = av_hwframe_ctx_init(frames); r < 0) {
            *why = QStringLiteral("VAAPI NV12 surfaces: %1").arg(averr(r));
            av_buffer_unref(&frames);
            avcodec_free_context(&ctx);
            return false;
        }
        ctx->hw_frames_ctx = frames;
        av_dict_set(&opts, "rc_mode", s.constantBitrate ? "CBR" : "VBR", 0);
        av_dict_set(&opts, "low_power", lowPower ? "1" : "0", 0);
        if (!s.preset.isEmpty())
            av_dict_set(&opts, "quality", preset.constData(), 0);
    } else if (cand.name == QLatin1String("libx264")) {
        ctx->pix_fmt = AV_PIX_FMT_NV12;
        av_dict_set(&opts, "preset", s.preset.isEmpty() ? latin(s.softwarePreset).constData() : preset.constData(), 0);
        av_dict_set(&opts, "tune", latin(s.softwareTune).constData(), 0);
        const int threads = std::clamp(QThread::idealThreadCount() / 2, 1, 8);
        av_dict_set_int(&opts, "threads", threads, 0);
        av_dict_set(&opts, "sc_threshold", "0", 0);
        av_dict_set(&opts, "forced-idr", "1", 0);
        if (s.frameTag) {
            av_dict_set(&opts, "udu_sei", "1", 0);
            sei = true;
        }
        if (s.strictCbr)
            av_dict_set(&opts, "x264-params", "nal-hrd=cbr", 0);
    } else if (cand.name == QLatin1String("libx265")) {
        planar = !supports(codec, AV_PIX_FMT_NV12);
        ctx->pix_fmt = planar ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_NV12;
        av_dict_set(&opts, "preset", s.preset.isEmpty() ? latin(s.softwarePreset).constData() : preset.constData(), 0);
        av_dict_set(&opts, "tune", latin(s.softwareTune).constData(), 0);
        av_dict_set(&opts, "forced-idr", "1", 0);
        if (s.frameTag) {
            av_dict_set(&opts, "udu_sei", "1", 0);
            sei = true;
        }
        const QByteArray p =
            QStringLiteral("log-level=error:scenecut=0:open-gop=0:keyint=%1:min-keyint=%1:bframes=%2").arg(gop).arg(ctx->max_b_frames).toLatin1();
        av_dict_set(&opts, "x265-params", p.constData(), 0);
    } else {
        planar = !supports(codec, AV_PIX_FMT_NV12);
        ctx->pix_fmt = planar ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_NV12;
        if (!s.preset.isEmpty())
            av_dict_set(&opts, "preset", preset.constData(), 0);
        // SVT-AV1: CBR needs the low-delay prediction structure and no max rate.
        ctx->rc_max_rate = 0;
        const QByteArray p = QStringLiteral("scd=0:keyint=%1:pred-struct=1:rc=2").arg(gop).toLatin1();
        av_dict_set(&opts, "svtav1-params", p.constData(), 0);
    }
    const int r = avcodec_open2(ctx, codec, &opts);
    if (r < 0) {
        *why = QStringLiteral("%1: %2").arg(cand.name, averr(r));
        av_dict_free(&opts);
        avcodec_free_context(&ctx);
        return false;
    }
    if (av_dict_count(opts) > 0) {
        QStringList unused;
        const AVDictionaryEntry *e = nullptr;
        while ((e = av_dict_iterate(opts, e)))
            unused << QString::fromLatin1(e->key);
        qCDebug(lcVideoCodec).noquote() << cand.name << "ignored options:" << unused.join(u' ');
        if (unused.contains(QLatin1String("udu_sei")))
            sei = false;
    }
    av_dict_free(&opts);
    out->ctx = ctx;
    out->name = cand.name;
    out->kind = cand.kind;
    out->planar = planar;
    out->vaapi = vaapi;
    out->sei = sei;
    return true;
}

} // namespace

bool openVideoEncoder(const EncoderCandidate &cand, const EncoderSettings &s, VideoEncoder *out, QString *why)
{
    installFfmpegLog();
    if (cand.kind != QLatin1String("vaapi"))
        return openOnce(cand, s, false, nullptr, out, why);
    if (!avcodec_find_encoder_by_name(latin(cand.name).constData())) {
        *why = QStringLiteral("%1 is not in this libavcodec").arg(cand.name);
        return false;
    }
    QStringList tried;
    const QStringList devices = vaapiDevices(s);
    if (devices.isEmpty()) {
        *why = QStringLiteral("%1: no DRM render node").arg(cand.name);
        return false;
    }
    for (const QString &dev : devices) {
        AVBufferRef *hw = nullptr;
        const int r = av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, latin(dev).constData(), nullptr, 0);
        if (r < 0) {
            tried << QStringLiteral("%1: VA driver does not initialise (%2)").arg(dev, averr(r));
            continue;
        }
        QString e;
        for (const bool lowPower : {true, false}) {
            if (openOnce(cand, s, lowPower, hw, out, &e)) {
                out->hwDevice = hw;
                out->device = dev + (lowPower ? QStringLiteral(" (low power)") : QString());
                return true;
            }
        }
        tried << QStringLiteral("%1: %2").arg(dev, e);
        av_buffer_unref(&hw);
    }
    *why = QStringLiteral("%1: %2").arg(cand.name, tried.join(QStringLiteral("; ")));
    return false;
}

#endif // OBC_HAVE_FFMPEG

} // namespace obc::videocodec
