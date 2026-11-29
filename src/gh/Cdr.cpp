#include "Cdr.h"

#include <QStringDecoder>
#include <QtEndian>

#include <cstring>

namespace obc::gh {

QByteArray hubBytes(const QString &text)
{
    return text.toUtf8();
}

QString hubText(const QByteArray &bytes)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(bytes);
    return utf8.hasError() ? QString::fromLatin1(bytes) : s;
}

// --- writer -------------------------------------------------------------

void CdrWriter::put(const void *p, int n, bool padding)
{
    m_buf.append(static_cast<const char *>(p), n);
    m_pad.insert(m_pad.size(), n, padding);
}

template<typename T> void CdrWriter::putInt(T v)
{
    align(int(sizeof(T)));
    T w = m_le ? qToLittleEndian(v) : qToBigEndian(v);
    put(&w, sizeof(T));
}

void CdrWriter::align(int n)
{
    const int pad = (n - size() % n) % n;
    static const char zeros[8] = {};
    if (pad)
        put(zeros, pad, true);
}

void CdrWriter::writeU8(quint8 v) { put(&v, 1); }
void CdrWriter::writeU16(quint16 v) { putInt(v); }
void CdrWriter::writeU32(quint32 v) { putInt(v); }
void CdrWriter::writeU64(quint64 v) { putInt(v); }

void CdrWriter::writeStringBytes(const QByteArray &latin1)
{
    writeU32(quint32(latin1.size() + 1));
    put(latin1.constData(), int(latin1.size()));
    const char nul = 0;
    put(&nul, 1);
}

void CdrWriter::writeString(const QString &s)
{
    writeStringBytes(s.toLatin1());
}

void CdrWriter::writeRaw(const QByteArray &bytes)
{
    put(bytes.constData(), int(bytes.size()));
}

void CdrWriter::writeOctetSeq(const QByteArray &bytes)
{
    writeU32(quint32(bytes.size()));
    writeRaw(bytes);
}

void CdrWriter::writeEncapsulation(const CdrWriter &sub)
{
    writeU32(quint32(sub.size()));
    const int at = size();
    writeRaw(sub.data());
    for (int i = 0; i < sub.size(); ++i)
        m_pad[at + i] = sub.paddingMask()[i];
}

void CdrWriter::append(const CdrWriter &sub)
{
    const int at = size();
    writeRaw(sub.data());
    for (int i = 0; i < sub.size(); ++i)
        m_pad[at + i] = sub.paddingMask()[i];
}

void CdrWriter::patchU32(int offset, quint32 v)
{
    if (offset < 0 || offset + 4 > size())
        return;
    const quint32 w = m_le ? qToLittleEndian(v) : qToBigEndian(v);
    std::memcpy(m_buf.data() + offset, &w, 4);
}

// --- reader -------------------------------------------------------------

bool CdrReader::need(int n)
{
    if (!m_ok || n < 0 || m_pos + n > m_data.size()) {
        m_ok = false;
        return false;
    }
    return true;
}

void CdrReader::align(int n)
{
    const int rel = m_pos - m_base;
    const int pad = (n - rel % n) % n;
    if (pad == 0)
        return;
    // Padding at the very end of a message (e.g. before an absent value) is
    // tolerated; a value read afterwards will fail on its own.
    m_pos = qMin(m_pos + pad, int(m_data.size()) + pad);
}

template<typename T> T CdrReader::getInt()
{
    align(int(sizeof(T)));
    if (!need(int(sizeof(T))))
        return 0;
    T v;
    std::memcpy(&v, m_data.constData() + m_pos, sizeof(T));
    m_pos += int(sizeof(T));
    return m_le ? qFromLittleEndian(v) : qFromBigEndian(v);
}

quint8 CdrReader::readU8()
{
    if (!need(1))
        return 0;
    return quint8(m_data[m_pos++]);
}

quint16 CdrReader::readU16() { return getInt<quint16>(); }
quint32 CdrReader::readU32() { return getInt<quint32>(); }
quint64 CdrReader::readU64() { return getInt<quint64>(); }

QByteArray CdrReader::readRaw(int n)
{
    if (!need(n))
        return {};
    QByteArray r = m_data.mid(m_pos, n);
    m_pos += n;
    return r;
}

QByteArray CdrReader::readStringBytes()
{
    const quint32 len = readU32();
    if (!m_ok)
        return {};
    if (len == 0)
        return {}; // not strictly legal CDR, tolerated
    if (len > quint32(remaining())) {
        m_ok = false;
        return {};
    }
    QByteArray r = readRaw(int(len));
    if (r.endsWith('\0'))
        r.chop(1);
    return r;
}

QString CdrReader::readString()
{
    return QString::fromLatin1(readStringBytes());
}

QByteArray CdrReader::readOctetSeq()
{
    const quint32 n = readU32();
    if (!m_ok || n > quint32(remaining())) {
        m_ok = false;
        return {};
    }
    return readRaw(int(n));
}

CdrReader CdrReader::readEncapsulation()
{
    const QByteArray enc = readOctetSeq();
    if (!m_ok || enc.isEmpty()) {
        CdrReader r(enc, 0, 0, true);
        r.m_ok = false;
        return r;
    }
    CdrReader r(enc, 1, 0, (enc[0] & 1) != 0);
    return r;
}

// --- blob reader ----------------------------------------------------------

QByteArray BlobReader::raw(int n)
{
    if (!m_ok || n < 0 || m_pos + n > m_b.size()) {
        m_ok = false;
        return {};
    }
    QByteArray r = m_b.mid(m_pos, n);
    m_pos += n;
    return r;
}

quint8 BlobReader::u8()
{
    const QByteArray r = raw(1);
    return r.isEmpty() ? 0 : quint8(r[0]);
}

quint16 BlobReader::u16()
{
    const QByteArray r = raw(2);
    return r.size() == 2 ? qFromLittleEndian<quint16>(r.constData()) : 0;
}

quint32 BlobReader::u32()
{
    const QByteArray r = raw(4);
    return r.size() == 4 ? qFromLittleEndian<quint32>(r.constData()) : 0;
}

quint64 BlobReader::u64()
{
    const QByteArray r = raw(8);
    return r.size() == 8 ? qFromLittleEndian<quint64>(r.constData()) : 0;
}

QString BlobReader::lstring()
{
    const quint32 n = u32();
    if (!m_ok || n > quint32(remaining())) {
        m_ok = false;
        return {};
    }
    return hubText(raw(int(n)));
}

} // namespace obc::gh
