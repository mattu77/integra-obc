// The display output (specs/output/outputs.md OO§7): the program's fill or key on a
// DisplayPort / HDMI / DVI connector that belongs to the renderer, not to the desktop. All
// display outputs of the process form one group (OO§7.6): their connectors are leased from
// the compositor together (DrmLease), set to the program format's size and rate in one
// commit, and fed by one thread: the render thread delivers each output its read-back program
// frame; when every output has the picture of the same program frame the thread converts
// them (fill shaped / unshaped, the key as a grey picture) into the back buffers and flips
// all displays in one atomic commit. The program clock follows the first display's vertical
// blank (clockReference, OO§7.5), so every tick gives exactly one shown frame.
// A lost lease (a display returned to the desktop, unplugged) is retried every 2 s; a display
// that is not offered yet is taken into the lease when it is.
#pragma once

#include "program/Output.h"

#include <QLoggingCategory>
#include <QString>

#include <atomic>
#include <memory>

namespace obc::output {

Q_DECLARE_LOGGING_CATEGORY(lcDisplay)

class DisplayGroup;

struct DisplayConfig {
    QString id = QStringLiteral("display1");
    QString connector; // "DP-3"
    program::OutputRequest::Signal signal = program::OutputRequest::Signal::Fill;
    bool enabled = true;
};

// One 8-bit RGBA program pixel row → XRGB8888 (the scan-out format) for `signal`:
// the shaped fill (the premultiplied colour), the key (α as a grey) or the unshaped fill
// (c = α ? min(255, round(c · 255 / α)) : 0, OO§2.3).
void convertDisplayRow(const uchar *rgba, quint32 *xrgb, int width, program::OutputRequest::Signal signal);

class DisplayOutput : public program::Output
{
public:
    explicit DisplayOutput(const DisplayConfig &config);
    ~DisplayOutput() override;

    const DisplayConfig &config() const { return m_config; }
    // The mode in use ("1920x1080 50.000 Hz"), empty while not running.
    QString modeText() const;

    QString id() const override { return m_config.id; }
    QString kind() const override { return QStringLiteral("display"); }
    program::Clocking clocking() const override { return program::Clocking::Paced; }
    program::OutputRequest request(const program::VideoFormat &) const override;
    bool open(const program::VideoFormat &format, QString *error) override; // control thread
    void close() override;                                                  // control thread
    bool active() const override { return m_active.load(); }
    // OO§7.7, on the render thread: the picture drawn on the card into a scan-out buffer.
    void attach(QRhi *rhi) override;
    void detach() override;
    void record(QRhiCommandBuffer *cb, const program::ProgramFrameGpu &frame) override;
    bool wantsFrameCompleted() const override;
    void frameCompleted(qint64 programFrame) override;
    // "card" (drawn into the scan-out buffer) or "copy" (read back and converted on the
    // CPU); empty while not running.
    QString pathText() const;
    void deliver(std::shared_ptr<const program::OutputFrame> frame) override;
    void skipped(qint64 programFrame) override;
    program::OutputStatus status() const override;
    bool clockReference(qint64 *anchorNs, double *periodNs) const override;
    // The last measured time between handing a frame to the display and its vertical blank.
    double marginMs() const;
    // The time between the first display's vertical blank and the last one's for the same
    // frame (0 when the displays' timings run together; one display: 0).
    double skewMs() const;
    // "atomic" (one commit flips every display) or "separate" (one call per display); empty
    // while not running.
    QString commitText() const;

    struct Impl;

private:
    friend class DisplayGroup;
    DisplayConfig m_config;
    std::unique_ptr<Impl> m_impl;
    std::atomic<bool> m_active{false};
    std::atomic<bool> m_onCard{false}; // the session shows buffers the renderer draws on the card
};

} // namespace obc::output
