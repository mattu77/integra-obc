#include "Elements.h"

#include <QtEndian>

namespace obc::native::el {

bool isTableEntry(const Element &e, quint32 key)
{
    if (e.id != 0x0007)
        return false;
    // The key is the entry's only payload piece (no copy of the payload).
    const QByteArray *k = nullptr;
    int pieces = 0;
    for (const Element::Part &p : e.parts)
        if (p.kind == Element::Part::Payload && ++pieces == 1)
            k = &p.bytes;
    if (pieces == 1)
        return k->size() == 4 && qFromLittleEndian<quint32>(k->constData()) == key;
    return pieces > 1 && e.payloadSize() == 4 && u32(e.payload()) == key;
}

int tableIndex(const Element *table, quint32 key)
{
    if (!table)
        return -1;
    for (size_t i = 0; i < table->children.size(); ++i)
        if (isTableEntry(table->children[i], key))
            return int(i);
    return -1;
}

Element *tableEntry(Element *table, quint32 key)
{
    const int i = tableIndex(table, key);
    return i < 0 ? nullptr : &table->children[size_t(i)];
}

Element *tableValue(Element *table, quint32 key)
{
    return kid(tableEntry(table, key), 0x0410);
}

const Element *tableValue(const Element *table, quint32 key)
{
    return tableValue(const_cast<Element *>(table), key);
}

quint32 slotClass(const Element *value)
{
    const Element *h = kid(value, 0x0006);
    if (!h)
        return 0;
    const QByteArray p = h->payload();
    return p.size() >= 6 ? qFromLittleEndian<quint32>(p.constData() + 2) : 0;
}

QByteArray u32Bytes(quint32 v)
{
    QByteArray b(4, Qt::Uninitialized);
    qToLittleEndian<quint32>(v, b.data());
    return b;
}

QByteArray u16Bytes(quint16 v)
{
    QByteArray b(2, Qt::Uninitialized);
    qToLittleEndian<quint16>(v, b.data());
    return b;
}

QByteArray f32Bytes(std::initializer_list<float> v)
{
    QByteArray b(qsizetype(v.size() * 4), Qt::Uninitialized);
    int i = 0;
    for (float f : v)
        std::memcpy(b.data() + 4 * i++, &f, 4);
    return b;
}

QByteArray f64Bytes(double v)
{
    QByteArray b(8, Qt::Uninitialized);
    std::memcpy(b.data(), &v, 8);
    return b;
}

QByteArray stringBytes(const QString &s)
{
    const QByteArray u = s.toUtf8();
    return u16Bytes(quint16(qMin<qsizetype>(u.size(), 0xFFFF))) + u.left(0xFFFF);
}

QString stringOf(const QByteArray &p)
{
    if (p.size() < 2)
        return {};
    const quint16 n = u16(p);
    return QString::fromUtf8(p.mid(2, n));
}

std::array<float, 4> getVec(const Element *e, int n, std::array<float, 4> fb)
{
    if (!e || e->payloadSize() < 4 * n)
        return fb;
    const QByteArray p = e->payload();
    std::array<float, 4> out = fb;
    for (int i = 0; i < n; ++i)
        out[size_t(i)] = f32(p, i);
    return out;
}

void setVec(Element *e, const float *v, int n)
{
    if (!e)
        return;
    // In place when the payload is one piece of the right size (script writes per field).
    Element::Part *only = nullptr;
    int pieces = 0;
    for (Element::Part &p : e->parts)
        if (p.kind == Element::Part::Payload && ++pieces == 1)
            only = &p;
    if (pieces == 1 && only->bytes.size() == 4 * n) {
        std::memcpy(only->bytes.data(), v, size_t(4 * n));
        return;
    }
    QByteArray b(4 * n, Qt::Uninitialized);
    std::memcpy(b.data(), v, size_t(4 * n));
    e->setPayload(b);
}

Element *boxed(Element *e, quint16 outer, quint16 inner)
{
    return kid(kid(kid(e, outer), 0x0001), inner);
}

Element *find(Element *e, quint16 id)
{
    if (!e)
        return nullptr;
    for (Element &k : e->children) {
        if (k.id == id)
            return &k;
        if (Element *f = find(&k, id))
            return f;
    }
    return nullptr;
}

int indexOf(const Element *parent, quint16 id, int nth)
{
    return parent ? parent->childIndex(id, nth) : -1;
}

Element &setChild(Element *parent, Element value, quint16 beforeId)
{
    const int i = parent->childIndex(value.id);
    if (i >= 0) {
        parent->children[size_t(i)] = std::move(value);
        return parent->children[size_t(i)];
    }
    if (beforeId) {
        const int b = parent->childIndex(beforeId);
        if (b >= 0)
            return parent->insertChild(parent->partOfChild(b), std::move(value));
    }
    return parent->appendChild(std::move(value));
}

void removeChildren(Element *parent, quint16 id)
{
    if (!parent)
        return;
    for (int i = int(parent->children.size()) - 1; i >= 0; --i)
        if (parent->children[size_t(i)].id == id)
            parent->removeChild(i);
}

} // namespace obc::native::el
