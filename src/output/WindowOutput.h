// The window output (specs/output/outputs.md OO§3): a QWindow, windowed or
// full screen on a chosen monitor, with its own swapchain on the program
// render thread's QRhi. As the clock master it presents with vsync (FIFO)
// and its vblank paces the program (OT§3.2); otherwise it presents without
// waiting (mailbox / immediate) and never blocks the render thread. Closing
// the window hides it (RENDERER*VGA_PREVIEW SET 1 shows it again).
#pragma once

#include "program/Output.h"

#include <QHash>
#include <QImage>
#include <QLoggingCategory>
#include <QMutex>
#include <QPointer>
#include <QRect>
#include <QString>

#include <atomic>
#include <memory>

class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiRenderBuffer;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTextureRenderTarget;
class QScreen;
struct QRhiReadbackResult;

namespace obc::program {
class ProgramChannel;
} // namespace obc::program

namespace obc::output {

Q_DECLARE_LOGGING_CATEGORY(lcWindow)

struct WindowConfig {
    QString id = QStringLiteral("window1");
    QString monitor = QStringLiteral("primary"); // connector name ("DP-3"), 0-based index, or "primary"
    bool fullscreen = false;
    QRect geometry;                               // windowed: x, y, w, h (Wayland ignores the position)
    QString title = QStringLiteral("OBC Renderer — Program");
    enum class Scale { Fit, OneToOne, Stretch } scale = Scale::Fit;
    bool vsync = true;
    enum class ClockMaster { Auto, Yes, No } clockMaster = ClockMaster::Auto;
    bool keyPreview = false;
    bool hideCursor = true;                       // in full screen
    bool enabled = true;
};

// The screen named by `monitor` (OO§3), or null.
QScreen *findScreen(const QString &monitor);
// "--list-monitors": one line per screen.
QString describeScreens();

class ProgramWindow;

class WindowOutput : public program::Output
{
public:
    WindowOutput(const WindowConfig &config, program::ProgramChannel *channel);
    ~WindowOutput() override;

    const WindowConfig &config() const { return m_config; }

    // program::Output
    QString id() const override { return m_config.id; }
    QString kind() const override { return QStringLiteral("window"); }
    program::Clocking clocking() const override;
    program::OutputRequest request(const program::VideoFormat &) const override;
    bool open(const program::VideoFormat &format, QString *error) override; // GUI thread
    void close() override;                                                  // GUI thread
    void attach(QRhi *rhi) override;
    void detach() override;
    bool presents() const override { return m_offscreenSize.isEmpty(); }
    QRhiSwapChain *swapChain() override;
    void frameOpResult(int result) override;
    void record(QRhiCommandBuffer *cb, const program::ProgramFrameGpu &frame) override;
    void deliver(std::shared_ptr<const program::OutputFrame>) override {}
    bool canBeClockMaster() const override;
    double refreshHz() const override { return m_refreshHz.load(); }
    void setClockMaster(bool on) override;
    program::OutputStatus status() const override;

    // GUI thread: show / hide (closing the window hides it), full screen.
    void setVisible(bool on);
    bool isVisible() const { return m_visible.load(); }
    void setFullScreen(bool on);
    void setKeyPreview(bool on) { m_keyPreview = on; }

    // Test hook (OX§4.2): reads back the swapchain image of the next presented
    // frame after the composite (before present); takeGrab() returns it once
    // there (RGBA8888, top-down, alpha 255), with the frame number.
    void requestGrab();
    bool takeGrab(QImage *image, qint64 *frame = nullptr);
    // The rectangle the program frame occupied in the last frame (window pixels, top-left origin).
    QRect frameRect() const;
    // Headless tests (OX§4.2 "offscreen window target"): no QWindow; the same
    // composite pass draws into a texture of `size` inside the program frame.
    // Call before adding the output to the channel.
    void setOffscreenTarget(QSize size);

private:
    friend class ProgramWindow;
    void exposed(bool on, QSize pixels);
    void surfaceGoing();
    void releaseSwapChain(); // render thread
    bool createPipeline();

    WindowConfig m_config;
    program::ProgramChannel *m_channel;
    program::VideoFormat m_format;
    std::unique_ptr<ProgramWindow> m_window;

    // Cross-thread state.
    std::atomic<bool> m_visible{false};
    std::atomic<bool> m_exposed{false};
    std::atomic<bool> m_keyPreview{false};
    std::atomic<double> m_refreshHz{0};
    mutable QMutex m_mutex;
    QSize m_pixels;                  // surface size in device pixels (GUI → render)
    program::OutputStatus m_status;
    QRect m_frameRect;
    bool m_grabRequested = false, m_grabRecorded = false, m_grabDone = false;
    QImage m_grab;
    qint64 m_grabFrame = -1;

    // Render thread.
    QRhi *m_rhi = nullptr;
    QRhiSwapChain *m_sc = nullptr;
    QRhiRenderPassDescriptor *m_rp = nullptr;
    bool m_scReady = false;
    std::atomic<bool> m_master{false};
    bool m_flagsChanged = false;
    QRhiGraphicsPipeline *m_pipeline = nullptr;
    QRhiShaderResourceBindings *m_layoutSrb = nullptr;          // the pipeline's layout
    QHash<QRhiTexture *, QRhiShaderResourceBindings *> m_srbs;  // per program texture (two slots alternate)
    QRhiBuffer *m_ubuf = nullptr;
    QRhiSampler *m_linear = nullptr;
    QRhiTexture *m_dummy = nullptr;
    std::unique_ptr<QRhiReadbackResult> m_grabRead;
    qint64 m_grabReadFrame = -1;
    QRect m_grabRect;
    // Offscreen test target.
    QSize m_offscreenSize;
    QRhiTexture *m_offTex = nullptr;
    QRhiTextureRenderTarget *m_offRt = nullptr;
    QRhiRenderPassDescriptor *m_offRp = nullptr;
};

} // namespace obc::output
