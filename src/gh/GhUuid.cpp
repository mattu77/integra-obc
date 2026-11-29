#include "GhUuid.h"

#include <QStringList>
#include <QUuid>

#include <cstring>

namespace obc::gh {

GhUuid GhUuid::fromWire(const QByteArray &bytes)
{
    GhUuid u;
    if (bytes.size() == 16)
        std::memcpy(u.m_b.data(), bytes.constData(), 16);
    return u;
}

GhUuid GhUuid::fromWire(const char *bytes16)
{
    GhUuid u;
    std::memcpy(u.m_b.data(), bytes16, 16);
    return u;
}

GhUuid GhUuid::createRandom()
{
    const QUuid q = QUuid::createUuid();
    GhUuid u;
    for (int i = 0; i < 4; ++i)
        u.m_b[i] = (q.data1 >> (8 * i)) & 0xff;
    u.m_b[4] = q.data2 & 0xff;
    u.m_b[5] = q.data2 >> 8;
    u.m_b[6] = q.data3 & 0xff;
    u.m_b[7] = q.data3 >> 8;
    std::memcpy(u.m_b.data() + 8, q.data4, 8);
    return u;
}

bool GhUuid::isNull() const
{
    for (unsigned char c : m_b)
        if (c)
            return false;
    return true;
}

QString GhUuid::toCallbackHex() const
{
    return QString::fromLatin1(wire().toHex().toUpper());
}

QString GhUuid::toHex() const
{
    return QString::fromLatin1(wire().toHex());
}

QString GhUuid::toEngineString(bool brackets) const
{
    const auto &b = m_b;
    const quint32 d1 = quint32(b[0]) | quint32(b[1]) << 8 | quint32(b[2]) << 16 | quint32(b[3]) << 24;
    const quint16 d2 = quint16(b[4] | b[5] << 8);
    const quint16 d3 = quint16(b[6] | b[7] << 8);
    const QString tail = QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(b.data() + 8), 8).toHex().toUpper());
    const QString s = QStringLiteral("%1-%2-%3-%4")
                          .arg(d1, 8, 16, QLatin1Char('0'))
                          .arg(d2, 4, 16, QLatin1Char('0'))
                          .arg(d3, 4, 16, QLatin1Char('0'))
                          .arg(tail)
                          .toUpper();
    return brackets ? u'<' + s + u'>' : s;
}

GhUuid GhUuid::parse(const QString &textIn, bool *ok)
{
    QString t = textIn.trimmed();
    for (QChar c : {u'<', u'>', u'{', u'}', u'"'})
        t.remove(c);
    if (ok)
        *ok = false;
    GhUuid u;
    if (t.size() == 32 && !t.contains(u'-')) {
        const QByteArray raw = QByteArray::fromHex(t.toLatin1());
        if (raw.size() != 16)
            return {};
        u = fromWire(raw);
    } else {
        const QStringList parts = t.split(u'-');
        // 8-4-4-16 (engine form) or 8-4-4-4-12 (Windows GUID form)
        QString tail;
        if (parts.size() == 4 && parts[3].size() == 16)
            tail = parts[3];
        else if (parts.size() == 5 && parts[3].size() == 4 && parts[4].size() == 12)
            tail = parts[3] + parts[4];
        else
            return {};
        if (parts[0].size() != 8 || parts[1].size() != 4 || parts[2].size() != 4)
            return {};
        bool o1 = false, o2 = false, o3 = false;
        const quint32 d1 = parts[0].toUInt(&o1, 16);
        const quint16 d2 = quint16(parts[1].toUInt(&o2, 16));
        const quint16 d3 = quint16(parts[2].toUInt(&o3, 16));
        const QByteArray t8 = QByteArray::fromHex(tail.toLatin1());
        if (!o1 || !o2 || !o3 || t8.size() != 8)
            return {};
        u.m_b[0] = d1 & 0xff;
        u.m_b[1] = (d1 >> 8) & 0xff;
        u.m_b[2] = (d1 >> 16) & 0xff;
        u.m_b[3] = (d1 >> 24) & 0xff;
        u.m_b[4] = d2 & 0xff;
        u.m_b[5] = d2 >> 8;
        u.m_b[6] = d3 & 0xff;
        u.m_b[7] = d3 >> 8;
        std::memcpy(u.m_b.data() + 8, t8.constData(), 8);
    }
    if (ok)
        *ok = true;
    return u;
}

} // namespace obc::gh
