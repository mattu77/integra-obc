#include "Giop.h"

#include <QtEndian>

namespace obc::gh {

// --- IOR --------------------------------------------------------------------

QList<IiopProfile> Ior::iiopProfiles() const
{
    QList<IiopProfile> r;
    for (const IorProfile &p : profiles)
        if (p.isIiop)
            r.append(p.iiop);
    return r;
}

QByteArray encodeIiopProfile(const IiopProfile &p)
{
    CdrWriter w;
    w.writeU8(1); // little endian
    w.writeU8(p.major);
    w.writeU8(p.minor);
    w.writeString(p.host);
    w.writeU16(p.port);
    w.writeOctetSeq(p.objectKey);
    if (p.minor >= 1) {
        w.writeU32(quint32(p.components.size()));
        for (const TaggedComponent &c : p.components) {
            w.writeU32(c.tag);
            w.writeOctetSeq(c.data);
        }
    }
    return w.data();
}

IiopProfile decodeIiopProfile(const QByteArray &data, bool *ok)
{
    IiopProfile p;
    if (data.isEmpty()) {
        if (ok)
            *ok = false;
        return p;
    }
    CdrReader r(data, 1, 0, (data[0] & 1) != 0);
    p.major = r.readU8();
    p.minor = r.readU8();
    p.host = r.readString();
    p.port = r.readU16();
    p.objectKey = r.readOctetSeq();
    if (p.minor >= 1 && r.ok() && !r.atEnd()) {
        const quint32 n = r.readU32();
        for (quint32 i = 0; i < n && r.ok() && i < 64; ++i) {
            TaggedComponent c;
            c.tag = r.readU32();
            c.data = r.readOctetSeq();
            p.components.append(c);
        }
    }
    if (ok)
        *ok = r.ok();
    return p;
}

void Ior::encode(CdrWriter &w) const
{
    w.writeString(typeId);
    w.writeU32(quint32(profiles.size()));
    for (const IorProfile &p : profiles) {
        w.writeU32(p.tag);
        if (p.isIiop && p.raw.isEmpty()) {
            w.writeOctetSeq(encodeIiopProfile(p.iiop));
        } else {
            w.writeOctetSeq(p.raw);
        }
    }
}

Ior Ior::decode(CdrReader &r)
{
    Ior ior;
    ior.typeId = r.readString();
    const quint32 n = r.readU32();
    for (quint32 i = 0; i < n && r.ok() && i < 32; ++i) {
        IorProfile p;
        p.tag = r.readU32();
        p.raw = r.readOctetSeq();
        if (p.tag == 0) {
            bool ok = false;
            p.iiop = decodeIiopProfile(p.raw, &ok);
            p.isIiop = ok;
        }
        ior.profiles.append(p);
    }
    return ior;
}

TaggedComponent orbTypeComponent()
{
    CdrWriter w;
    w.writeU8(1);
    w.writeU32(0x54414f00u); // TAO's ORB type id, as in the hub's IORs
    return {0, w.data()};
}

TaggedComponent codeSetsComponent()
{
    CdrWriter w;
    w.writeU8(1);
    w.writeU32(0x00010001u); // char native: ISO-8859-1
    w.writeU32(1);
    w.writeU32(0x05010001u); // conversion: UTF-8
    w.writeU32(0x00010109u); // wchar native: UTF-16
    w.writeU32(0);
    return {1, w.data()};
}

Ior Ior::make(const QString &typeId, const QStringList &hosts, quint16 port, const QByteArray &objectKey)
{
    Ior ior;
    ior.typeId = typeId;
    for (const QString &h : hosts) {
        IorProfile p;
        p.tag = 0;
        p.isIiop = true;
        p.iiop.host = h;
        p.iiop.port = port;
        p.iiop.objectKey = objectKey;
        p.iiop.components = {orbTypeComponent(), codeSetsComponent()};
        p.raw = encodeIiopProfile(p.iiop);
        ior.profiles.append(p);
    }
    return ior;
}

// --- service contexts -------------------------------------------------------

ServiceContext makeBiDirContext(const QList<ListenPoint> &points)
{
    CdrWriter w;
    w.writeU8(1);
    w.writeU32(quint32(points.size()));
    for (const ListenPoint &lp : points) {
        w.writeString(lp.host);
        w.writeU16(lp.port);
    }
    return {kCtxBiDirIiop, w.data()};
}

ServiceContext makeCodeSetsContext()
{
    CdrWriter w;
    w.writeU8(1);
    w.writeU32(0x00010001u); // TCS-C ISO-8859-1
    w.writeU32(0x00010109u); // TCS-W UTF-16
    return {kCtxCodeSets, w.data()};
}

QList<ListenPoint> parseBiDirContext(const QByteArray &data, bool *ok)
{
    QList<ListenPoint> r;
    if (data.isEmpty()) {
        if (ok)
            *ok = false;
        return r;
    }
    CdrReader rd(data, 1, 0, (data[0] & 1) != 0);
    const quint32 n = rd.readU32();
    for (quint32 i = 0; i < n && rd.ok() && i < 64; ++i) {
        ListenPoint lp;
        lp.host = rd.readString();
        lp.port = rd.readU16();
        r.append(lp);
    }
    if (ok)
        *ok = rd.ok();
    return r;
}

// --- messages ---------------------------------------------------------------

qint64 giopFrameSize(const QByteArray &buf)
{
    if (buf.size() < kGiopHeaderSize)
        return 0;
    if (!buf.startsWith("GIOP"))
        return -1;
    const bool le = (buf[6] & 1) != 0;
    const quint32 sz = le ? qFromLittleEndian<quint32>(buf.constData() + 8) : qFromBigEndian<quint32>(buf.constData() + 8);
    if (sz > kMaxGiopMessage)
        return -1;
    return qint64(kGiopHeaderSize) + sz;
}

GiopMessage parseGiop(const QByteArray &bytes)
{
    GiopMessage m;
    m.bytes = bytes;
    if (bytes.size() < kGiopHeaderSize || !bytes.startsWith("GIOP")) {
        m.error = QStringLiteral("not a GIOP message");
        return m;
    }
    m.major = quint8(bytes[4]);
    m.minor = quint8(bytes[5]);
    m.flags = quint8(bytes[6]);
    m.type = GiopMsgType(quint8(bytes[7]));
    m.littleEndian = (m.flags & 1) != 0;
    if (m.major != 1 || m.minor < 2) {
        m.error = QStringLiteral("unsupported GIOP version %1.%2").arg(m.major).arg(m.minor);
        return m;
    }
    const qint64 frame = giopFrameSize(bytes);
    if (frame != bytes.size()) {
        m.error = QStringLiteral("size mismatch");
        return m;
    }
    CdrReader r(bytes, kGiopHeaderSize, 0, m.littleEndian);
    auto readContexts = [&] {
        const quint32 n = r.readU32();
        for (quint32 i = 0; i < n && r.ok() && i < 64; ++i) {
            ServiceContext c;
            c.id = r.readU32();
            c.data = r.readOctetSeq();
            m.contexts.append(c);
        }
    };
    switch (m.type) {
    case GiopMsgType::Request: {
        m.requestId = r.readU32();
        m.responseFlags = r.readU8();
        r.readRaw(3);
        const quint16 disposition = r.readU16();
        if (disposition != 0) {
            m.error = QStringLiteral("unsupported target address disposition %1").arg(disposition);
            return m;
        }
        m.objectKey = r.readOctetSeq();
        m.operation = r.readString();
        readContexts();
        break;
    }
    case GiopMsgType::Reply:
        m.requestId = r.readU32();
        m.replyStatus = r.readU32();
        readContexts();
        break;
    case GiopMsgType::LocateRequest:
        // GIOP 1.2: request id + TargetAddress (KeyAddr only).
        m.requestId = r.readU32();
        if (r.readU16() == 0)
            m.objectKey = r.readOctetSeq();
        break;
    case GiopMsgType::LocateReply:
    case GiopMsgType::CancelRequest:
    case GiopMsgType::Fragment:
        m.requestId = r.readU32();
        break;
    case GiopMsgType::CloseConnection:
    case GiopMsgType::MessageError:
        break;
    }
    if (!r.ok()) {
        m.error = QStringLiteral("truncated header");
        return m;
    }
    // GIOP 1.2: the body (if any) starts at the next multiple of 8.
    int off = r.pos();
    if (off < bytes.size())
        off = (off + 7) & ~7;
    m.bodyOffset = qMin(off, int(bytes.size()));
    m.valid = true;
    return m;
}

namespace {

void appendBody(CdrWriter &w, const BodyWriter &body)
{
    if (!body)
        return;
    CdrWriter b(w.littleEndian());
    body(b);
    if (b.size() == 0)
        return;
    w.align(8);
    // Body alignment is relative to the message start; the body starts at a
    // multiple of 8, so encoding it from 0 is equivalent.
    w.append(b);
}

void writeHeader(CdrWriter &w, GiopMsgType type)
{
    w.writeRaw("GIOP");
    w.writeU8(1);
    w.writeU8(2);
    w.writeU8(w.littleEndian() ? 1 : 0);
    w.writeU8(quint8(type));
    w.writeU32(0); // size, patched later
}

void writeContexts(CdrWriter &w, const QList<ServiceContext> &contexts)
{
    w.writeU32(quint32(contexts.size()));
    for (const ServiceContext &c : contexts) {
        w.writeU32(c.id);
        w.writeOctetSeq(c.data);
    }
}

EncodedMessage finish(CdrWriter &w)
{
    w.patchU32(8, quint32(w.size() - kGiopHeaderSize));
    return {w.data(), w.paddingMask()};
}

} // namespace

EncodedMessage encodeRequestFlags(quint32 requestId, quint8 responseFlags, const QByteArray &objectKey,
                                  const QString &operation, const QList<ServiceContext> &contexts,
                                  const BodyWriter &body)
{
    CdrWriter w;
    writeHeader(w, GiopMsgType::Request);
    w.writeU32(requestId);
    w.writeU8(responseFlags);
    w.writeRaw(QByteArray(3, '\0'));
    w.writeU16(0); // KeyAddr
    w.writeOctetSeq(objectKey);
    w.writeString(operation);
    writeContexts(w, contexts);
    appendBody(w, body);
    return finish(w);
}

EncodedMessage encodeRequest(quint32 requestId, bool responseExpected, const QByteArray &objectKey,
                             const QString &operation, const QList<ServiceContext> &contexts,
                             const BodyWriter &body)
{
    return encodeRequestFlags(requestId, responseExpected ? 3 : 0, objectKey, operation, contexts, body);
}

EncodedMessage encodeReply(quint32 requestId, quint32 status, const QList<ServiceContext> &contexts,
                           const BodyWriter &body)
{
    CdrWriter w;
    writeHeader(w, GiopMsgType::Reply);
    w.writeU32(requestId);
    w.writeU32(status);
    writeContexts(w, contexts);
    appendBody(w, body);
    return finish(w);
}

} // namespace obc::gh
