// The view channel's wire format (specs/native/split/view-transport.md SV§3):
// a 16-byte little-endian header {u32 magic 'OBCV', u16 type, u16 fdCount,
// u32 payloadLength, u32 surface} + a packed little-endian payload; strings
// are u32 length + UTF-8. Descriptors travel as SCM_RIGHTS of the header's
// first byte (ViewSocket). Shared by obc-renderer (obcviewservice) and
// obc-editor (obcviewclient); no GPU code here.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <array>
#include <cstdint>

namespace obc::viewchannel {

constexpr quint32 Magic = 0x5643424F; // 'OBCV'
constexpr quint16 Version = 1;
constexpr int HeaderSize = 16;
constexpr quint32 MaxPayload = 64u << 20; // a lossless still (QOI) of a large view, SV§9
constexpr int BufferCount = 4; // SV§3.5

// SURFACE_MODE (SV§6.2): what a program monitor shows.
enum MonitorSignal : quint8 {
    MonitorFill = 0,
    MonitorKey = 1,
    MonitorFillKeyBeside = 2, // fill left, key right
    MonitorFillKeyStacked = 3, // fill above, key below
};

enum class Type : quint16 {
    Hello = 1,
    HelloAck = 2,
    Error = 3,
    Bye = 4,
    SurfaceCreate = 10,
    SurfaceCreated = 11,
    SurfaceResize = 12,
    SurfaceVisible = 13,
    SurfaceDestroy = 14,
    SurfaceBuffers = 15,
    BuffersAck = 16,
    SurfaceMode = 17, // the program monitor's picture (SV§6.2): u8 signal, u8 unshaped
    FrameRequest = 20,
    FrameReady = 21,
    FrameRelease = 22,
    Grab = 23,
    GrabResult = 24,
    Status = 25,
    Stats = 26,
    Input = 30,
    Cursor = 31,
    PointerGrab = 32,
    PointerWarp = 33,
    HubLogin = 40,
    HubLoginResult = 41,
};

// HELLO transports bits / the chosen transport (SV§3.3).
enum Transport : quint32 {
    VkOpaqueFd = 1u << 0,
    DmaBuf = 1u << 1,
    Shm = 1u << 2,
    Encoded = 1u << 3,
    Win32Nt = 1u << 4,
    IoSurface = 1u << 5,
};
// A descriptor of a message or of shared memory: close(), or CloseHandle() on Windows.
void closeShared(int fd);
#ifdef Q_OS_WIN
// A file mapping (createMemfd(), or received in a message) into this process.
void *winMapShared(int handle, size_t size, bool write);
void winUnmapShared(void *p);
#endif

QString transportName(quint32 t);
quint32 transportFromName(const QString &name); // "vk-opaque-fd" → VkOpaqueFd; 0 = auto / unknown

// One message; `fds` are owned by whoever holds the message (closeFds()).
struct Message {
    Type type = Type::Error;
    quint32 surface = 0;
    QByteArray payload;
    QList<int> fds;
    void closeFds();
};

// Header encode / decode.
QByteArray encodeHeader(Type type, quint16 fdCount, quint32 payloadLength, quint32 surface);
struct Header {
    quint32 magic = 0;
    quint16 type = 0, fdCount = 0;
    quint32 length = 0, surface = 0;
};
Header decodeHeader(const char *p);

class Writer
{
public:
    Writer &u8(quint8 v);
    Writer &u16(quint16 v);
    Writer &u32(quint32 v);
    Writer &i32(qint32 v);
    Writer &u64(quint64 v);
    Writer &f32(float v);
    Writer &f64(double v);
    Writer &str(const QString &s);
    Writer &raw(const void *p, int n);
    QByteArray data;
};

class Reader
{
public:
    explicit Reader(const QByteArray &d) : m_d(d) {}
    quint8 u8();
    quint16 u16();
    quint32 u32();
    qint32 i32();
    quint64 u64();
    float f32();
    double f64();
    QString str();
    void raw(void *p, int n);
    QByteArray bytes(quint32 n);
    bool ok() const { return m_ok; }
    bool atEnd() const { return m_pos >= m_d.size(); }

private:
    bool need(int n);
    const QByteArray &m_d;
    int m_pos = 0;
    bool m_ok = true;
};

// --- payloads (SV§3.3–§3.6) ------------------------------------------------------------------------

struct Hello {
    quint16 version = Version;
    quint32 pid = 0;
    QString sessionToken;
    quint32 transports = 0;
    std::array<quint8, 16> deviceUuid{}, driverUuid{};
    quint64 drmRenderDev = 0;
    quint64 luid = 0;
    quint32 api = 1; // 1 Vulkan, 2 OpenGL
    QList<quint64> modifiers;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct HelloAck {
    quint16 version = Version;
    quint32 client = 0;
    quint32 transport = 0;
    std::array<quint8, 16> deviceUuid{}, driverUuid{};
    quint64 drmRenderDev = 0;
    quint32 maxSurfaces = 16;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct ErrorMsg {
    quint32 code = 0;
    QString text;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct SurfaceCreate {
    quint32 surface = 0, width = 0, height = 0;
    float devicePixelRatio = 1;
    quint32 flags = 0; // bit 0: program monitor (ONAIR)
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct SurfaceCreated {
    quint32 surface = 0;
    QString token;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct SurfaceResize {
    quint32 width = 0, height = 0;
    float devicePixelRatio = 1;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct SurfaceBuffers {
    quint32 generation = 0, count = BufferCount, vkFormat = 37 /*VK_FORMAT_R8G8B8A8_UNORM*/, drmFourcc = 0x34324241 /*ABGR8888*/;
    quint32 allocWidth = 0, allocHeight = 0;
    struct Plane {
        quint32 offset = 0, rowPitch = 0;
    };
    struct Buffer {
        quint64 allocationSize = 0, drmModifier = 0;
        QList<Plane> planes;
    };
    QList<Buffer> buffers;
    // vk-opaque-fd / dmabuf: the VkImageCreateInfo fields the importer repeats.
    quint32 imageFlags = 0, imageType = 1 /*2D*/, tiling = 0, usage = 0, sharingMode = 0, dedicated = 1;
    quint32 memoryTypeBits = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct BuffersAck {
    quint32 generation = 0, status = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct FrameRequest {
    quint64 seq = 0, targetPresentNs = 0, refreshNs = 0, latchDeadlineNs = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct FrameReady {
    // flags: bit 0 approximate (NV§6.3); OBC additions for `encoded` [I]: bit 1 the lossless
    // still of a static view (sent without a FRAME_REQUEST), bit 2 skipped (no picture, the
    // request is answered; congestion, SV§9).
    enum Flags : quint32 { Approximate = 1, Still = 2, Skipped = 4 };
    quint32 generation = 0, buffer = 0, contentWidth = 0, contentHeight = 0;
    quint64 frameNumber = 0, requestSeq = 0, lastInputSeq = 0;
    double sceneTime = 0;
    quint32 flags = 0, renderCpuUs = 0, gpuUs = 0;
    // SV§9 `encoded`: the packet (`u32 codec`, `u8 keyframe`, `u32 size`, bytes) after the
    // fields above; codec 0 = no packet (the shared-buffer transports). Codec numbers:
    // 1 H.264, 2 HEVC 4:4:4, 3 QOI (videocodec::StreamCodec).
    quint32 codec = 0;
    quint8 keyframe = 0;
    QByteArray packet;
    quint32 encodeUs = 0; // the renderer's conversion + encode time (after the packet; diagnostics)
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct FrameRelease {
    quint32 generation = 0, buffer = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct GrabRequest {
    quint32 requestId = 0, flags = 0; // bit 0: with overlays
    // Optional (SV§8, Snap): the scene frame rendered at this size instead of the
    // view's frame rectangle; 0 × 0 (or absent on the wire) = the view's size.
    quint32 width = 0, height = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct GrabResult {
    quint32 requestId = 0, width = 0, height = 0, stride = 0, status = 0;
    // Over TCP (no descriptors, SV§3.1 remote): the image inline after the fields as
    // `u32 codec` (3 = QOI, lossless) + `u32 size` + bytes [I].
    quint32 inlineCodec = 0;
    QByteArray inlineData;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct StatusMsg {
    QString text;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct StatsMsg {
    quint32 frames = 0, skipped = 0;
    float renderP50 = 0, renderP99 = 0, gpuP50 = 0, gpuP99 = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct Input {
    enum Kind : quint16 { Move = 1, Press, Release, DoubleClick, Wheel, Enter, Leave, KeyPress, KeyRelease, FocusIn, FocusOut };
    quint64 seq = 0, timestampNs = 0;
    quint16 kind = Move;
    float x = 0, y = 0;
    quint32 buttons = 0, button = 0, modifiers = 0;
    qint32 angleDeltaX = 0, angleDeltaY = 0;
    float pixelDeltaX = 0, pixelDeltaY = 0;
    quint32 qtKey = 0, nativeScanCode = 0, nativeVirtualKey = 0;
    quint8 autoRepeat = 0;
    QString text;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct CursorMsg {
    quint32 shape = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct PointerWarp {
    float x = 0, y = 0;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct HubLogin {
    QString user, host;
    quint32 port = 0;
    QString server, password;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

struct HubLoginResult {
    quint32 status = 0;
    QString message;
    QByteArray encode() const;
    bool decode(const QByteArray &d);
};

// Monotonic clock (CLOCK_MONOTONIC, ns) used by every timestamp of the channel.
quint64 monotonicNs();

// SV§2.2: "obcsurf:<instance>:<client>:<surface>".
QString surfaceToken(int instance, quint32 client, quint32 surface);
bool parseSurfaceToken(const QString &token, int *instance, quint32 *client, quint32 *surface);

// SV§2.5: grow-only allocation rounded up to multiples of 64 px.
inline quint32 roundAlloc(quint32 v)
{
    return (v + 63u) & ~63u;
}

// The default endpoint (SG§1): $XDG_RUNTIME_DIR/obc/renderer-<instance>.view.
QString defaultSocketPath(int instance);

} // namespace obc::viewchannel
