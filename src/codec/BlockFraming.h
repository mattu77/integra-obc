// Block framing of asset units (vdb-container.md §5.1, cited V§5.1) and the
// 64-bit check value made of two CRC-32 values (V§7, via-archive.md §3.3).
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QString>

namespace obc::codec {

struct FrameBlock {
    quint32 blockLen = 0; // including the 8-byte block header
    quint32 rawLen = 0;
    bool stored = false; // blockLen - 8 == rawLen
    qsizetype offset = 0; // in the framed unit
};

struct UnframeResult {
    bool ok = false;
    QString error;
    QByteArray raw;
    QList<FrameBlock> blocks;
};

class BlockFraming
{
public:
    static constexpr int MaxRawPerBlock = 51192; // V§5.1
    static constexpr int FragmentSize = 51200;   // V§4.2

    static UnframeResult unframe(QByteArrayView framed);
    // Frames `raw` into blocks of at most maxRaw decoded bytes; each block is
    // zlib-compressed (level 1, like the original writer) unless that does not
    // make it smaller, then it is stored. Not byte-identical to the original
    // writer's output (V§5.1): keep original framed bytes for unchanged units.
    static QByteArray frame(QByteArrayView raw, int maxRaw = MaxRawPerBlock, int level = 1);
    // Frames as the original writes icon units (V§5.1): three stored blocks,
    // the 6 open-token bytes, the body, the 6 close-token bytes.
    static QByteArray frameStoredPieces(const QList<QByteArrayView> &pieces);
};

// lo/hi pair of zlib CRC-32 values; step() consumes one chunk (V§7):
//   lo = crc32(chunk, lo); hi = crc32(chunk[1:], hi); hi = crc32(chunk[0:1], hi)
class CheckValue
{
public:
    void step(QByteArrayView chunk);
    // Steps over `data` in pieces of `pieceSize` bytes (last piece shorter).
    void stepPieces(QByteArrayView data, qsizetype pieceSize);
    quint32 lo() const { return m_lo; }
    quint32 hi() const { return m_hi; }
    // The 8 stored bytes: blob header 0x174 = lo, hi; archives = hi, lo.
    QByteArray loHiBytes() const;
    QByteArray hiLoBytes() const;
    friend bool operator==(const CheckValue &a, const CheckValue &b) { return a.m_lo == b.m_lo && a.m_hi == b.m_hi; }

private:
    quint32 m_lo = 0;
    quint32 m_hi = 0;
};

// Feeds a stream of arbitrary byte ranges into a CheckValue in fixed-size
// pieces (the archive header checksum steps over 1024-byte pieces, §3.3).
class PieceChecker
{
public:
    explicit PieceChecker(qsizetype pieceSize) : m_piece(pieceSize) {}
    void feed(QByteArrayView data);
    CheckValue finish();

private:
    qsizetype m_piece;
    QByteArray m_pending;
    CheckValue m_cv;
};

} // namespace obc::codec
