// CDR (Common Data Representation) reader/writer, GIOP 1.2 subset.
// Spec: specs/protocol/gh-corba.md §2.4. Alignment is relative to `base`
// (the first byte of the GIOP message, or of an encapsulation).
#pragma once

#include "GhUuid.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace obc::gh {

// Names and other strings are opaque bytes on the hub (gh-corba-write.md
// §10): OBC sends UTF-8 and decodes UTF-8, falling back to Latin-1 for invalid
// sequences (older content). Used by the operation letter 'S' and the record
// parsers; the GIOP/IOR layer keeps ISO-8859-1 (writeString/readString).
QByteArray hubBytes(const QString &text);
QString hubText(const QByteArray &bytes);

class CdrWriter
{
public:
    explicit CdrWriter(bool littleEndian = true) : m_le(littleEndian) {}

    void align(int n);
    void writeU8(quint8 v);
    void writeBool(bool v) { writeU8(v ? 1 : 0); }
    void writeU16(quint16 v);
    void writeI16(qint16 v) { writeU16(quint16(v)); }
    void writeU32(quint32 v);
    void writeI32(qint32 v) { writeU32(quint32(v)); }
    void writeU64(quint64 v);
    // u32 length incl. NUL, ISO-8859-1 bytes, NUL.
    void writeString(const QString &s);
    void writeStringBytes(const QByteArray &latin1);
    void writeRaw(const QByteArray &bytes);  // no alignment
    void writeOctetSeq(const QByteArray &bytes);
    void writeUuid(const GhUuid &u) { writeRaw(u.wire()); }
    // Writes `sub` as sequence<octet>, keeping its padding mask.
    void writeEncapsulation(const CdrWriter &sub);
    // Appends `sub` verbatim (no length), keeping its padding mask.
    void append(const CdrWriter &sub);

    void patchU32(int offset, quint32 v);

    int size() const { return int(m_buf.size()); }
    const QByteArray &data() const { return m_buf; }
    // One entry per byte: true where the byte is alignment padding.
    const QVector<bool> &paddingMask() const { return m_pad; }
    bool littleEndian() const { return m_le; }

private:
    void put(const void *p, int n, bool padding = false);
    template<typename T> void putInt(T v);

    QByteArray m_buf;
    QVector<bool> m_pad;
    bool m_le = true;
};

class CdrReader
{
public:
    CdrReader() = default;
    // `pos` is the read position, `base` the alignment origin (both offsets into data).
    CdrReader(const QByteArray &data, int pos, int base, bool littleEndian)
        : m_data(data), m_pos(pos), m_base(base), m_le(littleEndian) {}

    bool ok() const { return m_ok; }
    bool atEnd() const { return m_pos >= m_data.size(); }
    int pos() const { return m_pos; }
    int remaining() const { return int(m_data.size()) - m_pos; }
    bool littleEndian() const { return m_le; }
    const QByteArray &data() const { return m_data; }
    void fail() { m_ok = false; }

    void align(int n);
    quint8 readU8();
    bool readBool() { return readU8() != 0; }
    quint16 readU16();
    qint16 readI16() { return qint16(readU16()); }
    quint32 readU32();
    qint32 readI32() { return qint32(readU32()); }
    quint64 readU64();
    QString readString();
    QByteArray readStringBytes(); // without the NUL
    QByteArray readRaw(int n);
    QByteArray readOctetSeq();
    GhUuid readUuid() { return GhUuid::fromWire(readRaw(16)); }
    // Reads a sequence<octet> and returns a reader positioned after the byte-order
    // flag of that encapsulation (alignment restarts at its first byte).
    CdrReader readEncapsulation();

private:
    bool need(int n);
    template<typename T> T getInt();

    QByteArray m_data;
    int m_pos = 0;
    int m_base = 0;
    bool m_le = true;
    bool m_ok = true;
};

// Packed little-endian reader for the hub's record blobs (§7.5–7.10, §8): no
// alignment, explicit bounds checks.
class BlobReader
{
public:
    explicit BlobReader(const QByteArray &b, int pos = 0) : m_b(b), m_pos(pos) {}
    bool ok() const { return m_ok; }
    bool atEnd() const { return m_pos >= m_b.size(); }
    int pos() const { return m_pos; }
    void seek(int p) { m_pos = p; }
    int remaining() const { return int(m_b.size()) - m_pos; }
    quint8 u8();
    quint16 u16();
    quint32 u32();
    quint64 u64();
    QByteArray raw(int n);
    GhUuid uuid() { return GhUuid::fromWire(raw(16)); }
    // u32 length + bytes (no NUL), decoded with hubText().
    QString lstring();
    void skip(int n) { raw(n); }

private:
    QByteArray m_b;
    int m_pos = 0;
    bool m_ok = true;
};

} // namespace obc::gh
