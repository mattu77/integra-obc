// Little-endian byte reader/writer shared by the codec readers and writers
// (all integers in specs/format/ are little-endian).
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QStringDecoder>

#include <cstring>

namespace obc::codec {

// Bounds-checked reader over a byte range. A read past the end sets !ok() and
// returns 0 / empty; callers check ok() once after a group of reads.
class ByteReader
{
public:
    ByteReader() = default;
    explicit ByteReader(QByteArrayView data, qsizetype pos = 0) : m_data(data), m_pos(pos) {}

    bool ok() const { return m_ok; }
    void fail() { m_ok = false; }
    qsizetype pos() const { return m_pos; }
    void seek(qsizetype p)
    {
        if (p < 0 || p > m_data.size())
            m_ok = false;
        else
            m_pos = p;
    }
    qsizetype size() const { return m_data.size(); }
    qsizetype remaining() const { return m_data.size() - m_pos; }
    bool has(qsizetype n) const { return n >= 0 && n <= remaining(); }
    QByteArrayView data() const { return m_data; }

    quint8 u8() { return quint8(take<quint8>()); }
    quint16 u16() { return take<quint16>(); }
    quint32 u32() { return take<quint32>(); }
    quint64 u64() { return take<quint64>(); }
    qint64 i64() { return qint64(take<quint64>()); }
    QByteArrayView bytes(qsizetype n)
    {
        if (!has(n)) {
            m_ok = false;
            m_pos = m_data.size();
            return {};
        }
        QByteArrayView v = m_data.sliced(m_pos, n);
        m_pos += n;
        return v;
    }
    // u16 byte length + bytes (via-archive.md §4, element-stream.md §6.1).
    QByteArray string16() { return bytes(u16()).toByteArray(); }
    // u32 length + bytes (vdb attribute values, vdb-container.md §4.1).
    QByteArray string32() { return bytes(u32()).toByteArray(); }

private:
    template<typename T> T take()
    {
        if (!has(qsizetype(sizeof(T)))) {
            m_ok = false;
            m_pos = m_data.size();
            return 0;
        }
        T v = 0;
        for (size_t i = 0; i < sizeof(T); ++i)
            v |= T(T(quint8(m_data[m_pos + qsizetype(i)])) << (8 * i));
        m_pos += qsizetype(sizeof(T));
        return v;
    }

    QByteArrayView m_data;
    qsizetype m_pos = 0;
    bool m_ok = true;
};

class ByteWriter
{
public:
    void u8(quint8 v) { m_buf.append(char(v)); }
    void u16(quint16 v) { put(v); }
    void u32(quint32 v) { put(v); }
    void u64(quint64 v) { put(v); }
    void i64(qint64 v) { put(quint64(v)); }
    void bytes(QByteArrayView b) { m_buf.append(b); }
    void zeros(qsizetype n) { m_buf.append(n, '\0'); }
    void string16(QByteArrayView s)
    {
        u16(quint16(s.size()));
        bytes(s);
    }
    void string32(QByteArrayView s)
    {
        u32(quint32(s.size()));
        bytes(s);
    }
    void patchU32(qsizetype at, quint32 v) { patch(at, v); }
    void patchU64(qsizetype at, quint64 v) { patch(at, v); }
    qsizetype size() const { return m_buf.size(); }
    QByteArray &buffer() { return m_buf; }
    const QByteArray &data() const { return m_buf; }

private:
    template<typename T> void put(T v)
    {
        char b[sizeof(T)];
        for (size_t i = 0; i < sizeof(T); ++i)
            b[i] = char((v >> (8 * i)) & 0xff);
        m_buf.append(b, qsizetype(sizeof(T)));
    }
    template<typename T> void patch(qsizetype at, T v)
    {
        for (size_t i = 0; i < sizeof(T); ++i)
            m_buf[at + qsizetype(i)] = char((v >> (8 * i)) & 0xff);
    }

    QByteArray m_buf;
};

inline quint16 readU16(const char *p) { return quint16(quint8(p[0]) | quint8(p[1]) << 8); }
inline quint32 readU32(const char *p)
{
    return quint32(quint8(p[0])) | quint32(quint8(p[1])) << 8 | quint32(quint8(p[2])) << 16 | quint32(quint8(p[3])) << 24;
}
inline quint64 readU64(const char *p) { return quint64(readU32(p)) | quint64(readU32(p + 4)) << 32; }
inline void writeU32(char *p, quint32 v)
{
    for (int i = 0; i < 4; ++i)
        p[i] = char((v >> (8 * i)) & 0xff);
}
inline void writeU64(char *p, quint64 v)
{
    writeU32(p, quint32(v));
    writeU32(p + 4, quint32(v >> 32));
}

inline QByteArray u32Bytes(quint32 v)
{
    QByteArray b(4, '\0');
    writeU32(b.data(), v);
    return b;
}
inline QByteArray f32Bytes(float f)
{
    quint32 u;
    std::memcpy(&u, &f, 4);
    return u32Bytes(u);
}
inline float f32At(QByteArrayView b, qsizetype at = 0)
{
    if (b.size() < at + 4)
        return 0.f;
    const quint32 u = readU32(b.data() + at);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
inline double f64At(QByteArrayView b, qsizetype at = 0)
{
    if (b.size() < at + 8)
        return 0.;
    const quint64 u = readU64(b.data() + at);
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}
inline QByteArray f64Bytes(double d)
{
    quint64 u;
    std::memcpy(&u, &d, 8);
    QByteArray b(8, '\0');
    writeU64(b.data(), u);
    return b;
}

// Names and strings are UTF-8 in 5.x files and Latin-1 in older ones
// (S§2, AR§4): decode as UTF-8 when that is valid, else as Latin-1.
inline QString textFromBytes(QByteArrayView b)
{
    QStringDecoder dec(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString s = dec.decode(b);
    return dec.hasError() ? QString::fromLatin1(b) : s;
}

} // namespace obc::codec
