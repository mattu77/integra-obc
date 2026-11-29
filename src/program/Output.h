// The output interface of the program channel (specs/output/outputs.md OO§1):
// what an output asks from the render thread each frame, the frame it gets,
// its status. Implementations live in obcoutput (window; NDI, SRT/RTMP in
// O3/O4; SDI later) and here (the capture consumer).
#pragma once

#include "VideoFormat.h"

#include <QSize>
#include <QString>

#include <array>
#include <functional>
#include <memory>

class QRhi;
class QRhiCommandBuffer;
class QRhiSwapChain;
class QRhiTexture;

namespace obc::program {

enum class Clocking {
    Paced,        // consumes frames at the program clock (NDI, streams, a window that is not master)
    ProvidesClock // can be the master clock (a vsync'd window, later an SDI board)
};

struct OutputRequest {
    enum class Pixel { None, ProgramTexture, RGBA8, BGRA8_Straight, UYVA, NV12, P010, V210 };
    Pixel pixel = Pixel::None; // None: the output draws from the program texture itself (window)
    bool readback = false;     // a CPU copy is needed
    bool keyPlane = false;     // separate key image (fill + key)
    // What an NV12 read-back carries (OO§2.3, §5.6): the shaped fill (premultiplied colour = over
    // black), the key (α as luma, 16 … 235, neutral chroma) or the unshaped fill (straight colour).
    enum class Signal { Fill, Key, FillUnshaped };
    Signal signal = Signal::Fill;
    int ringSize = 3;          // readback slots in flight (≥ 2)
};

// The program frame on the GPU, valid during the frame's recording only (OO§1.1).
struct ProgramFrameGpu {
    QRhiTexture *program = nullptr; // composed RGBA8 premultiplied (OO§2.3)
    qint64 programFrame = 0;
    qint64 tickNs = 0;
    bool fieldOdd = false;          // interlaced: the bottom field's tick (OT§3.4)
    VideoFormat format;
    bool yUp = false;               // QRhi::isYUpInFramebuffer() (row order of `program`)
};

// One program frame as the output asked for it (OO§1.3); the CPU data stays
// valid until the last reference is released (the slot then returns to the ring).
struct OutputFrame {
    qint64 programFrame = 0;
    qint64 tickNs = 0;
    Rational rate;
    bool interlaced = false;
    bool topFieldFirst = true;
    QSize size;
    OutputRequest::Pixel pixel = OutputRequest::Pixel::None;
    std::array<const uchar *, 3> planes{};
    std::array<int, 3> strides{};
    bool bottomUp = false; // rows stored bottom-up (OpenGL read-backs)
    std::shared_ptr<void> hold; // keeps the slot
};

struct OutputStatus {
    enum class State { Off, Opening, Running, Degraded, Failed, Retrying };
    State state = State::Off;
    QString reason;
    quint64 framesDelivered = 0;
    quint64 framesDropped = 0;         // render side: no free slot / not presentable
    quint64 framesDroppedInternal = 0; // the output's own queue / overload
    quint64 framesRepeated = 0;
    double latencyMsP50 = 0, latencyMsP99 = 0;
    double bitrate = 0;
    int connections = 0;
    QString encoder;
    static QString stateName(State s);
};

class Output
{
public:
    virtual ~Output() = default;
    virtual QString id() const = 0;   // "window1", "ndi", "srt1" (the configuration section)
    virtual QString kind() const = 0; // "window", "ndi", "srt", "rtmp", "capture"
    virtual Clocking clocking() const = 0;
    virtual OutputRequest request(const VideoFormat &) const = 0;

    // Lifecycle: control thread, never the render thread.
    virtual bool open(const VideoFormat &format, QString *error) = 0;
    virtual void close() = 0; // returns within 2 s

    // Render thread, once the channel's QRhi exists / before it goes: GPU resources.
    virtual void attach(QRhi * /*rhi*/) {}
    virtual void detach() {}
    // Presenting outputs (windows): the swapchain the channel begins a frame on,
    // or null when nothing can be presented now (hidden, not created yet).
    // record() then runs inside that swapchain frame (for the master window:
    // the program frame itself).
    virtual bool presents() const { return false; }
    virtual QRhiSwapChain *swapChain() { return nullptr; }
    // The QRhi::FrameOpResult of beginFrame / endFrame on that swapchain
    // (out of date → the output recreates it). Render thread.
    virtual void frameOpResult(int /*QRhi::FrameOpResult*/) {}
    // Render thread, each frame: false = no conversion pass and no read-back for
    // this output now (a disabled capture, a stream while disconnected: its
    // encoder is closed, OO§5.4).
    virtual bool active() const { return true; }
    // Render thread: GPU work for this output. Must only record; never wait.
    virtual void record(QRhiCommandBuffer *cb, const ProgramFrameGpu &frame) = 0;
    // Render thread: a frame with the requested CPU data. Returns within 50 µs.
    virtual void deliver(std::shared_ptr<const OutputFrame> frame) = 0;
    // Render thread: the frame `programFrame` was not read back for this output
    // (no free read-back slot: its framesDropped, OO§1.3). Returns at once.
    virtual void skipped(qint64 /*programFrame*/) {}

    // An output that draws on the card into memory of its own (a display's scan-out buffers,
    // OO§7.6) does so in record(); frameCompleted() tells it, on the render thread, that the
    // card has finished everything record() drew for that program frame.
    virtual bool wantsFrameCompleted() const { return false; }
    virtual void frameCompleted(qint64 /*programFrame*/) {}

    // ProvidesClock outputs: whether this one may be the master now, and the
    // refresh rate it presents at (Hz, 0 = unknown).
    virtual bool canBeClockMaster() const { return false; }
    virtual double refreshHz() const { return 0; }
    // The channel tells a ProvidesClock output whether it is the master (FIFO
    // presentation) or not (non-blocking presentation). Render thread.
    virtual void setClockMaster(bool) {}

    // A Paced output with a time base of its own (a display the renderer drives itself,
    // OO§7.5): when it answers true the program clock follows it — ticks happen at
    // `*anchorNs` + n · `*periodNs` (monotonic time), the anchor being a moment a tick
    // should happen at so that its frame reaches the output's vertical blank with a margin.
    // False while the output has no timing (not running). Render thread, returns at once.
    virtual bool clockReference(qint64 * /*anchorNs*/, double * /*periodNs*/) const { return false; }

    virtual OutputStatus status() const = 0; // any thread
};

} // namespace obc::program
