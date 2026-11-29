// OBC's sources for the Live channels (specs/render/live-sources.md LS, an OBC
// extension): each of the 32 channels of a renderer process can get a source in
// the renderer configuration — a local capture device (V4L2 on Linux, DirectShow
// on Windows), a network stream (SRT, RTMP(S), RTSP, HTTP(S) incl. HLS, UDP), a
// local media file, or an FFmpeg lavfi graph (tests). One decoder thread per
// configured channel publishes its newest frame into render::live (LiveInputs.h),
// shared by every scene, layer, view and snapshot of the process. Sources never
// block the caller: opening, reading and reconnecting run on the source's
// thread, interruptible at any time.
#pragma once

#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

namespace obc::livein {

constexpr int Channels = 32;

// One `[livein.<n>]` section (LS§2).
struct SourceConfig {
    QString source;          // "" | device | URL | lavfi:<graph> (a file only with allowFile)
    int width = 0, height = 0; // capture size asked of a device (0: its default)
    double fps = 0;          // capture rate asked of a device (0: its default)
    QString pixelFormat;     // a device's input pixel format (mjpeg, yuyv422 …)
    QString inputFormat;     // force an FFmpeg demuxer (mpegts, v4l2, lavfi …)
    int latencyMs = -1;      // stream buffering (-1: per protocol, LS§3.3)
    bool loop = true;        // a file starts again at its end
    // Not a configuration key: files are Clip channels' sources (user decision 2026-11-19), so a
    // Live channel refuses them; the decoder itself still plays files for that use and for tests.
    bool allowFile = false;
    QString deinterlace = QStringLiteral("auto"); // auto | on | off
    bool audio = false;      // audio is out of scope: ignored (LS§2)
    int reconnectS = 2;      // seconds between attempts
    bool operator==(const SourceConfig &o) const = default;
    bool isEmpty() const { return source.trimmed().isEmpty(); }
};

enum class SourceKind { None, Device, Lavfi, Network, File, Invalid };

// How a `source` value is opened (LS§3.1); pure, for tests and the GUI.
struct ParsedSource {
    SourceKind kind = SourceKind::None;
    QString url;    // what FFmpeg opens
    QString format; // a forced demuxer / device format (v4l2, dshow, lavfi), or empty
    QString error;  // Invalid: why
};
ParsedSource parseSource(const QString &source, const QString &inputFormat = {}, bool allowFile = false);

// The URL as it may be logged and shown: credentials, RTMP stream keys and SRT
// passphrases replaced by `***`.
QString redactedSource(const QString &source);

// FFmpeg built in (OBC_HAVE_FFMPEG) / libavdevice built in (capture devices, lavfi).
bool decodingAvailable();
bool devicesAvailable();

// Local capture devices (LS§3.2): Linux the V4L2 capture nodes from sysfs (no
// device is opened), Windows the DirectShow video devices. "path\tname" each.
QStringList captureDevices();

struct SourceStats {
    QSize size;
    double fps = 0;          // frames per second published over the last interval
    double nominalFps = 0;   // the stream's own rate (0: unknown)
    quint64 frames = 0;      // published since the source started
    quint64 dropped = 0;     // decoded, replaced by a newer one before a renderer took it
    double decodeMs = 0;     // mean per frame: decode
    double convertMs = 0;    // mean per frame: colour conversion (swscale)
    int reconnects = 0;
};

// The 32 channels' sources of a process. Thread-safe; configure() returns at once
// (a replaced source stops in the background).
class LiveInputManager
{
public:
    LiveInputManager();
    ~LiveInputManager();
    LiveInputManager(const LiveInputManager &) = delete;
    LiveInputManager &operator=(const LiveInputManager &) = delete;

    // Applies a channel's configuration; only a changed channel is restarted.
    void configure(int channel, const SourceConfig &config);
    SourceConfig config(int channel) const;
    // NO_SOURCE | CONNECTING | OK <w> <h> <fps> | ERROR <reason> (LS§4).
    QString status(int channel) const;
    SourceStats stats(int channel) const;

    // Messages (rate-limited by the sources: a state change, a repeated error at most every 30 s).
    using Logger = std::function<void(int channel, const QString &message, bool error)>;
    void setLogger(Logger logger);

    // Stops every source (waits up to `timeoutMs` for the threads).
    void stopAll(int timeoutMs = 3000);

private:
    struct Private;
    std::unique_ptr<Private> d;
};

// The `[livein.<n>]` keys of the renderer configuration (LS§2): names, values,
// validation. A bad value leaves `config` unchanged and says why.
QStringList configKeyNames(); // source width height fps pixelFormat inputFormat latency loop deinterlace audio reconnect
QString configValue(const SourceConfig &config, const QString &key);
bool setConfigValue(SourceConfig &config, const QString &key, const QString &value, QString *error);

// The GUI channel's keys (LS§4), after "CONFIGURATION*": OBC_LIVEIN*<n>*<KEY> (KEY =
// SOURCE WIDTH HEIGHT FPS PIXELFORMAT INPUTFORMAT LATENCY LOOP DEINTERLACE RECONNECT,
// and STATUS read only), OBC_LIVEIN*INACTIVE_MODE (BLACK | TRANSPARENT) and
// OBC_LIVEIN_DEVICES (read only). keyGet: nullopt for an unknown key. keySet: empty
// when applied (`*channel` = the channel whose source changed, 0 for the global key).
std::optional<QString> keyGet(const LiveInputManager &manager, const QString &key);
QString keySet(LiveInputManager &manager, const QString &key, const QString &value, int *channel);
// The configuration file key of a GUI key ("PIXELFORMAT" → "pixelFormat"), empty if none.
QString fileKeyOf(const QString &guiKey);

} // namespace obc::livein
