// 16-byte object id used by the asset server (spec gh-corba.md §7.1).
#pragma once

#include <QByteArray>
#include <QHashFunctions>
#include <QMetaType>
#include <QString>

#include <array>

namespace obc::gh {

class GhUuid
{
public:
    GhUuid() { m_b.fill(0); }
    // From the 16 wire bytes; anything else gives the null id.
    static GhUuid fromWire(const QByteArray &bytes);
    static GhUuid fromWire(const char *bytes16);

    // Text forms (§7.1):
    //  engine:   "<302429AC-F7C9-D145-B1FE3218BECFA514>" (8-4-4-16, LE groups)
    //  callback: "AC292430C9F745D1B1FE3218BECFA514"      (32 hex digits, wire order)
    // parse() accepts both, with or without <> / {} / quotes, any case.
    static GhUuid parse(const QString &text, bool *ok = nullptr);
    // A fresh random (version 4) GUID in wire form: the first three groups
    // little-endian (G§7.1). New files get their id from the client (W§5.2).
    static GhUuid createRandom();

    QByteArray wire() const { return QByteArray(reinterpret_cast<const char *>(m_b.data()), 16); }
    const unsigned char *data() const { return m_b.data(); }
    bool isNull() const;

    QString toEngineString(bool brackets = true) const; // "<8-4-4-16>"
    QString toCallbackHex() const;                      // upper-case wire hex
    QString toHex() const;                              // lower-case wire hex (test vectors)

    friend bool operator==(const GhUuid &a, const GhUuid &b) { return a.m_b == b.m_b; }
    friend bool operator!=(const GhUuid &a, const GhUuid &b) { return a.m_b != b.m_b; }
    friend bool operator<(const GhUuid &a, const GhUuid &b) { return a.m_b < b.m_b; }

private:
    std::array<unsigned char, 16> m_b;
};

inline size_t qHash(const GhUuid &u, size_t seed = 0)
{
    return qHashBits(u.data(), 16, seed);
}

} // namespace obc::gh

Q_DECLARE_METATYPE(obc::gh::GhUuid)
