#include "TextGeometry.h"

#include "Bidi.h"
#include "Extrusion.h"
#include "codec/ClassicFont.h"

#include <QCache>
#include <QMutex>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace obc::render {

namespace {

struct Placed {
    const Font *font = nullptr;
    quint32 index = 0;
    int ch = 0;          // index into Layout::chars
    double x = 0, y = 0; // pen position (object units, before alignment)
    double scale = 0;    // object units per font unit of `font`
    double sx = 1;       // SCALE_JUSTIFIED: x factor of the line (RTS§4.4)
    char32_t code = 0;
    double size = 1;     // the character's size factor (055E)
    bool own = true;     // a glyph of the text's font (false: of the fallback font)
    int fx = -1;         // V4: the font effect of the glyph's face (TextLayoutOptions::v4Effects)
};

struct Layout {
    QList<Placed> glyphs;
    QList<TextChar> chars;
    BoundingBox box;
    BoundingBox frame; // the text box outline (TextGeometry::frame)
    BoundingBox ink;     // V4: the glyphs' ink (TV§5.9 GEOMETRIC)
    BoundingBox textBox; // V4: the text box, W × H as stored (TV§5.9 TEXT_BOX)
    std::shared_ptr<Font> font, fallback;
    bool approximate = false;
    int missingGlyphs = 0; // V4: characters the face lacks, laid out as `.notdef` (TV§4.4)
    bool unshaped = false; // V4: laid out without OpenType shaping (TV§5.1, the fallback)
    double lineBottom = 0, lineTop = 0; // TextGeometry
    QList<BoundingBox> lineEnds;
    // V4 automatic font size (TV§5.6): the lines' pitches together (n · p), and the widest
    // line's advance (a vertical text: the columns' widths together, the longest column).
    double stack = 0, along = 0;
    QList<TextBar> bars; // V4: the underline bars (TV§6)
};

// TV§14.1 G [V]: a subscript or superscript is the glyph and its advance × 0.58, lowered
// 0.098 em or raised 0.435 em (em of the character's own size).
constexpr double kModifierScale = 0.58, kSuperscriptRaise = 0.435, kSubscriptRaise = -0.098;

// The records of a V4 text's characters as the layout reads them (TV§2.2, §6), by the
// character's index in the text. A text without them (also every classic text): one font,
// size 1, `advanceScale` and `tracking` for every character.
struct Records {
    const TextLayoutOptions &o;
    Font &base;
    bool mixed() const { return !o.v4Chars.isEmpty(); }
    const V4CharStyle *style(int si) const { return si >= 0 && si < o.v4Chars.size() ? &o.v4Chars[si] : nullptr; }
    Font &font(int si) const
    {
        const V4CharStyle *st = style(si);
        return st && st->font ? *st->font : base;
    }
    // The record's font size against the text's; with the modifier: what the glyph is drawn at.
    double record(int si) const
    {
        const V4CharStyle *st = style(si);
        return st ? st->size : 1.0;
    }
    double glyph(int si) const
    {
        const V4CharStyle *st = style(si);
        return st ? st->size * (st->modifier ? kModifierScale : 1.0) : 1.0;
    }
    double raise(int si) const
    {
        const V4CharStyle *st = style(si);
        return !st || !st->modifier ? 0.0 : (st->modifier == 2 ? kSuperscriptRaise : kSubscriptRaise) * o.emUnits * st->size;
    }
    // Letter spacing (TV§5.4): the factor of the advance and the extension after it.
    double scale(int si) const { return o.charAdvanceScale.value(si, o.advanceScale); }
    double extra(int si) const { return si >= 0 && si < o.charSpacing.size() ? o.charSpacing[si] : o.tracking; }
    // The font effect of a face (TV§8): its index in the options; −1: none.
    int effect(const Font *f) const
    {
        for (int i = 0; i < int(o.v4Effects.size()); ++i)
            if (o.v4Effects[i].font ? o.v4Effects[i].font.get() == f : f == &base)
                return i;
        return -1;
    }
    // The ink of a glyph under a font effect, about (ox, oy), `gs` object units per font unit:
    // the outline's box grown by Bold, then its four corners through scale, shear and offset.
    void effectInk(BoundingBox &ink, int fx, const GlyphInfo &g, double upem, double gs, double ox, double oy) const
    {
        const V4FontEffect &e = o.v4Effects[fx].fx;
        const double x0 = g.xMin, y0 = g.yMin, x1 = g.xMax + e.boldX * upem, y1 = g.yMax + e.boldY * upem;
        for (const auto &c : {std::pair{x0, y0}, std::pair{x1, y0}, std::pair{x0, y1}, std::pair{x1, y1}})
            ink.add(ox + (e.scaleX * c.first + e.shearX * c.second + e.offsetX * upem) * gs,
                    oy + (e.shearY * c.first + e.scaleY * c.second + e.offsetY * upem) * gs, 0);
    }
    // What makes a shaping run (TV§5.1 step 1): the face is compared by the shaper itself.
    quint32 runStyle(int si) const
    {
        const V4CharStyle *st = style(si);
        return st ? quint32(qHash(st->size)) * 4u + st->modifier : 0u;
    }
    // The shaped glyphs of a line in drawing order; ShapedGlyph::font is never null.
    QList<ShapedGlyph> shape(const QList<uint> &codes, const QList<int> &src) const
    {
        QList<ShapedGlyph> run;
        if (!mixed()) {
            run = base.shape(codes, o.v4Rtl);
        } else {
            QList<const Font *> fonts;
            QList<quint32> styles;
            fonts.reserve(codes.size());
            styles.reserve(codes.size());
            for (qsizetype i = 0; i < codes.size(); ++i) {
                fonts.append(&font(src.value(i, -1)));
                styles.append(runStyle(src.value(i, -1)));
            }
            run = Font::shapeRuns(codes, o.v4Rtl, fonts, styles);
        }
        for (ShapedGlyph &g : run)
            if (!g.font)
                g.font = &base;
        return run;
    }
};

std::shared_ptr<Font> resolveFont(const TextLayoutOptions &o, bool *approximate)
{
    *approximate = false;
    if (o.font)
        return o.font;
    *approximate = true;
    // TV§4.4 (V4 text): a system font of the stored family and style, else the default
    // sans-serif. Classic text: Arial first when no family is known.
    if (o.v4Vertical > 0 && o.fontFamily.isEmpty())
        return Font::system(QString());
    if (auto f = Font::system(o.fontFamily.isEmpty() ? QStringLiteral("Arial") : o.fontFamily, o.fontStyle))
        return f;
    return Font::system(QString());
}

// One line of the text: its characters with their indices in the text (the records of a V4
// text address them), and the index of the character that ends it — the line break, or the
// space a wrap dropped; −1: none (the last line, a break inside a word).
struct SourceLine {
    QList<uint> codes;
    QList<int> src;
    int breakSrc = -1;
};

// The explicit lines of the text: split at line breaks, a trailing one ignored, carriage
// returns dropped. Empty for an empty text.
QList<SourceLine> sourceLines(const TextLayoutOptions &o)
{
    QList<uint> text = o.text.toUcs4();
    if (!text.isEmpty() && text.last() == U'\n')
        text.removeLast();
    if (text.isEmpty())
        return {};
    QList<SourceLine> lines(1);
    for (qsizetype i = 0; i < text.size(); ++i) {
        const uint c = text[i];
        if (c == U'\r')
            continue;
        if (c == U'\n') {
            lines.last().breakSrc = int(i);
            lines.append(SourceLine{});
            continue;
        }
        // TV§5.7 SPACE: a tab is a space, for width and for wrapping.
        lines.last().codes.append(o.v4TabMode == 2 && c == U'\t' ? uint(U' ') : c);
        lines.last().src.append(int(i));
    }
    return lines;
}

// TV§5.7 TAB_STOP [V 14.1 F]: the next multiple of the tab stop width past `pen` (the distance
// from the line's start); a pen on a stop goes to the next one. A width of 0: no advance. A
// negative width moves the pen back: measured, `H⇥H` with the width −50 puts the second `H`
// 50 left of the first, which is the stop number of the positive width times the negative one.
double nextTabStop(double pen, double stop)
{
    if (stop == 0 || !std::isfinite(stop))
        return pen;
    return (std::floor(std::max(pen, 0.0) / std::abs(stop) + 1e-9) + 1) * stop;
}

bool isMark(char32_t c)
{
    const QChar::Category k = QChar::category(c);
    return k == QChar::Mark_NonSpacing || k == QChar::Mark_Enclosing;
}

// TV§5.8 [V 14.1 E]: one upright glyph per character in a cell of 1 em; the middle of the
// glyph's advance width is on the column's centre line and its ink box is centred vertically
// in the cell (no baseline). A font with vertical metrics (`vmtx`) was not measured: the
// glyph's advance height and its vertical origin [OBC rule].
struct ColumnGlyph {
    quint32 index = 0;
    double advance = 0;        // down the column, object units, before letter spacing
    double originX = 0, originY = 0; // from the glyph's origin to the top centre of its cell
};

ColumnGlyph columnGlyph(const Font &font, const V4VerticalMetrics &vm, double gs, char32_t c)
{
    ColumnGlyph out;
    out.index = font.glyphIndex(c);
    double a = 0, x = 0, y = 0;
    if (font.verticalMetrics(out.index, &a, &x, &y)) {
        out.advance = a * gs;
        out.originX = x * gs;
        out.originY = y * gs;
    } else {
        Q_UNUSED(vm);
        const GlyphInfo g = font.glyph(out.index);
        out.advance = font.unitsPerEm() * gs;
        out.originX = g.advance * gs / 2;
        out.originY = out.advance / 2 + (g.hasOutline ? (g.yMin + g.yMax) * gs / 2 : 0.0);
    }
    return out;
}

// The advance of the character `si` of the text down its column: SCALE · cell + the
// extension (TV§5.4, §14.1 E). A combining mark stays with the character before it.
double columnAdvance(const TextLayoutOptions &o, const Records &R, char32_t c, int si)
{
    if (isMark(c))
        return 0;
    Font &f = R.font(si);
    const double gs = o.emUnits / f.unitsPerEm() * o.charSize.value(si, 1.0) * R.glyph(si);
    return columnGlyph(f, v4VerticalMetrics(f), gs, c).advance * R.scale(si) + o.charKerning.value(si, 0.0) + R.extra(si);
}

// RX§1.4: pen advance + kerning rounded to upem/32, the line box from the
// descender to the tallest glyph used so far, lines at the line height plus
// LINE_SPACING, alignment on each line's box.
// V4 wrapping (text-fix.md §1.1 [I]): lines broken at the box width by pen
// advance (kerning ignored); WORD / SPACE at spaces, ANY anywhere.
// Classic box (RTS§4.2): the font's pair kerning counts too; a space at a break hangs (§4.3).
struct WrapLine {
    QString text;
    bool midWord = false;   // broken inside a word: aligned on the pen, boxed on the ink (RTS§4.3)
    bool paragraphEnd = true; // the last line of an explicit line: JUSTIFIED leaves it (RTS§4.4)
    QList<int> src;         // SourceLine::src of its characters
    int breakSrc = -1;      // SourceLine::breakSrc
};

QList<WrapLine> wrapLines(const QList<SourceLine> &in, const TextLayoutOptions &o, Font &font, double s)
{
    QList<WrapLine> out;
    const bool v4 = o.v4Vertical > 0;
    const Records R{o, font};
    const auto whole = [](const SourceLine &line) {
        return WrapLine{QString::fromUcs4(reinterpret_cast<const char32_t *>(line.codes.constData()), line.codes.size()), false, true, line.src, line.breakSrc};
    };
    // TV§5.8: the lines of a vertical text are columns; they break at the box height.
    const bool columns = v4 && o.v4Columns;
    const double width = o.wrapWidth > 0 ? o.wrapWidth : columns ? o.boxHeight : o.boxWidth;
    // V4 (TF§1.1): no wrapping keeps everything; a wrapping text without a width breaks at each chance.
    if (o.wrap <= 1 || (!(width > 0) && !v4)) {
        for (const SourceLine &line : in)
            out.append(whole(line));
        return out;
    }
    const bool tabStops = v4 && o.v4TabMode == 3; // TV§5.7
    // The classic pair kerning is rounded to upem / 32 (RX§1.4.3); V4 text takes it unrounded (TV§5.1).
    const int kernStep = v4 ? 1 : std::max(1, font.unitsPerEm() / 32);
    // V4 with the shaper (TV§5.1): the advances of the explicit line as shaped — the first
    // character of a cluster carries its glyphs' advances (kerning included), the others none.
    const bool shaped = v4 && !columns && font.canShape();
    QList<double> shapedAdvance;
    QList<bool> clusterStart;
    const auto shapeLine = [&](const SourceLine &line) {
        shapedAdvance.fill(0.0, line.codes.size());
        clusterStart.fill(false, line.codes.size());
        for (const ShapedGlyph &g : R.shape(line.codes, line.src))
            if (g.cluster >= 0 && g.cluster < line.codes.size()) {
                const int si = line.src[g.cluster];
                clusterStart[g.cluster] = true;
                shapedAdvance[g.cluster] += g.advance * o.emUnits / g.font->unitsPerEm() * o.charSize.value(si, 1.0) * R.glyph(si) * R.scale(si);
            }
    };
    for (const SourceLine &line : in) {
        const QList<uint> &cs = line.codes;
        if (shaped)
            shapeLine(line);
        // `ci`: the character's index in the explicit line; `pen`: the wrapped line's length
        // before it (a tab stop is measured from the line's start). Its record — size, letter
        // spacing — is that of its index in the text (TE§7.2, TV§2.2).
        const auto adv = [&](qsizetype ci, char32_t before, double pen) {
            const char32_t c = cs[ci];
            const int si = line.src[ci];
            if (tabStops && c == U'\t')
                return nextTabStop(pen, o.v4TabStop) - pen;
            if (columns)
                return columnAdvance(o, R, c, si);
            if (shaped) // the letter spacing's extension once per cluster (TV§5.4)
                return clusterStart.value(ci, false) ? shapedAdvance[ci] + o.charKerning.value(si, 0.0) + R.extra(si) : 0.0;
            Font &f = R.font(si);
            double a = f.glyph(f.glyphIndex(c)).advance * (o.emUnits / f.unitsPerEm()) * o.charSize.value(si, 1.0) * R.glyph(si) * R.scale(si)
                     + o.charKerning.value(si, 0.0) + R.extra(si) + (c == U' ' ? o.wordSpacing : 0);
            if ((o.wrapWidth > 0 || v4) && o.kerning && before && &f == &font)
                if (const int k = font.kerning(font.glyphIndex(before), font.glyphIndex(c)))
                    a += std::round(double(k) / kernStep) * kernStep * s * (ci > 0 ? R.scale(line.src[ci - 1]) : o.advanceScale);
            return a;
        };
        // The wrapped line cs[first, first + count).
        qsizetype first = 0, count = 0;
        const auto emitLine = [&](qsizetype from, qsizetype n, bool midWord, bool end, int breakSrc) {
            while (n > 0 && cs[from + n - 1] == U' ' && !end) {
                --n;
                midWord = false;
                breakSrc = line.src[from + n]; // the first of the spaces dropped
            }
            out.append({QString::fromUcs4(reinterpret_cast<const char32_t *>(cs.constData() + from), n), midWord, end, line.src.mid(from, n), breakSrc});
        };
        double w = 0;
        qsizetype lastSpace = -1; // in the wrapped line
        for (qsizetype ci = 0; ci < cs.size(); ++ci) {
            const uint c = cs[ci];
            double a = adv(ci, count ? cs[ci - 1] : 0, w);
            // A character inside a cluster (the rest of a ligature, a mark) stays with its cluster.
            const bool inCluster = shaped && !clusterStart.value(ci, true);
            if (count > 0 && w + a > width && c != U' ' && !inCluster) {
                if (o.wrap != 4 && lastSpace >= 0) {
                    emitLine(first, lastSpace, false, false, line.src[first + lastSpace]);
                    count -= lastSpace + 1;
                    first += lastSpace + 1;
                } else if (o.wrap == 4) {
                    emitLine(first, count, true, false, -1);
                    first = ci;
                    count = 0;
                }
                w = 0;
                for (qsizetype i = 0; i < count; ++i)
                    w += adv(first + i, i ? cs[first + i - 1] : 0, w);
                a = adv(ci, count ? cs[ci - 1] : 0, w);
                lastSpace = -1;
                for (qsizetype i = 0; i < count; ++i)
                    if (cs[first + i] == U' ')
                        lastSpace = i;
            }
            if (c == U' ')
                lastSpace = count;
            ++count;
            w += a;
        }
        emitLine(first, count, false, true, line.breakSrc);
    }
    return out;
}

// TV§5.8: a V4 text with LAYOUT VERTICAL. Each line is a column, `pitch` wide (the line
// height terms act as the column width); the characters run top to bottom, one upright glyph
// each, centred in the column (columnGlyph). COLUMN_PROGRESSION puts each new column to the
// right or to the left of the one before.
// Placement [V 14.1 E for the cases measured]: the horizontal alignment places the block of
// columns — from x = 0, centred on it, or ending at it — and the vertical alignment each
// column on its own: its top at y = 0, centred on it, or its end at it (a space at a
// column's end hangs [OBC rule]). FIRST_LINE is as ALIGNMENT. Adjustment NONE places both
// inside the box instead [OBC rule, mirrored from TF§1.1; the box was not measured].
void layoutColumns(const TextLayoutOptions &o, Layout &L, Font &font, double s, const V4VerticalMetrics &vm, double pitch, const QList<WrapLine> &lines)
{
    const Records R{o, font};
    // [V 14.1 E] The first column's centre line is (A + D) / 2 from the block's starting edge
    // whatever the scale, the columns one pitch apart: the mirror of "top = first baseline + A",
    // so the block is n · p − S · G wide (the gap lies between columns only).
    const double half = (vm.ascent + vm.descent) * s / 2;
    const double gap = vm.lineGap * s * o.lineScale;
    struct Column {
        qsizetype firstGlyph = 0, endGlyph = 0;
        double length = 0; // the pen after the last character
        double align = 0;  // the same without white space at the end
    };
    QList<Column> columns;
    const bool tabStops = o.v4TabMode == 3;
    for (qsizetype li = 0; li < lines.size(); ++li) {
        if (li > 0) { // the line break ends the previous column
            TextChar br;
            br.code = U'\n';
            br.line = int(li) - 1;
            br.y = -columns.last().length;
            br.source = lines[li - 1].breakSrc;
            L.chars.append(br);
        }
        Column col;
        col.firstGlyph = L.glyphs.size();
        double pen = 0, penWord = 0; // down from the column's top
        double baseX = 0, baseY = 0; // where a combining mark of the last character goes
        bool base = false;
        const QList<uint> codes = lines[li].text.toUcs4();
        for (qsizetype ci = 0; ci < codes.size(); ++ci) {
            const char32_t c = codes[ci];
            const qsizetype at = L.chars.size();
            // The character's record (TV§6): its face and size; a subscript or superscript is
            // only smaller here (its shift in a column is not measured).
            const int si = lines[li].src.value(ci, -1);
            Font &cf = R.font(si);
            const double size = o.charSize.value(at, 1.0) * R.glyph(si), gs = o.emUnits / cf.unitsPerEm() * size;
            TextChar tc;
            tc.code = c;
            tc.line = int(li);
            tc.size = size;
            tc.source = si;
            if (tabStops && c == U'\t') { // TV§5.7: the next stop down the column
                tc.y = -pen;
                tc.advance = 0;
                pen = nextTabStop(pen, o.v4TabStop);
                L.chars.append(tc);
                base = false;
                continue;
            }
            const bool mark = base && isMark(c);
            const ColumnGlyph cg = columnGlyph(cf, vm, gs, c);
            if (!cg.index && c > 0x20)
                ++L.missingGlyphs; // TV§4.4: the face's own `.notdef`
            const GlyphInfo g = cf.glyph(cg.index);
            // x is relative to the column's centre line until the columns are placed.
            const double gx = mark ? baseX : -cg.originX, gy = mark ? baseY : -pen - cg.originY;
            tc.x = gx;
            tc.y = gy;
            tc.advance = g.advance * gs;
            if (g.hasOutline) {
                const int fx = R.effect(&cf);
                if (fx >= 0) {
                    R.effectInk(tc.ink, fx, g, cf.unitsPerEm(), gs, 0, 0);
                } else {
                    tc.ink.add(g.xMin * gs, g.yMin * gs, 0);
                    tc.ink.add(g.xMax * gs, g.yMax * gs, 0);
                }
                L.glyphs.append({&cf, cg.index, int(at), gx, gy, gs, 1, c, size, true, fx});
            }
            L.chars.append(tc);
            if (mark)
                continue;
            baseX = gx + g.advance * gs;
            baseY = gy;
            base = true;
            pen += cg.advance * R.scale(si) + R.extra(si) + o.charKerning.value(at, 0.0);
            if (c != U' ' && c != U'\t')
                penWord = pen;
        }
        col.endGlyph = L.glyphs.size();
        col.length = pen;
        col.align = penWord;
        columns.append(col);
    }
    const qsizetype n = columns.size();
    const bool none = o.v4Adjustment == 1; // inside the box, which moves the text (TF§1.1)
    const double W = o.boxWidth, H = o.boxHeight;
    // The block of columns before alignment: from x = 0 to the right, or to the left.
    const double blockWidth = double(n) * pitch - gap;
    const double blockMin = o.v4ColumnsRtl ? -blockWidth : 0, blockMax = o.v4ColumnsRtl ? 0 : blockWidth;
    L.stack = double(n) * pitch;
    double dx = o.horizontal == 2 ? -blockMax : o.horizontal == 3 ? -(blockMin + blockMax) / 2 : -blockMin;
    if (none)
        dx += o.horizontal == 2 ? W : o.horizontal == 3 ? W / 2 : 0;
    L.lineTop = vm.ascent * s;
    L.lineBottom = -vm.descent * s;
    double top = 0, bottom = 0;
    for (qsizetype i = 0; i < n; ++i) {
        const Column &col = columns[i];
        const double centre = (o.v4ColumnsRtl ? -1 : 1) * (half + double(i) * pitch) + dx;
        L.along = std::max(L.along, col.length);
        double dy = o.v4Vertical == 2 ? col.align / 2 : o.v4Vertical == 3 ? col.align : 0;
        if (none)
            dy -= o.v4Vertical == 2 ? H / 2 : o.v4Vertical == 3 ? H : 0;
        for (qsizetype k = col.firstGlyph; k < col.endGlyph; ++k) {
            L.glyphs[k].x += centre;
            L.glyphs[k].y += dy;
        }
        for (TextChar &c : L.chars)
            if (c.line == int(i)) {
                c.x += centre;
                c.y += dy;
            }
        top = i == 0 ? dy : std::max(top, dy);
        bottom = i == 0 ? dy - col.length : std::min(bottom, dy - col.length);
        BoundingBox end; // the column's end, across its width
        end.add(centre - pitch / 2, dy - col.length, 0);
        end.add(centre + pitch / 2, dy - col.length, 0);
        L.lineEnds.append(end);
    }
    L.box.add(blockMin + dx, bottom, 0);
    L.box.add(blockMax + dx, top, o.extrusion > 0 ? -o.extrusion : 0);
    for (const TextChar &c : std::as_const(L.chars))
        if (c.ink.valid) {
            L.ink.add(c.x + c.ink.min[0], c.y + c.ink.min[1], 0);
            L.ink.add(c.x + c.ink.max[0], c.y + c.ink.max[1], 0);
        }
    // The text box, W × H as stored, anchored like the text (TV§5.9, TF§1.1).
    const double x0 = none ? 0 : o.horizontal == 2 ? -W : o.horizontal == 3 ? -W / 2 : 0;
    const double y1 = none ? 0 : o.v4Vertical == 2 ? H / 2 : o.v4Vertical == 3 ? H : 0;
    L.textBox.add(x0, y1 - H, 0);
    L.textBox.add(x0 + W, y1, 0);
    if (o.frameWidth > 0 || o.frameHeight > 0) { // an axis without a size follows the text
        L.frame.add(o.frameWidth > 0 ? x0 : L.box.min[0], o.frameHeight > 0 ? y1 - H : L.box.min[1], 0);
        L.frame.add(o.frameWidth > 0 ? x0 + W : L.box.max[0], o.frameHeight > 0 ? y1 : L.box.max[1], 0);
    }
}

std::optional<Layout> layout(const TextLayoutOptions &o)
{
    const QList<SourceLine> explicitLines = sourceLines(o);
    if (explicitLines.isEmpty())
        return std::nullopt;
    Layout L;
    L.font = resolveFont(o, &L.approximate);
    if (!L.font)
        return std::nullopt;
    Font &font = *L.font;
    const double s = o.emUnits / font.unitsPerEm();
    QList<WrapLine> wrapped = wrapLines(explicitLines, o, font, s);
    // V4 (TF§1.1, TV§5.2–5.3): pitch = S · (A + D + G) + L with the font's V4 metrics
    // (v4VerticalMetrics); the block's top is the first baseline + A.
    const bool v4 = o.v4Vertical > 0;
    const V4VerticalMetrics vm = v4 ? v4VerticalMetrics(font) : V4VerticalMetrics{};
    const double ascent = v4 ? vm.ascent * s : font.ascender() * s;
    const double pitch = (v4 ? vm.ascent + vm.descent + vm.lineGap : font.lineHeight()) * s * o.lineScale + o.lineSpacing;
    bool justify = o.wrapWidth > 0;
    if (o.wrapWidth > 0) {
        // The lines that fit the height (RTS§4.2): one line box, then one pitch per line [I block
        // height]. None fits: as without the box.
        for (const WrapLine &line : wrapped)
            for (char32_t c : line.text.toUcs4())
                if (const GlyphInfo g = font.glyph(font.glyphIndex(c)); g.hasOutline)
                    font.markUsed(g.yMax);
        const double lineBox = (font.usedTop() - font.descender()) * s;
        qsizetype keep = o.wrapHeight < lineBox ? 0
                       : pitch > 0              ? qsizetype((o.wrapHeight - lineBox) / pitch) + 1
                                                : wrapped.size();
        if (keep <= 0) {
            TextLayoutOptions plain = o;
            plain.wrap = 1;
            wrapped = wrapLines(explicitLines, plain, font, s);
            justify = false;
        } else if (keep < wrapped.size()) {
            wrapped.resize(keep);
        }
    }
    if (v4 && o.wrap > 1 && pitch > 0) {
        // V4 wrapping: whole lines of one pitch each fit the height, the first always stays (TF§1.1).
        // A vertical text (TV§5.8): whole columns of one pitch each fit the box width.
        const qsizetype keep = std::max<qsizetype>(1, qsizetype(std::floor((o.v4Columns ? o.boxWidth : o.boxHeight) / pitch)));
        if (keep < wrapped.size())
            wrapped.resize(keep);
    }
    QStringList lines;
    for (const WrapLine &line : wrapped)
        lines << line.text;
    if (v4 && o.v4Columns) {
        layoutColumns(o, L, font, s, vm, pitch, wrapped);
        return L;
    }
    const Records R{o, font};
    // TV§5.3, §14.1 G [V]: the ascent, descent and gap of each line are the largest of its
    // characters' — the record of the character that ends the line included — each of its own
    // face at its own size (several faces in a line: [I]); the next baseline is
    //   baseline(i + 1) = baseline(i) + A_i − (S · (A_i + D_i + G_i) + L) − A_(i + 1).
    // A text whose characters all have the text's face and size: −i · p, as ever.
    struct LineMetric {
        double A = 0, D = 0, G = 0, baseline = 0;
    };
    QList<LineMetric> metric(wrapped.size());
    if (v4) {
        for (qsizetype li = 0; li < wrapped.size(); ++li) {
            LineMetric &m = metric[li];
            if (!R.mixed()) {
                m = {ascent, vm.descent * s, vm.lineGap * s, -double(li) * pitch};
                continue;
            }
            QList<int> of = wrapped[li].src;
            if (wrapped[li].breakSrc >= 0)
                of.append(wrapped[li].breakSrc);
            if (of.isEmpty()) // an empty last line: the character before it
                of.append(li > 0 && wrapped[li - 1].breakSrc >= 0 ? wrapped[li - 1].breakSrc : 0);
            for (const int si : std::as_const(of)) {
                const Font &f = R.font(si);
                const V4VerticalMetrics fm = v4VerticalMetrics(f);
                const double k = o.emUnits / f.unitsPerEm() * R.record(si);
                m.A = std::max(m.A, fm.ascent * k);
                m.D = std::max(m.D, fm.descent * k);
                m.G = std::max(m.G, fm.lineGap * k);
            }
            if (li > 0) {
                const LineMetric &b = metric[li - 1];
                m.baseline = b.baseline + b.A - (o.lineScale * (b.A + b.D + b.G) + o.lineSpacing) - m.A;
            }
        }
    }
    std::shared_ptr<Font> fallback; // for characters the font lacks (resolved on demand)
    bool fallbackTried = false;
    // The classic pair kerning is rounded to upem / 32 (RX§1.4.3). V4 text (TV§5.1): shaped
    // with the font's OpenType tables, advances unrounded; without the shaper the advances and
    // the `kern` pairs, unrounded, no ligatures, and the text is reported approximate.
    const int kernStep = v4 ? 1 : std::max(1, font.unitsPerEm() / 32);
    const bool shaped = v4 && font.canShape();
    L.unshaped = v4 && !shaped;

    struct Line {
        double xmin = 0, xmax = 0;
        double align = 0; // the right edge the alignment uses (the pen of a line broken in a word, RTS§4.3)
        qsizetype first = 0, end = 0;
        double penEnd = 0;  // where the line ends (TE§7.3): the pen after its last character, its start when right to left
        double anchor = 0;  // ORIENTATION CHAR: the pen of the justification character, else the line's end (TE§8)
        double size = 1;    // the largest character size of the line
        double baseline = 0;
    };
    const bool rtl = o.direction == 1, vertical = o.direction == 2 || o.direction == 3;
    const bool fixed = o.fixedCell > 0;
    // The glyph of a character: the font's, else the fallback font's.
    const auto resolve = [&](char32_t c, const Font **gf, quint32 *idx) {
        *gf = &font;
        *idx = font.glyphIndex(c);
        if (*idx || c <= 0x20)
            return;
        if (o.v4Vertical > 0) {
            // TV§4.4 [OBC rule]: a V4 text draws the face's own `.notdef` glyph for a character
            // the face lacks; a glyph of another font would change widths.
            ++L.missingGlyphs;
            return;
        }
        if (!fallbackTried) {
            fallbackTried = true;
            fallback = Font::system(QString());
            if (fallback.get() == &font)
                fallback.reset();
        }
        if (fallback)
            if (const quint32 fi = fallback->glyphIndex(c)) {
                *gf = fallback.get();
                *idx = fi;
                L.approximate = true;
            }
    };
    if (vertical) {
        // TE§8, §13.1 [V 2026-12-14 for one line]: one upright character per row at the column's
        // pen x with its own bearings, the baselines one em (× the character's size) + KERNING
        // apart, going down or up. The box is the column's width — the font's line pitch
        // + LINE_SPACING — whatever the characters; ORIENTATION RIGHT / CENTER shift by the font
        // box's x max and its half. Further lines are further columns to the right [U: not
        // measured].
        const bool up = o.direction == 3;
        double columnX = 0, top = 0, bottom = 0, penEnd = 0, lowest = 0;
        double shift = 0;
        bool any = false;
        const double step = up ? 1 : -1;
        // One em in whole internal units of the base font, as the advances are (51.2 for an em of 51.1973).
        const double rowEm = o.advanceStep > 0 ? std::round(o.emUnits / o.advanceStep) * o.advanceStep : o.emUnits;
        const double descender = o.lineBox ? o.lineBottom : font.descender() * s;
        const auto ascender = [&] { return o.lineBox && (font.usedTop() <= font.asciiYMax() || font.usedTop() * s < o.lineTop) ? o.lineTop : font.usedTop() * s; };
        struct Row {
            double y, size;
        };
        QList<Row> rows;
        for (qsizetype li = 0; li < lines.size(); ++li) {
            if (li > 0) {
                TextChar br;
                br.code = U'\n';
                br.line = int(li) - 1;
                br.x = columnX;
                L.chars.append(br);
            }
            double y = 0, columnSize = 0;
            const qsizetype firstRow = rows.size();
            for (char32_t c : lines[li].toUcs4()) {
                const Font *gf = nullptr;
                quint32 idx = 0;
                resolve(c, &gf, &idx);
                const qsizetype at = L.chars.size();
                const double size = o.charSize.value(at, 1.0);
                columnSize = std::max(columnSize, size);
                const double unscaled = o.emUnits / gf->unitsPerEm();
                const GlyphInfo g = gf->glyph(idx);
                const auto units = [&](double fontUnits) {
                    const double v = fontUnits * unscaled;
                    return (o.advanceStep > 0 ? std::round(v / o.advanceStep) * o.advanceStep : v) * size;
                };
                TextChar tc;
                tc.code = c;
                tc.line = int(li);
                tc.x = columnX;
                tc.y = y;
                tc.size = size;
                tc.advance = units(g.advance);
                if (g.hasOutline) {
                    tc.ink.add(units(g.xMin) - o.outline * size, units(g.yMin) - o.outline * size, 0);
                    tc.ink.add(units(g.xMax) + o.outline * size, units(g.yMax) + o.outline * size, 0);
                    font.markUsed(gf == &font ? g.yMax : int(std::ceil(g.yMax * unscaled / s - 1e-6)));
                    L.glyphs.append({gf, idx, int(at), columnX, y, unscaled * size, 1, c, size, gf == &font});
                }
                L.chars.append(tc);
                rows.append({y, size});
                y += step * (rowEm * size + o.tracking + o.charKerning.value(at, 0.0) + (c == U' ' ? o.wordSpacing : 0));
            }
            if (columnSize <= 0)
                columnSize = 1;
            const double width = font.lineHeight() * s * o.lineScale * columnSize + o.lineSpacing;
            if (rows.size() > firstRow) {
                const Row &a = rows[firstRow], &b = rows.last();
                const double t = up ? b.y + ascender() * b.size : a.y + ascender() * a.size;
                const double bt = up ? a.y + descender * a.size : b.y + descender * b.size;
                top = any ? std::max(top, t) : t;
                bottom = any ? std::min(bottom, bt) : bt;
                penEnd = any ? std::max(penEnd, y) : y;
                lowest = any ? std::min({lowest, a.y, b.y}) : std::min(a.y, b.y);
                any = true;
            }
            shift = std::max(shift, (o.fontBox ? o.fontBoxRight : font.header().xMax * s) * columnSize);
            columnX += width;
        }
        L.lineTop = ascender();
        L.lineBottom = descender;
        if (!any) {
            top = L.lineTop;
            bottom = L.lineBottom;
        }
        double dy = 0;
        switch (o.vertical) {
        case 4: dy = -std::max(top, penEnd); break; // TOP: the pen's end of a text going up (TE§13.1)
        case 5: dy = -lowest; break;                // BOTTOM: the lowest baseline
        case 3: dy = -(top + bottom) / 2; break;
        default: break;
        }
        const double dx = o.horizontal == 2 ? -shift : o.horizontal == 3 ? -shift / 2 : 0;
        for (Placed &p : L.glyphs) {
            p.x += dx;
            p.y += dy;
        }
        for (TextChar &c : L.chars) {
            c.x += dx;
            c.y += dy;
        }
        L.fallback = fallback;
        L.box.add(dx, bottom + dy, 0);
        L.box.add(columnX + dx, top + dy, 0);
        L.lineEnds.append(L.box);
        return L;
    }
    QList<Line> boxes;
    // TE§7.2: a character's size scales its line box too; the text's box takes the largest of
    // the first line for its top and of the last line for its bottom.
    double firstLineSize = 1, lastLineSize = 1;
    for (qsizetype li = 0; li < lines.size(); ++li) {
        double lineSize = 0;
        Line line;
        line.first = L.glyphs.size();
        const double baseline = v4 ? metric[li].baseline : -double(li) * pitch;
        const QList<int> &srcs = wrapped[li].src;
        double pen = 0;
        bool firstInk = true;
        double inkRight = 0;
        double penWord = 0; // the pen after the last character that is not a space
        quint32 prev = 0;
        double prevSpacing = 1;
        if (li > 0) { // the line break ends the previous line
            TextChar br;
            br.code = U'\n';
            br.line = int(li) - 1;
            br.y = v4 ? metric[li - 1].baseline : -double(li - 1) * pitch;
            br.x = boxes.isEmpty() ? 0 : boxes.last().penEnd;
            br.source = v4 ? wrapped[li - 1].breakSrc : int(L.chars.size());
            L.chars.append(br);
        }
        // The characters stay in the text's order (their records address them, TE§7.1); a
        // right-to-left line visits them from the last to the first (TE§8).
        const QList<uint> codes = lines[li].toUcs4();
        const qsizetype count = codes.size(), lineBase = L.chars.size();
        L.chars.resize(lineBase + count);
        qsizetype anchorAt = -1;
        double anchorX = 0;
        if (shaped) {
            // TV§5.1: the line's glyphs from the shaper, in drawing order. A cluster is the
            // glyphs of one or more characters (a ligature, a base with its marks): its first
            // character carries the advance and the ink, and its record's size, letter spacing
            // (TV§5.4: SCALE · advance + the extension, once per cluster) and colour apply.
            const QList<ShapedGlyph> run = R.shape(codes, srcs);
            // TV§5.7 TAB_STOP: the pen jumps to the next stop, measured from the line's start
            // in reading order (the visual order differs in bidirectional text): the advance
            // of every tab, from the clusters' advances in the text's order.
            QList<double> tabAdvance;
            if (o.v4TabMode == 3 && codes.contains(uint(U'\t'))) {
                QList<double> own(count, 0.0);
                QList<bool> start(count, false);
                for (const ShapedGlyph &g : run) {
                    const qsizetype cl = std::clamp(g.cluster, 0, int(count) - 1);
                    own[cl] += g.advance * (o.emUnits / g.font->unitsPerEm()) * o.charSize.value(lineBase + cl, 1.0) * R.glyph(srcs.value(cl, -1))
                             * R.scale(srcs.value(cl, -1));
                    start[cl] = true;
                }
                tabAdvance.fill(0.0, count);
                double reading = 0;
                for (qsizetype j = 0; j < count; ++j) {
                    if (codes[j] == U'\t') {
                        tabAdvance[j] = nextTabStop(reading, o.v4TabStop) - reading;
                        reading += tabAdvance[j];
                    } else if (start[j]) {
                        reading += own[j] + R.extra(srcs.value(j, -1)) + o.charKerning.value(lineBase + j, 0.0);
                    }
                }
            }
            QList<int> starts;
            starts.reserve(run.size());
            for (const ShapedGlyph &g : run)
                starts.append(g.cluster);
            std::sort(starts.begin(), starts.end());
            starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
            for (qsizetype j = 0; j < count; ++j) { // every character, also one without a glyph
                TextChar tc;
                tc.code = codes[j];
                tc.line = int(li);
                tc.y = baseline;
                tc.source = srcs.value(j, -1);
                L.chars[lineBase + j] = tc;
            }
            for (qsizetype gi = 0; gi < run.size();) {
                const int cluster = std::clamp(run[gi].cluster, 0, int(count) - 1);
                qsizetype ge = gi + 1;
                while (ge < run.size() && run[ge].cluster == run[gi].cluster)
                    ++ge;
                const auto next = std::upper_bound(starts.cbegin(), starts.cend(), cluster);
                const qsizetype clusterEnd = next == starts.cend() ? count : std::min<qsizetype>(*next, count);
                const qsizetype at = lineBase + cluster;
                // The record of the cluster's first character (TV§2.2, §6): face and size (the
                // run was shaped with them), modifier, letter spacing.
                const int si = srcs.value(cluster, -1);
                const Font &gfont = *run[gi].font;
                const double size = o.charSize.value(at, 1.0) * R.glyph(si);
                lineSize = std::max(lineSize, size);
                const double gs = o.emUnits / gfont.unitsPerEm() * size;
                const double spacing = R.scale(si);
                const double raised = baseline + R.raise(si) * o.charSize.value(at, 1.0);
                TextChar &tc = L.chars[at];
                tc.x = pen;
                tc.y = raised;
                tc.size = size;
                double advance = 0;
                bool space = true;
                for (qsizetype j = cluster; j < clusterEnd; ++j)
                    space = space && codes[j] == U' ';
                if (!tabAdvance.isEmpty() && codes[cluster] == U'\t') {
                    // The tab itself draws nothing and is white space at the line's end.
                    tc.advance = tabAdvance[cluster];
                    pen += tc.advance;
                    for (qsizetype j = cluster + 1; j < clusterEnd; ++j)
                        L.chars[lineBase + j].x = pen;
                    gi = ge;
                    continue;
                }
                for (qsizetype k = gi; k < ge; ++k) {
                    const ShapedGlyph &sg = run[k];
                    if (!sg.index && codes[cluster] > 0x20)
                        ++L.missingGlyphs; // TV§4.4: the face's own `.notdef`
                    const GlyphInfo g = gfont.glyph(sg.index);
                    const double gx = advance + sg.xOffset * gs, gy = sg.yOffset * gs;
                    if (g.hasOutline) {
                        const int fx = R.effect(&gfont);
                        if (fx >= 0) {
                            R.effectInk(tc.ink, fx, g, gfont.unitsPerEm(), gs, gx, gy);
                        } else {
                            tc.ink.add(gx + g.xMin * gs, gy + g.yMin * gs, 0);
                            tc.ink.add(gx + g.xMax * gs, gy + g.yMax * gs, 0);
                        }
                        if (firstInk)
                            line.xmin = std::min(0.0, pen + gx + g.xMin * gs);
                        firstInk = false;
                        inkRight = std::max(inkRight, pen + gx + g.xMax * gs);
                        if (&gfont == &font)
                            font.markUsed(g.yMax);
                        L.glyphs.append({&gfont, sg.index, int(at), pen + gx, raised + gy, gs, 1, codes[cluster], size, true, fx});
                    }
                    advance += sg.advance * gs * spacing;
                }
                const double extra = R.extra(si) + o.charKerning.value(at, 0.0);
                tc.advance = advance + extra;
                pen += advance + extra;
                for (qsizetype j = cluster + 1; j < clusterEnd; ++j) // the cluster's other characters: at its end, no advance
                    L.chars[lineBase + j].x = pen;
                if (!space)
                    penWord = pen;
                gi = ge;
            }
        }
        // V4 without the shaper (TV§5.1, §5.8): the characters in the visual order of the
        // bidirectional algorithm, one glyph each (a mirrored character's mirror image).
        QList<int> visual;
        QList<quint8> levels;
        if (v4 && !shaped && (o.v4Rtl || bidiNeeded(codes))) {
            levels = bidiLevels(codes, o.v4Rtl);
            visual = bidiVisualOrder(levels);
        }
        for (qsizetype k = 0; k < count && !shaped; ++k) {
            const qsizetype j = !visual.isEmpty() ? visual[k] : rtl ? count - 1 - k : k;
            const char32_t c = codes[j];
            if (v4 && o.v4TabMode == 3 && c == U'\t') {
                // TV§5.7 TAB_STOP (here from the line's left end).
                TextChar tc;
                tc.code = c;
                tc.line = int(li);
                tc.x = pen;
                tc.y = baseline;
                tc.advance = nextTabStop(pen, o.v4TabStop) - pen;
                tc.source = srcs.value(j, -1);
                L.chars[lineBase + j] = tc;
                pen += tc.advance;
                prev = 0;
                continue;
            }
            // The record of the character (TE§1.2): 055E scales the glyph, its advance and its
            // line box about the pen origin; 055F is added after it. The font's pair kerning and
            // the text-wide spacings are not scaled [I]. A V4 character (TV§2.2): its record of
            // the text — face, size, modifier, letter spacing.
            const qsizetype at = lineBase + j;
            const int si = v4 ? srcs.value(j, -1) : int(at);
            const Font *gf = nullptr;
            quint32 idx = 0;
            const char32_t shown = !levels.isEmpty() && (levels[j] & 1) && QChar::hasMirrored(c) ? QChar::mirroredChar(c) : c;
            if (v4 && &R.font(si) != &font) {
                gf = &R.font(si);
                idx = gf->glyphIndex(shown);
                if (!idx && shown > 0x20)
                    ++L.missingGlyphs;
            } else {
                resolve(shown, &gf, &idx);
            }
            const double size = o.charSize.value(at, 1.0) * R.glyph(si);
            lineSize = std::max(lineSize, size);
            const double unscaled = o.emUnits / gf->unitsPerEm();
            const double gs = unscaled * size;
            const double raised = baseline + R.raise(si) * o.charSize.value(at, 1.0);
            // TV§5.4: the letter spacing scale of a character multiplies its own advance and the
            // pair kerning after it.
            const double spacing = R.scale(si);
            if (prev && gf == &font && idx && o.kerning && !fixed) {
                const int k = font.kerning(prev, idx);
                if (k)
                    pen += std::round(double(k) / kernStep) * kernStep * s * prevSpacing;
            }
            prevSpacing = spacing;
            const GlyphInfo g = gf->glyph(idx);
            // The advance and the ink box in whole internal units of the base font
            // (TextLayoutOptions::advanceStep), then the character's size.
            const auto units = [&](double fontUnits) {
                const double v = fontUnits * unscaled;
                return (o.advanceStep > 0 ? std::round(v / o.advanceStep) * o.advanceStep : v) * size;
            };
            // Fixed pitch (TE§6): one cell for every character, × its size; the glyph keeps its
            // bearings at the start of the cell.
            const double advance = (fixed ? o.fixedCell * size : units(g.advance)) * spacing;
            // The last occurrence in the line (vectors `justification_char`: `a.b.c` → −68.65 …).
            if (o.justifyChar && c == o.justifyChar && (anchorAt < 0 || j > anchorAt)) {
                anchorAt = j;
                anchorX = pen;
            }
            TextChar tc;
            tc.code = c;
            tc.line = int(li);
            tc.x = pen;
            tc.y = raised;
            tc.size = size;
            tc.source = si;
            tc.advance = advance + (c == u' ' ? o.wordSpacing : 0) + R.extra(si) + o.charKerning.value(at, 0.0);
            const double ring = o.outline * size; // an Outline variant's ink is wider by its ring (TE§5.4)
            const int fx = v4 && g.hasOutline ? R.effect(gf) : -1;
            if (fx >= 0) {
                R.effectInk(tc.ink, fx, g, gf->unitsPerEm(), gs, 0, 0);
            } else if (g.hasOutline) {
                tc.ink.add(units(g.xMin) - ring, units(g.yMin) - ring, 0);
                tc.ink.add(units(g.xMax) + ring, units(g.yMax) + ring, 0);
            }
            L.chars[at] = tc;
            if (g.hasOutline) {
                if (firstInk)
                    line.xmin = std::min(0.0, pen + units(g.xMin) - ring);
                firstInk = false;
                inkRight = std::max(inkRight, pen + units(g.xMax) + ring);
                font.markUsed(gf == &font ? g.yMax : int(std::ceil(g.yMax * unscaled / s - 1e-6)));
                L.glyphs.append({gf, idx, int(at), pen, raised, gs, 1, c, size, gf == &font || v4, fx});
            }
            pen += advance + R.extra(si) + o.charKerning.value(at, 0.0);
            if (c == u' ')
                pen += o.wordSpacing;
            else
                penWord = pen;
            prev = gf == &font ? idx : 0;
        }
        line.xmax = line.align = std::max(pen, inkRight);
        line.penEnd = pen;
        if (rtl) {
            // TE§13.1: the line's end is at its start, so the box ends at the ink; the
            // alignment still takes the pen.
            line.xmax = inkRight;
            line.align = pen;
            line.penEnd = 0;
        }
        line.anchor = anchorAt >= 0 ? anchorX : pen;
        line.baseline = baseline;
        if (wrapped[li].midWord) {
            line.xmax = inkRight;
            line.align = pen;
        }
        if (v4) {
            // TF§1.1, TV§14.1 C [V]: the line is as wide as its pen advance — the ink of a glyph
            // past its advance (a letter spacing scale below 1) is neither in the block nor in
            // the alignment; a trailing space hangs: in the block, not in the alignment.
            line.xmin = 0;
            line.xmax = pen;
            line.align = penWord;
        }
        line.end = L.glyphs.size();
        if (lineSize <= 0)
            lineSize = 1; // an empty line
        line.size = lineSize;
        if (li == 0)
            firstLineSize = lineSize;
        lastLineSize = lineSize;
        if (justify && o.horizontal == 8 && !wrapped[li].paragraphEnd && pen < o.wrapWidth) {
            // JUSTIFIED (RTS§4.4): the rest of the box into the gaps at spaces [I], or between the
            // characters of a line without one.
            QList<int> own;
            int spaces = 0;
            for (int ci = 0; ci < int(L.chars.size()); ++ci)
                if (L.chars[ci].line == int(li) && L.chars[ci].code != U'\n') {
                    own << ci;
                    spaces += L.chars[ci].code == U' ' ? 1 : 0;
                }
            const int gaps = spaces > 0 ? spaces : int(own.size()) - 1;
            if (gaps > 0) {
                const double step = (o.wrapWidth - pen) / gaps;
                QHash<int, double> shift;
                double at = 0;
                for (int ci : own) {
                    L.chars[ci].x += at;
                    shift.insert(ci, at);
                    if (spaces == 0 || L.chars[ci].code == U' ')
                        at += step;
                }
                for (qsizetype i = line.first; i < line.end; ++i)
                    L.glyphs[i].x += shift.value(L.glyphs[i].ch);
                const double grown = o.wrapWidth - pen;
                line.xmax = inkRight + grown;
                line.align = line.penEnd = line.xmax;
            }
        } else if (justify && o.horizontal == 9 && line.xmax > 0) {
            // SCALE_JUSTIFIED (RTS§4.4): the line scaled in x to the box, also a last line [? wrapped].
            const double f = o.wrapWidth / line.xmax;
            for (qsizetype i = line.first; i < line.end; ++i) {
                L.glyphs[i].x *= f;
                L.glyphs[i].sx = f;
            }
            for (TextChar &c : L.chars)
                if (c.line == int(li)) {
                    c.x *= f;
                    c.advance *= f;
                    c.sx = f;
                }
            line.xmin *= f;
            line.xmax = line.align = line.penEnd = o.wrapWidth;
        }
        boxes.append(line);
    }

    // Vertical: the box top is the tallest glyph used so far (RX§1.4.5).
    // V4 (TF§1.1 [V]): the block is one line height per line, from the ascender of the first line.
    const double lastBaseline = v4 ? metric.last().baseline : -double(lines.size() - 1) * pitch;
    L.lineTop = v4 ? ascent : font.usedTop() * s;
    L.lineBottom = v4 ? -vm.descent * s : font.descender() * s;
    if (o.lineBox && !v4) {
        // The FONT's own box (AD§5.4.1); a glyph taller than the prebuilt ones raises the top.
        L.lineBottom = o.lineBottom;
        if (font.usedTop() <= font.asciiYMax() || font.usedTop() * s < o.lineTop)
            L.lineTop = o.lineTop;
    }
    const bool mixedLines = v4 && R.mixed();
    const double top = mixedLines ? metric.first().A : L.lineTop * firstLineSize;
    // V4 [V 14.1 B]: the gap of a typo-metrics font lies between lines only, so the block is
    // n · p − S · G high: bottom = last baseline − (S · (A + D) − A) − L.
    const double bottom = mixedLines ? lastBaseline - (o.lineScale * (metric.last().A + metric.last().D) - metric.last().A) - o.lineSpacing
                        : v4         ? ascent - double(lines.size()) * pitch + vm.lineGap * s * o.lineScale
                                     : lastBaseline + L.lineBottom * lastLineSize;
    L.stack = double(lines.size()) * pitch;
    if (mixedLines) {
        L.stack = 0;
        for (const LineMetric &m : std::as_const(metric))
            L.stack += o.lineScale * (m.A + m.D + m.G) + o.lineSpacing;
    }
    for (const Line &line : std::as_const(boxes))
        L.along = std::max(L.along, line.penEnd);
    double dy = 0;
    switch (o.vertical) {
    case 4: dy = -top; break;                  // TOP
    case 5: dy = -lastBaseline; break;         // BOTTOM
    case 3: dy = -(top + bottom) / 2; break;   // CENTER
    default: break;                            // FIRST_LINE
    }
    if (v4) { // the box does not move it
        const bool firstLine = o.v4Adjustment == 3;
        const double down = o.v4Adjustment == 1 ? o.boxHeight : 0; // NONE: inside the box, which moves it
        switch (o.v4Vertical) {
        case 2: dy = -(top + bottom) / 2 - down / 2; break;              // MIDDLE
        case 3: dy = firstLine ? -lastBaseline : -bottom - down; break;  // BOTTOM
        default: dy = firstLine ? 0 : -top; break;                       // TOP
        }
    }
    double xmin = 1e300, xmax = -1e300;
    for (qsizetype bi = 0; bi < boxes.size(); ++bi) {
        const Line &line = boxes[bi];
        double dx = 0;
        if (o.horizontal == 2)
            dx = -line.align;
        else if (o.horizontal == 3)
            dx = -(line.xmin + line.align) / 2;
        else if (o.horizontal == 7) // CHAR: the justification character at x = 0, else the line's end (TE§8)
            dx = -line.anchor;
        if (v4 && o.v4Adjustment == 1) // NONE: inside the box (TF§1.1)
            dx += o.horizontal == 2 ? o.boxWidth : o.horizontal == 3 ? o.boxWidth / 2 : 0;
        for (qsizetype i = line.first; i < line.end; ++i) {
            L.glyphs[i].x += dx;
            L.glyphs[i].y += dy;
        }
        for (TextChar &c : L.chars)
            if (c.line == int(bi)) {
                c.x += dx;
                c.y += dy;
            }
        xmin = std::min(xmin, line.xmin + dx);
        xmax = std::max(xmax, line.xmax + dx);
        if (o.bboxOld) // the font box's left edge (TE§8: `0483`[0]); without one the smallest xMin of printable ASCII [I]
            xmin = std::min(xmin, dx + (o.fontBox ? o.fontBoxLeft : std::min(0, font.asciiXMin()) * s));
        BoundingBox end;
        end.add(line.penEnd + dx, line.baseline + dy + L.lineBottom * line.size, 0);
        end.add(line.penEnd + dx, line.baseline + dy + L.lineTop * line.size, 0);
        L.lineEnds.append(end);
    }
    L.fallback = fallback;
    L.box.add(xmin, bottom + dy, 0);
    L.box.add(xmax, top + dy, o.extrusion > 0 ? -o.extrusion : 0);
    if (o.frameWidth > 0 || o.frameHeight > 0) {
        // Anchored as the text is aligned, so that it stays where it is; an axis without a size
        // follows the text [I].
        double x0 = xmin, x1 = xmax, y0 = bottom + dy, y1 = top + dy;
        if (o.frameWidth > 0) {
            x0 = o.horizontal == 2 ? -o.frameWidth : o.horizontal == 3 ? -o.frameWidth / 2 : 0;
            if (v4 && o.v4Adjustment == 1)
                x0 = 0;
            x1 = x0 + o.frameWidth;
        }
        if (o.frameHeight > 0) {
            const bool middle = o.v4Vertical > 0 ? o.v4Vertical == 2 : o.vertical == 3;
            const bool low = o.v4Vertical > 0 ? o.v4Vertical == 3 : o.vertical == 5;
            if (v4 && o.v4Adjustment == 1) {
                y0 = -o.frameHeight;
                y1 = 0;
            } else if (middle) {
                y0 = (y0 + y1 - o.frameHeight) / 2;
                y1 = y0 + o.frameHeight;
            } else if (low) {
                y1 = y0 + o.frameHeight;
            } else {
                y0 = y1 - o.frameHeight;
            }
        }
        L.frame.add(x0, y0, 0);
        L.frame.add(x1, y1, 0);
    }
    if (v4 && R.mixed()) {
        // TV§6, §14.1 G [V]: the underline. One bar from the pen of the first underlined
        // character to the advance end of the last; its top edge at the base position —
        // BASELINE 0, HALF_DESCENDER −D / 2, DESCENDER −D, D of the character's face at its
        // size — moved up by the offset, and it grows downward by the thickness. Characters
        // that follow each other in a line share a bar while their thickness, offset, base
        // position and colour are the same [D: JOIN]. `UNDERLINE*SKIP_MODE` and `SPLIT` are
        // not measured and not applied.
        struct Run {
            bool open = false;
            int line = -1;
            double top = 0, thickness = 0;
            quint32 group = 0;
            TextBar bar;
        } run;
        const auto close = [&] {
            if (run.open && run.thickness > 0 && run.bar.x1 > run.bar.x0)
                L.bars.append(run.bar);
            run.open = false;
        };
        for (int ci = 0; ci < int(L.chars.size()); ++ci) {
            const TextChar &c = L.chars[ci];
            const V4CharStyle *st = c.code == U'\n' ? nullptr : R.style(c.source);
            if (!st || !st->underline) {
                close();
                continue;
            }
            const Font &f = R.font(c.source);
            const double descent = v4VerticalMetrics(f).descent * o.emUnits / f.unitsPerEm() * st->size;
            const double base = o.v4UnderlinePosition == 4 ? 0.0 : o.v4UnderlinePosition == 1 ? -descent : -descent / 2;
            const double y1 = boxes[c.line].baseline + dy + base + st->underlineOffset;
            if (run.open && (run.line != c.line || run.top != y1 || run.thickness != st->underlineThickness || run.group != st->underlineGroup))
                close();
            if (!run.open) {
                run.open = true;
                run.line = c.line;
                run.top = y1;
                run.thickness = st->underlineThickness;
                run.group = st->underlineGroup;
                run.bar = {c.x, y1 - st->underlineThickness, c.x + c.advance, y1, ci};
            }
            run.bar.x0 = std::min({run.bar.x0, c.x, c.x + c.advance});
            run.bar.x1 = std::max({run.bar.x1, c.x, c.x + c.advance});
        }
        close();
    }
    if (v4) {
        // TV§5.9. The ink: the glyphs' boxes where they are drawn, and the underline bars.
        for (const TextBar &b : std::as_const(L.bars)) {
            L.ink.add(b.x0, b.y0, 0);
            L.ink.add(b.x1, b.y1, 0);
        }
        for (const TextChar &c : std::as_const(L.chars))
            if (c.ink.valid) {
                L.ink.add(c.x + c.ink.min[0] * c.sx, c.y + c.ink.min[1], 0);
                L.ink.add(c.x + c.ink.max[0] * c.sx, c.y + c.ink.max[1], 0);
            }
        // The text box, W × H as stored (TF§1.1): NONE [0, W] × [−H, 0]; else anchored like
        // the text — x from 0, centred, ending at 0; y from the block's top, about its middle,
        // from its bottom. A side of size 0 is a box of no extent there [I].
        const double W = o.boxWidth, H = o.boxHeight;
        double x0 = o.horizontal == 2 ? -W : o.horizontal == 3 ? -W / 2 : 0;
        double y1 = top + dy;
        if (o.v4Vertical == 2)
            y1 = (top + bottom) / 2 + dy + H / 2;
        else if (o.v4Vertical == 3)
            y1 = bottom + dy + H;
        if (o.v4Adjustment == 1) {
            x0 = 0;
            y1 = 0;
        }
        L.textBox.add(x0, y1 - H, 0);
        L.textBox.add(x0 + W, y1, 0);
    }
    return L;
}

} // namespace

V4VerticalMetrics v4VerticalMetrics(const Font &font, V4MetricsSource source)
{
    const Font::Os2 &o = font.os2();
    if (source == V4MetricsSource::Os2 && o.present) {
        if (o.useTypoMetrics)
            return {double(o.typoAscender), double(-o.typoDescender), double(o.typoLineGap)};
        return {double(o.winAscent), double(o.winDescent), 0.0};
    }
    // `hhea`; also a font without an `OS/2` table (TV§5.2, OBC rule). The gap does not count (TF§1.1).
    return {double(font.ascender()), double(-font.descender()), 0.0};
}

namespace {


void putVertex(Mesh &m, double x, double y, double z, float nx, float ny, float nz, const BoundingBox &b)
{
    MeshVertex v;
    v.px = float(x);
    v.py = float(y);
    v.pz = float(z);
    v.nx = nx;
    v.ny = ny;
    v.nz = nz;
    const double w = b.max[0] - b.min[0], h = b.max[1] - b.min[1];
    v.u = float(w > 0 ? (x - b.min[0]) / w : 0);
    v.v = float(h > 0 ? (y - b.min[1]) / h : 0);
    m.add(v);
}

// The triangles of glyph `index` of `font` at the pen (x, y), counter-clockwise seen from +z,
// the face's normal side (PRX§1.5), whatever the glyph triangulation's orientation.
void putGlyph(Mesh &m, QList<int> &vertexChar, const Font &font, quint32 index, int ch, double x, double y, double scale, double sx,
              const BoundingBox &box)
{
    const auto gm = font.mesh(index);
    auto X = [&](float fx) { return x + fx * scale * sx; };
    auto Y = [&](float fy) { return y + fy * scale; };
    for (qsizetype i = 0; i + 2 < gm->triangles.size(); i += 3) {
        quint32 t[3] = {gm->triangles[i], gm->triangles[i + 1], gm->triangles[i + 2]};
        const double area = (double(gm->xy[2 * t[1]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[2] + 1]) - gm->xy[2 * t[0] + 1])
                          - (double(gm->xy[2 * t[2]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[1] + 1]) - gm->xy[2 * t[0] + 1]);
        if (area * scale < 0)
            std::swap(t[1], t[2]);
        for (quint32 k : t) {
            putVertex(m, X(gm->xy[2 * k]), Y(gm->xy[2 * k + 1]), 0, 0, 0, 1, box);
            vertexChar.append(ch);
        }
    }
}

// A glyph under a font effect (TV§8): the triangles of the outline grown by Bold, each vertex
// through scale, shear and offset about the glyph's origin (em units of its font).
void putEffectGlyph(Mesh &m, QList<int> &vertexChar, const Font &font, quint32 index, int ch, double x, double y, double scale,
                    const V4FontEffect &e, const BoundingBox &box)
{
    const double upem = font.unitsPerEm();
    const auto gm = e.bold() ? font.boldMesh(index, e.boldX * upem, e.boldY * upem) : font.mesh(index);
    const double turn = scale * scale * e.determinant();
    for (qsizetype i = 0; i + 2 < gm->triangles.size(); i += 3) {
        quint32 t[3] = {gm->triangles[i], gm->triangles[i + 1], gm->triangles[i + 2]};
        const double area = (double(gm->xy[2 * t[1]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[2] + 1]) - gm->xy[2 * t[0] + 1])
                          - (double(gm->xy[2 * t[2]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[1] + 1]) - gm->xy[2 * t[0] + 1]);
        if (area * turn < 0)
            std::swap(t[1], t[2]);
        for (quint32 k : t) {
            const double fx = gm->xy[2 * k], fy = gm->xy[2 * k + 1];
            putVertex(m, x + (e.scaleX * fx + e.shearX * fy + e.offsetX * upem) * scale, y + (e.shearY * fx + e.scaleY * fy + e.offsetY * upem) * scale, 0,
                      0, 0, 1, box);
            vertexChar.append(ch);
        }
    }
}

// The triangles of a glyph as its FONT stores them (AD§5.4.2): scene units about the pen
// origin, × the character's size.
void putStored(Mesh &m, QList<int> &vertexChar, const codec::ClassicFontMesh &shape, int ch, double x, double y, double size, double sx,
               const BoundingBox &box)
{
    for (qsizetype i = 0; i + 2 < shape.triangles.size(); i += 3) {
        quint32 t[3] = {shape.triangles[i], shape.triangles[i + 1], shape.triangles[i + 2]};
        const double area = (double(shape.xy[2 * t[1]]) - shape.xy[2 * t[0]]) * (double(shape.xy[2 * t[2] + 1]) - shape.xy[2 * t[0] + 1])
                          - (double(shape.xy[2 * t[2]]) - shape.xy[2 * t[0]]) * (double(shape.xy[2 * t[1] + 1]) - shape.xy[2 * t[0] + 1]);
        if (area * size * sx < 0)
            std::swap(t[1], t[2]);
        for (quint32 k : t) {
            putVertex(m, x + shape.xy[2 * k] * size * sx, y + shape.xy[2 * k + 1] * size, 0, 0, 0, 1, box);
            vertexChar.append(ch);
        }
    }
}

// One glyph of a text into `m`: the FONT's stored triangles at the detail level when it has
// them (not for the fallback font's glyphs), else the font file's outline tessellated — for
// an Outline variant the band around it (TE§5.4). Counts what STATISTICS reports for it:
// the stored mesh's vertices and primitives; OBC's own triangles count as one list, added by
// the caller (`*ownVertices`).
void putTextGlyph(Mesh &m, QList<int> &vertexChar, const Font &font, const std::shared_ptr<Font> &lookup, quint32 index, char32_t code,
                  bool ownFont, int ch, double x, double y, double scale, double size, double sx, const BoundingBox &box,
                  const std::shared_ptr<TextureFont> &glyphs, int detail, double outline, int *statVertices, int *statPrimitives,
                  int *ownVertices)
{
    codec::ClassicFontMesh shape;
    if (glyphs && ownFont && glyphs->storedMesh(code, lookup, detail, &shape)) {
        const qsizetype before = m.vertices.size();
        putStored(m, vertexChar, shape, ch, x, y, size, sx, box);
        if (shape.vertices >= 0) {
            *statVertices += shape.vertices;
            *statPrimitives += shape.primitives;
        } else {
            *ownVertices += int(m.vertices.size() - before);
        }
        return;
    }
    const qsizetype before = m.vertices.size();
    if (outline > 0 && scale != 0) {
        // The ring's width in font units of this glyph's font.
        const auto gm = font.bandMesh(index, outline * size / std::abs(scale));
        for (qsizetype i = 0; i + 2 < gm->triangles.size(); i += 3) {
            quint32 t[3] = {gm->triangles[i], gm->triangles[i + 1], gm->triangles[i + 2]};
            const double area = (double(gm->xy[2 * t[1]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[2] + 1]) - gm->xy[2 * t[0] + 1])
                              - (double(gm->xy[2 * t[2]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[1] + 1]) - gm->xy[2 * t[0] + 1]);
            if (area * scale < 0)
                std::swap(t[1], t[2]);
            for (quint32 k : t) {
                putVertex(m, x + gm->xy[2 * k] * scale * sx, y + gm->xy[2 * k + 1] * scale, 0, 0, 0, 1, box);
                vertexChar.append(ch);
            }
        }
    } else {
        putGlyph(m, vertexChar, font, index, ch, x, y, scale, sx, box);
    }
    *ownVertices += int(m.vertices.size() - before);
}

} // namespace

std::optional<TextGeometry> buildText(const TextLayoutOptions &o)
{
    auto L = layout(o);
    if (!L)
        return std::nullopt;
    TextGeometry g;
    g.box = L->box;
    g.frame = L->frame;
    g.approximate = L->approximate;
    g.missingGlyphs = L->missingGlyphs;
    g.unshaped = L->unshaped;
    g.glyphs.reserve(L->glyphs.size());
    for (const Placed &p : L->glyphs)
        g.glyphs.append({p.font, p.index, p.ch, p.x, p.y, p.scale, p.sx, p.fx});
    for (const V4FaceEffect &e : o.v4Effects)
        g.effects.append(e.fx);
    g.fontName = (L->font->family() + u' ' + L->font->style()).trimmed();
    g.chars = L->chars;
    g.bars = L->bars;
    if (o.v4Vertical <= 0) // a classic text's records address the laid-out characters
        for (int i = 0; i < int(g.chars.size()); ++i)
            g.chars[i].source = i;
    g.font = L->font;
    g.fallbackFont = L->fallback;
    g.emUnits = o.emUnits;
    g.lineBottom = L->lineBottom;
    g.lineTop = L->lineTop;
    g.tessellated = o.tessellate;
    g.lineEnds = L->lineEnds;
    {
        // TE§6: the bar's top is the font file's underline position, its thickness the file's
        // (FreeType hands out the bar's centre).
        const Font::Header h = L->font->header();
        const double s = o.emUnits / L->font->unitsPerEm();
        g.underlineCentre = h.underlinePosition * s;
        g.underlineThickness = std::max(0, h.underlineThickness) * s;
    }
    Mesh &m = g.mesh;
    if (o.tessellate) {
        // The FONT's stored triangles are flat faces of their own tessellation: an extruded text
        // keeps the font file's outlines, which the Extrude builder knows.
        const std::shared_ptr<TextureFont> glyphs = o.extrusion > 0 ? nullptr : o.glyphs;
        const int detail = std::clamp(o.detail, 1, 6);
        int own = 0;
        m.beginPrimitive(MeshPrimitive::Triangles);
        for (const Placed &p : L->glyphs) {
            if (p.fx >= 0) {
                const qsizetype before = m.vertices.size();
                putEffectGlyph(m, g.vertexChar, *p.font, p.index, p.ch, p.x, p.y, p.scale, o.v4Effects[p.fx].fx, g.box);
                own += int(m.vertices.size() - before);
                continue;
            }
            putTextGlyph(m, g.vertexChar, *p.font, L->font, p.index, p.code, p.own, p.ch, p.x, p.y, p.scale, p.size, p.sx, g.box, glyphs, detail,
                         o.outline, &g.statVertices, &g.statPrimitives, &own);
        }
        // The underline bars (TV§6): two triangles each, counter-clockwise seen from +z.
        for (const TextBar &b : std::as_const(g.bars)) {
            const double corner[6][2] = {{b.x0, b.y0}, {b.x1, b.y0}, {b.x1, b.y1}, {b.x0, b.y0}, {b.x1, b.y1}, {b.x0, b.y1}};
            for (const auto &c : corner) {
                putVertex(m, c[0], c[1], 0, 0, 0, 1, g.box);
                g.vertexChar.append(b.ch);
            }
            own += 6;
        }
        m.endPrimitive();
        g.statExact = own == 0 && g.statPrimitives > 0;
        if (own > 0) {
            g.statVertices += own;
            g.statPrimitives += 1;
        }
    }
    if (o.extrusion > 0 && o.tessellate) {
        // The Extrude builder (PB4A§1, one implementation for every flat geometry).
        ExtrusionParams ep;
        ep.depth = o.extrusion;
        QList<int> groups;
        if (auto deep = extrudeMesh(m, ep, &g.vertexChar, &groups)) {
            m = std::move(*deep);
            g.vertexChar = std::move(groups);
        }
    }
    // The original's tessellation (`A`: 17 vertices, 3 primitives, RX§1.4.10)
    // is not reproduced.
    m.layoutKnown = false;
    if (g.approximate)
        m.note = QStringLiteral("text drawn with the stand-in font %1 (no font file for the text's font)").arg(g.fontName);
    else if (g.missingGlyphs > 0)
        m.note = QStringLiteral("text with %1 character(s) the font face %2 lacks, drawn as its .notdef glyph (TV§4.4)").arg(g.missingGlyphs).arg(g.fontName);
    else if (double a = 0, x = 0, y = 0; o.v4Vertical > 0 && o.v4Columns && L->font->verticalMetrics(0, &a, &x, &y))
        m.note = QStringLiteral("V4 vertical text with a font that has vertical metrics: laid out by a rule that is not measured (TV§5.8)");
    else if (g.unshaped)
        m.note = QStringLiteral("V4 text laid out without OpenType shaping: no GPOS kerning, no ligatures (TV§5.1; %1)")
                     .arg(Font::shaperAvailable() ? QStringLiteral("the font %1 has no file to shape from").arg(g.fontName)
                                                  : QStringLiteral("this build has no shaper"));
    return g;
}

Mesh textTriangles(const TextGeometry &text, const std::shared_ptr<Font> &shapes, double shapeEmUnits, QList<int> *vertexChar,
                   const std::shared_ptr<TextureFont> &glyphs, int detail, double outline, int *statVertices, int *statPrimitives)
{
    Mesh m;
    QList<int> chars;
    int sv = 0, sp = 0, own = 0;
    m.beginPrimitive(MeshPrimitive::Triangles);
    for (int ci = 0; ci < int(text.chars.size()); ++ci) {
        const TextChar &c = text.chars[ci];
        if (c.code <= 0x20)
            continue;
        // As the layout does: the font's glyph, else the fallback font's.
        const Font *font = shapes.get();
        double em = shapeEmUnits;
        quint32 index = font ? font->glyphIndex(c.code) : 0;
        bool ownFont = true;
        if (!index && text.fallbackFont) {
            font = text.fallbackFont.get();
            em = text.emUnits;
            index = font->glyphIndex(c.code);
            ownFont = false;
        }
        if (!font || !index || !font->glyph(index).hasOutline)
            continue;
        putTextGlyph(m, chars, *font, shapes, index, c.code, ownFont, ci, c.x, c.y, em / font->unitsPerEm() * c.size, c.size, c.sx, text.box, glyphs,
                     std::clamp(detail, 1, 6), outline, &sv, &sp, &own);
    }
    m.endPrimitive();
    m.layoutKnown = false;
    if (vertexChar)
        *vertexChar = chars;
    if (statVertices)
        *statVertices = sv + own;
    if (statPrimitives)
        *statPrimitives = sp + (own > 0 ? 1 : 0);
    return m;
}

namespace {

// Everything of the options a layout depends on, as a cache key; `top`: the top of the
// layout's box (the font's "used so far" state, RX§1.4.5).
QString layoutKey(const TextLayoutOptions &o, double top)
{
    // The per-character sizes and kernings (TE§7.2), when there are any.
    QString perChar;
    const auto neutral = [](const QList<double> &v, double n) { return std::all_of(v.cbegin(), v.cend(), [n](double x) { return x == n; }); };
    if (!neutral(o.charSize, 1.0) || !neutral(o.charKerning, 0.0)) {
        for (double v : o.charSize)
            perChar += QString::number(v, 'g', 9) + u',';
        perChar += u';';
        for (double v : o.charKerning)
            perChar += QString::number(v, 'g', 9) + u',';
    }
    if (o.direction || o.justifyChar || o.fixedCell > 0 || o.outline > 0 || o.glyphs || o.detail != 1 || o.fontBox)
        perChar += QStringLiteral("^%1^%2^%3^%4^%5^%6^%7^%8").arg(o.direction).arg(uint(o.justifyChar)).arg(o.fixedCell, 0, 'g', 9).arg(o.outline, 0, 'g', 9)
                       .arg(quintptr(o.glyphs.get())).arg(o.detail).arg(o.fontBox ? o.fontBoxLeft : 0.0, 0, 'g', 9).arg(o.fontBox ? o.fontBoxRight : 0.0, 0, 'g', 9);
    if (o.advanceScale != 1 || !neutral(o.charAdvanceScale, o.advanceScale)) {
        perChar += QStringLiteral("~%1~").arg(o.advanceScale, 0, 'g', 17);
        for (double v : o.charAdvanceScale)
            perChar += QString::number(v, 'g', 9) + u',';
    }
    if (!o.charSpacing.isEmpty() || !o.v4Chars.isEmpty()) {
        perChar += QStringLiteral("{%1{").arg(o.v4UnderlinePosition);
        for (double v : o.charSpacing)
            perChar += QString::number(v, 'g', 9) + u',';
        for (const V4CharStyle &c : o.v4Chars)
            perChar += QStringLiteral(";%1,%2,%3,%4,%5,%6,%7")
                           .arg(quintptr(c.font.get()), 0, 16)
                           .arg(c.size, 0, 'g', 9)
                           .arg(int(c.modifier))
                           .arg(int(c.underline))
                           .arg(c.underlineThickness, 0, 'g', 9)
                           .arg(c.underlineOffset, 0, 'g', 9)
                           .arg(c.underlineGroup);
    }
    for (const V4FaceEffect &e : o.v4Effects)
        perChar += QStringLiteral("$%1,%2,%3,%4,%5,%6,%7,%8,%9")
                       .arg(quintptr(e.font.get()), 0, 16)
                       .arg(e.fx.boldX, 0, 'g', 9)
                       .arg(e.fx.boldY, 0, 'g', 9)
                       .arg(e.fx.scaleX, 0, 'g', 9)
                       .arg(e.fx.shearX, 0, 'g', 9)
                       .arg(e.fx.shearY, 0, 'g', 9)
                       .arg(e.fx.scaleY, 0, 'g', 9)
                       .arg(e.fx.offsetX, 0, 'g', 9)
                       .arg(e.fx.offsetY, 0, 'g', 9);
    if (o.v4Vertical > 0 && (o.v4TabMode != 3 || o.v4TabStop != 240 || o.v4Columns || o.v4Rtl))
        perChar += QStringLiteral("`%1`%2`%3").arg(o.v4TabMode).arg(o.v4TabStop, 0, 'g', 9).arg(int(o.v4Columns) | int(o.v4ColumnsRtl) << 1 | int(o.v4Rtl) << 2);
    if (o.lineBox || o.advanceStep > 0)
        perChar += QStringLiteral("|%1|%2|%3").arg(o.lineBox ? o.lineBottom : 0.0, 0, 'g', 9).arg(o.lineBox ? o.lineTop : 0.0, 0, 'g', 9).arg(o.advanceStep, 0, 'g', 9);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9|%10|%11|%12|%13|%14|%15|%16|%17|%18|%19|%20|%21|%23|%22")
                            .arg(o.v4Vertical * 10 + o.v4Adjustment)
                            .arg(o.boxWidth, 0, 'g', 17)
                            .arg(o.boxHeight, 0, 'g', 17)
                            .arg(o.wrap)
                            .arg(o.tracking, 0, 'g', 17)
                            .arg(quintptr(o.font.get()))
                            .arg(o.fontFamily, o.fontStyle)
                            .arg(o.emUnits, 0, 'g', 17)
                            .arg(o.horizontal)
                            .arg(o.vertical)
                            .arg(o.lineSpacing, 0, 'g', 17)
                            .arg(o.wordSpacing, 0, 'g', 17)
                            .arg(int(o.bboxOld) | int(o.kerning) << 1 | int(o.tessellate) << 2)
                            .arg(o.extrusion, 0, 'g', 17)
                            .arg(top, 0, 'g', 17)
                            .arg(o.wrapWidth, 0, 'g', 17)
                            .arg(o.wrapHeight, 0, 'g', 17)
                            .arg(o.lineScale, 0, 'g', 17)
                            .arg(o.frameWidth, 0, 'g', 17)
                            .arg(o.frameHeight, 0, 'g', 17)
                            .arg(o.text, perChar);
    return key;
}

} // namespace

std::shared_ptr<const TextGeometry> sharedText(const TextLayoutOptions &o)
{
    struct Entry {
        std::shared_ptr<const TextGeometry> text;
    };
    static QMutex mutex;
    static QCache<QString, Entry> cache(64 * 1024 * 1024); // cost: vertex bytes
    // The layout depends on the font's "used so far" top (RX§1.4.5): lay out
    // first (it marks the glyphs), then key by the state after that.
    const BoundingBox box = measureText(o);
    if (!box.valid)
        return nullptr;
    const QString key = layoutKey(o, box.max[1]);
    QMutexLocker lock(&mutex);
    if (Entry *e = cache.object(key))
        return e->text;
    auto t = buildText(o);
    if (!t)
        return nullptr;
    auto shared = std::make_shared<const TextGeometry>(std::move(*t));
    const qsizetype cost = std::max<qsizetype>(1, shared->mesh.vertices.size() * qsizetype(sizeof(MeshVertex)));
    if (cost <= cache.maxCost())
        cache.insert(key, new Entry{shared}, cost);
    return shared;
}

void cubicTextureCoordinates(Mesh &mesh, const BoundingBox &box, const std::array<double, 3> &scaling, const std::array<double, 3> &translation,
                             const std::array<double, 3> &rotation, QList<int> *vertexGroups)
{
    const double W = box.max[0] - box.min[0], H = box.max[1] - box.min[1];
    if (!box.valid || !(W > 0) || !(H > 0))
        return;
    const auto put = [&](MeshVertex &v, int axis, bool positive) {
        const double X = (v.px - box.min[0]) / W * scaling[0] + translation[0];
        const double Y = (v.py - box.min[1]) / H * scaling[1] + translation[1];
        const double Z = -v.pz / (axis == 1 ? H : W) * scaling[2] + translation[2];
        double s = 0, t = 0;
        switch (axis) {
        case 0:
            s = positive ? Z : 1 - Z;
            t = Y;
            break;
        case 1:
            s = X;
            t = positive ? Z : 1 - Z;
            break;
        default:
            s = positive ? X : 1 - X;
            t = Y;
            break;
        }
        if (rotation[size_t(axis)] != 0) {
            const double a = rotation[size_t(axis)] * M_PI / 180, c = std::cos(a), n = std::sin(a);
            const double ds = s - 0.5, dt = t - 0.5;
            s = 0.5 + c * ds - n * dt;
            t = 0.5 + n * ds + c * dt;
        }
        v.u = float(s);
        v.v = float(t);
    };
    const auto facing = [](double nx, double ny, double nz, int *axis, bool *positive) {
        const double ax = std::abs(nx), ay = std::abs(ny), az = std::abs(nz);
        *axis = az >= ax && az >= ay ? 2 : ax >= ay ? 0 : 1;
        *positive = (*axis == 0 ? nx : *axis == 1 ? ny : nz) >= 0;
    };
    // Every triangle gets coordinates of its own plane, so the strips and fans of the walls
    // of an extruded text become single triangles (two triangles that share a vertex may look
    // along different axes).
    QList<MeshVertex> out;
    QList<int> outGroups;
    out.reserve(mesh.vertices.size());
    const bool grouped = vertexGroups && vertexGroups->size() == mesh.vertices.size();
    const auto triangle = [&](int ia, int ib, int ic, bool keepEmpty) {
        MeshVertex a = mesh.vertices[ia], b = mesh.vertices[ib], c = mesh.vertices[ic];
        const double ux = double(b.px) - a.px, uy = double(b.py) - a.py, uz = double(b.pz) - a.pz;
        const double vx = double(c.px) - a.px, vy = double(c.py) - a.py, vz = double(c.pz) - a.pz;
        double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        if (nx == 0 && ny == 0 && nz == 0) { // a triangle without area: its first vertex's normal
            if (!keepEmpty)
                return;
            nx = a.nx;
            ny = a.ny;
            nz = a.nz;
        }
        int axis = 2;
        bool positive = true;
        facing(nx, ny, nz, &axis, &positive);
        put(a, axis, positive);
        put(b, axis, positive);
        put(c, axis, positive);
        out.append(a);
        out.append(b);
        out.append(c);
        if (grouped) {
            outGroups.append((*vertexGroups)[ia]);
            outGroups.append((*vertexGroups)[ib]);
            outGroups.append((*vertexGroups)[ic]);
        }
    };
    for (const MeshPrimitive &p : std::as_const(mesh.primitives)) {
        const int end = std::min(p.first + p.count, int(mesh.vertices.size()));
        switch (p.type) {
        case MeshPrimitive::Triangles:
            for (int i = p.first; i + 2 < end; i += 3)
                triangle(i, i + 1, i + 2, true);
            break;
        case MeshPrimitive::TriangleStrip:
            for (int i = p.first; i + 2 < end; ++i) {
                if ((i - p.first) % 2 == 0)
                    triangle(i, i + 1, i + 2, false);
                else
                    triangle(i + 1, i, i + 2, false); // every other triangle of a strip turns the other way
            }
            break;
        case MeshPrimitive::TriangleFan:
            for (int i = p.first + 1; i + 1 < end; ++i)
                triangle(p.first, i, i + 1, false);
            break;
        }
    }
    mesh.vertices = out;
    mesh.primitives = {MeshPrimitive{MeshPrimitive::Triangles, 0, int(out.size())}};
    mesh.tangents.clear();
    if (grouped)
        *vertexGroups = outGroups;
    mesh.cachedKey = 0;
}

BoundingBox measureText(const TextLayoutOptions &o)
{
    auto L = layout(o);
    return L ? L->box : BoundingBox{};
}

namespace {

// The numbers of the fit (TV§5.6): the text laid out with every line kept — the side of the
// box across the lines, which trims them (TF§1.1), is taken away for the layout.
bool fitNumbers(const TextLayoutOptions &options, bool unwrapped, double *stack, double *along)
{
    TextLayoutOptions o = options;
    o.tessellate = false;
    o.frameWidth = o.frameHeight = 0;
    o.v4Adjustment = 2;
    if (unwrapped)
        o.wrap = 1;
    (o.v4Columns ? o.boxWidth : o.boxHeight) = 1e12; // every line is kept (a count that still fits an integer)
    const auto L = layout(o);
    if (!L || !L->box.valid)
        return false; // an empty text
    *stack = L->stack;
    *along = L->along;
    return true;
}

bool within(double extent, double side)
{
    return extent <= side * (1 + 1e-9);
}

} // namespace

// [V 14.1 F] Without wrapping: the widest line's advance within W and n · p within H. With a
// wrapping mode: the text wrapped at W at that size, then n · p within H only (a word that
// cannot be broken and is wider than W does not count). A box side of 0 fits nothing. A
// vertical text (not measured) [OBC rule]: the same with the columns across the width.
bool v4TextFits(const TextLayoutOptions &options)
{
    if (!(options.boxWidth > 0) || !(options.boxHeight > 0))
        return false;
    const bool columns = options.v4Columns;
    const double across = columns ? options.boxWidth : options.boxHeight, alongSide = columns ? options.boxHeight : options.boxWidth;
    double stack = 0, along = 0;
    if (!fitNumbers(options, false, &stack, &along))
        return true;
    if (!within(stack, across))
        return false;
    return options.wrap > 1 || within(along, alongSide);
}

int v4AutoFontSize(int minSize, int maxSize, const std::function<TextLayoutOptions(int)> &sized)
{
    minSize = std::max(1, minSize);
    if (maxSize <= minSize)
        return minSize;
    // The terms of the options that depend on the size are linear in it: two sizes name them all.
    static QMutex mutex;
    static QCache<QString, int> cache(4096);
    const TextLayoutOptions atMin = sized(minSize), atMax = sized(maxSize);
    const QString key = layoutKey(atMin, 0) + QStringLiteral("\n%1\n%2\n").arg(minSize).arg(maxSize) + layoutKey(atMax, 0);
    {
        QMutexLocker lock(&mutex);
        if (const int *known = cache.object(key))
            return *known;
    }
    const auto answer = [&](int size) {
        QMutexLocker lock(&mutex);
        cache.insert(key, new int(size));
        return size;
    };
    if (!(atMin.boxWidth > 0) || !(atMin.boxHeight > 0))
        return answer(minSize); // a side of 0 fits nothing
    if (v4TextFits(atMax))
        return answer(maxSize);
    // The largest size that fits. The fit of a wrapped text is not a threshold in the size (the
    // lines change at a size of their own, TV§14.1 F), so every size is tried, from the top.
    // The top is lowered first by what every fitting size must pass: the text as its explicit
    // lines (wrapping only adds lines), n · p within the box — and without wrapping that is the
    // fit itself. That bound is a threshold when no term shrinks as the size grows, which is
    // checked on the options; then it is found by halving.
    const bool wraps = atMin.wrap > 1;
    const auto bound = [&](const TextLayoutOptions &o) {
        if (!wraps)
            return v4TextFits(o);
        double stack = 0, along = 0;
        return !fitNumbers(o, true, &stack, &along) || within(stack, o.v4Columns ? o.boxWidth : o.boxHeight);
    };
    bool growing = atMin.lineScale >= 0 && atMin.advanceScale >= 0 && atMax.lineSpacing >= atMin.lineSpacing && atMax.tracking >= atMin.tracking
                && atMin.v4TabStop >= 0 && atMax.charKerning.size() == atMin.charKerning.size();
    for (qsizetype i = 0; growing && i < atMin.charKerning.size(); ++i)
        growing = atMax.charKerning[i] >= atMin.charKerning[i];
    for (const double scale : atMin.charAdvanceScale)
        growing = growing && scale >= 0;
    growing = growing && atMax.charSpacing.size() == atMin.charSpacing.size();
    for (qsizetype i = 0; growing && i < atMin.charSpacing.size(); ++i)
        growing = atMax.charSpacing[i] >= atMin.charSpacing[i];
    int top = maxSize;
    if (growing) {
        if (!bound(atMin))
            return answer(minSize);
        int low = minSize, high = maxSize; // low passes the bound, high does not fit
        if (!bound(atMax)) {
            while (high - low > 1) {
                const int mid = low + (high - low) / 2;
                (bound(sized(mid)) ? low : high) = mid;
            }
            top = low;
        }
        if (!wraps)
            return answer(top);
    }
    for (int size = top; size > minSize; --size)
        if (v4TextFits(sized(size)))
            return answer(size);
    return answer(minSize);
}

BoundingBox measureTextBox(const TextLayoutOptions &o)
{
    auto L = layout(o);
    if (!L && o.v4Vertical <= 0 && sourceLines(o).isEmpty()) {
        // An empty classic text keeps a box: width 0 at x = 0, the line's height (PTX§3.1 [V]:
        // x 0 … 0, y −11.575 … 41.2625 where "HH" spans 0 … 71.275). The line is a space's; x of
        // another alignment or a text box is not measured [I: the origin].
        TextLayoutOptions one = o;
        one.text = QStringLiteral(" ");
        auto line = layout(one);
        if (!line || !line->box.valid)
            return {};
        BoundingBox b;
        b.add(0, line->box.min[1], line->box.min[2]);
        b.add(0, line->box.max[1], line->box.max[2]);
        return b;
    }
    if (!L)
        return {};
    if (o.v4Vertical > 0 && o.v4BoxType == 1)
        return L->ink;
    if (o.v4Vertical > 0 && o.v4BoxType == 2)
        return L->textBox;
    return L->box;
}

} // namespace obc::render
