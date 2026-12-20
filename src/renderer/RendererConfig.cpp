#include "RendererConfig.h"

#include "livein/LiveSources.h"
#include "output/StreamOutput.h"
#include "program/VideoFormat.h"

#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

namespace obc::renderer {

namespace {

enum class Type { String, Bool, Int, Real, Enum, Format, Clock, Rect, Address, Cidrs, Port, Bitrate, Gop };

struct Key {
    const char *key;
    const char *def;
    Type type;
    const char *allowed = nullptr; // Enum: space-separated
    double min = 0, max = 0;
    const char *help = nullptr;
};

QString dataDir()
{
    QString d = qEnvironmentVariable("XDG_DATA_HOME");
    if (d.isEmpty())
        d = QDir::homePath() + QStringLiteral("/.local/share");
    return d + QStringLiteral("/Integra/obc-renderer");
}

// OO§6.1 and PO§9.
const Key kKeys[] = {
    {"program.format", "1080I_5000_SMPTE274", Type::Format, nullptr, 0, 0, "the program's video format (--list-formats; also FULLSCREEN <rate> or USER_DEFINED <w> <h> <rate> <x> <y>)"},
    {"program.aspect", "0", Type::Real, nullptr, 0, 10, "display aspect ratio, width / height (0: the format's own)"},
    {"program.onAirFormat", "", Type::String, nullptr, 0, 0, "the output format that Adaptive Scene Design scenes prefer on air (CONFIGURATION*FORMAT*ONAIR; empty: none)"},
    {"program.clock", "auto", Type::Clock, nullptr, 0, 0, "what paces the program: auto, internal (the computer's clock), window:<id> (a window output's refresh) or display:<id> (a display output's refresh)"},
    {"program.load.back", "", Type::String, nullptr, 0, 0, "scene put on the back layer at start (its database path)"},
    {"program.load.main", "", Type::String, nullptr, 0, 0, "scene put on the main layer at start (its database path)"},
    {"program.load.front", "", Type::String, nullptr, 0, 0, "scene put on the front layer at start (its database path)"},
    {"program.start", "false", Type::Bool, nullptr, 0, 0, "start the directors of the scenes loaded at start"},
    {"program.msaa", "-1", Type::Int, nullptr, -1, 16, "multisample anti-aliasing, samples per pixel (-1: the same as the editor's view)"},
    {"program.postProcessing", "true", Type::Bool, nullptr, 0, 0, "post-processing as in the editor's view (has no effect yet: always as the editor's view)"},
    {"program.readyTimeout", "5000", Type::Int, nullptr, 0, 600000, "milliseconds a take waits for the scene's textures and geometry to be on the graphics card"},
    {"program.uploadBudget", "8388608", Type::Int, nullptr, 0, 1 << 30, "texture bytes sent to the graphics card per frame while a taken scene warms up"},
    {"hub.host", "127.0.0.1", Type::String, nullptr, 0, 0, "the database (asset server) host"},
    {"hub.port", "19396", Type::Port, nullptr, 1, 65535, "the database's naming port"},
    {"hub.server", "VizDbServer", Type::String, nullptr, 0, 0, "the database's server name"},
    {"hub.user", "Admin", Type::String, nullptr, 0, 0, "the database user (password: OBC_GH_PASSWORD or hub.passwordFile)"},
    {"hub.passwordFile", "", Type::String, nullptr, 0, 0, "a file holding the database password, readable only by the user"},
    {"hub.saveAsViz", "false", Type::Bool, nullptr, 0, 0, "saved files name Viz 5.3 as their writer instead of OBC"},
    {"hub.offline", "false", Type::Bool, nullptr, 0, 0, "no database: scenes only from assets.dir"},
    {"assets.dir", "", Type::String, nullptr, 0, 0, "a local folder of .vdb / .via scene files, used instead of the database"},
    {"snapshot.directory", "", Type::String, nullptr, 0, 0, "folder of the pictures RENDERER SNAPSHOT saves (empty: $XDG_DATA_HOME/Integra/obc-renderer/snapshots)"},
    {"log.level", "info", Type::Enum, "debug info warning error", 0, 0, "the least important messages written to the terminal and the log file: debug, info, warning or error"},
    {"log.file", "", Type::String, nullptr, 0, 0, "log file, rotated at 10 MB, 10 files kept (empty: $XDG_STATE_HOME/obc/logs/obc-renderer.log, obc-renderer-<n>.log for instance n; off: none)"},
    {"log.stats", "10", Type::Int, nullptr, 0, 86400, "seconds between statistics lines in the log file (0: off)"},
    {"render.backend", "vulkan", Type::Enum, "vulkan gl", 0, 0, "graphics API: vulkan (Metal on macOS) or gl (OpenGL); the environment variable OBC_RHI overrides"},
    {"render.device", "", Type::String, nullptr, 0, 0, "the Vulkan graphics card by its index (empty: the system's choice)"},
    {"render.reflections", "ssr", Type::Enum, "ssr raytraced", 0, 0, "reflections of Modern scenes (GLOBALS*SSR): ssr (screen space) or raytraced (hardware ray tracing where the graphics card has it, else ssr; OBC_REFLECTIONS overrides)"},
    {"process.realtime", "auto", Type::Enum, "auto off", 0, 0, "auto: higher priorities for the render and command threads where the system allows it; off: normal priorities"},
    {"process.mode", "onair", Type::Enum, "edit onair", 0, 0, "start mode: onair (outputs open) or edit (outputs closed, IS_ON_AIR answers 0)"},
    {"process.orphanTimeout", "60", Type::Int, nullptr, 0, 86400, "seconds a renderer owned by an editor stays off air after that editor left, then quits (0: never quits)"},
    {"gui.enabled", "true", Type::Bool, nullptr, 0, 0, "open the editor ports (gui.port and gui.binaryPort)"},
    {"gui.port", "6999", Type::Port, nullptr, 0, 65535, "the editor port, text channel (0: any free port; instance n: 6999 + 10(n-1))"},
    {"gui.binaryPort", "6998", Type::Port, nullptr, 0, 65535, "the editor port, binary channel for icons (0: any free port; instance n: 6998 + 10(n-1))"},
    {"gui.listen", "127.0.0.1", Type::Address, nullptr, 0, 0, "address of the editor ports (127.0.0.1: this computer only; 0.0.0.0: every network)"},
    {"gui.allow", "", Type::Cidrs, nullptr, 0, 0, "networks (CIDRs, comma-separated) whose editors may use the editor and view ports (empty: this computer only)"},
    {"gui.maxClients", "8", Type::Int, nullptr, 1, 1000, "editors connected at once"},
    {"gui.allowExit", "owner", Type::Enum, "owner any never", 0, 0, "who may quit the renderer with MAIN EXIT on the editor port: owner (the editor that started it), any or never"},
    {"gui.allowModeSwitch", "owner", Type::Enum, "owner any", 0, 0, "who may switch between edit and on air on the editor port: owner or any"},
    {"view.enabled", "true", Type::Bool, nullptr, 0, 0, "the view channel that gives the editors their Scene Editor picture"},
    {"view.socket", "", Type::String, nullptr, 0, 0, "the view channel's local socket (empty: $XDG_RUNTIME_DIR/obc/renderer-<instance>.view)"},
    {"view.transport", "auto", Type::Enum, "auto vk-opaque-fd win32-nt dmabuf shm encoded", 0, 0, "how frames reach an editor on this computer: auto, vk-opaque-fd, win32-nt, dmabuf, shm (shared graphics or memory buffers) or encoded (the compressed stream of remote editors)"},
    {"view.port", "", Type::Port, nullptr, 0, 65535, "the view channel over TCP for editors on other computers (empty: gui.port - 2 when gui.listen is not loopback, else off; none: off; 0: any free port)"},
    {"view.streamBitrate", "20M", Type::String, nullptr, 0, 0, "highest bit rate of the compressed view stream (lowered when the network is congested)"},
    {"view.stillDelayMs", "200", Type::Int, nullptr, 0, 5000, "compressed view stream: milliseconds without change before a lossless still is sent"},
    {"view.streamEncoder", "auto", Type::Enum, "auto nvenc vaapi software", 0, 0, "encoder of the compressed view stream: auto (NVENC, VAAPI, then software), nvenc, vaapi or software"},
    {"view.stats", "false", Type::Bool, nullptr, 0, 0, "STATS messages once a second on the view channel (diagnostics)"},
    {"view.programMonitorFps", "0", Type::Int, nullptr, 0, 240, "frames per second of the program monitor in the editors (0: every program frame)"},
    {"view.onAirMaxFps", "0", Type::Int, nullptr, 0, 240, "frames per second of the editors' views while on air (0: paused, the last frame stays)"},
    {"console.show", "true", Type::Bool, nullptr, 0, 0, "show the console window when a display exists (--no-console, -C: never)"},
    {"console.title", "", Type::String, nullptr, 0, 0, "console window title (empty: OBC Renderer [<instance>])"},
    {"console.onTop", "false", Type::Bool, nullptr, 0, 0, "keep the console window above other windows"},
    {"console.showCommands", "false", Type::Bool, nullptr, 0, 0, "show the command lines from the start (as MAIN SHOW_COMMANDS 1)"},
    {"console.showInternal", "false", Type::Bool, nullptr, 0, 0, "show the commands that come from no connection (scripts, the renderer itself)"},
    {"console.showBroadcasts", "false", Type::Bool, nullptr, 0, 0, "show the messages sent to every connected editor at once"},
    {"console.level", "info", Type::Enum, "trace debug info warning error", 0, 0, "the least important messages the console window shows: trace, debug, info, warning or error"},
    {"console.scrollback", "100000", Type::Int, nullptr, 100, 10000000, "lines the console window keeps (at most 64 MiB)"},
    {"console.maxLineBytes", "4096", Type::Int, nullptr, 256, 65536, "command and reply text longer than this is cut in the console"},
    {"console.theme", "dark", Type::Enum, "dark original light", 0, 0, "console colours: dark, original (black on grey) or light (the same as original)"},
    {"console.textBackground", "192,192,192", Type::String, nullptr, 0, 0, "theme original: the grey behind written text, as R,G,B (not below 150)"},
    {"console.commandFormat", "original", Type::Enum, "original extended", 0, 0, "how command lines look: original (receive …) or extended (#client channel ---> …)"},
    {"console.font", "", Type::String, nullptr, 0, 0, "console font as Family,pointSize (empty: the system's fixed-width font in 8 x 16 pixel cells)"},
    {"console.showOnError", "false", Type::Bool, nullptr, 0, 0, "show a hidden console window again when an error is logged"},
    {"console.traceSize", "500", Type::Int, nullptr, 10, 100000, "last commands kept for clog snapshots and crash logs"},
    {"communication.port", "6100", Type::Port, nullptr, 0, 65535, "the command port (instance n: 6100 + 10(n-1))"},
    {"communication.listen", "0.0.0.0", Type::Address, nullptr, 0, 0, "address of the command port (0.0.0.0: every network)"},
    {"communication.allow", "", Type::Cidrs, nullptr, 0, 0, "networks (CIDRs, comma-separated) allowed to connect to the command port (empty: all)"},
    {"communication.maxConnections", "255", Type::Int, nullptr, 1, 100000, "control clients connected at once"},
    {"communication.allowExit", "false", Type::Bool, nullptr, 0, 0, "MAIN EXIT on the command port quits the renderer (false: refused)"},
    {"communication.readOnlyHub", "false", Type::Bool, nullptr, 0, 0, "commands on the command port may not write to the database"},
    {"communication.versionReply", "", Type::String, nullptr, 0, 0, "what MAIN VERSION answers after 'Version: ' (empty: 5.3.0.0 OBC <version>)"},
    {"communication.udp", "off", Type::Enum, "off udp multicast both", 0, 0, "commands over UDP and multicast too: off, udp, multicast or both (EnableUdpAndMulticast)"},
    {"communication.udpPort", "", Type::Port, nullptr, 0, 65535, "UDP / multicast command port (empty: the same as communication.port; UdpPort)"},
    {"communication.multicastAddress", "224.1.1.1", Type::Address, nullptr, 0, 0, "the multicast group commands arrive on (MulticastIp)"},
    {"communication.multicastInterface", "", Type::String, nullptr, 0, 0, "the network interface (name or address) that joins the group (empty: all)"},
    {"communication.log", "errors", Type::Enum, "off errors all", 0, 0, "commands written to the log file: off, errors (the failed ones) or all"},
    {"communication.gfxPort", "60000", Type::Port, nullptr, 0, 65535, "first GFX port: GFX channel n on gfxPort + n - 1, 32 ports (1 … 65504; none: off; instance n: 60000 + 32(n-1))"},
    {"communication.notificationsOnMuxPorts", "false", Type::Bool, nullptr, 0, 0, "answer 0 ERROR … to failed fire-and-forget (-1) commands on the MUX and preview ports"},
    {"shm.tcpPort", "", Type::Port, nullptr, 0, 65535, "shared-memory values over TCP (empty or none: off)"},
    {"shm.udpPort", "", Type::Port, nullptr, 0, 65535, "shared-memory values over UDP (empty or none: off)"},
    {"shm.multicastAddress", "224.2.2.2", Type::Address, nullptr, 0, 0, "the multicast group of shared-memory values"},
    {"shm.multicastPort", "", Type::Port, nullptr, 0, 65535, "shared-memory values over multicast (empty or none: off)"},
    {"shm.multicastInterface", "", Type::String, nullptr, 0, 0, "the network interface (name or address) that joins the group (empty: all)"},
    {"shm.maxConnections", "1", Type::Int, nullptr, 1, 255, "shared-memory TCP connections at once (smm_thread_count)"},
    {"shm.log", "off", Type::Enum, "off on verbose", 0, 0, "log the shared-memory traffic: off, on or verbose (smm_log_mode)"},
    {"feedback.port", "7476", Type::Port, nullptr, 0, 65535, "UDP port command feedback is sent from (0: any; none: off; command_feedback_port)"},
    {"feedback.version", "VERSION_2.8_EXT", Type::Enum, "VERSION_2.8 VERSION_2.8_EXT VERSION_3.X VERSION_FULL", 0, 0, "format of the command feedback messages (command_feedback_version)"},
    {"feedback.maxClients", "64", Type::Int, nullptr, 1, 4096, "command feedback clients at once"},
    {"mux.isolatedPort", "50007", Type::Port, nullptr, 0, 65535, "MUX port of sessions with their own scenes (none: closed)"},
    {"mux.sharedPort", "50008", Type::Port, nullptr, 0, 65535, "MUX port of sessions sharing scenes (none: closed)"},
    {"mux.fixedPort", "50009", Type::Port, nullptr, 0, 65535, "MUX port of shared sessions with fixed names (none: closed)"},
    {"mux.maxSessions", "64", Type::Int, nullptr, 1, 4096, "MUX sessions at once"},
    {"preview.port", "50010", Type::Port, nullptr, 0, 65535, "still-preview port (none: closed)"},
    {"preview.currentAllLayers", "true", Type::Bool, nullptr, 0, 0, "PREVIEW CURRENT draws all three layers (CurrentPreviewAllLayers)"},
    {"preview.cloneScenes", "false", Type::Bool, nullptr, 0, 0, "previews draw a copy of the session's scene (PreviewCloneScenes)"},
    {"preview.noActions", "false", Type::Bool, nullptr, 0, 0, "no script actions in preview copies (no_actions_during_preview)"},
    {"livein.inactiveMode", "testcard", Type::Enum, "testcard black transparent", 0, 0,
     "what a Live, Clip or GFX channel without a picture shows: its test card (testcard), opaque black or transparent"},
    // The Clip channel players (specs/render/clip-players.md CP§4).
    {"clipin.root", "", Type::String, nullptr, 0, 0,
     "folders the Clip channels find clip files in, separated by ';', the first that has the file wins (empty: $XDG_DATA_HOME/obc/clips)"},
    {"clipin.aliases", "", Type::String, nullptr, 0, 0,
     "clip name prefixes of other computers mapped to local folders: prefix=folder, separated by ';' (D:/clips/=/srv/clips)"},
    {"clipin.channels", "32", Type::Int, nullptr, 0, 32, "Clip channels 1 … n that have players (the others are inactive)"},
    {"clipin.buffer", "8", Type::Int, nullptr, 2, 60, "frames each clip player decodes ahead"},
    {"clipin.loadOnSceneLoad", "true", Type::Bool, nullptr, 0, 0, "a scene load gives its stored clip names to the players (clip_load_on_scene_load)"},
};

// The keys of a `[livein.<n>]` section (live-sources.md LS§2): defaults and help;
// values are checked by livein::setConfigValue.
const Key kLiveInKeys[] = {
    {"source", "", Type::String, nullptr, 0, 0,
     "empty | /dev/videoN | v4l2:/dev/videoN | dshow:<name> | device:<name> | srt:// | rtmp(s):// | rtsp:// | http(s)://….m3u8 | udp:// | file | lavfi:<graph>"},
    {"width", "0", Type::Int, nullptr, 0, 16384, "device capture width (0: the device's default)"},
    {"height", "0", Type::Int, nullptr, 0, 16384, "device capture height"},
    {"fps", "0", Type::Real, nullptr, 0, 1000, "device capture rate (0: default)"},
    {"pixelFormat", "", Type::String, nullptr, 0, 0, "device pixel format (mjpeg, yuyv422 …; FFmpeg input_format)"},
    {"inputFormat", "", Type::String, nullptr, 0, 0, "force an FFmpeg demuxer (mpegts, flv …)"},
    {"latency", "-1", Type::Int, nullptr, -1, 60000, "stream buffering in ms (-1: per protocol; SRT latency, RTMP buffer, RTSP max delay)"},
    {"loop", "true", Type::Bool, nullptr, 0, 0, "a file starts again at its end"},
    {"deinterlace", "auto", Type::Enum, "auto on off", 0, 0, "auto (interlaced frames only), on or off"},
    {"audio", "off", Type::Enum, "off", 0, 0, "audio is not supported (ignored)"},
    {"reconnect", "2", Type::Int, nullptr, 1, 3600, "seconds between attempts (streams and devices retry forever)"},
};

// `livein.<n>.<key>` with n = 1 … 32: the channel, else 0.
int liveInChannelOf(const QString &key)
{
    if (!key.startsWith(QLatin1String("livein.")))
        return 0;
    bool ok = false;
    const int n = key.section(u'.', 1, 1).toInt(&ok);
    return ok && n >= 1 && n <= 32 ? n : 0;
}

// Keys of an output section by type (OO§3–§5).
const Key kWindowKeys[] = {
    {"type", "window", Type::Enum, "window srt rtmp display", 0, 0, "the output's kind: window, display, srt or rtmp"},
    {"enabled", "true", Type::Bool, nullptr, 0, 0, "the output runs while the renderer is on air (false: kept, but off)"},
    {"monitor", "primary", Type::String, nullptr, 0, 0, "the monitor: its connector name (DP-1), its index from 0, or primary (--list-monitors)"},
    {"fullscreen", "false", Type::Bool, nullptr, 0, 0, "full screen on that monitor (Ctrl+F in the window switches)"},
    {"geometry", "", Type::Rect, nullptr, 0, 0, "window position and size as x,y,w,h (empty: the program's size fitted to half the monitor)"},
    {"title", "OBC Renderer — Program", Type::String, nullptr, 0, 0, "window title"},
    {"scale", "fit", Type::Enum, "fit 1:1 stretch", 0, 0, "how the program fits the window: fit (keeps the aspect ratio), 1:1 (pixel for pixel) or stretch"},
    {"vsync", "true", Type::Bool, nullptr, 0, 0, "present in step with the monitor's refresh"},
    {"clockMaster", "auto", Type::Enum, "auto yes no", 0, 0, "the window's refresh paces the program: auto, yes or no"},
    {"keyPreview", "false", Type::Bool, nullptr, 0, 0, "show the key (the alpha as black and white) instead of the fill"},
    {"hideCursor", "true", Type::Bool, nullptr, 0, 0, "hide the mouse pointer over the window"},
    {"overlay", "none", Type::Enum, "none performance", 0, 0, "none, or performance: the performance bar drawn into the window"},
};
// The SRT / RTMP keys (OO§5.1); an empty default means "per protocol / encoder".
// `type` and `enabled` come from the window table.
const Key kStreamTyped[] = {
    {"url", "", Type::String, nullptr, 0, 0, "the address: srt://host:port with ?mode=caller, listener or rendezvous, &latency=<us> and &streamid=…; or rtmp(s)://host/app/key"},
    {"codec", "h264", Type::Enum, "h264 hevc av1", 0, 0, "video codec: h264, hevc or av1"},
    {"encoder", "auto", Type::Enum, "auto nvenc vaapi software", 0, 0, "auto (NVENC, then VAAPI, then software), nvenc, vaapi or software"},
    {"bitrate", "", Type::Bitrate, nullptr, 0, 0, "CBR (12M, 6000k, 12000000); default 12 Mbit/s SRT, 6 Mbit/s RTMP"},
    {"gop", "2s", Type::Gop, nullptr, 0, 0, "keyframe interval: seconds (2, 2s) or frames (120f)"},
    {"bframes", "0", Type::Int, nullptr, 0, 2, "B-frames between reference frames (0 … 2)"},
    {"preset", "", Type::String, nullptr, 0, 0, "default p4 (NVENC), veryfast (x264 / x265), driver default (VAAPI)"},
    {"audio", "", Type::Enum, "silent none", 0, 0, "audio track: silent or none (default silent for RTMP, none for SRT)"},
    {"interlaced", "false", Type::Bool, nullptr, 0, 0, "woven fields for interlaced formats (not implemented yet: progressive at the field rate)"},
    {"container", "", Type::Enum, "mpegts flv", 0, 0, "fixed: mpegts (SRT), flv (RTMP)"},
    {"alpha", "false", Type::Bool, nullptr, 0, 0, "streams carry no alpha (the key is a second stream: signal = key)"},
    {"signal", "fill", Type::Enum, "fill key", 0, 0, "fill: the picture; key: its alpha as a black-and-white picture"},
    {"fill", "shaped", Type::Enum, "shaped unshaped", 0, 0, "the fill's colour: shaped (premultiplied, over black) or unshaped (straight)"},
    {"connector", "", Type::String, nullptr, 0, 0, "display output: the connector taken from the desktop (DP-3, HDMI-A-1)"},
    {"passphraseFile", "", Type::String, nullptr, 0, 0, "SRT passphrase file readable only by the user (else OBC_SRT_PASSPHRASE)"},
    {"vaapiDevice", "", Type::String, nullptr, 0, 0, "DRM render node (default: the first whose VA driver opens)"},
};
// Output keys accepted without a typed check.
const char *const kStreamKeys[] = {"pixel", "fill"};

const Key *findStreamKey(const QString &key)
{
    for (const Key &k : kStreamTyped)
        if (key == QLatin1String(k.key))
            return &k;
    return nullptr;
}

const Key *findKey(const QString &key)
{
    for (const Key &k : kKeys)
        if (key == QLatin1String(k.key))
            return &k;
    return nullptr;
}

const Key *findWindowKey(const QString &key)
{
    for (const Key &k : kWindowKeys)
        if (key == QLatin1String(k.key))
            return &k;
    return nullptr;
}

bool parseBool(const QString &v, bool *out)
{
    const QString l = v.trimmed().toLower();
    if (l == QLatin1String("true") || l == QLatin1String("1") || l == QLatin1String("yes") || l == QLatin1String("on")) {
        *out = true;
        return true;
    }
    if (l == QLatin1String("false") || l == QLatin1String("0") || l == QLatin1String("no") || l == QLatin1String("off")) {
        *out = false;
        return true;
    }
    return false;
}

bool check(const Key &k, const QString &key, const QString &v, QString *error)
{
    auto bad = [&](const QString &allowed) {
        if (error)
            *error = QStringLiteral("%1 = \"%2\": %3").arg(key, v, allowed);
        return false;
    };
    switch (k.type) {
    case Type::String:
        return true;
    case Type::Bool: {
        bool b;
        return parseBool(v, &b) || bad(QStringLiteral("expected true or false"));
    }
    case Type::Int:
    case Type::Port: {
        if (k.type == Type::Port && (v.trimmed().isEmpty() || v.trimmed().compare(QLatin1String("none"), Qt::CaseInsensitive) == 0))
            return true;
        bool ok = false;
        const qlonglong n = v.trimmed().toLongLong(&ok);
        if (!ok || n < qlonglong(k.min) || n > qlonglong(k.max))
            return bad(QStringLiteral("expected an integer from %1 to %2").arg(qlonglong(k.min)).arg(qlonglong(k.max)));
        return true;
    }
    case Type::Real: {
        bool ok = false;
        const double d = v.trimmed().toDouble(&ok);
        if (!ok || d < k.min || d > k.max)
            return bad(QStringLiteral("expected a number from %1 to %2").arg(k.min).arg(k.max));
        return true;
    }
    case Type::Bitrate:
        return v.trimmed().isEmpty() || output::StreamConfig::parseBitrate(v, nullptr)
            || bad(QStringLiteral("expected a bit rate from 100k to 1G (12M, 6000k, 12000000)"));
    case Type::Gop:
        return output::StreamConfig::parseGop(v, nullptr, nullptr) || bad(QStringLiteral("expected seconds (2, 2s) or frames (120f)"));
    case Type::Enum: {
        if (v.trimmed().isEmpty() && *k.def == 0)
            return true; // an empty default: per protocol
        const QStringList allowed = QString::fromLatin1(k.allowed).split(u' ');
        return allowed.contains(v.trimmed()) || bad(QStringLiteral("allowed: ") + allowed.join(QStringLiteral(", ")));
    }
    case Type::Format:
        return program::VideoFormat::fromId(v).has_value()
            || bad(QStringLiteral("allowed: ") + program::VideoFormat::knownIds().join(QStringLiteral(", ")));
    case Type::Clock:
        return v == QLatin1String("auto") || v == QLatin1String("internal") || (v.startsWith(QLatin1String("window:")) && v.size() > 7)
            || (v.startsWith(QLatin1String("display:")) && v.size() > 8) || bad(QStringLiteral("allowed: auto, internal, window:<id>, display:<id>"));
    case Type::Rect: {
        if (v.trimmed().isEmpty())
            return true;
        const QStringList p = v.split(u',');
        bool ok = p.size() == 4;
        for (const QString &x : p) {
            bool k2 = false;
            x.trimmed().toInt(&k2);
            ok = ok && k2;
        }
        return ok || bad(QStringLiteral("expected x,y,w,h"));
    }
    case Type::Address:
        return !QHostAddress(v.trimmed()).isNull() || bad(QStringLiteral("expected an IP address"));
    case Type::Cidrs:
        for (const QString &c : v.split(u',', Qt::SkipEmptyParts))
            if (QHostAddress::parseSubnet(c.trimmed()).first.isNull())
                return bad(QStringLiteral("expected a comma-separated list of CIDRs (192.168.1.0/24)"));
        return true;
    }
    return true;
}

} // namespace

RendererConfig::RendererConfig()
{
    for (const Key &k : kKeys)
        m_values.insert(QLatin1String(k.key), QLatin1String(k.def));
    m_values.insert(QStringLiteral("snapshot.directory"), dataDir() + QStringLiteral("/snapshots"));
}

QString RendererConfig::defaultPath(int instance)
{
    QString d = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (d.isEmpty())
        d = QDir::homePath() + QStringLiteral("/.config");
    return d + (instance <= 1 ? QStringLiteral("/Integra/obc-renderer.conf") : QStringLiteral("/Integra/obc-renderer-%1.conf").arg(instance));
}

bool RendererConfig::validate(const QString &key, const QString &value, QString *error) const
{
    if (key.startsWith(QLatin1String("output."))) {
        const QString sub = key.section(u'.', 2);
        if (const Key *k = findWindowKey(sub))
            return check(*k, key, value, error);
        if (const Key *k = findStreamKey(sub))
            return check(*k, key, value, error);
        return true; // other output keys are not checked
    }
    if (const Key *k = findKey(key))
        return check(*k, key, value, error);
    return true;
}

bool RendererConfig::set(const QString &key, const QString &value, QString *error)
{
    if (const int n = liveInChannelOf(key)) {
        // A Live channel's source (LS§2): checked by the source library's rules.
        const QString sub = key.section(u'.', 2);
        if (!livein::configKeyNames().contains(sub)) {
            m_warnings << QStringLiteral("unknown key %1 (ignored)").arg(key);
            return true;
        }
        livein::SourceConfig c;
        QString e;
        if (!livein::setConfigValue(c, sub, value, &e)) {
            if (error)
                *error = QStringLiteral("livein.%1.%2").arg(n).arg(e);
            return false;
        }
        m_values.insert(key, value);
        return true;
    }
    if (key.startsWith(QLatin1String("livein.")) && !findKey(key)) {
        if (error)
            *error = QStringLiteral("%1: expected livein.<1…32>.<key> or livein.inactiveMode").arg(key);
        return false;
    }
    if (key.startsWith(QLatin1String("output."))) {
        const QString id = key.section(u'.', 1, 1), sub = key.section(u'.', 2);
        if (id.isEmpty() || sub.isEmpty()) {
            if (error)
                *error = QStringLiteral("%1: expected output.<id>.<key>").arg(key);
            return false;
        }
        if (!findWindowKey(sub) && !findStreamKey(sub) && !std::any_of(std::begin(kStreamKeys), std::end(kStreamKeys), [&](const char *k) { return sub == QLatin1String(k); }))
            m_warnings << QStringLiteral("unknown key %1 (ignored)").arg(key);
        if (!m_outputOrder.contains(id))
            m_outputOrder << id;
    } else if (!findKey(key)) {
        m_warnings << QStringLiteral("unknown key %1 (ignored)").arg(key);
        return true;
    }
    if (!validate(key, value, error))
        return false;
    m_values.insert(key, value);
    return true;
}

bool RendererConfig::loadFile(const QString &path, QString *error)
{
    if (!QFileInfo::exists(path)) {
        if (error)
            *error = QStringLiteral("configuration file %1 not found").arg(path);
        return false;
    }
    QSettings s(path, QSettings::IniFormat);
    if (s.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("cannot parse %1").arg(path);
        return false;
    }
    for (const QString &group : s.childGroups()) {
        s.beginGroup(group);
        for (const QString &k : s.childKeys()) {
            const QVariant v = s.value(k);
            // QSettings splits values at commas: join them back (geometry, allow).
            const QString value = v.typeId() == QMetaType::QStringList ? v.toStringList().join(u',') : v.toString();
            QString e;
            if (!set(group + u'.' + k, value, &e)) {
                if (error)
                    *error = QStringLiteral("%1: %2").arg(path, e);
                return false;
            }
        }
        s.endGroup();
    }
    for (const QString &k : s.childKeys())
        m_warnings << QStringLiteral("key %1 outside a section (ignored)").arg(k);
    return true;
}

QList<int> RendererConfig::liveInChannels() const
{
    QList<int> out;
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
        if (const int n = liveInChannelOf(it.key()); n && !out.contains(n))
            out << n;
    std::sort(out.begin(), out.end());
    return out;
}

QString RendererConfig::liveInValue(int channel, const QString &key) const
{
    const QString k = QStringLiteral("livein.%1.%2").arg(channel).arg(key);
    if (m_values.contains(k))
        return m_values.value(k);
    for (const Key &d : kLiveInKeys)
        if (key == QLatin1String(d.key))
            return QLatin1String(d.def);
    return {};
}

QStringList RendererConfig::liveInKeys(int channel) const
{
    QStringList keys;
    const QString prefix = QStringLiteral("livein.%1.").arg(channel);
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
        if (it.key().startsWith(prefix))
            keys << it.key().mid(prefix.size());
    return keys;
}

void RendererConfig::clearLiveIn()
{
    for (auto it = m_values.begin(); it != m_values.end();)
        it = liveInChannelOf(it.key()) ? m_values.erase(it) : std::next(it);
}

QStringList RendererConfig::liveInKeyNames()
{
    QStringList names;
    for (const Key &k : kLiveInKeys)
        names << QLatin1String(k.key);
    return names;
}

bool RendererConfig::saveLiveIn(const QString &path, int channel, QString *error) const
{
    // The GUI channel's OBC_LIVEIN keys persist in the renderer's file (LS§4); other sections kept.
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    const QString group = QStringLiteral("livein.%1").arg(channel);
    s.remove(group);
    s.beginGroup(group);
    for (const QString &k : liveInKeys(channel))
        s.setValue(k, m_values.value(QStringLiteral("livein.%1.%2").arg(channel).arg(k)));
    s.endGroup();
    s.sync();
    if (s.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("cannot write %1").arg(path);
        return false;
    }
    return true;
}

QString RendererConfig::value(const QString &key) const
{
    if (const int n = liveInChannelOf(key))
        return liveInValue(n, key.section(u'.', 2));
    if (key.startsWith(QLatin1String("output."))) {
        if (m_values.contains(key))
            return m_values.value(key);
        if (const Key *k = findWindowKey(key.section(u'.', 2)))
            return QLatin1String(k->def);
        if (const Key *k = findStreamKey(key.section(u'.', 2)))
            return QLatin1String(k->def);
        return {};
    }
    return m_values.value(key);
}

bool RendererConfig::flag(const QString &key) const
{
    bool b = false;
    parseBool(value(key), &b);
    return b;
}

int RendererConfig::number(const QString &key) const
{
    return value(key).trimmed().toInt();
}

int RendererConfig::portOrNone(const QString &key) const
{
    const QString v = value(key).trimmed();
    if (v.isEmpty() || v.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0)
        return -1;
    return v.toInt();
}

double RendererConfig::real(const QString &key) const
{
    return value(key).trimmed().toDouble();
}

QStringList RendererConfig::outputIds() const
{
    return m_outputOrder;
}

QString RendererConfig::outputValue(const QString &id, const QString &key) const
{
    return value(QStringLiteral("output.%1.%2").arg(id, key));
}

QStringList RendererConfig::outputKeys(const QString &id) const
{
    QStringList keys;
    const QString prefix = QStringLiteral("output.%1.").arg(id);
    for (auto it = m_values.cbegin(); it != m_values.cend(); ++it)
        if (it.key().startsWith(prefix))
            keys << it.key().mid(prefix.size());
    return keys;
}

QStringList RendererConfig::windowKeyNames()
{
    QStringList names;
    for (const Key &k : kWindowKeys)
        names << QLatin1String(k.key);
    return names;
}

QStringList RendererConfig::streamKeyNames()
{
    QStringList names{QStringLiteral("type"), QStringLiteral("enabled")};
    for (const Key &k : kStreamTyped)
        if (qstrcmp(k.key, "connector") != 0)
            names << QLatin1String(k.key);
    return names;
}

QStringList RendererConfig::displayKeyNames()
{
    return {QStringLiteral("type"), QStringLiteral("enabled"), QStringLiteral("connector"), QStringLiteral("signal"), QStringLiteral("fill")};
}

bool RendererConfig::saveKeys(const QString &path, const QStringList &keys, QString *error) const
{
    // Only `keys` ("section.key") are rewritten; the rest of the file stays.
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    for (const QString &k : keys)
        s.setValue(QString(k).replace(k.indexOf(u'.'), 1, u'/'), m_values.value(k));
    s.sync();
    if (s.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("cannot write %1").arg(path);
        return false;
    }
    return true;
}

bool RendererConfig::saveOutputs(const QString &path, QString *error) const
{
    // SL§7.2: the outputs edited through MAIN*OBC_OUTPUTS persist in the renderer's file;
    // the other sections are left as they are.
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings s(path, QSettings::IniFormat);
    for (const QString &group : s.childGroups())
        if (group.startsWith(QLatin1String("output.")))
            s.remove(group);
    for (const QString &id : m_outputOrder) {
        s.beginGroup(QStringLiteral("output.") + id);
        for (const QString &k : outputKeys(id))
            s.setValue(k, m_values.value(QStringLiteral("output.%1.%2").arg(id, k)));
        s.endGroup();
    }
    s.sync();
    if (s.status() != QSettings::NoError) {
        if (error)
            *error = QStringLiteral("cannot write %1").arg(path);
        return false;
    }
    return true;
}

void RendererConfig::removeOutput(const QString &id)
{
    m_outputOrder.removeAll(id);
    const QString prefix = QStringLiteral("output.%1.").arg(id);
    for (auto it = m_values.begin(); it != m_values.end();)
        it = it.key().startsWith(prefix) ? m_values.erase(it) : std::next(it);
}

QString RendererConfig::toIni() const
{
    QString out;
    QString section;
    auto put = [&](const QString &key, const QString &v) {
        const QString sec = key.startsWith(QLatin1String("output.")) ? key.section(u'.', 0, 1) : key.section(u'.', 0, 0);
        const QString name = key.startsWith(QLatin1String("output.")) ? key.section(u'.', 2) : key.section(u'.', 1);
        if (sec != section) {
            out += (out.isEmpty() ? QString() : QStringLiteral("\n")) + u'[' + sec + QStringLiteral("]\n");
            section = sec;
        }
        QString shown = v;
        if (name.contains(QLatin1String("password"), Qt::CaseInsensitive) && !name.endsWith(QLatin1String("File")) && !v.isEmpty())
            shown = QStringLiteral("********");
        if (name == QLatin1String("url") && sec.startsWith(QLatin1String("output.")) && v.startsWith(QLatin1String("rtmp"))) {
            output::StreamConfig c; // the RTMP stream key is a credential
            c.protocol = output::StreamConfig::Protocol::Rtmp;
            c.url = v;
            shown = c.displayUrl();
        }
        out += name + QStringLiteral(" = ") + shown + u'\n';
    };
    for (const Key &k : kKeys)
        put(QLatin1String(k.key), value(QLatin1String(k.key)));
    for (const QString &id : m_outputOrder) {
        const QString type = outputValue(id, QStringLiteral("type"));
        if (type == QLatin1String("window") || type.isEmpty()) {
            for (const Key &k : kWindowKeys)
                put(QStringLiteral("output.%1.%2").arg(id, QLatin1String(k.key)), outputValue(id, QLatin1String(k.key)));
        } else if (type == QLatin1String("srt") || type == QLatin1String("rtmp")) {
            for (const char *k : {"type", "enabled"})
                put(QStringLiteral("output.%1.%2").arg(id, QLatin1String(k)), outputValue(id, QLatin1String(k)));
            for (const Key &k : kStreamTyped)
                put(QStringLiteral("output.%1.%2").arg(id, QLatin1String(k.key)), outputValue(id, QLatin1String(k.key)));
        } else {
            const QString prefix = QStringLiteral("output.%1.").arg(id);
            for (auto it = m_values.begin(); it != m_values.end(); ++it)
                if (it.key().startsWith(prefix))
                    put(it.key(), it.value());
        }
    }
    for (const int n : liveInChannels()) {
        // Credentials in a stream URL are masked (LS§2).
        out += QStringLiteral("\n[livein.%1]\n").arg(n);
        for (const Key &k : kLiveInKeys) {
            QString v = liveInValue(n, QLatin1String(k.key));
            if (QLatin1String(k.key) == QLatin1String("source"))
                v = livein::redactedSource(v);
            out += QStringLiteral("%1 = %2\n").arg(QLatin1String(k.key), v);
        }
    }
    return out;
}

QString RendererConfig::describeKeys()
{
    QString out;
    for (const Key &k : kKeys)
        out += QStringLiteral("  %1 = %2%3\n").arg(QLatin1String(k.key), QLatin1String(k.def),
                                                   k.help ? QStringLiteral("    ; ") + QString::fromUtf8(k.help) : QString());
    out += QStringLiteral("  [output.<id>] type = window, and:\n");
    for (const Key &k : kWindowKeys)
        out += QStringLiteral("    %1 = %2%3\n").arg(QLatin1String(k.key), QString::fromUtf8(k.def),
                                                     k.help ? QStringLiteral("    ; ") + QString::fromUtf8(k.help) : QString());
    out += QStringLiteral("  [output.<id>] type = srt | rtmp, enabled, and:\n");
    for (const Key &k : kStreamTyped)
        if (qstrcmp(k.key, "connector") != 0)
            out += QStringLiteral("    %1 = %2%3\n").arg(QLatin1String(k.key), QString::fromUtf8(k.def),
                                                         k.help ? QStringLiteral("    ; ") + QString::fromUtf8(k.help) : QString());
    out += QStringLiteral("  [output.<id>] type = display, enabled, and:\n");
    for (const QString &name : displayKeyNames())
        if (const Key *k = findStreamKey(name))
            out += QStringLiteral("    %1 = %2%3\n").arg(name, QString::fromUtf8(k->def),
                                                         k->help ? QStringLiteral("    ; ") + QString::fromUtf8(k->help) : QString());
    out += QStringLiteral("  [livein.<n>] n = 1 … 32, the source of Live channel n:\n");
    for (const Key &k : kLiveInKeys)
        out += QStringLiteral("    %1 = %2%3\n").arg(QLatin1String(k.key), QString::fromUtf8(k.def),
                                                     k.help ? QStringLiteral("    ; ") + QString::fromUtf8(k.help) : QString());
    return out;
}

} // namespace obc::renderer
