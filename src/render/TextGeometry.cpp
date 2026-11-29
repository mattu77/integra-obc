#include "TextGeometry.h"

#include "Extrusion.h"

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
};

struct Layout {
    QList<Placed> glyphs;
    QList<TextChar> chars;
    BoundingBox box;
    BoundingBox frame; // the text box outline (TextGeometry::frame)
    std::shared_ptr<Font> font;
    bool approximate = false;
};

std::shared_ptr<Font> resolveFont(const TextLayoutOptions &o, bool *approximate)
{
    *approximate = false;
    if (o.font)
        return o.font;
    *approximate = true;
    if (auto f = Font::system(o.fontFamily.isEmpty() ? QStringLiteral("Arial") : o.fontFamily, o.fontStyle))
        return f;
    return Font::system(QString());
}

QStringList textLines(const TextLayoutOptions &o)
{
    QString text = o.text;
    if (text.endsWith(u'\n'))
        text.chop(1);
    if (text.isEmpty())
        return {};
    text.remove(u'\r');
    return text.split(u'\n');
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
};

QList<WrapLine> wrapLines(const QStringList &in, const TextLayoutOptions &o, Font &font, double s)
{
    QList<WrapLine> out;
    const double width = o.wrapWidth > 0 ? o.wrapWidth : o.boxWidth;
    // V4 (TF§1.1): no wrapping keeps everything; a wrapping text without a width breaks at each chance.
    if (o.wrap <= 1 || (!(width > 0) && o.v4Vertical <= 0)) {
        for (const QString &line : in)
            out.append({line, false, true});
        return out;
    }
    const int kernStep = std::max(1, font.unitsPerEm() / 32);
    auto adv = [&](char32_t c, char32_t before) {
        double a = font.glyph(font.glyphIndex(c)).advance * s + o.tracking + (c == U' ' ? o.wordSpacing : 0);
        if ((o.wrapWidth > 0 || o.v4Vertical > 0) && o.kerning && before)
            if (const int k = font.kerning(font.glyphIndex(before), font.glyphIndex(c)))
                a += std::round(double(k) / kernStep) * kernStep * s;
        return a;
    };
    auto emitLine = [&](QList<uint> line, bool midWord, bool end) {
        while (!line.isEmpty() && line.last() == U' ' && !end) {
            line.removeLast();
            midWord = false;
        }
        out.append({QString::fromUcs4(reinterpret_cast<const char32_t *>(line.constData()), line.size()), midWord, end});
    };
    for (const QString &line : in) {
        const QList<uint> cs = line.toUcs4();
        QList<uint> cur;
        double w = 0;
        qsizetype lastSpace = -1;
        for (uint c : cs) {
            double a = adv(c, cur.isEmpty() ? 0 : cur.last());
            if (!cur.isEmpty() && w + a > width && c != U' ') {
                if (o.wrap != 4 && lastSpace >= 0) {
                    QList<uint> rest = cur.mid(lastSpace + 1);
                    emitLine(cur.mid(0, lastSpace), false, false);
                    cur = rest;
                } else if (o.wrap == 4) {
                    emitLine(cur, true, false);
                    cur.clear();
                }
                w = 0;
                for (qsizetype i = 0; i < cur.size(); ++i)
                    w += adv(cur[i], i ? cur[i - 1] : 0);
                a = adv(c, cur.isEmpty() ? 0 : cur.last());
                lastSpace = -1;
                for (qsizetype i = 0; i < cur.size(); ++i)
                    if (cur[i] == U' ')
                        lastSpace = i;
            }
            if (c == U' ')
                lastSpace = cur.size();
            cur << c;
            w += a;
        }
        emitLine(cur, false, true);
    }
    return out;
}

std::optional<Layout> layout(const TextLayoutOptions &o)
{
    QStringList lines = textLines(o);
    if (lines.isEmpty())
        return std::nullopt;
    Layout L;
    L.font = resolveFont(o, &L.approximate);
    if (!L.font)
        return std::nullopt;
    Font &font = *L.font;
    const double s = o.emUnits / font.unitsPerEm();
    const QStringList explicitLines = lines;
    QList<WrapLine> wrapped = wrapLines(lines, o, font, s);
    // V4 (TF§1.1 [V]): the line height is the font's ascender − descender, without its line gap.
    const bool v4 = o.v4Vertical > 0;
    const double ascent = font.ascender() * s;
    const double pitch = (v4 ? font.ascender() - font.descender() : font.lineHeight()) * s * o.lineScale + o.lineSpacing;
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
            wrapped.clear();
            for (const QString &line : explicitLines)
                wrapped.append({line, false, true});
            justify = false;
        } else if (keep < wrapped.size()) {
            wrapped.resize(keep);
        }
    }
    if (v4 && o.wrap > 1 && pitch > 0) {
        // V4 wrapping: whole lines of one pitch each fit the height, the first always stays (TF§1.1).
        const qsizetype keep = std::max<qsizetype>(1, qsizetype(std::floor(o.boxHeight / pitch)));
        if (keep < wrapped.size())
            wrapped.resize(keep);
    }
    lines.clear();
    for (const WrapLine &line : wrapped)
        lines << line.text;
    std::shared_ptr<Font> fallback; // for characters the font lacks (resolved on demand)
    bool fallbackTried = false;
    const int kernStep = std::max(1, font.unitsPerEm() / 32);

    struct Line {
        double xmin = 0, xmax = 0;
        double align = 0; // the right edge the alignment uses (the pen of a line broken in a word, RTS§4.3)
        qsizetype first = 0, end = 0;
    };
    QList<Line> boxes;
    for (qsizetype li = 0; li < lines.size(); ++li) {
        Line line;
        line.first = L.glyphs.size();
        const double baseline = -double(li) * pitch;
        double pen = 0;
        bool firstInk = true;
        double inkRight = 0;
        double penWord = 0; // the pen after the last character that is not a space
        quint32 prev = 0;
        if (li > 0) { // the line break ends the previous line
            TextChar br;
            br.code = U'\n';
            br.line = int(li) - 1;
            br.y = -double(li - 1) * pitch;
            br.x = L.chars.isEmpty() ? 0 : L.chars.last().x + L.chars.last().advance;
            L.chars.append(br);
        }
        for (char32_t c : lines[li].toUcs4()) {
            const Font *gf = &font;
            quint32 idx = font.glyphIndex(c);
            if (!idx && c > 0x20) {
                if (!fallbackTried) {
                    fallbackTried = true;
                    fallback = Font::system(QString());
                    if (fallback.get() == &font)
                        fallback.reset();
                }
                if (fallback) {
                    if (const quint32 fi = fallback->glyphIndex(c)) {
                        gf = fallback.get();
                        idx = fi;
                        L.approximate = true;
                    }
                }
            }
            const double gs = o.emUnits / gf->unitsPerEm();
            if (prev && gf == &font && idx && o.kerning) {
                const int k = font.kerning(prev, idx);
                if (k)
                    pen += std::round(double(k) / kernStep) * kernStep * s;
            }
            const GlyphInfo g = gf->glyph(idx);
            TextChar tc;
            tc.code = c;
            tc.line = int(li);
            tc.x = pen;
            tc.y = baseline;
            tc.advance = g.advance * gs + (c == u' ' ? o.wordSpacing : 0) + o.tracking;
            if (g.hasOutline) {
                tc.ink.add(g.xMin * gs, g.yMin * gs, 0);
                tc.ink.add(g.xMax * gs, g.yMax * gs, 0);
            }
            L.chars.append(tc);
            if (g.hasOutline) {
                if (firstInk)
                    line.xmin = std::min(0.0, pen + g.xMin * gs);
                firstInk = false;
                inkRight = std::max(inkRight, pen + g.xMax * gs);
                font.markUsed(gf == &font ? g.yMax : int(std::ceil(g.yMax * gs / s - 1e-6)));
                L.glyphs.append({gf, idx, int(L.chars.size()) - 1, pen, baseline, gs});
            }
            pen += g.advance * gs + o.tracking;
            if (c == u' ')
                pen += o.wordSpacing;
            else
                penWord = pen;
            prev = gf == &font ? idx : 0;
        }
        line.xmax = line.align = std::max(pen, inkRight);
        if (wrapped[li].midWord) {
            line.xmax = inkRight;
            line.align = pen;
        }
        if (v4)
            line.align = std::max(penWord, inkRight); // a trailing space hangs (TF§1.1)
        line.end = L.glyphs.size();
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
                line.align = line.xmax;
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
                }
            line.xmin *= f;
            line.xmax = line.align = o.wrapWidth;
        }
        boxes.append(line);
    }

    // Vertical: the box top is the tallest glyph used so far (RX§1.4.5).
    // V4 (TF§1.1 [V]): the block is one line height per line, from the ascender of the first line.
    const double lastBaseline = -double(lines.size() - 1) * pitch;
    const double top = v4 ? ascent : font.usedTop() * s;
    const double bottom = v4 ? ascent - double(lines.size()) * pitch : lastBaseline + font.descender() * s;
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
        if (o.bboxOld) // a font-wide left bearing: the smallest xMin of printable ASCII [I]
            xmin = std::min(xmin, dx + std::min(0, font.asciiXMin()) * s);
    }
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
    return L;
}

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
    g.fontName = (L->font->family() + u' ' + L->font->style()).trimmed();
    g.chars = L->chars;
    Mesh &m = g.mesh;
    m.beginPrimitive(MeshPrimitive::Triangles);
    for (const Placed &p : L->glyphs) {
        const auto gm = p.font->mesh(p.index);
        auto X = [&](float fx) { return p.x + fx * p.scale * p.sx; };
        auto Y = [&](float fy) { return p.y + fy * p.scale; };
        // Counter-clockwise seen from +z, the face's normal side (PRX§1.5), whatever the
        // glyph triangulation's orientation.
        for (qsizetype i = 0; i + 2 < gm->triangles.size(); i += 3) {
            quint32 t[3] = {gm->triangles[i], gm->triangles[i + 1], gm->triangles[i + 2]};
            const double area = (double(gm->xy[2 * t[1]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[2] + 1]) - gm->xy[2 * t[0] + 1])
                              - (double(gm->xy[2 * t[2]]) - gm->xy[2 * t[0]]) * (double(gm->xy[2 * t[1] + 1]) - gm->xy[2 * t[0] + 1]);
            if (area * p.scale < 0)
                std::swap(t[1], t[2]);
            for (quint32 k : t) {
                putVertex(m, X(gm->xy[2 * k]), Y(gm->xy[2 * k + 1]), 0, 0, 0, 1, g.box);
                g.vertexChar.append(p.ch);
            }
        }
    }
    m.endPrimitive();
    if (o.extrusion > 0) {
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
    return g;
}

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
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9|%10|%11|%12|%13|%14|%15|%16|%17|%18|%19|%20|%21|%22")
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
                            .arg(int(o.bboxOld) | int(o.kerning) << 1)
                            .arg(o.extrusion, 0, 'g', 17)
                            .arg(box.max[1], 0, 'g', 17)
                            .arg(o.wrapWidth, 0, 'g', 17)
                            .arg(o.wrapHeight, 0, 'g', 17)
                            .arg(o.lineScale, 0, 'g', 17)
                            .arg(o.frameWidth, 0, 'g', 17)
                            .arg(o.frameHeight, 0, 'g', 17)
                            .arg(o.text);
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

BoundingBox measureText(const TextLayoutOptions &o)
{
    auto L = layout(o);
    return L ? L->box : BoundingBox{};
}

} // namespace obc::render
