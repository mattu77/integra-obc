// The preview render thread (specs/output/o5.md O5§4.2): `RENDERER PREVIEW`,
// session snapshots and `peak_get_icon CAPTURE` of a session render here,
// on their own render::OffscreenRenderer (own QRhi on the same GPU, normal
// priority), never inside the program's frame budget and never waited for
// by the program render thread. A request carries immutable snapshots of
// the scenes (native::SceneSource, taken on the interpreter thread at the
// command) and the director times to show: the preview copy is that
// snapshot, so the program's instances are never touched. At most one
// preview renders at a time; at most 16 wait.
#pragma once

#include "native/ViewFeed.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

class QOffscreenSurface;
class QSurfaceFormat;

namespace obc::program {

struct PreviewLayer {
    std::shared_ptr<const native::SceneSource> source;
    quint64 contentRevision = 0; // the scene's content revision (mirror reuse)
    int camera = 1;
    QHash<QString, double> times; // director path → time (NR§7.4 paths)
};

struct PreviewRequest {
    QList<PreviewLayer> layers;  // back to front, composed premultiplied "over" (OO§2.3)
    QSize renderSize;            // the program format's size
    QSize outputSize;            // the PREVIEW_SIZE box (empty: renderSize)
    int samples = -1;            // program.msaa
    // A scene icon (SCENE SAVE_AS): the Modern particle systems show a fresh simulation of this many
    // fields from their reset (particles.md §11.2 [V]: 5); 0: their live state.
    int iconParticleSteps = 0;
    // Called on `context`'s thread with the image (RGBA8888 premultiplied,
    // top-down) or an error; without a context, on the preview thread.
    std::function<void(QImage image, QString error)> done;
    QObject *context = nullptr;
};

class PreviewRenderer
{
public:
    using GlSurfaceFactory = std::function<QOffscreenSurface *(const QSurfaceFormat &)>;
    // `openGL`: the program channel's backend (else Vulkan; OBC_RHI overrides as for OffscreenRenderer).
    explicit PreviewRenderer(GlSurfaceFactory glSurface = {}, bool openGL = false);
    ~PreviewRenderer();
    PreviewRenderer(const PreviewRenderer &) = delete;
    PreviewRenderer &operator=(const PreviewRenderer &) = delete;

    static constexpr int MaxQueued = 16;
    // False when the queue is full (`preview queue full`).
    bool submit(PreviewRequest request);
    // Queued or rendering (MAIN*SYSTEM_GLOBALS*STILL_PREVIEW_REQUESTED).
    int pending() const { return m_pending.load(); }
    quint64 rendered() const { return m_rendered.load(); }
    void stop();

    // The scaling of O5§4.2: an area (box) filter; aspect not preserved.
    static QImage boxScale(const QImage &image, QSize size);
    // Premultiplied RGBA8 "over", back to front (OO§2.3).
    static QImage composeOver(const QList<QImage> &layers, QSize size);
    // The O5§4.3 binary still-image block: status 1, "RAW", byte count, "RGBA",
    // 8, w, h, pixel bytes, rows bottom-up. `image` top-down RGBA8888.
    static QByteArray answerBlock(const QImage &image);
    // `png`: the same block with tag "PNG" and the PNG file as pixels.
    static QByteArray answerBlockPng(const QImage &image);
    // An error block: status 0 and the NUL-terminated text.
    static QByteArray errorBlock(const QString &text);
    // Uncompressed 32-bit TGA (bottom-up, BGRA), the pixels as given (premultiplied like the program frame).
    static bool writeTga(const QImage &image, const QString &path);

private:
    void run();
    QImage render(const PreviewRequest &r, QString *error);

    GlSurfaceFactory m_glSurface;
    bool m_openGL = false;
    std::mutex m_mutex;
    std::condition_variable m_cond;
    std::deque<PreviewRequest> m_queue;
    bool m_stop = false;
    std::atomic<int> m_pending{0};
    std::atomic<quint64> m_rendered{0};
    std::thread m_thread;
    struct Private;
    std::unique_ptr<Private> d; // render-thread state (renderer, mirror cache)
};

} // namespace obc::program
