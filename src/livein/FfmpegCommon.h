// FFmpeg helpers shared by the Live channel sources (LiveSources.cpp) and the Clip
// channel players (ClipPlayers.cpp): initialisation, error text, the colour matrix
// and range of a frame, RAII closers and the conversion of a decoded frame to the
// RGBA8888 picture of render::live (specs/render/live-sources.md LS§5,
// clip-players.md CP§5). Internal to obclivein; only built with FFmpeg.
#pragma once

#if OBC_HAVE_FFMPEG

#include <QImage>
#include <QString>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace obc::livein::ff {

void init();
QString error(int e);
// The colour matrix of a frame (LS§5): its own, else BT.709 from 720 lines up and BT.601 below.
int swsColorspace(const AVFrame *f);
bool fullRange(const AVFrame *f);
bool isInterlaced(const AVFrame *f);

struct FormatCloser {
    AVFormatContext *ctx = nullptr;
    ~FormatCloser()
    {
        if (ctx)
            avformat_close_input(&ctx);
    }
};
struct CodecCloser {
    AVCodecContext *ctx = nullptr;
    ~CodecCloser() { avcodec_free_context(&ctx); }
};
struct FrameCloser {
    AVFrame *f = av_frame_alloc();
    ~FrameCloser() { av_frame_free(&f); }
};
struct PacketCloser {
    AVPacket *p = av_packet_alloc();
    ~PacketCloser() { av_packet_free(&p); }
};
struct SwsCloser {
    SwsContext *c = nullptr;
    ~SwsCloser() { sws_freeContext(c); }
};

// The frame as an RGBA8888 picture of its own size (alpha kept straight when the format has
// one); `topField`: only the top field, scaled to the full height (a cheap deinterlace).
QImage toRgba(SwsCloser &sws, const AVFrame *f, bool topField = false);
// The frame's luma (Y' as stored, 16 … 235 for limited range video) as one byte per
// pixel at `size` (a key clip, CL§5.4); RGB formats give their green channel.
QByteArray toLuma(SwsCloser &sws, const AVFrame *f, QSize size);

} // namespace obc::livein::ff

#endif
