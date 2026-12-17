#include "ClassicText.h"

#include "Elements.h"

#include <QStringList>

#include <optional>

namespace obc::native::ctext {

using namespace el;

namespace {

// The order of the fields in the engine's own bodies and records (classic_fresh_0581.txt);
// a field added later goes before the next one of the order that is present.
constexpr quint16 kBodyOrder[] = {
    0x056E, 0x0556, 0x057E, 0x0557, 0x0554, 0x0551, 0x0555, 0x0761, 0x0760, 0x0552, 0x0510, 0x051B, 0x050B, 0x0515, 0x0514,
    0x0516, 0x0513, 0x050C, 0x051C, 0x0518, 0x0519, 0x050D, 0x050E, 0x0530, 0x0512, 0x0504, 0x0502, 0x0503, 0x057C, 0x057B,
    0x057F, 0x056C, 0x056D, 0x0579, 0x057A, 0x0553, 0x056F, 0x0570, 0x0573, 0x0578, 0x1835, 0x1841, 0x1840, 0x1842,
};
constexpr quint16 kRecordOrder[] = {
    Kerning, PositionUsed, Position, RotationUsed, Rotation, ScalingUsed, Scaling, CenterUsed,
    Center,  Shadow,       Entries,  Flags,        0x056B,   0x0566,      Size,
};
// The trailer of an object (ES§6.6) follows every field.
constexpr quint16 kTrailerFirst = 0x2101;

Element leafU8(quint16 id, quint8 v) { return Element::leaf(id, QByteArray(1, char(v))); }
Element leafU32(quint16 id, quint32 v) { return Element::leaf(id, u32Bytes(v)); }
Element leafF32(quint16 id, std::initializer_list<float> v) { return Element::leaf(id, f32Bytes(v)); }

// Defaults of TE§1.1 (body) and RTS§1.
std::optional<Element> bodyDefault(quint16 id)
{
    switch (id) {
    case Direction: return leafU8(id, 0);
    case JustifyChar: return leafU8(id, '.');
    case Sharpen:
    case ShadowSharpen:
    case UnderlinePosition: return leafF32(id, {0});
    case Anisotropy:
    case ShadowAnisotropy: return leafF32(id, {4});
    case UnderlineSize: return leafF32(id, {1});
    case UnderlineType: return leafU32(id, 2);
    case BboxMethod: return leafU32(id, 1);
    case ComplexScript: return leafU32(id, 1);
    case 0x0556: return leafF32(id, {0});
    case 0x0557: return Element::leaf(id, u32Bytes(1) + u32Bytes(6));
    case 0x0504:
    case 0x0502: return leafF32(id, {500});
    case 0x0503:
    case 0x057B:
    case 0x057F: return leafU8(id, 0);
    default: return std::nullopt;
    }
}

// One `055C` entry's fields after its `0001 [u32 i]` (TE§1.2).
void appendEntry(Element &list, quint32 index)
{
    list.appendChild(leafU32(0x0001, index));
    list.appendChild(leafU8(EntryFontSlot, 0));
    list.appendChild(leafU8(EntryLitMark, index == 0 ? 0xFF : 0));
    list.appendChild(leafU32(0x055B, 0));
    list.appendChild(leafF32(EntryAlpha, {0}));
    Element box(0x0001);
    box.appendChild(leafF32(0x0410, {1, 1, 1, 1}));
    Element color(EntryColor);
    color.appendChild(std::move(box));
    list.appendChild(std::move(color));
    list.appendChild(leafU8(EntryLit, 0));
    list.appendChild(leafU32(EntryType, 0));
}

Element defaultEntries()
{
    Element list(Entries);
    appendEntry(list, 0);
    appendEntry(list, 1);
    return list;
}

std::optional<Element> recordDefault(quint16 id)
{
    switch (id) {
    case Kerning:
    case 0x056B:
    case 0x0566: return leafF32(id, {0});
    case Size: return leafF32(id, {1});
    case PositionUsed:
    case RotationUsed:
    case ScalingUsed:
    case CenterUsed:
    case Flags: return leafU32(id, 0);
    case Position:
    case Rotation:
    case Center: return leafF32(id, {0, 0, 0});
    case Scaling: return leafF32(id, {1, 1, 1});
    case Shadow: return leafF32(id, {320, 10, -0.5f});
    case Entries: return defaultEntries();
    default: return std::nullopt;
    }
}

template<size_t N> Element *fieldInOrder(Element *parent, quint16 id, const quint16 (&order)[N], std::optional<Element> fresh)
{
    if (!parent)
        return nullptr;
    if (Element *e = parent->child(id))
        return e;
    if (!fresh)
        return nullptr;
    size_t at = 0;
    while (at < N && order[at] != id)
        ++at;
    for (size_t i = at + 1; i < N; ++i)
        if (const int next = parent->childIndex(order[i]); next >= 0)
            return &parent->insertChild(parent->partOfChild(next), std::move(*fresh));
    if (const int trailer = parent->childIndex(kTrailerFirst); trailer >= 0)
        return &parent->insertChild(parent->partOfChild(trailer), std::move(*fresh));
    return &parent->appendChild(std::move(*fresh));
}

// Whether `055C` holds both entries with every field.
bool entriesComplete(const Element *list)
{
    if (!list)
        return false;
    for (const quint16 id : {quint16(0x0001), EntryFontSlot, EntryLitMark, EntryAlpha, EntryColor, EntryLit, EntryType})
        if (!list->child(id, 1))
            return false;
    return list->child(EntryColor, 0)->path({0x0001, 0x0410}) && list->child(EntryColor, 1)->path({0x0001, 0x0410});
}

} // namespace

Element defaultRecord()
{
    Element r(Record);
    for (const quint16 id : kRecordOrder)
        r.appendChild(*recordDefault(id));
    return r;
}

Element defaultBody(const QString &text)
{
    Element body(Body);
    body.appendChild(Element::leaf(Text, stringBytes(text + u'\n')));
    body.appendChild(*bodyDefault(0x0556));
    body.appendChild(*bodyDefault(0x0557));
    body.appendChild(*bodyDefault(Direction));
    Element cursor(CursorRecord);
    cursor.appendChild(defaultRecord());
    body.appendChild(std::move(cursor));
    for (const quint16 id : {quint16(0x0504), quint16(0x0502), quint16(0x0503), BboxMethod, quint16(0x057B), quint16(0x057F), Sharpen,
                             ShadowSharpen, Anisotropy, ShadowAnisotropy, JustifyChar, UnderlinePosition, UnderlineSize, UnderlineType,
                             ComplexScript})
        body.appendChild(*bodyDefault(id));
    return body;
}

Element *bodyField(Element *body, quint16 id)
{
    return fieldInOrder(body, id, kBodyOrder, bodyDefault(id));
}

Element *recordField(Element *record, quint16 id)
{
    Element *e = fieldInOrder(record, id, kRecordOrder, recordDefault(id));
    if (e && id == Entries && !entriesComplete(e)) {
        // A short list (an older writer): the complete one, keeping what the stored one holds.
        Element fresh = defaultEntries();
        for (int entry = 0; entry < 2; ++entry)
            for (const quint16 f : {EntryFontSlot, EntryLitMark, quint16(0x055B), EntryAlpha, EntryColor, EntryLit, EntryType})
                if (const Element *old = e->child(f, entry))
                    *fresh.child(f, entry) = *old;
        *e = std::move(fresh);
    }
    return e;
}

Element *entryField(Element *record, int entry, quint16 id)
{
    Element *list = recordField(record, Entries);
    return list ? list->child(id, entry) : nullptr;
}

const Element *entryField(const Element *record, int entry, quint16 id)
{
    const Element *list = record ? record->child(Entries) : nullptr;
    return list ? list->child(id, entry) : nullptr;
}

Element *entryColor(Element *record, int entry)
{
    Element *c = entryField(record, entry, EntryColor);
    return c ? c->path({0x0001, 0x0410}) : nullptr;
}

const Element *entryColor(const Element *record, int entry)
{
    const Element *c = entryField(record, entry, EntryColor);
    return c ? c->path({0x0001, 0x0410}) : nullptr;
}

Records records(Element *body)
{
    Records out;
    if (!body)
        return out;
    out.cursor = path(body, {CursorRecord, Record});
    if (Element *list = body->child(RecordList))
        for (Element &item : list->children)
            if (Element *r = item.child(Record))
                out.chars.append(r);
    return out;
}

void resizeRecords(Element *body, int characters)
{
    Element *list = body ? body->child(RecordList) : nullptr;
    if (!list || list->children.empty())
        return;
    const int want = characters + 1;
    const Element *cursor = path(body, {CursorRecord, Record});
    // The last record stays the terminator's: characters come and go before it.
    while (int(list->children.size()) < want) {
        const int last = int(list->children.size()) - 1;
        Element one(0x0001);
        one.appendChild(cursor ? *cursor : *list->children[size_t(last)].child(Record));
        list->insertChild(list->partOfChild(last), std::move(one));
    }
    while (int(list->children.size()) > want && list->children.size() > 1)
        list->removeChild(int(list->children.size()) - 2);
}

int recordIndex(const QString &text, int line, int column)
{
    const QStringList lines = text.split(u'\n');
    if (line < 1 || line > lines.size() || column < 0)
        return -1;
    int at = 0;
    for (int i = 0; i + 1 < line; ++i)
        at += int(lines[i].toUcs4().size()) + 1;
    if (column >= int(lines[line - 1].toUcs4().size()))
        return -1;
    return at + column;
}

} // namespace obc::native::ctext
