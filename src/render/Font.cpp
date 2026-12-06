#include "Font.h"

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
#else
#include <QFont>
#include <QRawFont>
#endif
#if OBC_HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

#include <algorithm>
#include <cmath>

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
    int usedTop = 0;

    ~Impl()
    {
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

Font::Header Font::header() const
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

QPainterPath Font::outline(quint32 index) const
{
    QMutexLocker lock(&d->mutex);
    return d->outline(index);
}

std::shared_ptr<const GlyphMesh> Font::mesh(quint32 index) const
{
    QPainterPath path;
    {
        QMutexLocker lock(&d->mutex);
        if (auto it = d->meshes.constFind(index); it != d->meshes.cend())
            return *it;
        path = d->outline(index);
    }
    auto m = std::make_shared<GlyphMesh>();
    if (!path.isEmpty()) {
        const double s = TessellationEm / m_upem;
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
    }
    QMutexLocker lock(&d->mutex);
    auto it = d->meshes.insert(index, m);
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
