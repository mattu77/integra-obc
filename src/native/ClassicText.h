// The stored form of a classic text (specs/render/text-effects.md, cited TE§n;
// text-spacing.md RTS§1; the element order of specs/vectors/text-fix/elements/
// classic_fresh_0581.txt): the body `0581 → 0500 → 0550`, its character records
// `0558` (the record at the cursor in `0555`, one per character + 1 in `0552`),
// the flag word `0565` and the two `055C` entries (0 text, 1 shadow).
//
// The commands edit the element tree in place, so every field and bit that is
// not named here round-trips as stored. A body or a record that lacks a field
// (a text written by an older OBC, an old engine version) reads the default
// and gets the field when a command sets it.
#pragma once

#include "codec/ElementStream.h"

#include <QList>
#include <QString>

namespace obc::native::ctext {

using codec::Element;

// `0565` (TE§1.2).
enum Flag : quint32 {
    FontAssigned = 0x10,
    ShadowGlyph = 0x20, // written with ShadowOn on the records that have FontAssigned (TE vectors sh_on)
    ShadowOn = 0x40,
    QualityHigh = 0x80,
    ShadowQualityHigh = 0x100,
    ColorEnabled = 0x200,
    ShadowColorEnabled = 0x400,
    Underline = 0x800,
    FixedPitch = 0x4000,
    Transform = 0x8000,
    CharAlpha = 0x20000,
};

// Element ids.
constexpr quint16 Body = 0x0550, Text = 0x056E, CursorRecord = 0x0555, RecordList = 0x0552, Record = 0x0558;
constexpr quint16 FontSlots = 0x0760, OwnMaterial = 0x0761;
constexpr quint16 Direction = 0x0554, JustifyChar = 0x0553, Sharpen = 0x056C, ShadowSharpen = 0x056D;
constexpr quint16 Anisotropy = 0x0579, ShadowAnisotropy = 0x057A, UnderlinePosition = 0x056F, UnderlineSize = 0x0570;
constexpr quint16 UnderlineType = 0x1835, BboxMethod = 0x057C, ComplexScript = 0x1840;
constexpr quint16 Kerning = 0x055F, Size = 0x055E, Position = 0x0561, PositionUsed = 0x0568, Rotation = 0x0562, RotationUsed = 0x0569;
constexpr quint16 Scaling = 0x0563, ScalingUsed = 0x056A, Center = 0x055A, CenterUsed = 0x0567, Shadow = 0x0564, Flags = 0x0565;
constexpr quint16 Entries = 0x055C, EntryFontSlot = 0x055D, EntryLitMark = 0x0560, EntryAlpha = 0x0559, EntryColor = 0x0574;
constexpr quint16 EntryLit = 0x1843, EntryType = 0x1844;

// A character record of a text without a font (flags 0, both text types 0).
Element defaultRecord();
// The body OBC writes for a new classic text: the fields TE§1.1 and RTS§1 name, at their defaults.
Element defaultBody(const QString &text);

// The field `id` of the body / of a record, added at its default (in the order of the
// engine's own bodies) when it is missing. Null for an id without a known default.
Element *bodyField(Element *body, quint16 id);
Element *recordField(Element *record, quint16 id);
// Field `id` of entry `entry` (0 text, 1 shadow) of the record's `055C`; the list is completed first.
Element *entryField(Element *record, int entry, quint16 id);
const Element *entryField(const Element *record, int entry, quint16 id);
// The colour leaf `0574 → 0001 → 0410` of an entry.
Element *entryColor(Element *record, int entry);
const Element *entryColor(const Element *record, int entry);

// The records in write order: the cursor record, then every `0552` record; the last
// `0552` record is the terminator's.
struct Records {
    Element *cursor = nullptr;
    QList<Element *> chars;
};
Records records(Element *body);
// `0552` follows the text: one record per character + 1. New characters take a copy of the
// cursor record (TE§1.2, RTS§1.1 [I]); nothing happens while the text has no `0552`.
void resizeRecords(Element *body, int characters);
// The index into `0552` of the character at `line` (from 1), `column` (from 0) of `text`
// (the string without its closing line feed); −1 outside the text.
int recordIndex(const QString &text, int line, int column);

} // namespace obc::native::ctext
