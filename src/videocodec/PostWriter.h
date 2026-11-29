// Post rendering's writer (specs/output/post.md PR§5): video clips through
// FFmpeg (libavformat / libavcodec / libswscale) and PNG / JPG / TGA image
// sequences, frame by frame, nothing dropped. postCaps() lists the containers,
// the curated codecs and the encoders that work on this machine (hardware
// encoders are probed once per process). Without FFmpeg (OBC_HAVE_FFMPEG = 0)
// the caps are empty and open() fails.
#pragma once

#include <QImage>
#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>

#include <memory>

namespace obc::videocodec {

// PR§5.2. `extension` is without the dot ("mov").
struct PostContainer {
    QString id, label, extension;
    QStringList codecs; // codec ids, in the order of PR§5.2
};
// `kind`: software | nvenc | vaapi | qsv | amf | videotoolbox | mediafoundation.
struct PostEncoder {
    QString name, kind, label;
};
struct PostCodec {
    QString id, label;
    bool alpha = false;
    QList<PostEncoder> encoders; // software first, then the hardware encoders that opened
};
struct PostCaps {
    QList<PostContainer> containers;
    QList<PostCodec> codecs;

    const PostContainer *container(const QString &id) const;
    const PostCodec *codec(const QString &id) const;
};
// Probed once per process (hardware encoders opened at 256 × 144), then cached.
// Thread-safe. Without FFmpeg (OBC_HAVE_FFMPEG = 0): empty.
const PostCaps &postCaps();

struct PostSettings {
    enum class Kind { Clip, Png, Jpg, Tga } kind = Kind::Clip;
    QString container, codec, encoder;   // Clip
    int quality = 90;                    // 1…100
    double bitrateMbps = 0;              // Clip; 0 = quality
    bool alpha = false;                  // RGBA
    bool premultiplied = false;          // RGBA: write shaped fill; false = unshaped (straight)
    enum class Fields { Progressive, TopFirst, BottomFirst } fields = Fields::Progressive;
    QSize size;
    int rateNum = 50, rateDen = 1;       // clip frames per second
    QString path;                        // Clip: the file (with extension). Images: the path without extension;
                                         // frame f is written to <path>_<f, 5 digits>.<ext>
    int firstFrame = 0;                  // the number of the first image
};

class PostWriter
{
public:
    PostWriter();
    ~PostWriter();
    PostWriter(const PostWriter &) = delete;
    PostWriter &operator=(const PostWriter &) = delete;

    bool open(const PostSettings &, QString *error);
    // One clip frame: RGBA8888 (or RGBA8888_Premultiplied: the bytes are read as
    // premultiplied either way), top-down, already woven when interlaced, `size` pixels.
    bool write(const QImage &frame, QString *error);
    bool close(QString *error);          // flushes the encoder, writes the trailer; idempotent
    QString path() const;                // the clip file, or the first image's path
    // The file extension without the dot: the container's ("mov"), or png / jpg / tga.
    static QString extension(const PostSettings &);

    bool isOpen() const;
    int framesWritten() const;
    // The FFmpeg encoder in use ("prores_ks", "png", …), empty when closed.
    QString encoderName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace obc::videocodec
