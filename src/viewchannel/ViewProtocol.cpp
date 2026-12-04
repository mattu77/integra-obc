#include "ViewProtocol.h"

#include <QDir>
#include <QStandardPaths>
#include <QtEndian>

#include <chrono>
#include <cstring>
#include <ctime>
#include <unistd.h>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace obc::viewchannel {

QString transportName(quint32 t)
{
    switch (t) {
#ifdef Q_OS_WIN
    case VkOpaqueFd: return QStringLiteral("win32-nt"); // the same path over an opaque NT handle
#else
    case VkOpaqueFd: return QStringLiteral("vk-opaque-fd");
#endif
    case DmaBuf: return QStringLiteral("dmabuf");
    case Shm: return QStringLiteral("shm");
    case Encoded: return QStringLiteral("encoded");
    case Win32Nt: return QStringLiteral("win32-nt");
    case IoSurface: return QStringLiteral("iosurface");
    default: return QStringLiteral("none");
    }
}

quint32 transportFromName(const QString &name)
{
    const QString n = name.trimmed().toLower();
    if (n == QLatin1String("vk-opaque-fd") || n == QLatin1String("win32-nt"))
        return VkOpaqueFd;
    if (n == QLatin1String("dmabuf"))
        return DmaBuf;
    if (n == QLatin1String("shm"))
        return Shm;
    if (n == QLatin1String("encoded"))
        return Encoded;
    return 0;
}

void closeShared(int fd)
{
#ifdef Q_OS_WIN
    ::CloseHandle(reinterpret_cast<HANDLE>(quintptr(fd)));
#else
    ::close(fd);
#endif
}

#ifdef Q_OS_WIN
void *winMapShared(int handle, size_t size, bool write)
{
    return ::MapViewOfFile(reinterpret_cast<HANDLE>(quintptr(handle)), write ? FILE_MAP_ALL_ACCESS : FILE_MAP_READ, 0, 0, size);
}

void winUnmapShared(void *p)
{
    ::UnmapViewOfFile(p);
}
#endif

void Message::closeFds()
{
    for (int fd : std::as_const(fds))
        if (fd >= 0)
            closeShared(fd);
    fds.clear();
}

QByteArray encodeHeader(Type type, quint16 fdCount, quint32 payloadLength, quint32 surface)
{
    Writer w;
    w.u32(Magic).u16(quint16(type)).u16(fdCount).u32(payloadLength).u32(surface);
    return w.data;
}

Header decodeHeader(const char *p)
{
    Header h;
    h.magic = qFromLittleEndian<quint32>(p);
    h.type = qFromLittleEndian<quint16>(p + 4);
    h.fdCount = qFromLittleEndian<quint16>(p + 6);
    h.length = qFromLittleEndian<quint32>(p + 8);
    h.surface = qFromLittleEndian<quint32>(p + 12);
    return h;
}

// --- Writer / Reader ----------------------------------------------------------------------------------

template<typename T>
static void put(QByteArray &d, T v)
{
    char b[sizeof(T)];
    qToLittleEndian<T>(v, b);
    d.append(b, sizeof(T));
}

Writer &Writer::u8(quint8 v)
{
    data.append(char(v));
    return *this;
}
Writer &Writer::u16(quint16 v)
{
    put(data, v);
    return *this;
}
Writer &Writer::u32(quint32 v)
{
    put(data, v);
    return *this;
}
Writer &Writer::i32(qint32 v)
{
    put(data, v);
    return *this;
}
Writer &Writer::u64(quint64 v)
{
    put(data, v);
    return *this;
}
Writer &Writer::f32(float v)
{
    quint32 u;
    std::memcpy(&u, &v, 4);
    return u32(u);
}
Writer &Writer::f64(double v)
{
    quint64 u;
    std::memcpy(&u, &v, 8);
    return u64(u);
}
Writer &Writer::str(const QString &s)
{
    const QByteArray u = s.toUtf8();
    u32(quint32(u.size()));
    data.append(u);
    return *this;
}
Writer &Writer::raw(const void *p, int n)
{
    data.append(static_cast<const char *>(p), n);
    return *this;
}

bool Reader::need(int n)
{
    if (!m_ok || m_pos + n > m_d.size()) {
        m_ok = false;
        return false;
    }
    return true;
}

template<typename T>
static T get(const QByteArray &d, int &pos)
{
    const T v = qFromLittleEndian<T>(d.constData() + pos);
    pos += int(sizeof(T));
    return v;
}

quint8 Reader::u8()
{
    return need(1) ? quint8(m_d[m_pos++]) : 0;
}
quint16 Reader::u16()
{
    return need(2) ? get<quint16>(m_d, m_pos) : 0;
}
quint32 Reader::u32()
{
    return need(4) ? get<quint32>(m_d, m_pos) : 0;
}
qint32 Reader::i32()
{
    return need(4) ? get<qint32>(m_d, m_pos) : 0;
}
quint64 Reader::u64()
{
    return need(8) ? get<quint64>(m_d, m_pos) : 0;
}
float Reader::f32()
{
    const quint32 u = u32();
    float v;
    std::memcpy(&v, &u, 4);
    return v;
}
double Reader::f64()
{
    const quint64 u = u64();
    double v;
    std::memcpy(&v, &u, 8);
    return v;
}
QString Reader::str()
{
    const quint32 n = u32();
    if (!m_ok || n > quint32(m_d.size() - m_pos)) {
        m_ok = false;
        return {};
    }
    const QString s = QString::fromUtf8(m_d.constData() + m_pos, int(n));
    m_pos += int(n);
    return s;
}
QByteArray Reader::bytes(quint32 n)
{
    if (!m_ok || n > quint32(m_d.size() - m_pos)) {
        m_ok = false;
        return {};
    }
    const QByteArray b = m_d.mid(m_pos, qsizetype(n));
    m_pos += int(n);
    return b;
}
void Reader::raw(void *p, int n)
{
    if (!need(n)) {
        std::memset(p, 0, size_t(n));
        return;
    }
    std::memcpy(p, m_d.constData() + m_pos, size_t(n));
    m_pos += n;
}

// --- payloads -------------------------------------------------------------------------------------------

QByteArray Hello::encode() const
{
    Writer w;
    w.u16(version).u32(pid).str(sessionToken).u32(transports).raw(deviceUuid.data(), 16).raw(driverUuid.data(), 16).u64(drmRenderDev).u64(luid).u32(api);
    w.u32(quint32(modifiers.size()));
    for (quint64 m : modifiers)
        w.u64(m);
    return w.data;
}
bool Hello::decode(const QByteArray &d)
{
    Reader r(d);
    version = r.u16();
    pid = r.u32();
    sessionToken = r.str();
    transports = r.u32();
    r.raw(deviceUuid.data(), 16);
    r.raw(driverUuid.data(), 16);
    drmRenderDev = r.u64();
    luid = r.u64();
    api = r.u32();
    const quint32 n = r.u32();
    if (n > 4096)
        return false;
    modifiers.clear();
    for (quint32 i = 0; i < n && r.ok(); ++i)
        modifiers << r.u64();
    return r.ok();
}

QByteArray HelloAck::encode() const
{
    Writer w;
    w.u16(version).u32(client).u32(transport).raw(deviceUuid.data(), 16).raw(driverUuid.data(), 16).u64(drmRenderDev).u32(maxSurfaces);
    return w.data;
}
bool HelloAck::decode(const QByteArray &d)
{
    Reader r(d);
    version = r.u16();
    client = r.u32();
    transport = r.u32();
    r.raw(deviceUuid.data(), 16);
    r.raw(driverUuid.data(), 16);
    drmRenderDev = r.u64();
    maxSurfaces = r.u32();
    return r.ok();
}

QByteArray ErrorMsg::encode() const
{
    Writer w;
    w.u32(code).str(text);
    return w.data;
}
bool ErrorMsg::decode(const QByteArray &d)
{
    Reader r(d);
    code = r.u32();
    text = r.str();
    return r.ok();
}

QByteArray SurfaceCreate::encode() const
{
    Writer w;
    w.u32(surface).u32(width).u32(height).f32(devicePixelRatio).u32(flags);
    return w.data;
}
bool SurfaceCreate::decode(const QByteArray &d)
{
    Reader r(d);
    surface = r.u32();
    width = r.u32();
    height = r.u32();
    devicePixelRatio = r.f32();
    flags = r.u32();
    return r.ok();
}

QByteArray SurfaceCreated::encode() const
{
    Writer w;
    w.u32(surface).str(token);
    return w.data;
}
bool SurfaceCreated::decode(const QByteArray &d)
{
    Reader r(d);
    surface = r.u32();
    token = r.str();
    return r.ok();
}

QByteArray SurfaceResize::encode() const
{
    Writer w;
    w.u32(width).u32(height).f32(devicePixelRatio);
    return w.data;
}
bool SurfaceResize::decode(const QByteArray &d)
{
    Reader r(d);
    width = r.u32();
    height = r.u32();
    devicePixelRatio = r.f32();
    return r.ok();
}

QByteArray SurfaceBuffers::encode() const
{
    Writer w;
    w.u32(generation).u32(count).u32(vkFormat).u32(drmFourcc).u32(allocWidth).u32(allocHeight);
    for (const Buffer &b : buffers) {
        w.u64(b.allocationSize).u64(b.drmModifier).u32(quint32(b.planes.size()));
        for (const Plane &p : b.planes)
            w.u32(p.offset).u32(p.rowPitch);
    }
    w.u32(imageFlags).u32(imageType).u32(tiling).u32(usage).u32(sharingMode).u32(dedicated).u32(memoryTypeBits);
    return w.data;
}
bool SurfaceBuffers::decode(const QByteArray &d)
{
    Reader r(d);
    generation = r.u32();
    count = r.u32();
    vkFormat = r.u32();
    drmFourcc = r.u32();
    allocWidth = r.u32();
    allocHeight = r.u32();
    if (count > 16)
        return false;
    buffers.clear();
    for (quint32 i = 0; i < count && r.ok(); ++i) {
        Buffer b;
        b.allocationSize = r.u64();
        b.drmModifier = r.u64();
        const quint32 planes = r.u32();
        if (planes > 4)
            return false;
        for (quint32 k = 0; k < planes && r.ok(); ++k) {
            Plane p;
            p.offset = r.u32();
            p.rowPitch = r.u32();
            b.planes << p;
        }
        buffers << b;
    }
    imageFlags = r.u32();
    imageType = r.u32();
    tiling = r.u32();
    usage = r.u32();
    sharingMode = r.u32();
    dedicated = r.u32();
    memoryTypeBits = r.u32();
    return r.ok();
}

QByteArray BuffersAck::encode() const
{
    Writer w;
    w.u32(generation).u32(status);
    return w.data;
}
bool BuffersAck::decode(const QByteArray &d)
{
    Reader r(d);
    generation = r.u32();
    status = r.u32();
    return r.ok();
}

QByteArray FrameRequest::encode() const
{
    Writer w;
    w.u64(seq).u64(targetPresentNs).u64(refreshNs).u64(latchDeadlineNs);
    return w.data;
}
bool FrameRequest::decode(const QByteArray &d)
{
    Reader r(d);
    seq = r.u64();
    targetPresentNs = r.u64();
    refreshNs = r.u64();
    latchDeadlineNs = r.u64();
    return r.ok();
}

QByteArray FrameReady::encode() const
{
    Writer w;
    w.u32(generation).u32(buffer).u32(contentWidth).u32(contentHeight).u64(frameNumber).u64(requestSeq).u64(lastInputSeq).f64(sceneTime).u32(flags)
        .u32(renderCpuUs).u32(gpuUs);
    if (codec) {
        w.u32(codec).u8(keyframe).u32(quint32(packet.size()));
        w.data.append(packet);
        w.u32(encodeUs);
    }
    return w.data;
}
bool FrameReady::decode(const QByteArray &d)
{
    Reader r(d);
    generation = r.u32();
    buffer = r.u32();
    contentWidth = r.u32();
    contentHeight = r.u32();
    frameNumber = r.u64();
    requestSeq = r.u64();
    lastInputSeq = r.u64();
    sceneTime = r.f64();
    flags = r.u32();
    renderCpuUs = r.u32();
    gpuUs = r.u32();
    codec = 0;
    keyframe = 0;
    packet.clear();
    encodeUs = 0;
    if (r.ok() && !r.atEnd()) {
        codec = r.u32();
        keyframe = r.u8();
        packet = r.bytes(r.u32());
        if (!r.atEnd())
            encodeUs = r.u32();
    }
    return r.ok();
}

QByteArray FrameRelease::encode() const
{
    Writer w;
    w.u32(generation).u32(buffer);
    return w.data;
}
bool FrameRelease::decode(const QByteArray &d)
{
    Reader r(d);
    generation = r.u32();
    buffer = r.u32();
    return r.ok();
}

QByteArray GrabRequest::encode() const
{
    Writer w;
    w.u32(requestId).u32(flags);
    if (width && height)
        w.u32(width).u32(height);
    return w.data;
}
bool GrabRequest::decode(const QByteArray &d)
{
    Reader r(d);
    requestId = r.u32();
    flags = r.u32();
    width = height = 0;
    if (r.ok() && !r.atEnd()) {
        width = r.u32();
        height = r.u32();
    }
    return r.ok();
}

QByteArray GrabResult::encode() const
{
    Writer w;
    w.u32(requestId).u32(width).u32(height).u32(stride).u32(status);
    if (inlineCodec) {
        w.u32(inlineCodec).u32(quint32(inlineData.size()));
        w.data.append(inlineData);
    }
    return w.data;
}
bool GrabResult::decode(const QByteArray &d)
{
    Reader r(d);
    requestId = r.u32();
    width = r.u32();
    height = r.u32();
    stride = r.u32();
    status = r.u32();
    inlineCodec = 0;
    inlineData.clear();
    if (r.ok() && !r.atEnd()) {
        inlineCodec = r.u32();
        inlineData = r.bytes(r.u32());
    }
    return r.ok();
}

QByteArray StatusMsg::encode() const
{
    Writer w;
    w.str(text);
    return w.data;
}
bool StatusMsg::decode(const QByteArray &d)
{
    Reader r(d);
    text = r.str();
    return r.ok();
}

QByteArray StatsMsg::encode() const
{
    Writer w;
    w.u32(frames).u32(skipped).f32(renderP50).f32(renderP99).f32(gpuP50).f32(gpuP99);
    return w.data;
}
bool StatsMsg::decode(const QByteArray &d)
{
    Reader r(d);
    frames = r.u32();
    skipped = r.u32();
    renderP50 = r.f32();
    renderP99 = r.f32();
    gpuP50 = r.f32();
    gpuP99 = r.f32();
    return r.ok();
}

QByteArray Input::encode() const
{
    Writer w;
    w.u64(seq).u64(timestampNs).u16(kind).f32(x).f32(y).u32(buttons).u32(button).u32(modifiers).i32(angleDeltaX).i32(angleDeltaY).f32(pixelDeltaX)
        .f32(pixelDeltaY).u32(qtKey).u32(nativeScanCode).u32(nativeVirtualKey).u8(autoRepeat).str(text);
    return w.data;
}
bool Input::decode(const QByteArray &d)
{
    Reader r(d);
    seq = r.u64();
    timestampNs = r.u64();
    kind = r.u16();
    x = r.f32();
    y = r.f32();
    buttons = r.u32();
    button = r.u32();
    modifiers = r.u32();
    angleDeltaX = r.i32();
    angleDeltaY = r.i32();
    pixelDeltaX = r.f32();
    pixelDeltaY = r.f32();
    qtKey = r.u32();
    nativeScanCode = r.u32();
    nativeVirtualKey = r.u32();
    autoRepeat = r.u8();
    text = r.str();
    return r.ok();
}

QByteArray CursorMsg::encode() const
{
    Writer w;
    w.u32(shape);
    return w.data;
}
bool CursorMsg::decode(const QByteArray &d)
{
    Reader r(d);
    shape = r.u32();
    return r.ok();
}

QByteArray PointerWarp::encode() const
{
    Writer w;
    w.f32(x).f32(y);
    return w.data;
}
bool PointerWarp::decode(const QByteArray &d)
{
    Reader r(d);
    x = r.f32();
    y = r.f32();
    return r.ok();
}

QByteArray HubLogin::encode() const
{
    Writer w;
    w.str(user).str(host).u32(port).str(server).str(password);
    return w.data;
}
bool HubLogin::decode(const QByteArray &d)
{
    Reader r(d);
    user = r.str();
    host = r.str();
    port = r.u32();
    server = r.str();
    password = r.str();
    return r.ok();
}

QByteArray HubLoginResult::encode() const
{
    Writer w;
    w.u32(status).str(message);
    return w.data;
}
bool HubLoginResult::decode(const QByteArray &d)
{
    Reader r(d);
    status = r.u32();
    message = r.str();
    return r.ok();
}

quint64 monotonicNs()
{
#ifdef __APPLE__
    // steady_clock's own clock (CLOCK_UPTIME_RAW), as the program clock uses there.
    return quint64(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#else
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return quint64(ts.tv_sec) * 1'000'000'000ull + quint64(ts.tv_nsec);
#endif
}

QString surfaceToken(int instance, quint32 client, quint32 surface)
{
    return QStringLiteral("obcsurf:%1:%2:%3").arg(instance).arg(client).arg(surface);
}

bool parseSurfaceToken(const QString &token, int *instance, quint32 *client, quint32 *surface)
{
    if (!token.startsWith(QLatin1String("obcsurf:")))
        return false;
    const QStringList p = token.mid(8).split(u':');
    if (p.size() != 3)
        return false;
    bool a = false, b = false, c = false;
    const int i = p[0].toInt(&a);
    const quint32 cl = p[1].toUInt(&b), s = p[2].toUInt(&c);
    if (!a || !b || !c)
        return false;
    if (instance)
        *instance = i;
    if (client)
        *client = cl;
    if (surface)
        *surface = s;
    return true;
}

QString defaultSocketPath(int instance)
{
    QString dir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (dir.isEmpty())
        dir = QDir::tempPath();
    return dir + QStringLiteral("/obc/renderer-%1.view").arg(instance);
}

} // namespace obc::viewchannel
