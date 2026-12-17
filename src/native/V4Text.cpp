#include "V4Text.h"

#include <cstring>

#include <algorithm>

namespace obc::native::v4text {

using namespace el;

namespace {

// TV§2.1: the order of the 5.3.0 engine. Key 8 comes before key 4; there is no key 3.
const quint32 kOrder530[] = {0xFFFF, 0x0001, 0x0002, 0x0008, 0x0004, 0x0005, 0x0006, 0x0007, 0x1001, 0x1002, 0x1003, 0x1101, 0x1301,
                             0x1302, 0x1201, 0x1202, 0x1203, 0x2001, 0x2002, 0x2003, 0x2004, 0x3001, 0x3002, 0x3101, 0x3102, 0x3103,
                             0x3106, 0x3104, 0x3105, 0x3107, 0x3201, 0x3202, 0x3203, 0x3204, 0x3205, 0x5001, 0x5002, 0x5003, 0x4001,
                             0x4002, 0x4003, 0x3301, 0x3302, 0x3303, 0x3304, 0x5101, 0x5102, 0x5103, 0x5201, 0x5202};
constexpr quint32 kOnly530 = 0x3107;

// TV§2.2.
const quint32 kStyleOrder[] = {0xFFFF, 0x0001, 0x0002, 0x1001, 0x3001, 0x1101, 0x044F, 0x0450, 0x0452, 0x0453, 0x2001, 0x2002, 0x2003};

QByteArray byte(quint8 v)
{
    return QByteArray(1, char(v));
}

Element entry(quint32 key, Element value)
{
    Element e(0x0007);
    e.appendPayload(u32Bytes(key));
    e.appendChild(std::move(value));
    return e;
}

Element entry(quint32 key, const QByteArray &bytes)
{
    return entry(key, Element::leaf(0x0410, bytes));
}

Element value(Element inner)
{
    Element v(0x0410);
    v.appendChild(std::move(inner));
    return v;
}

Element listCount(quint32 n)
{
    return Element::leaf(ListCount, u32Bytes(n) + u32Bytes(0));
}

// An empty list `<2003 <2004 [0, 0]>>` (the variable-font and font-effect keys).
Element emptyList()
{
    Element l(List);
    l.appendChild(listCount(0));
    return l;
}

// The fresh payload of a style key (TV§2.2).
QByteArray freshStyleBytes(quint32 key)
{
    switch (key) {
    case 0xFFFF: return u32Bytes(StyleSchema);
    case 0x0001: return u16Bytes(0);
    case 0x0002: return u32Bytes(600);
    case 0x1001: return byte(1);
    case 0x3001: return f32Bytes({1, 1, 1, 1});
    case 0x1101: return byte(0);
    case 0x044F: return f32Bytes({0.08f});
    case 0x2001: return f32Bytes({1});
    default: return f32Bytes({0}); // 0x0450, 0x0452, 0x0453, 0x2002, 0x2003
    }
}

Element recordList(const Element &record, quint32 count)
{
    Element items(ListItems);
    for (quint32 i = 0; i < count; ++i)
        items.appendChild(record);
    Element list(List);
    list.appendChild(listCount(count));
    list.appendChild(std::move(items));
    return list;
}

// The fresh entry of a text table key (TV§2.1). `text`, `style`: for keys 1, 8 and 4.
Element freshEntry(quint32 key, const QString &text, const Element &style)
{
    switch (key) {
    case 0xFFFF: return entry(key, u32Bytes(Schema530));
    case 0x0001: return entry(key, stringBytes(text));
    case 0x0002: return entry(key, value(listCount(0)));
    case 0x0008: return entry(key, value(recordList(style, quint32(text.toUcs4().size()) + 1)));
    case 0x0004: return entry(key, value(style));
    case 0x0005:
    case 0x0006:
    case 0x0007: return entry(key, u32Bytes(0));
    case 0x1001:
    case 0x1002: return entry(key, f32Bytes({0}));
    case 0x1003: return entry(key, byte(3)); // FIRST_LINE
    case 0x1101: return entry(key, byte(1)); // NONE
    case 0x1301: return entry(key, byte(3)); // TAB_STOP
    case 0x1302: return entry(key, f32Bytes({240}));
    case 0x1201: return entry(key, byte(0));
    case 0x1202: return entry(key, u32Bytes(100));
    case 0x1203: return entry(key, u32Bytes(600));
    case 0x2001: return entry(key, byte(1));
    case 0x2002: return entry(key, byte(3));
    case 0x2003: return entry(key, byte(1)); // LEFT
    case 0x2004: return entry(key, byte(1)); // TOP
    case 0x3001: return entry(key, byte(1)); // RAZOR
    case 0x3002:
    case 0x3101:
    case 0x3104: return entry(key, byte(0));
    case 0x3102:
    case 0x3103:
    case 0x3106:
    case 0x3105: return entry(key, f32Bytes({0}));
    case 0x3107: return entry(key, byte(1));
    case 0x3201: return entry(key, byte(1));
    case 0x3202:
    case 0x3203: return entry(key, byte(0));
    case 0x3204: return entry(key, f32Bytes({4}));
    case 0x3205: return entry(key, f32Bytes({0}));
    case 0x5001: return entry(key, byte(2));
    case 0x5002: return entry(key, byte(5));
    case 0x5003: return entry(key, byte(1));
    case 0x4001: return entry(key, f32Bytes({1}));
    case 0x4002:
    case 0x4003: return entry(key, f32Bytes({0}));
    case 0x3301: return entry(key, byte(0));
    case 0x3302: return entry(key, f32Bytes({1, 1, 1}));
    case 0x3303:
    case 0x3304: return entry(key, f32Bytes({0, 0, 0}));
    default: return entry(key, value(emptyList())); // 0x5101–0x5103, 0x5201, 0x5202
    }
}

quint32 keyOf(const Element &e)
{
    return u32(e.payload());
}

int rankIn(const QList<quint32> &order, quint32 key)
{
    return int(order.indexOf(key));
}

// The table rebuilt with its known keys in `order` (taken from the table, else made by
// `fresh`), then everything else it holds in its own order.
template <typename Fresh>
void rebuild(Element *t, const QList<quint32> &order, Fresh fresh)
{
    Element out(t->id);
    out.ending = t->ending;
    out.closeToken = t->closeToken;
    if (const QByteArray p = t->payload(); !p.isEmpty())
        out.appendPayload(p);
    std::vector<bool> taken(t->children.size(), false);
    for (quint32 key : order) {
        const int i = tableIndex(t, key);
        if (i >= 0) {
            taken[size_t(i)] = true;
            out.appendChild(std::move(t->children[size_t(i)]));
        } else {
            out.appendChild(fresh(key));
        }
    }
    for (size_t i = 0; i < t->children.size(); ++i)
        if (!taken[i])
            out.appendChild(std::move(t->children[i]));
    *t = std::move(out);
}

bool lacksKeys(const Element *t, const QList<quint32> &order)
{
    return std::any_of(order.cbegin(), order.cend(), [&](quint32 key) { return tableIndex(t, key) < 0; });
}

bool completeStyle(Element *s)
{
    if (!s || s->id != Style)
        return false;
    Element *schema = tableValue(s, SchemaKey);
    // OBC's short form carried the text's schema number in its styles.
    const bool ownOld = schema && getU32(schema) == Schema530;
    if (schema && getU32(schema) != StyleSchema && !ownOld)
        return false; // a form OBC does not know: as it is
    const QList<quint32> order = styleKeyOrder();
    if (!ownOld && !lacksKeys(s, order))
        return false;
    if (ownOld)
        schema->setPayload(u32Bytes(StyleSchema));
    if (lacksKeys(s, order))
        rebuild(s, order, [](quint32 key) { return entry(key, freshStyleBytes(key)); });
    return true;
}

} // namespace

QList<quint32> keyOrder(quint32 schema)
{
    if (schema != Schema530 && schema != Schema512)
        return {};
    QList<quint32> out;
    for (quint32 k : kOrder530)
        if (schema == Schema530 || k != kOnly530)
            out.append(k);
    return out;
}

QList<quint32> styleKeyOrder()
{
    return QList<quint32>(std::begin(kStyleOrder), std::end(kStyleOrder));
}

Element freshStyle()
{
    Element s(Style);
    for (quint32 key : kStyleOrder)
        s.appendChild(entry(key, freshStyleBytes(key)));
    return s;
}

Element freshTable(const QString &text)
{
    const Element style = freshStyle();
    Element t(Properties);
    for (quint32 key : kOrder530)
        t.appendChild(freshEntry(key, text, style));
    return t;
}

Element *table(Element *geometry)
{
    return kid(tableValue(path(geometry, {0x0500, Text}), 1), Properties);
}

const Element *table(const Element *geometry)
{
    return table(const_cast<Element *>(geometry));
}

Element *editorStyle(Element *t)
{
    return kid(tableValue(t, KeyEditorStyle), Style);
}

const Element *editorStyle(const Element *t)
{
    return editorStyle(const_cast<Element *>(t));
}

Element *records(Element *t)
{
    return kid(kid(tableValue(t, KeyRecords), List), ListItems);
}

const Element *records(const Element *t)
{
    return records(const_cast<Element *>(t));
}

int faceCount(const Element *t)
{
    const Element *items = kid(tableValue(t, KeyFaces), ListItems);
    return items ? int(std::count_if(items->children.cbegin(), items->children.cend(), [](const Element &e) { return e.id == 0x0004; })) : 0;
}

bool isFreshStyle(const Element *style)
{
    if (!style)
        return true;
    for (quint32 key : kStyleOrder) {
        if (key == SchemaKey)
            continue;
        const Element *v = tableValue(style, key);
        if (v && v->payload() != freshStyleBytes(key))
            return false;
    }
    return true;
}

bool recordsAreFresh(const Element *t)
{
    const Element *list = records(t);
    return !list || std::all_of(list->children.cbegin(), list->children.cend(), [](const Element &r) { return isFreshStyle(&r); });
}

QByteArray freshStyleValue(quint32 key)
{
    return freshStyleBytes(key);
}

Selection selection(const Element *t)
{
    Selection s;
    s.begin = getU32(tableValue(const_cast<Element *>(t), KeySelectionBegin), 0);
    s.end = getU32(tableValue(const_cast<Element *>(t), KeySelectionEnd), 0);
    s.cursor = getU32(tableValue(const_cast<Element *>(t), KeyCursor), 0);
    return s;
}

void setSelection(Element *t, const Selection &s)
{
    setKey(t, KeySelectionEnd, u32Bytes(s.end));
    setKey(t, KeySelectionBegin, u32Bytes(s.begin));
    setKey(t, KeyCursor, u32Bytes(s.cursor));
}

int characterCount(const Element *t)
{
    return int(getString(tableValue(const_cast<Element *>(t), KeyText)).toUcs4().size());
}

int recordCount(const Element *t)
{
    const Element *list = records(t);
    return list ? int(std::count_if(list->children.cbegin(), list->children.cend(), [](const Element &e) { return e.id == Style; })) : 0;
}

Element *record(Element *t, int index)
{
    Element *list = records(t);
    if (!list || index < 0)
        return nullptr;
    for (Element &r : list->children)
        if (r.id == Style && index-- == 0)
            return &r;
    return nullptr;
}

const Element *record(const Element *t, int index)
{
    return record(const_cast<Element *>(t), index);
}

void copyTerminator(Element *t)
{
    const int n = recordCount(t);
    if (n < 2)
        return;
    const Element last = *record(t, n - 2);
    *record(t, n - 1) = last;
}

void setStyleKeyInRange(Element *t, quint32 key, const QByteArray &bytes, int first, int end)
{
    setKey(editorStyle(t), key, bytes);
    const int characters = recordCount(t) - 1;
    for (int i = std::max(0, first); i < end && i < characters; ++i)
        setKey(record(t, i), key, bytes);
    copyTerminator(t);
}

void rebuildRecords(Element *t, int characters)
{
    Element *holder = kid(tableValue(t, KeyRecords), List);
    Element *list = kid(holder, ListItems);
    const Element *style = editorStyle(t);
    if (!holder || !style)
        return;
    Element terminator = *style;
    if (const int n = recordCount(t); n > 0)
        terminator = *record(t, n - 1);
    Element items(ListItems);
    for (int i = 0; i < characters; ++i)
        items.appendChild(*style);
    items.appendChild(std::move(terminator));
    if (list)
        *list = std::move(items);
    else
        holder->appendChild(std::move(items));
    if (Element *n = kid(holder, ListCount))
        n->setPayload(u32Bytes(quint32(characters) + 1) + u32Bytes(0));
}

void setStyleKeyEverywhere(Element *t, quint32 key, const QByteArray &bytes)
{
    setKey(editorStyle(t), key, bytes);
    if (Element *list = records(t))
        for (Element &r : list->children)
            if (r.id == Style)
                setKey(&r, key, bytes);
}

void setKey(Element *t, quint32 key, const QByteArray &bytes)
{
    if (!t)
        return;
    if (Element *v = tableValue(t, key)) {
        v->setPayload(bytes);
        return;
    }
    const QList<quint32> order = t->id == Style ? styleKeyOrder() : keyOrder(Schema530);
    const int r = rankIn(order, key);
    if (r >= 0)
        for (int i = 0; i < int(t->children.size()); ++i) {
            const Element &c = t->children[size_t(i)];
            const int cr = c.id == 0x0007 ? rankIn(order, keyOf(c)) : -1;
            if (cr > r) {
                t->insertChild(t->partOfChild(i), entry(key, bytes));
                return;
            }
        }
    t->appendChild(entry(key, bytes));
}

namespace {

// The blobs of a list key, one after the other.
QByteArray listBytes(const Element *t, quint32 key)
{
    QByteArray all;
    if (const Element *items = kid(kid(tableValue(t, key), List), ListItems))
        for (const Element &e : items->children)
            all += e.hasBlob ? e.blob : e.payload();
    return all;
}

// Key `key` as a list of blobs, with `count` in its header.
void setBlobList(Element *t, quint32 key, quint32 count, const QList<QByteArray> &blobs)
{
    Element list(List);
    list.appendChild(listCount(count));
    Element items(ListItems);
    for (const QByteArray &b : blobs)
        items.appendChild(Element::blobElement(b));
    list.appendChild(std::move(items));
    setKey(t, key, QByteArray());
    Element *v = tableValue(t, key);
    v->setPayload(QByteArray());
    while (!v->children.empty())
        v->removeChild(int(v->children.size()) - 1);
    v->appendChild(std::move(list));
}

} // namespace

FontEffect fontEffect(const Element *t, int face)
{
    FontEffect fx;
    const QByteArray faces = listBytes(t, KeyEffectFaces), values = listBytes(t, KeyEffects);
    for (qsizetype i = 0; (i + 1) * 32 <= values.size(); ++i) {
        const int of = (i + 1) * 2 <= faces.size() ? int(quint8(faces[i * 2])) | int(quint8(faces[i * 2 + 1])) << 8 : int(i);
        if (of == face) {
            std::memcpy(fx.v, values.constData() + i * 32, 32);
            break;
        }
    }
    return fx;
}

void setFontEffect(Element *t, int face, const FontEffect &effect)
{
    if (!t || face < 0)
        return;
    const QByteArray faces = listBytes(t, KeyEffectFaces), values = listBytes(t, KeyEffects);
    QList<QByteArray> faceBlobs, valueBlobs;
    bool found = false;
    const QByteArray bytes(reinterpret_cast<const char *>(effect.v), 32);
    for (qsizetype i = 0; (i + 1) * 32 <= values.size(); ++i) {
        const int of = (i + 1) * 2 <= faces.size() ? int(quint8(faces[i * 2])) | int(quint8(faces[i * 2 + 1])) << 8 : int(i);
        faceBlobs.append(u16Bytes(quint16(of)));
        valueBlobs.append(of == face && !found ? bytes : values.mid(i * 32, 32));
        found = found || of == face;
    }
    if (!found) {
        faceBlobs.append(u16Bytes(quint16(face)));
        valueBlobs.append(bytes);
    }
    // The engine's header counts the floats: 8 for the one record measured (TV§8).
    setBlobList(t, KeyEffectFaces, quint32(faceBlobs.size()), faceBlobs);
    setBlobList(t, KeyEffects, quint32(8 * valueBlobs.size()), valueBlobs);
}

bool complete(Element *t)
{
    if (!t || t->id != Properties)
        return false;
    const Element *schema = tableValue(t, SchemaKey);
    const QList<quint32> order = keyOrder(schema ? getU32(schema) : Schema530);
    if (order.isEmpty())
        return false; // a schema OBC does not know: as it is
    bool changed = false;
    if (lacksKeys(t, order)) {
        changed = true;
        // New records take the editor style the text has (else the fresh one), as the
        // characters typed into an empty text would.
        Element style = freshStyle();
        if (Element *own = editorStyle(t)) {
            completeStyle(own);
            style = *own;
        }
        const QString text = getString(tableValue(t, KeyText));
        rebuild(t, order, [&](quint32 key) { return freshEntry(key, text, style); });
    }
    changed = completeStyle(editorStyle(t)) || changed;
    if (Element *list = records(t))
        for (Element &r : list->children)
            changed = completeStyle(&r) || changed;
    return changed;
}

int completeAll(Element *root)
{
    if (!root)
        return 0;
    int n = 0;
    if (root->id == Properties && complete(root))
        ++n;
    for (Element &k : root->children)
        n += completeAll(&k);
    return n;
}

} // namespace obc::native::v4text
