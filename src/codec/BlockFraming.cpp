#include "BlockFraming.h"

#include "Bytes.h"

#include <zlib.h>

namespace obc::codec {

UnframeResult BlockFraming::unframe(QByteArrayView framed)
{
    UnframeResult r;
    const char *d = framed.data();
    const qsizetype n = framed.size();
    qsizetype pos = 0;
    qsizetype total = 0;
    // First pass: block table and the decoded size.
    while (pos < n) {
        if (n - pos < 8) {
            r.error = QStringLiteral("truncated block header at %1").arg(pos);
            return r;
        }
        FrameBlock b;
        b.offset = pos;
        b.blockLen = readU32(d + pos);
        b.rawLen = readU32(d + pos + 4);
        if (b.blockLen < 8 || qsizetype(b.blockLen) > n - pos) {
            r.error = QStringLiteral("bad block length %1 at %2").arg(b.blockLen).arg(pos);
            return r;
        }
        b.stored = b.blockLen - 8 == b.rawLen;
        total += b.rawLen;
        r.blocks.append(b);
        pos += b.blockLen;
    }
    r.raw.resize(total);
    char *out = r.raw.data();
    for (const FrameBlock &b : std::as_const(r.blocks)) {
        const char *src = d + b.offset + 8;
        if (b.stored) {
            std::memcpy(out, src, b.rawLen);
        } else {
            uLongf destLen = b.rawLen;
            uLong srcLen = b.blockLen - 8;
            const int rc = uncompress2(reinterpret_cast<Bytef *>(out), &destLen, reinterpret_cast<const Bytef *>(src), &srcLen);
            if (rc != Z_OK || destLen != b.rawLen) {
                r.error = QStringLiteral("zlib block at %1 failed (rc %2, %3 of %4 bytes)")
                              .arg(b.offset)
                              .arg(rc)
                              .arg(destLen)
                              .arg(b.rawLen);
                return r;
            }
        }
        out += b.rawLen;
    }
    r.ok = true;
    return r;
}

QByteArray BlockFraming::frame(QByteArrayView raw, int maxRaw, int level)
{
    QByteArray out;
    if (raw.isEmpty())
        return out; // an empty unit has no blocks (V§4.2)
    qsizetype pos = 0;
    QByteArray buf;
    do {
        const qsizetype len = std::min<qsizetype>(maxRaw, raw.size() - pos);
        const char *src = raw.data() + pos;
        uLongf cap = compressBound(uLong(len));
        buf.resize(qsizetype(cap));
        const int rc = compress2(reinterpret_cast<Bytef *>(buf.data()), &cap, reinterpret_cast<const Bytef *>(src), uLong(len), level);
        const bool useZlib = rc == Z_OK && qsizetype(cap) < len;
        const qsizetype body = useZlib ? qsizetype(cap) : len;
        char hdr[8];
        writeU32(hdr, quint32(body + 8));
        writeU32(hdr + 4, quint32(len));
        out.append(hdr, 8);
        out.append(useZlib ? buf.constData() : src, body);
        pos += len;
    } while (pos < raw.size());
    return out;
}

QByteArray BlockFraming::frameStoredPieces(const QList<QByteArrayView> &pieces)
{
    QByteArray out;
    for (QByteArrayView p : pieces) {
        char hdr[8];
        writeU32(hdr, quint32(p.size() + 8));
        writeU32(hdr + 4, quint32(p.size()));
        out.append(hdr, 8);
        out.append(p);
    }
    return out;
}

// --- CheckValue ----------------------------------------------------------------

void CheckValue::step(QByteArrayView chunk)
{
    if (chunk.isEmpty())
        return;
    const auto *p = reinterpret_cast<const Bytef *>(chunk.data());
    m_lo = quint32(crc32_z(m_lo, p, z_size_t(chunk.size())));
    m_hi = quint32(crc32_z(m_hi, p + 1, z_size_t(chunk.size() - 1)));
    m_hi = quint32(crc32_z(m_hi, p, 1));
}

void CheckValue::stepPieces(QByteArrayView data, qsizetype pieceSize)
{
    for (qsizetype pos = 0; pos < data.size(); pos += pieceSize)
        step(data.sliced(pos, std::min(pieceSize, data.size() - pos)));
}

QByteArray CheckValue::loHiBytes() const
{
    QByteArray b(8, '\0');
    writeU32(b.data(), m_lo);
    writeU32(b.data() + 4, m_hi);
    return b;
}

QByteArray CheckValue::hiLoBytes() const
{
    QByteArray b(8, '\0');
    writeU32(b.data(), m_hi);
    writeU32(b.data() + 4, m_lo);
    return b;
}

void PieceChecker::feed(QByteArrayView data)
{
    if (!m_pending.isEmpty()) {
        const qsizetype need = m_piece - m_pending.size();
        if (data.size() < need) {
            m_pending.append(data);
            return;
        }
        m_pending.append(data.first(need));
        m_cv.step(m_pending);
        m_pending.clear();
        data = data.sliced(need);
    }
    const qsizetype whole = data.size() - data.size() % m_piece;
    m_cv.stepPieces(data.first(whole), m_piece);
    m_pending.append(data.sliced(whole));
}

CheckValue PieceChecker::finish()
{
    if (!m_pending.isEmpty())
        m_cv.step(m_pending);
    m_pending.clear();
    return m_cv;
}

} // namespace obc::codec
