// The stored form of a V4 text (specs/render/text-v4.md, cited TV§n; scene-data.md S§8.6):
// the key/value table `20F4` of the text and the `20F5` tables of its editor style and of
// its per-character records, with the key order and the fresh values of the engine (TV§2.1,
// §2.2). OBC writes the complete table; a text read with fewer keys is completed at the next
// save, a complete one is never touched (byte-exact round trip).
#pragma once

#include "Elements.h"

#include <QList>
#include <QString>

namespace obc::native::v4text {

using codec::Element;

constexpr quint16 Text = 0x20F3, Properties = 0x20F4, Style = 0x20F5;
constexpr quint16 List = 0x2003, ListCount = 0x2004, ListItems = 0x2005;

// The schemas of key 0xFFFF (TV§2.1): 5.3.0 writes 50 keys, the older one the same list
// without 0x3107. Both write the same style schema.
constexpr quint32 SchemaKey = 0xFFFF;
constexpr quint32 Schema530 = 0x00053001, Schema512 = 0x00050102, StyleSchema = 0x00050101;

// Text table keys (TV§2.1).
constexpr quint32 KeyText = 1, KeyFaces = 2, KeyRecords = 8, KeyEditorStyle = 4;
// The selection (TV§2.1 [V 14.1]): key 5 its end, key 6 its begin, key 7 the cursor.
constexpr quint32 KeySelectionEnd = 5, KeySelectionBegin = 6, KeyCursor = 7;
constexpr quint32 KeyBoxWidth = 0x1001, KeyBoxHeight = 0x1002, KeyBoxAdjustment = 0x1003, KeyWrapping = 0x1101;
constexpr quint32 KeyLayoutA = 0x2001, KeyLayoutB = 0x2002, KeyHorizontalAlignment = 0x2003, KeyVerticalAlignment = 0x2004;
constexpr quint32 KeyRenderingMethod = 0x3001, KeyBoundingBoxType = 0x3002;
constexpr quint32 KeyLineHeightScale = 0x4001, KeyLineHeightRel = 0x4002, KeyLineHeightAbs = 0x4003;

// Style and record keys (TV§2.2).
constexpr quint32 StyleFace = 1, StyleFontSize = 2, StyleModifier = 0x1001, StyleColor = 0x3001;
constexpr quint32 StyleUnderline = 0x1101, StyleUnderlineThicknessRel = 0x044F, StyleUnderlineThicknessAbs = 0x0450;
constexpr quint32 StyleUnderlineOffsetRel = 0x0452, StyleUnderlineOffsetAbs = 0x0453;
constexpr quint32 StyleLetterScale = 0x2001, StyleLetterRel = 0x2002, StyleLetterAbs = 0x2003;

// The keys of a text table of `schema`, in the order the engine writes them (8 before 4, no
// key 3); empty for a schema OBC does not know.
QList<quint32> keyOrder(quint32 schema);
// The keys of a style / record table in the engine's order.
QList<quint32> styleKeyOrder();

// A style with the fresh values (13 keys).
Element freshStyle();
// A text table with the fresh values of 5.3.0 (50 keys): no face, one record per character
// of `text` + 1.
Element freshTable(const QString &text = {});

// The `20F4` of a geometry object `0581` of kind 9; the editor style (key 4); the `2005`
// holding the records (key 8).
Element *table(Element *geometry);
const Element *table(const Element *geometry);
Element *editorStyle(Element *table);
const Element *editorStyle(const Element *table);
Element *records(Element *table);
const Element *records(const Element *table);
// The number of faces the text lists (key 2).
int faceCount(const Element *table);

// Whether a style or record holds the fresh values of TV§2.2 (a missing key counts as fresh),
// and whether every record of the text does.
bool isFreshStyle(const Element *style);
bool recordsAreFresh(const Element *table);
// Writes key `key` of the editor style and of every record (a style command on a text whose
// characters carry their own values, TV§2.2).
void setStyleKeyEverywhere(Element *table, quint32 key, const QByteArray &bytes);

// The fresh payload of a style / record key (TV§2.2).
QByteArray freshStyleValue(quint32 key);

// The selection of a text (keys 6, 5, 7): characters [begin, end) and the cursor.
struct Selection {
    quint32 begin = 0, end = 0, cursor = 0;
    bool empty() const { return end <= begin; }
};
Selection selection(const Element *table);
void setSelection(Element *table, const Selection &selection);
// The number of characters of the text (code points of key 1), and of records (key 8).
int characterCount(const Element *table);
int recordCount(const Element *table);
// Record `index` of the text (the last one is the terminator); null past the end.
Element *record(Element *table, int index);
const Element *record(const Element *table, int index);

// TV§14.1 C: a style command with a selection writes the editor style and the records
// [first, end) (cut to the characters of the text); after it the terminator record is a copy of
// the last character's record.
void setStyleKeyInRange(Element *table, quint32 key, const QByteArray &bytes, int first, int end);
// The terminator record made a copy of the last character's record (a text without characters: kept).
void copyTerminator(Element *table);
// TV§14.1 C, `UTF8_TEXT SET`: one record per character, each a copy of the editor style; the
// terminator record stays as it was.
void rebuildRecords(Element *table, int characters);

// TV§8 [V 14.1 H]: the font effect of face `face` (an index into the text's face list): eight
// floats — bold x, bold y, scale x, shear x, shear y, scale y, offset x, offset y — in key
// 0x5202, the faces that have a record in key 0x5201 (one 2-byte entry each). A face without
// a record has the neutral values 0 0 | 1 0 0 1 | 0 0.
constexpr quint32 KeyEffectFaces = 0x5201, KeyEffects = 0x5202;
struct FontEffect {
    float v[8] = {0, 0, 1, 0, 0, 1, 0, 0};
};
FontEffect fontEffect(const Element *table, int face);
// Writes the record of `face`, adding it when the face has none (the first SET writes both keys).
void setFontEffect(Element *table, int face, const FontEffect &effect);

// Writes key `key` of a text table or of a style (by the table's id); a missing key is put
// at its place in the engine's order (an unknown key: at the end).
void setKey(Element *table, quint32 key, const QByteArray &bytes);

// TV§2.1: gives a text table that lacks keys of its schema every key with its fresh value,
// in the engine's order (keys OBC does not know stay, after the known ones), and the same
// for its style and records. A complete table, and one of an unknown schema, is not touched.
// True when something changed.
bool complete(Element *table);
// `complete` for every text table below `root`; the number of tables changed.
int completeAll(Element *root);

} // namespace obc::native::v4text
