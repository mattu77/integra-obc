#include "Font.h"

#include "Bidi.h"

#include <QPainterPathStroker>

#include <optional>

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QStandardPaths>
#include <QTransform>

#include <QtGui/private/qtriangulator_p.h>

#if OBC_HAVE_FREETYPE
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_BBOX_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_IDS_H
#include FT_TRUETYPE_TABLES_H
#else
#include <QFont>
#include <QRawFont>
#endif
#if OBC_HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif
#if OBC_HAVE_HARFBUZZ
#include <hb.h>
#include <hb-ot.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obc::render {

namespace {

// Tessellation: outlines are flattened at 1/256 em (QPainterPath / qTriangulate
// flatten at 0.5 units of the space they work in, so the outline is scaled to
// an em of 128 units for them and back afterwards).
constexpr double TessellationEm = 128;

QMutex g_registryMutex;
QHash<QByteArray, std::shared_ptr<Font>> &registry()
{
    static QHash<QByteArray, std::shared_ptr<Font>> r;
    return r;
}

#if !OBC_HAVE_FREETYPE
// The vertical numbers of the font's `OS/2` table (big-endian; the fields up to usWinDescent
// are in every version of the table).
Font::Os2 os2Of(const QRawFont &raw)
{
    Font::Os2 o;
    const QByteArray t = raw.fontTable("OS/2");
    if (t.size() < 78)
        return o;
    const auto u16 = [&](int at) { return int(quint8(t[at])) << 8 | int(quint8(t[at + 1])); };
    const auto i16 = [&](int at) { return int(qint16(quint16(u16(at)))); };
    o.present = true;
    o.useTypoMetrics = (u16(62) & 0x80) != 0;
    o.typoAscender = i16(68);
    o.typoDescender = i16(70);
    o.typoLineGap = i16(72);
    o.winAscent = u16(74);
    o.winDescent = u16(76);
    return o;
}
#endif

} // namespace

struct Font::Impl {
    mutable QMutex mutex;
    QByteArray data; // FreeType reads the face from this memory
#if OBC_HAVE_FREETYPE
    FT_Library lib = nullptr;
    FT_Face face = nullptr;
#else
    QRawFont raw;
#endif
    mutable QHash<quint32, GlyphInfo> glyphs;
    mutable QHash<quint32, QPainterPath> outlines;
    mutable QHash<quint32, std::shared_ptr<const GlyphMesh>> meshes;
    mutable QHash<quint64, std::shared_ptr<const GlyphMesh>> bandMeshes; // by glyph and width in 1/64 font units
    mutable QHash<QByteArray, std::shared_ptr<const GlyphMesh>> boldMeshes; // by glyph and the two amounts
    mutable std::optional<Font::Header> header;
    int usedTop = 0;
#if OBC_HAVE_HARFBUZZ
    // The shaper's view of `data` (TV§5.1): made once, immutable, so shaping needs no lock.
    hb_font_t *hbFont = nullptr;
    bool hasVmtx = false; // the font has vertical metrics of its own (TV§5.8)
#endif

    ~Impl()
    {
#if OBC_HAVE_HARFBUZZ
        if (hbFont)
            hb_font_destroy(hbFont);
#endif
#if OBC_HAVE_FREETYPE
        if (face)
            FT_Done_Face(face);
        if (lib)
            FT_Done_FreeType(lib);
#endif
    }

    // Both under `mutex`.
    GlyphInfo loadGlyph(quint32 index, QPainterPath *outline)
    {
        GlyphInfo g;
        g.index = index;
#if OBC_HAVE_FREETYPE
        if (FT_Load_Glyph(face, index, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0)
            return g;
        FT_GlyphSlot s = face->glyph;
        g.advance = int(s->metrics.horiAdvance);
        if (s->format == FT_GLYPH_FORMAT_OUTLINE && s->outline.n_points > 0) {
            FT_BBox b;
            FT_Outline_Get_BBox(&s->outline, &b); // exact (the glyf header box), not the control box
            g.xMin = int(b.xMin);
            g.yMin = int(b.yMin);
            g.xMax = int(b.xMax);
            g.yMax = int(b.yMax);
            g.hasOutline = true;
            if (outline) {
                QPainterPath p;
                p.setFillRule(Qt::WindingFill);
                FT_Outline_Funcs f{};
                f.move_to = [](const FT_Vector *to, void *u) {
                    auto *pp = static_cast<QPainterPath *>(u);
                    if (pp->elementCount())
                        pp->closeSubpath();
                    pp->moveTo(to->x, to->y);
                    return 0;
                };
                f.line_to = [](const FT_Vector *to, void *u) {
                    static_cast<QPainterPath *>(u)->lineTo(to->x, to->y);
                    return 0;
                };
                f.conic_to = [](const FT_Vector *c, const FT_Vector *to, void *u) {
                    static_cast<QPainterPath *>(u)->quadTo(c->x, c->y, to->x, to->y);
                    return 0;
                };
                f.cubic_to = [](const FT_Vector *c1, const FT_Vector *c2, const FT_Vector *to, void *u) {
                    static_cast<QPainterPath *>(u)->cubicTo(c1->x, c1->y, c2->x, c2->y, to->x, to->y);
                    return 0;
                };
                FT_Outline_Decompose(&s->outline, &f, &p);
                if (p.elementCount())
                    p.closeSubpath();
                *outline = p;
            }
        }
#else
        const QList<QPointF> adv = raw.advancesForGlyphIndexes(QList<quint32>{index}, QRawFont::UseDesignMetrics);
        g.advance = adv.isEmpty() ? 0 : int(std::lround(adv[0].x()));
        QPainterPath p = raw.pathForGlyph(index);
        if (!p.isEmpty()) {
            p = QTransform(1, 0, 0, -1, 0, 0).map(p); // QRawFont: y down
            p.setFillRule(Qt::WindingFill);
            const QRectF r = p.controlPointRect();
            g.xMin = int(std::floor(r.left()));
            g.xMax = int(std::ceil(r.right()));
            g.yMin = int(std::floor(r.top()));
            g.yMax = int(std::ceil(r.bottom()));
            g.hasOutline = true;
            if (outline)
                *outline = p;
        }
#endif
        return g;
    }

    const GlyphInfo &glyph(quint32 index)
    {
        auto it = glyphs.constFind(index);
        if (it == glyphs.cend())
            it = glyphs.insert(index, loadGlyph(index, nullptr));
        return *it;
    }

    const QPainterPath &outline(quint32 index)
    {
        auto it = outlines.constFind(index);
        if (it == outlines.cend()) {
            QPainterPath p;
            const GlyphInfo g = loadGlyph(index, &p);
            glyphs.insert(index, g);
            it = outlines.insert(index, p);
        }
        return *it;
    }
};

Font::Font() : d(std::make_unique<Impl>()) {}
Font::~Font() = default;

std::shared_ptr<Font> Font::fromData(const QByteArray &data, int faceIndex, QString *error)
{
    if (data.isEmpty()) {
        if (error)
            *error = QStringLiteral("no font data");
        return nullptr;
    }
    const QByteArray key = QCryptographicHash::hash(data, QCryptographicHash::Sha1) + QByteArray::number(faceIndex);
    QMutexLocker lock(&g_registryMutex);
    if (auto it = registry().constFind(key); it != registry().cend())
        return *it;
    std::shared_ptr<Font> f(new Font);
    Impl &d = *f->d;
    d.data = data;
#if OBC_HAVE_FREETYPE
    if (FT_Init_FreeType(&d.lib) != 0
        || FT_New_Memory_Face(d.lib, reinterpret_cast<const FT_Byte *>(d.data.constData()), FT_Long(d.data.size()), faceIndex, &d.face) != 0
        || !FT_IS_SCALABLE(d.face)) {
        if (error)
            *error = QStringLiteral("not a scalable font file");
        return nullptr;
    }
    FT_Select_Charmap(d.face, FT_ENCODING_UNICODE);
    f->m_family = QString::fromUtf8(d.face->family_name ? d.face->family_name : "");
    f->m_style = QString::fromUtf8(d.face->style_name ? d.face->style_name : "");
    f->m_upem = d.face->units_per_EM;
    f->m_ascender = d.face->ascender;
    f->m_descender = d.face->descender;
    f->m_height = d.face->height;
    if (const auto *o = static_cast<const TT_OS2 *>(FT_Get_Sfnt_Table(d.face, FT_SFNT_OS2)); o && o->version != 0xFFFF) {
        f->m_os2.present = true;
        f->m_os2.typoAscender = o->sTypoAscender;
        f->m_os2.typoDescender = o->sTypoDescender;
        f->m_os2.typoLineGap = o->sTypoLineGap;
        f->m_os2.winAscent = o->usWinAscent;
        f->m_os2.winDescent = o->usWinDescent;
        f->m_os2.useTypoMetrics = (o->fsSelection & 0x80) != 0;
    }
#else
    Q_UNUSED(faceIndex);
    d.raw.loadFromData(data, 1, QFont::PreferNoHinting);
    if (!d.raw.isValid()) {
        if (error)
            *error = QStringLiteral("not a font file");
        return nullptr;
    }
    f->m_upem = int(std::lround(d.raw.unitsPerEm()));
    d.raw.setPixelSize(f->m_upem); // pixels = font units
    f->m_family = d.raw.familyName();
    f->m_style = d.raw.styleName();
    f->m_ascender = int(std::lround(d.raw.ascent()));
    f->m_descender = -int(std::lround(d.raw.descent()));
    f->m_height = f->m_ascender - f->m_descender + int(std::lround(d.raw.leading()));
    f->m_os2 = os2Of(d.raw);
#endif
#if OBC_HAVE_HARFBUZZ
    {
        // The shaper reads the same bytes (`d.data` lives as long as the font) with its own
        // OpenType functions; the scale is the em, so positions come back in font units.
        hb_blob_t *blob = hb_blob_create(d.data.constData(), uint(d.data.size()), HB_MEMORY_MODE_READONLY, nullptr, nullptr);
        hb_face_t *face = hb_face_create(blob, uint(std::max(0, faceIndex)));
        hb_blob_destroy(blob);
        if (hb_face_get_glyph_count(face) > 0) {
            d.hbFont = hb_font_create(face);
            hb_ot_font_set_funcs(d.hbFont);
            hb_font_set_scale(d.hbFont, f->m_upem, f->m_upem);
            hb_font_make_immutable(d.hbFont);
            hb_blob_t *vmtx = hb_face_reference_table(face, HB_TAG('v', 'm', 't', 'x'));
            d.hasVmtx = hb_blob_get_length(vmtx) >= 4;
            hb_blob_destroy(vmtx);
        }
        hb_face_destroy(face);
    }
#endif
    f->m_source = QStringLiteral("data");
    int top = 0, left = 0;
    for (char32_t c = 0x20; c < 0x7F; ++c) {
        const GlyphInfo &g = d.glyph(f->glyphIndex(c));
        if (!g.hasOutline)
            continue;
        top = std::max(top, g.yMax);
        left = std::min(left, g.xMin);
    }
    f->m_asciiYMax = top > 0 ? top : f->m_ascender;
    f->m_asciiXMin = left;
    d.usedTop = f->m_asciiYMax;
    registry().insert(key, f);
    return f;
}

std::shared_ptr<Font> Font::fromFile(const QString &path, int faceIndex, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return nullptr;
    }
    auto f = fromData(file.readAll(), faceIndex, error);
    if (f && f->m_source == QLatin1String("data"))
        f->m_source = path;
    return f;
}

QList<Font::FaceName> Font::faces(const QByteArray &data)
{
    QList<FaceName> out;
#if OBC_HAVE_FREETYPE
    FT_Library lib = nullptr;
    if (data.isEmpty() || FT_Init_FreeType(&lib) != 0)
        return out;
    FT_Face face = nullptr;
    const auto *bytes = reinterpret_cast<const FT_Byte *>(data.constData());
    if (FT_New_Memory_Face(lib, bytes, FT_Long(data.size()), -1, &face) == 0) {
        const FT_Long n = face->num_faces;
        FT_Done_Face(face);
        for (FT_Long i = 0; i < n; ++i) {
            if (FT_New_Memory_Face(lib, bytes, FT_Long(data.size()), i, &face) != 0)
                continue;
            if (FT_IS_SCALABLE(face))
                out.append({QString::fromUtf8(face->family_name ? face->family_name : ""),
                            QString::fromUtf8(face->style_name ? face->style_name : "")});
            FT_Done_Face(face);
        }
    }
    FT_Done_FreeType(lib);
#else
    if (auto f = fromData(data))
        out.append({f->family(), f->style()});
#endif
    return out;
}

namespace {

struct FontLocation {
    QString path;
    int index = 0;
};

#if OBC_HAVE_FONTCONFIG
FontLocation locate(const QString &family, const QString &style)
{
    FontLocation loc;
    FcPattern *pat = FcPatternCreate();
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8 *>(family.isEmpty() ? "sans-serif" : family.toUtf8().constData()));
    if (!style.isEmpty())
        FcPatternAddString(pat, FC_STYLE, reinterpret_cast<const FcChar8 *>(style.toUtf8().constData()));
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res = FcResultNoMatch;
    if (FcPattern *m = FcFontMatch(nullptr, pat, &res)) {
        FcChar8 *file = nullptr;
        int index = 0;
        if (FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch)
            loc.path = QString::fromUtf8(reinterpret_cast<const char *>(file));
        if (FcPatternGetInteger(m, FC_INDEX, 0, &index) == FcResultMatch)
            loc.index = index;
        FcPatternDestroy(m);
    }
    FcPatternDestroy(pat);
    return loc;
}
#elif OBC_HAVE_FREETYPE
// Without fontconfig: the font folders, by FreeType family / style name.
FontLocation locate(const QString &family, const QString &style)
{
    struct Entry {
        QString family, style, path;
        int index;
    };
    static const QList<Entry> index = [] {
        QList<Entry> out;
        QStringList dirs = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
        dirs << QStringLiteral("/usr/share/fonts") << QStringLiteral("/usr/local/share/fonts") << QStringLiteral("/Library/Fonts")
             << QStringLiteral("/System/Library/Fonts") << QDir::fromNativeSeparators(qEnvironmentVariable("WINDIR")) + QStringLiteral("/Fonts");
        FT_Library lib = nullptr;
        if (FT_Init_FreeType(&lib) != 0)
            return out;
        for (const QString &dir : dirs) {
            QDirIterator it(dir, {QStringLiteral("*.ttf"), QStringLiteral("*.otf"), QStringLiteral("*.ttc")}, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString p = it.next();
                FT_Face face = nullptr;
                if (FT_New_Face(lib, QFile::encodeName(p).constData(), 0, &face) != 0)
                    continue;
                out.append({QString::fromUtf8(face->family_name ? face->family_name : ""),
                            QString::fromUtf8(face->style_name ? face->style_name : ""), p, 0});
                FT_Done_Face(face);
            }
        }
        FT_Done_FreeType(lib);
        return out;
    }();
    const QString want = family.isEmpty() ? QStringLiteral("DejaVu Sans") : family;
    const Entry *best = nullptr;
    for (const Entry &e : index) {
        if (e.family.compare(want, Qt::CaseInsensitive) != 0)
            continue;
        if (!best || (!style.isEmpty() && e.style.compare(style, Qt::CaseInsensitive) == 0)
            || (style.isEmpty() && (e.style == QLatin1String("Regular") || e.style == QLatin1String("Book"))))
            best = &e;
    }
    if (!best && !index.isEmpty() && family.isEmpty())
        best = &index.first();
    return best ? FontLocation{best->path, best->index} : FontLocation{};
}
#endif

} // namespace

std::shared_ptr<Font> Font::system(const QString &family, const QString &style)
{
    static QMutex mutex;
    static QHash<QString, std::shared_ptr<Font>> cache;
    const QString key = family + u'\t' + style;
    {
        QMutexLocker lock(&mutex);
        if (auto it = cache.constFind(key); it != cache.cend())
            return *it;
    }
    std::shared_ptr<Font> f;
#if OBC_HAVE_FREETYPE
    const FontLocation loc = locate(family, style);
    if (!loc.path.isEmpty())
        f = fromFile(loc.path, loc.index);
#else
    QFont qf(family.isEmpty() ? QStringLiteral("DejaVu Sans") : family);
    qf.setStyleHint(QFont::SansSerif);
    if (!style.isEmpty())
        qf.setStyleName(style);
    const QRawFont raw = QRawFont::fromFont(qf);
    // QRawFont gives tables, not the file: rebuild nothing, wrap the raw font.
    if (raw.isValid()) {
        f.reset(new Font);
        f->d->raw = raw;
        f->m_upem = int(std::lround(raw.unitsPerEm()));
        f->d->raw.setPixelSize(f->m_upem);
        f->m_family = raw.familyName();
        f->m_style = raw.styleName();
        f->m_ascender = int(std::lround(f->d->raw.ascent()));
        f->m_descender = -int(std::lround(f->d->raw.descent()));
        f->m_height = f->m_ascender - f->m_descender + int(std::lround(f->d->raw.leading()));
        f->m_os2 = os2Of(f->d->raw);
        f->m_source = QStringLiteral("system");
        int top = 0, left = 0;
        for (char32_t c = 0x20; c < 0x7F; ++c) {
            const GlyphInfo &g = f->d->glyph(f->glyphIndex(c));
            if (g.hasOutline)
                top = std::max(top, g.yMax), left = std::min(left, g.xMin);
        }
        f->m_asciiYMax = top > 0 ? top : f->m_ascender;
        f->m_asciiXMin = left;
        f->d->usedTop = f->m_asciiYMax;
    }
#endif
    QMutexLocker lock(&mutex);
    cache.insert(key, f);
    return f;
}

quint32 Font::glyphIndex(char32_t c) const
{
#if OBC_HAVE_FREETYPE
    QMutexLocker lock(&d->mutex);
    return FT_Get_Char_Index(d->face, FT_ULong(c));
#else
    const QList<quint32> g = d->raw.glyphIndexesForString(QString::fromUcs4(&c, 1));
    return g.isEmpty() ? 0 : g[0];
#endif
}

Font::Header Font::readHeader() const
{
    Header h;
    h.typographicFamily = m_family;
#if OBC_HAVE_FREETYPE
    QMutexLocker lock(&d->mutex);
    const FT_Face f = d->face;
    h.glyphCount = int(f->num_glyphs);
    h.xMin = int(f->bbox.xMin);
    h.yMin = int(f->bbox.yMin);
    h.xMax = int(f->bbox.xMax);
    h.yMax = int(f->bbox.yMax);
    h.underlinePosition = f->underline_position;
    h.underlineThickness = f->underline_thickness;
    h.maxAdvance = f->max_advance_width;
    // Name 16 (typographic family): Windows Unicode first, then Macintosh Roman.
    QString mac;
    const FT_UInt n = FT_Get_Sfnt_Name_Count(f);
    for (FT_UInt i = 0; i < n; ++i) {
        FT_SfntName name;
        if (FT_Get_Sfnt_Name(f, i, &name) != 0 || name.name_id != 16 || !name.string_len)
            continue;
        if (name.platform_id == TT_PLATFORM_MICROSOFT) {
            QString s;
            for (FT_UInt k = 0; k + 1 < name.string_len; k += 2)
                s.append(QChar(char16_t(name.string[k] << 8 | name.string[k + 1])));
            if (!s.isEmpty()) {
                h.typographicFamily = s;
                return h;
            }
        } else if (name.platform_id == TT_PLATFORM_MACINTOSH && mac.isEmpty()) {
            mac = QString::fromLatin1(reinterpret_cast<const char *>(name.string), int(name.string_len));
        }
    }
    if (!mac.isEmpty())
        h.typographicFamily = mac;
#else
    // QRawFont has no header access: approximations from the metrics.
    h.xMin = 0;
    h.yMin = m_descender;
    h.xMax = m_upem;
    h.yMax = m_ascender;
    h.underlinePosition = int(-d->raw.underlinePosition());
    h.underlineThickness = int(d->raw.lineThickness());
    h.maxAdvance = int(std::lround(d->raw.maxCharWidth()));
#endif
    return h;
}

// The header is read once: a text's layout asks for the underline of its font (TE§6).
Font::Header Font::header() const
{
    {
        QMutexLocker lock(&d->mutex);
        if (d->header)
            return *d->header;
    }
    const Header h = readHeader();
    QMutexLocker lock(&d->mutex);
    d->header = h;
    return h;
}

QList<QPair<quint16, quint16>> Font::characterMap() const
{
    QList<QPair<quint16, quint16>> out;
#if OBC_HAVE_FREETYPE
    QMutexLocker lock(&d->mutex);
    FT_UInt g = 0;
    for (FT_ULong c = FT_Get_First_Char(d->face, &g); g != 0 && c <= 0xFFFF; c = FT_Get_Next_Char(d->face, c, &g))
        out.append({quint16(c), quint16(g)});
#else
    for (char32_t c = 0x20; c <= 0xFFFF; ++c)
        if (c < 0xD800 || c > 0xDFFF)
            if (const quint32 g = glyphIndex(c))
                out.append({quint16(c), quint16(g)});
#endif
    return out;
}

QString Font::glyphName(quint32 index) const
{
#if OBC_HAVE_FREETYPE
    QMutexLocker lock(&d->mutex);
    if (!FT_HAS_GLYPH_NAMES(d->face))
        return {};
    char buf[128] = {};
    if (FT_Get_Glyph_Name(d->face, index, buf, sizeof buf) != 0)
        return {};
    return QString::fromLatin1(buf);
#else
    Q_UNUSED(index);
    return {};
#endif
}

GlyphInfo Font::glyph(quint32 index) const
{
    QMutexLocker lock(&d->mutex);
    return d->glyph(index);
}

int Font::kerning(quint32 left, quint32 right) const
{
    if (!left || !right)
        return 0;
#if OBC_HAVE_FREETYPE
    QMutexLocker lock(&d->mutex);
    if (!FT_HAS_KERNING(d->face))
        return 0;
    FT_Vector v{0, 0};
    if (FT_Get_Kerning(d->face, left, right, FT_KERNING_UNSCALED, &v) != 0)
        return 0;
    return int(v.x);
#else
    QList<QPointF> plain = d->raw.advancesForGlyphIndexes(QList<quint32>{left, right}, QRawFont::UseDesignMetrics);
    QList<QPointF> kerned = d->raw.advancesForGlyphIndexes(QList<quint32>{left, right},
                                                           QRawFont::UseDesignMetrics | QRawFont::KernedAdvances);
    return plain.size() == 2 && kerned.size() == 2 ? int(std::lround(kerned[0].x() - plain[0].x())) : 0;
#endif
}

bool Font::shaperAvailable()
{
#if OBC_HAVE_HARFBUZZ
    return true;
#else
    return false;
#endif
}

bool Font::canShape() const
{
#if OBC_HAVE_HARFBUZZ
    return d->hbFont != nullptr;
#else
    return false;
#endif
}

bool Font::verticalMetrics(quint32 index, double *advance, double *originX, double *originY) const
{
#if OBC_HAVE_HARFBUZZ
    if (!d->hbFont || !d->hasVmtx)
        return false;
    hb_position_t x = 0, y = 0;
    if (!hb_font_get_glyph_v_origin(d->hbFont, index, &x, &y))
        return false;
    *advance = std::abs(double(hb_font_get_glyph_v_advance(d->hbFont, index))); // the shaper counts it downwards
    *originX = x;
    *originY = y;
    return true;
#else
    Q_UNUSED(index);
    Q_UNUSED(advance);
    Q_UNUSED(originX);
    Q_UNUSED(originY);
    return false;
#endif
}

namespace {

#if OBC_HAVE_HARFBUZZ
// The runs of a line and their glyphs (Font::shape, Font::shapeRuns). `single`: the one font
// of the line; else `fonts` and `styles` per character. `hbOf`: the shaper's font of a Font.
template <typename HbOf>
QList<ShapedGlyph> shapeLine(const QList<uint> &line, bool rightToLeft, const Font *single, const QList<const Font *> &fonts, const QList<quint32> &styles,
                             HbOf hbOf)
{
    QList<ShapedGlyph> out;
    if (line.isEmpty())
        return out;
    // Runs of one script (TV§5.1 step 1): a character without a script of its own (space,
    // digit, punctuation, a combining mark) stays with the run before it, and with the first
    // real script at the start of the line.
    hb_unicode_funcs_t *uni = hb_unicode_funcs_get_default();
    const auto real = [](hb_script_t s) { return s != HB_SCRIPT_COMMON && s != HB_SCRIPT_INHERITED && s != HB_SCRIPT_UNKNOWN; };
    QList<hb_script_t> scripts(line.size(), HB_SCRIPT_COMMON);
    hb_script_t current = HB_SCRIPT_COMMON;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const hb_script_t s = hb_unicode_script(uni, line[i]);
        if (real(s))
            current = s;
        scripts[i] = current;
    }
    hb_script_t first = HB_SCRIPT_LATIN;
    for (hb_script_t s : std::as_const(scripts))
        if (real(s)) {
            first = s;
            break;
        }
    for (hb_script_t &s : scripts)
        if (!real(s))
            s = first;
    const auto fontAt = [&](qsizetype i) { return single ? single : fonts.value(i, nullptr); };
    const auto sameStyle = [&](qsizetype a, qsizetype b) { return single || (fontAt(a) == fontAt(b) && styles.value(a, 0) == styles.value(b, 0)); };
    // TV§5.8: bidirectional text. A left-to-right paragraph without a right-to-left character
    // has every character at level 0: the runs of one script, each in its script's direction,
    // in the text's order (the layout of every such text before the algorithm was here).
    // Else the levels of UAX #9 (Bidi.h): a run is one script at one level, shaped in the
    // direction of its level, and the runs stand in the visual order of rule L2.
    struct Run {
        qsizetype start, end;
        bool rtl;
    };
    QList<Run> runs;
    if (!rightToLeft && !bidiNeeded(line)) {
        for (qsizetype start = 0; start < line.size();) {
            qsizetype end = start + 1;
            while (end < line.size() && scripts[end] == scripts[start] && sameStyle(start, end))
                ++end;
            runs.append({start, end, hb_script_get_horizontal_direction(scripts[start]) == HB_DIRECTION_RTL});
            start = end;
        }
    } else {
        const QList<quint8> levels = bidiLevels(line, rightToLeft);
        QList<Run> logical;
        QList<quint8> runLevels;
        for (qsizetype start = 0; start < line.size();) {
            qsizetype end = start + 1;
            while (end < line.size() && scripts[end] == scripts[start] && levels[end] == levels[start] && sameStyle(start, end))
                ++end;
            logical.append({start, end, bool(levels[start] & 1)});
            runLevels.append(levels[start]);
            start = end;
        }
        for (const int r : bidiVisualOrder(runLevels))
            runs.append(logical[r]);
    }
    hb_buffer_t *buffer = hb_buffer_create();
    for (const Run &run : std::as_const(runs)) {
        const qsizetype start = run.start, end = run.end;
        const Font *font = fontAt(start);
        hb_font_t *hb = font ? hbOf(*font) : nullptr;
        if (!hb) {
            // A font the shaper cannot read: one glyph per character, in the run's direction.
            for (qsizetype k = 0; font && k < end - start; ++k) {
                const qsizetype i = run.rtl ? end - 1 - k : start + k;
                ShapedGlyph g;
                g.index = font->glyphIndex(line[i]);
                g.cluster = int(i);
                g.advance = font->glyph(g.index).advance;
                g.font = font;
                out.append(g);
            }
            continue;
        }
        hb_buffer_reset(buffer);
        // The whole line as context, so that joining and contextual forms see the neighbours.
        hb_buffer_add_utf32(buffer, line.constData(), int(line.size()), uint(start), int(end - start));
        hb_buffer_set_script(buffer, scripts[start]);
        hb_buffer_set_direction(buffer, run.rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
        // No language (the font's default language system: the picture does not depend on the
        // machine's locale) and no feature list: the shaper's defaults are the set of TV§4.3.
        hb_shape(hb, buffer, nullptr, 0);
        uint count = 0;
        const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buffer, &count);
        const hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buffer, &count);
        out.reserve(out.size() + count);
        for (uint i = 0; i < count; ++i) {
            ShapedGlyph g;
            g.index = info[i].codepoint;
            g.cluster = int(info[i].cluster);
            g.advance = pos[i].x_advance;
            g.xOffset = pos[i].x_offset;
            g.yOffset = pos[i].y_offset;
            g.font = single ? nullptr : font;
            out.append(g);
        }
    }
    hb_buffer_destroy(buffer);
    return out;
}
#endif

} // namespace

QList<ShapedGlyph> Font::shape(const QList<uint> &line, bool rightToLeft) const
{
#if OBC_HAVE_HARFBUZZ
    if (!d->hbFont || line.isEmpty())
        return {};
    return shapeLine(line, rightToLeft, this, {}, {}, [](const Font &f) { return f.d->hbFont; });
#else
    Q_UNUSED(line);
    Q_UNUSED(rightToLeft);
    return {};
#endif
}

QList<ShapedGlyph> Font::shapeRuns(const QList<uint> &line, bool rightToLeft, const QList<const Font *> &fonts, const QList<quint32> &styles)
{
#if OBC_HAVE_HARFBUZZ
    return shapeLine(line, rightToLeft, nullptr, fonts, styles, [](const Font &f) { return f.d->hbFont; });
#else
    Q_UNUSED(line);
    Q_UNUSED(rightToLeft);
    Q_UNUSED(fonts);
    Q_UNUSED(styles);
    return {};
#endif
}

QPainterPath Font::outline(quint32 index) const
{
    QMutexLocker lock(&d->mutex);
    return d->outline(index);
}

namespace {

// A path in font units tessellated: triangles and flattened contours.
std::shared_ptr<GlyphMesh> tessellate(const QPainterPath &path, int upem)
{
    auto m = std::make_shared<GlyphMesh>();
    if (path.isEmpty())
        return m;
    const double s = TessellationEm / upem;
    const QTransform down = QTransform::fromScale(s, s);
    const QTriangleSet set = qTriangulate(path, down, 1, true);
    m->xy.reserve(set.vertices.size());
    for (qreal v : set.vertices)
        m->xy.append(float(v / s));
    const int n = set.indices.size();
    m->triangles.reserve(n);
    if (set.indices.type() == QVertexIndexVector::UnsignedInt) {
        const auto *p = static_cast<const quint32 *>(set.indices.data());
        m->triangles.append(QList<quint32>(p, p + n));
    } else {
        const auto *p = static_cast<const quint16 *>(set.indices.data());
        for (int i = 0; i < n; ++i)
            m->triangles.append(p[i]);
    }
    const QTransform up = QTransform::fromScale(1 / s, 1 / s);
    for (const QPolygonF &poly : path.toSubpathPolygons(down)) {
        QList<QPointF> c;
        c.reserve(poly.size());
        for (const QPointF &pt : poly)
            c.append(up.map(pt));
        if (c.size() > 1 && c.first() == c.last())
            c.removeLast();
        if (c.size() >= 3)
            m->contours.append(c);
    }
    return m;
}

} // namespace

std::shared_ptr<const GlyphMesh> Font::mesh(quint32 index) const
{
    QPainterPath path;
    {
        QMutexLocker lock(&d->mutex);
        if (auto it = d->meshes.constFind(index); it != d->meshes.cend())
            return *it;
        path = d->outline(index);
    }
    auto m = tessellate(path, m_upem);
    QMutexLocker lock(&d->mutex);
    auto it = d->meshes.insert(index, m);
    return *it;
}

QPainterPath Font::outlineBand(quint32 index, double width) const
{
    QPainterPath glyph = outline(index);
    if (glyph.isEmpty() || !(width > 0))
        return {};
    glyph.setFillRule(Qt::WindingFill);
    // The glyph grown by `width` with mitred corners, minus the glyph: the inside stays empty.
    QPainterPathStroker stroker;
    stroker.setWidth(2 * width);
    stroker.setJoinStyle(Qt::MiterJoin);
    stroker.setMiterLimit(4);
    stroker.setCapStyle(Qt::FlatCap);
    stroker.setCurveThreshold(m_upem / 4096.0);
    const QPainterPath solid = glyph.simplified();
    return stroker.createStroke(solid).united(solid).subtracted(solid);
}

std::shared_ptr<const GlyphMesh> Font::bandMesh(quint32 index, double width) const
{
    const quint64 key = (quint64(index) << 32) | quint32(std::lround(width * 64));
    {
        QMutexLocker lock(&d->mutex);
        if (auto it = d->bandMeshes.constFind(key); it != d->bandMeshes.cend())
            return *it;
    }
    auto m = tessellate(outlineBand(index, width), m_upem);
    QMutexLocker lock(&d->mutex);
    auto it = d->bandMeshes.insert(key, m);
    return *it;
}

QPainterPath Font::boldOutline(quint32 index, double boldX, double boldY) const
{
    const QPainterPath glyph = outline(index);
    if (glyph.isEmpty() || (boldX == 0 && boldY == 0))
        return glyph;
    // The contours as their points (on the curve and control points alike), and the sense
    // the outline runs in: the sign of its area (TrueType: the outer contours clockwise).
    struct Contour {
        int first = 0, count = 0;
    };
    QList<Contour> contours;
    const int n = glyph.elementCount();
    QList<QPointF> pts(n);
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const QPainterPath::Element e = glyph.elementAt(i);
        pts[i] = QPointF(e.x, e.y);
        if (e.type == QPainterPath::MoveToElement)
            contours.append({i, 0});
        if (!contours.isEmpty())
            ++contours.last().count;
    }
    for (const Contour &c : std::as_const(contours))
        for (int k = 0; k < c.count; ++k) {
            const QPointF a = pts[c.first + k], b = pts[c.first + (k + 1) % c.count];
            area += a.x() * b.y() - b.x() * a.y();
        }
    const double sense = area >= 0 ? 1 : -1; // counter-clockwise: the outside is to the right
    QList<QPointF> moved = pts;
    for (const Contour &c : std::as_const(contours)) {
        // A closed contour repeats its first point at the end: both take the same shift.
        int count = c.count;
        const bool closed = count > 1 && pts[c.first] == pts[c.first + count - 1];
        if (closed)
            --count;
        for (int k = 0; k < count; ++k) {
            const QPointF p = pts[c.first + k];
            // The nearest points before and after that are not on this one.
            QPointF in, out;
            bool hasIn = false, hasOut = false;
            for (int j = 1; j < count && !hasIn; ++j) {
                const QPointF q = pts[c.first + (k - j + count) % count];
                if (q != p) {
                    in = p - q;
                    hasIn = true;
                }
            }
            for (int j = 1; j < count && !hasOut; ++j) {
                const QPointF q = pts[c.first + (k + j) % count];
                if (q != p) {
                    out = q - p;
                    hasOut = true;
                }
            }
            double mx = 0, my = 0;
            if (hasIn && hasOut) {
                const double li = std::hypot(in.x(), in.y()), lo = std::hypot(out.x(), out.y());
                // The outward normals of the two edges, and their mitre.
                const double n1x = sense * in.y() / li, n1y = -sense * in.x() / li;
                const double n2x = sense * out.y() / lo, n2y = -sense * out.x() / lo;
                const double d = 1 + n1x * n2x + n1y * n2y;
                if (d > 0.0625) { // a turn sharper than about 160°: the point keeps its place
                    mx = (n1x + n2x) / d;
                    my = (n1y + n2y) / d;
                }
            }
            moved[c.first + k] = QPointF(p.x() + boldX / 2 * (mx + 1), p.y() + boldY / 2 * (my + 1));
        }
        if (closed)
            moved[c.first + c.count - 1] = moved[c.first];
    }
    QPainterPath grown;
    for (int i = 0; i < n; ++i) {
        const QPainterPath::Element e = glyph.elementAt(i);
        switch (e.type) {
        case QPainterPath::MoveToElement:
            grown.moveTo(moved[i]);
            break;
        case QPainterPath::LineToElement:
            grown.lineTo(moved[i]);
            break;
        case QPainterPath::CurveToElement:
            if (i + 2 < n) {
                grown.cubicTo(moved[i], moved[i + 1], moved[i + 2]);
                i += 2;
            }
            break;
        default:
            break;
        }
    }
    grown.setFillRule(Qt::WindingFill);
    return grown;
}

std::shared_ptr<const GlyphMesh> Font::boldMesh(quint32 index, double boldX, double boldY) const
{
    QByteArray key(sizeof(quint32) + 2 * sizeof(double), '\0');
    std::memcpy(key.data(), &index, sizeof(quint32));
    std::memcpy(key.data() + sizeof(quint32), &boldX, sizeof(double));
    std::memcpy(key.data() + sizeof(quint32) + sizeof(double), &boldY, sizeof(double));
    {
        QMutexLocker lock(&d->mutex);
        if (auto it = d->boldMeshes.constFind(key); it != d->boldMeshes.cend())
            return *it;
    }
    auto m = tessellate(boldOutline(index, boldX, boldY), m_upem);
    QMutexLocker lock(&d->mutex);
    auto it = d->boldMeshes.insert(key, m);
    return *it;
}

int Font::usedTop() const
{
    QMutexLocker lock(&d->mutex);
    return d->usedTop;
}

void Font::markUsed(int yMax)
{
    QMutexLocker lock(&d->mutex);
    d->usedTop = std::max(d->usedTop, yMax);
}

} // namespace obc::render
