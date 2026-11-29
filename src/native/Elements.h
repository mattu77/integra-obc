// Small readers and writers of element payloads (element-stream.md ES§6,
// scene-data.md S§2): the native model edits values in place in the element
// tree it owns (NR§1).
#pragma once

#include "codec/ElementStream.h"

#include <QByteArray>
#include <QString>
#include <QtEndian>

#include <array>
#include <cstring>
#include <initializer_list>

namespace obc::native::el {

using codec::Element;

inline Element *kid(Element *e, quint16 id, int nth = 0) { return e ? e->child(id, nth) : nullptr; }
inline const Element *kid(const Element *e, quint16 id, int nth = 0) { return e ? e->child(id, nth) : nullptr; }
inline Element *path(Element *e, std::initializer_list<quint16> ids)
{
    for (quint16 id : ids) {
        if (!e)
            return nullptr;
        e = e->child(id);
    }
    return e;
}
inline const Element *path(const Element *e, std::initializer_list<quint16> ids)
{
    for (quint16 id : ids) {
        if (!e)
            return nullptr;
        e = e->child(id);
    }
    return e;
}

// <0007 [u32 key] <0410 …>> of a key/value table (ES§6.3): the 0410 value.
Element *tableValue(Element *table, quint32 key);
const Element *tableValue(const Element *table, quint32 key);
// The 0007 entry itself.
Element *tableEntry(Element *table, quint32 key);
// Whether `e` is a table entry (0007) with `key`; the index of that entry in
// `table->children`, or -1.
bool isTableEntry(const Element &e, quint32 key);
int tableIndex(const Element *table, quint32 key);
// Class of a polymorphic slot header <0006 [u16 0, u32 class]> (S§3.2).
quint32 slotClass(const Element *value0410);

inline quint32 u32(const QByteArray &p) { return p.size() >= 4 ? qFromLittleEndian<quint32>(p.constData()) : 0; }
inline qint32 i32(const QByteArray &p) { return qint32(u32(p)); }
inline quint16 u16(const QByteArray &p) { return p.size() >= 2 ? qFromLittleEndian<quint16>(p.constData()) : 0; }
inline quint8 u8(const QByteArray &p) { return p.isEmpty() ? 0 : quint8(p[0]); }
inline float f32(const QByteArray &p, int i = 0)
{
    float f = 0;
    if (p.size() >= 4 * (i + 1))
        std::memcpy(&f, p.constData() + 4 * i, 4);
    return f;
}
inline double f64(const QByteArray &p)
{
    double d = 0;
    if (p.size() >= 8)
        std::memcpy(&d, p.constData(), 8);
    return d;
}
QByteArray u32Bytes(quint32 v);
QByteArray u16Bytes(quint16 v);
QByteArray f32Bytes(std::initializer_list<float> v);
QByteArray f64Bytes(double v);
// u16 length + UTF-8 (S§2).
QByteArray stringBytes(const QString &s);
QString stringOf(const QByteArray &p);

// Leaf accessors on an element (nullptr-safe: absent reads give the fallback).
inline quint32 getU32(const Element *e, quint32 fb = 0) { return e ? u32(e->payload()) : fb; }
inline quint8 getU8(const Element *e, quint8 fb = 0) { return e && e->payloadSize() >= 1 ? u8(e->payload()) : fb; }
inline float getF32(const Element *e, float fb = 0, int i = 0) { return e && e->payloadSize() >= 4 * (i + 1) ? f32(e->payload(), i) : fb; }
inline double getF64(const Element *e, double fb = 0) { return e && e->payloadSize() >= 8 ? f64(e->payload()) : fb; }
inline QString getString(const Element *e) { return e ? stringOf(e->payload()) : QString(); }
std::array<float, 4> getVec(const Element *e, int n, std::array<float, 4> fb = {0, 0, 0, 0});

inline void setU32(Element *e, quint32 v) { if (e) e->setPayload(u32Bytes(v)); }
inline void setU8(Element *e, quint8 v) { if (e) e->setPayload(QByteArray(1, char(v))); }
inline void setF32(Element *e, float v) { if (e) e->setPayload(f32Bytes({v})); }
inline void setF64(Element *e, double v) { if (e) e->setPayload(f64Bytes(v)); }
inline void setString(Element *e, const QString &s) { if (e) e->setPayload(stringBytes(s)); }
void setVec(Element *e, const float *v, int n);

// Boxed vectors <X <0001 <inner [f32×n]>>> (S§2).
Element *boxed(Element *e, quint16 outer, quint16 inner);
// The value leaf of a boxed colour <X <0001 <0410 [rgba]>>> (S§9.1).
inline Element *boxedColor(Element *e, quint16 id) { return boxed(e, id, 0x0410); }

// First element with `id` anywhere below `e` (pre-order), or nullptr.
Element *find(Element *e, quint16 id);
// Replaces the child with `id` by `value` (inserted before `beforeId` when
// missing, or at the end).
Element &setChild(Element *parent, Element value, quint16 beforeId = 0);
// Index in `parent.children` of the first child with `id`, or -1.
int indexOf(const Element *parent, quint16 id, int nth = 0);
void removeChildren(Element *parent, quint16 id);

} // namespace obc::native::el
