// 16-byte asset/folder id in wire order (vdb-container.md §1). Kept separate
// from gh::GhUuid so that the codec library does not depend on the network
// code; the byte layout and the text forms are the same.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QHashFunctions>
#include <QString>

#include <array>

namespace obc::codec {

class AssetId
{
public:
    AssetId() { m_b.fill(0); }
    static AssetId fromWire(QByteArrayView bytes16); // null unless 16 bytes
    // "8-4-4-16" engine form (with or without <>), 32 hex digits in wire order,
    // or the 8-4-4-4-12 Windows form; any case.
    static AssetId parse(const QString &text, bool *ok = nullptr);
    static AssetId createRandom();

    QByteArray wire() const { return QByteArray(reinterpret_cast<const char *>(m_b.data()), 16); }
    bool isNull() const;
    QString toEngineString(bool brackets = false) const; // "02EEB383-B332-A14F-8C9F875B47EE04A8"
    QString toHex() const;                               // lower-case wire hex (test vectors)
    QString toFileName() const { return toHex().toUpper(); } // store blob name (V§1)

    friend bool operator==(const AssetId &a, const AssetId &b) { return a.m_b == b.m_b; }
    friend bool operator!=(const AssetId &a, const AssetId &b) { return a.m_b != b.m_b; }
    friend bool operator<(const AssetId &a, const AssetId &b) { return a.m_b < b.m_b; }

private:
    std::array<unsigned char, 16> m_b;
};

inline size_t qHash(const AssetId &u, size_t seed = 0)
{
    const QByteArray w = u.wire();
    return qHashBits(w.constData(), 16, seed);
}

} // namespace obc::codec
