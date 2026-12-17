#include "ClassicFont.h"

#include "Bytes.h"
#include "GeometryData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace obc::codec {

namespace {

const Element *find(const Element &e, quint16 id)
{
    for (const Element &c : e.children) {
        if (c.id == id)
            return &c;
        if (const Element *f = find(c, id))
            return f;
    }
    return nullptr;
}

QString stringOf(const Element *e)
{
    const QByteArray p = e ? e->payload() : QByteArray();
    if (p.size() < 2)
        return {};
    return QString::fromUtf8(p.mid(2, readU16(p.constData())));
}

QByteArray stringBytes(const QString &s)
{
    const QByteArray u = s.toUtf8();
    QByteArray b(2, '\0');
    b[0] = char(u.size() & 0xFF);
    b[1] = char(u.size() >> 8);
    return b + u;
}

QByteArray floats(std::initializer_list<float> v)
{
    QByteArray b;
    for (const float f : v)
        b += f32Bytes(f);
    return b;
}

// A texture quad stored as its draw buffer only (AD§5.4.3, §3.2): older FONTs keep no arrays in
// their meshes — `0751` = 3 and `0752` = one group, GL primitive 9 (polygon), of four vertices
// of 24 bytes: i16×2 uv (snorm), i16×4 normal (0 0 1), f32×3 position. The corners are told
// apart by where they lie.
bool takeDrawBuffer(const Element *mesh, ClassicFontGlyph *g)
{
    const Element *flags = mesh->child(0x0751), *buffer = mesh->child(0x0752);
    if (!flags || flags->payloadSize() < 1 || quint8(flags->payload().at(0)) != 3 || !buffer || mesh->child(0x0756))
        return false;
    const Element *blob = buffer->child(Element::BlobId);
    if (!blob || !blob->hasBlob || blob->blob.size() != 8 + 4 * 24)
        return false;
    const char *p = blob->blob.constData();
    const quint32 primitive = readU32(p), count = readU32(p + 4);
    if (count != 4 || primitive != 9) // GL_POLYGON: the four corners in order
        return false;
    struct Corner {
        float x, y, z, u, v;
    };
    std::array<Corner, 4> c{};
    float minX = 0, maxX = 0, minY = 0, maxY = 0;
    for (int i = 0; i < 4; ++i) {
        const char *v = p + 8 + 24 * i;
        // round(v · 32767) (AD§3.2); the cell's corners are whole texels of the 1024² atlas.
        const auto snorm = [](const char *at) { return float(std::round(double(qint16(readU16(at))) / 32767.0 * 1024.0) / 1024.0); };
        float pos[3];
        std::memcpy(pos, v + 12, 12);
        c[size_t(i)] = {pos[0], pos[1], pos[2], snorm(v), snorm(v + 2)};
        minX = i ? std::min(minX, pos[0]) : pos[0];
        maxX = i ? std::max(maxX, pos[0]) : pos[0];
        minY = i ? std::min(minY, pos[1]) : pos[1];
        maxY = i ? std::max(maxY, pos[1]) : pos[1];
    }
    if (!(maxX > minX) || !(maxY > minY))
        return false;
    // Bottom-left, bottom-right, top-right, top-left: each corner once.
    int seen = 0;
    for (const Corner &k : c) {
        const bool right = k.x > (minX + maxX) / 2, top = k.y > (minY + maxY) / 2;
        const int slot = top ? (right ? 2 : 3) : (right ? 1 : 0);
        if ((k.x != minX && k.x != maxX) || (k.y != minY && k.y != maxY) || k.u < 0 || k.u > 1 || k.v < 0 || k.v > 1)
            return false;
        seen |= 1 << slot;
        g->position[size_t(slot)] = {k.x, k.y, k.z};
        g->uv[size_t(slot)] = {k.u, k.v};
    }
    if (seen != 15)
        return false;
    g->hasQuad = true;
    return true;
}

// The groups of a draw buffer `0752` whose vertex layout AD§3.2 does not list (`0751` = 0, the
// glyph triangles of a FONT): `u32 GL primitive, u32 count`, then the vertices, of which the
// last twelve bytes are the position in every known layout. The stride is the one that reads
// the buffer to its end [I]. False: not readable.
struct BufferGroup {
    quint32 primitive = 0;
    QList<std::array<float, 3>> positions;
};
bool readGroups(const QByteArray &buffer, QList<BufferGroup> *out)
{
    if (buffer.isEmpty())
        return false;
    for (const qsizetype stride : {12, 20, 24, 32}) {
        QList<BufferGroup> groups;
        qsizetype at = 0;
        bool good = true;
        while (good && at < buffer.size()) {
            if (buffer.size() - at < 8) {
                good = false;
                break;
            }
            BufferGroup g;
            g.primitive = readU32(buffer.constData() + at);
            const quint32 count = readU32(buffer.constData() + at + 4);
            at += 8;
            // GL primitives 4 … 9: triangles, strip, fan, quads, quad strip, polygon.
            if (g.primitive < 4 || g.primitive > 9 || count < 3 || qsizetype(count) > (buffer.size() - at) / stride) {
                good = false;
                break;
            }
            g.positions.resize(count);
            for (quint32 i = 0; i < count; ++i, at += stride)
                std::memcpy(g.positions[i].data(), buffer.constData() + at + stride - 12, 12);
            groups.append(std::move(g));
        }
        if (good && at == buffer.size() && !groups.isEmpty()) {
            *out = std::move(groups);
            return true;
        }
    }
    return false;
}

// The filled triangles of the detail levels (AD§5.4.2: `0527` entries 0 … 5): the arrays
// `0756` / `0755` where the mesh has them, else the draw buffer's groups (older FONTs).
void readLevels(const Element *levels, ClassicFontGlyph *g)
{
    if (!levels)
        return;
    for (const Element &item : levels->children) {
        if (item.id != 0x0001 || item.payloadSize() < 4)
            continue;
        const quint32 level = readU32(item.payload().constData());
        const Element *mesh = item.child(0x0750);
        if (level > 5 || !mesh)
            continue;
        ClassicFontMesh &out = g->levels[level];
        QByteArray buffer;
        if (const Element *b = mesh->child(0x0752))
            if (const Element *blob = b->child(Element::BlobId); blob && blob->hasBlob)
                buffer = blob->blob;
        QList<BufferGroup> groups;
        const bool counted = readGroups(buffer, &groups);
        if (counted) {
            out.vertices = 0;
            out.primitives = int(groups.size());
            for (const BufferGroup &bg : std::as_const(groups))
                out.vertices += int(bg.positions.size());
        }
        if (const auto m = GeomMesh::decode(mesh); m && m->vertexCount() >= 3 && m->indices.size() >= 3) {
            const qsizetype n = m->vertexCount();
            out.xy.reserve(2 * n);
            for (qsizetype i = 0; i < n; ++i)
                out.xy << m->positions[3 * i] << m->positions[3 * i + 1];
            for (qsizetype i = 0; i + 2 < m->indices.size(); i += 3)
                if (m->indices[i] < quint32(n) && m->indices[i + 1] < quint32(n) && m->indices[i + 2] < quint32(n))
                    out.triangles << m->indices[i] << m->indices[i + 1] << m->indices[i + 2];
        } else if (counted) {
            for (const BufferGroup &bg : std::as_const(groups)) {
                const quint32 first = quint32(out.xy.size() / 2), n = quint32(bg.positions.size());
                for (const auto &p : bg.positions)
                    out.xy << p[0] << p[1];
                switch (bg.primitive) {
                case 4:
                    for (quint32 i = 0; i + 2 < n; i += 3)
                        out.triangles << first + i << first + i + 1 << first + i + 2;
                    break;
                case 5:
                case 8: // a quad strip has the vertex order of a triangle strip
                    for (quint32 i = 0; i + 2 < n; ++i)
                        if (i & 1)
                            out.triangles << first + i + 1 << first + i << first + i + 2;
                        else
                            out.triangles << first + i << first + i + 1 << first + i + 2;
                    break;
                case 7:
                    for (quint32 i = 0; i + 3 < n; i += 4)
                        out.triangles << first + i << first + i + 1 << first + i + 2 << first + i << first + i + 2 << first + i + 3;
                    break;
                default: // 6 fan, 9 polygon
                    for (quint32 i = 1; i + 1 < n; ++i)
                        out.triangles << first << first + i << first + i + 1;
                    break;
                }
            }
        }
    }
}

// The underline strip `04AE` (AD§5.4.1): eight f32×3 — per corner (u, v, 0) and (x, y, 0).
// The corners are told apart by where they lie.
void readStrip(const Element *e, ClassicFontData *d)
{
    if (!e || e->payloadSize() < 96)
        return;
    const QByteArray p = e->payload();
    std::array<std::array<float, 3>, 8> v{};
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 3; ++k)
            v[size_t(i)][size_t(k)] = f32At(p, 12 * i + 4 * k);
    const auto unit = [&](int i) { return v[size_t(i)][0] >= 0 && v[size_t(i)][0] <= 1 && v[size_t(i)][1] >= 0 && v[size_t(i)][1] <= 1; };
    // Pairs (uv, position) per corner; were the four uv stored first, the fifth entry would be a position.
    const bool paired = unit(0) && unit(2) && unit(4) && unit(6);
    const bool blocked = !paired && unit(0) && unit(1) && unit(2) && unit(3);
    if (!paired && !blocked)
        return;
    float minX = 0, maxX = 0, minY = 0, maxY = 0;
    std::array<std::array<float, 2>, 4> pos{}, uv{};
    for (int i = 0; i < 4; ++i) {
        const auto &t = v[size_t(paired ? 2 * i : i)], &q = v[size_t(paired ? 2 * i + 1 : 4 + i)];
        uv[size_t(i)] = {t[0], t[1]};
        pos[size_t(i)] = {q[0], q[1]};
        minX = i ? std::min(minX, q[0]) : q[0];
        maxX = i ? std::max(maxX, q[0]) : q[0];
        minY = i ? std::min(minY, q[1]) : q[1];
        maxY = i ? std::max(maxY, q[1]) : q[1];
    }
    if (!(maxX > minX) || !(maxY > minY))
        return;
    int seen = 0;
    for (int i = 0; i < 4; ++i) {
        const bool right = pos[size_t(i)][0] > (minX + maxX) / 2, top = pos[size_t(i)][1] > (minY + maxY) / 2;
        const int slot = top ? (right ? 2 : 3) : (right ? 1 : 0);
        seen |= 1 << slot;
        d->stripPosition[size_t(slot)] = pos[size_t(i)];
        d->stripUv[size_t(slot)] = uv[size_t(i)];
    }
    d->hasStrip = seen == 15;
}

// The texture quad among the level meshes of `0527`: entry 6, else the mesh with four
// vertices and texture coordinates (AD§5.4.3).
void readQuad(const Element *levels, ClassicFontGlyph *g)
{
    if (!levels)
        return;
    const Element *quad = nullptr;
    for (const Element &item : levels->children) {
        if (item.id != 0x0001)
            continue;
        const Element *mesh = item.child(0x0750);
        if (!mesh)
            continue;
        if (item.payloadSize() >= 4 && readU32(item.payload().constData()) == 6)
            quad = mesh;
    }
    const auto take = [&](const Element *mesh) {
        const auto m = GeomMesh::decode(mesh);
        if (!m || m->vertexCount() != 4 || m->uv1.size() != 8)
            return false;
        for (int i = 0; i < 4; ++i) {
            g->position[size_t(i)] = {m->positions[3 * i], m->positions[3 * i + 1], m->positions[3 * i + 2]};
            g->uv[size_t(i)] = {m->uv1[2 * i], m->uv1[2 * i + 1]};
        }
        g->hasQuad = true;
        return true;
    };
    if (quad && take(quad))
        return;
    if (quad && takeDrawBuffer(quad, g))
        return;
    for (const Element &item : levels->children)
        if (const Element *mesh = item.id == 0x0001 ? item.child(0x0750) : nullptr; mesh && mesh->child(0x075A) && take(mesh))
            return;
}

} // namespace

const ClassicFontModifier *ClassicFontData::modifier(const QString &name) const
{
    for (const ClassicFontModifier &m : modifiers)
        if (m.active && m.name.compare(name, Qt::CaseInsensitive) == 0)
            return &m;
    return nullptr;
}

std::optional<ClassicFontData> ClassicFontData::decode(const Element &root)
{
    const Element *font = root.id == 0x0480 ? &root : root.child(0x0480);
    if (!font)
        return std::nullopt;
    ClassicFontData d;
    if (const Element *e = font->child(0x0495); e && e->payloadSize() >= 4)
        d.styleFlags = readU32(e->payload().constData());
    if (const Element *e = font->child(0x0487); e && e->payloadSize() >= 2)
        d.glyphCount = readU16(e->payload().constData());
    if (const Element *style = font->child(0x048F))
        if (const Element *box = find(*style, 0x0483); box && box->payloadSize() >= 16) {
            const QByteArray p = box->payload();
            for (int i = 0; i < 4; ++i)
                d.box[size_t(i)] = f32At(p, 4 * i);
            d.hasBox = true;
        }
    if (const Element *list = font->child(0x049B))
        for (const Element &item : list->children) {
            if (item.id != 0x0001 || item.payloadSize() < 8)
                continue;
            ClassicFontGlyph g;
            const QByteArray p = item.payload();
            g.index = readU32(p.constData());
            g.flags = readU32(p.constData() + 4);
            if (const Element *box = find(item, 0x0501); box && box->payloadSize() >= 24) {
                const QByteArray b = box->payload();
                for (int i = 0; i < 6; ++i)
                    g.box[size_t(i)] = f32At(b, 4 * i);
                g.hasBox = true;
            }
            readQuad(find(item, 0x0527), &g);
            readLevels(find(item, 0x0527), &g);
            d.glyphs.append(g);
        }
    // <04B0 per page <04B0 [u32 page] <0590 … <0591 picture>>> <04B1 [u32 page, u8 present]>>: 0594
    // size, 0597 format, 0593 the pixels. (A FONT OBC wrote before 2026-12-14 holds the one page
    // without the outer element.)
    QList<const Element *> holders;
    for (const Element &outer : font->children) {
        if (outer.id != 0x04B0)
            continue;
        bool nested = false;
        for (const Element &inner : outer.children)
            if (inner.id == 0x04B0) {
                holders.append(&inner);
                nested = true;
            }
        if (!nested)
            holders.append(&outer);
    }
    for (const Element *holderPtr : std::as_const(holders)) {
        const Element &holder = *holderPtr;
        const quint32 number = holder.payloadSize() >= 4 ? readU32(holder.payload().constData()) : 0;
        const Element *pic = find(holder, 0x0591);
        if (!pic || number > 15)
            continue;
        const Element *size = pic->child(0x0594), *format = pic->child(0x0597), *pixels = pic->child(0x0593);
        const Element *blob = pixels ? pixels->child(Element::BlobId) : nullptr;
        if (!size || size->payloadSize() < 8 || !blob || !format || format->payloadSize() < 4
            || readU32(format->payload().constData()) != GlAlpha)
            continue;
        const QByteArray sz = size->payload();
        const quint32 w = readU32(sz.constData()), h = readU32(sz.constData() + 4);
        if (w == 0 || h == 0 || w > 16384 || h > 16384 || qsizetype(w) * qsizetype(h) != blob->blob.size())
            continue;
        if (d.atlasPages.isEmpty()) {
            d.atlasWidth = int(w);
            d.atlasHeight = int(h);
        } else if (d.atlasWidth != int(w) || d.atlasHeight != int(h)) {
            continue;
        }
        while (d.atlasPages.size() <= qsizetype(number))
            d.atlasPages.append(QByteArray());
        d.atlasPages[qsizetype(number)] = blob->blob;
    }
    readStrip(font->child(0x04AE), &d);
    // <04A2 <04C2 <04A2 n × <0001 <04C3 0623 name, 0624 parameters, 0621 active>>>>>.
    if (const Element *holder = font->child(0x04A2)) {
        QList<const Element *> stack{holder};
        while (!stack.isEmpty()) {
            const Element *e = stack.takeLast();
            for (const Element &c : e->children) {
                if (c.id != 0x04C3) {
                    stack.append(&c);
                    continue;
                }
                ClassicFontModifier m;
                m.name = stringOf(c.child(0x0623));
                if (const Element *a = c.child(0x0621); a && a->payloadSize() >= 1)
                    m.active = a->payload()[0] != 0;
                // The parameter block (S§8.5): 062E name, 0631 kind, then the value (062A f32).
                if (const Element *block = c.child(0x0624)) {
                    QString name;
                    for (const Element &p : block->children) {
                        if (p.id == 0x062E)
                            name = stringOf(&p);
                        else if (p.id == 0x062A && p.payloadSize() >= 4 && !name.isEmpty())
                            m.values.insert(name, f32At(p.payload()));
                    }
                }
                d.modifiers.append(m);
            }
        }
    }
    return d;
}

Element ClassicFontData::encode() const
{
    Element font(0x0480);
    font.appendPayload(u32Bytes(2));
    font.appendChild(Element::leaf(0x0495, u32Bytes(styleFlags)));
    if (hasBox) {
        Element inner(0x048F);
        inner.appendChild(Element::leaf(0x04C1, u32Bytes(2)));
        inner.appendChild(Element::leaf(0x049D, QByteArray(1, '\0')));
        inner.appendChild(Element::leaf(0x0483, floats({box[0], box[1], box[2], box[3]})));
        Element style(0x048F);
        style.appendChild(std::move(inner));
        font.appendChild(std::move(style));
    }
    QByteArray count(2, '\0');
    count[0] = char(glyphCount & 0xFF);
    count[1] = char(glyphCount >> 8);
    font.appendChild(Element::leaf(0x0487, count));
    if (!glyphs.isEmpty()) {
        Element list(0x049B);
        for (const ClassicFontGlyph &g : glyphs) {
            Element item = Element::leaf(0x0001, u32Bytes(g.index) + u32Bytes(g.flags));
            Element entry(0x0580);
            Element levels(0x0527);
            for (quint32 li = 0; li < 6; ++li) {
                // A level's triangles: the arrays, `0751` = 0 and the draw buffer, here one group of
                // triangles with the position alone per vertex (readGroups).
                const ClassicFontMesh &lm = g.levels[li];
                if (lm.empty())
                    continue;
                GeomMesh m;
                for (qsizetype i = 0; i + 1 < lm.xy.size(); i += 2)
                    m.positions << lm.xy[i] << lm.xy[i + 1] << 0;
                m.indices = lm.triangles;
                m.hasNormals = false;
                m.flags = 0;
                QByteArray buffer = u32Bytes(4) + u32Bytes(quint32(lm.triangles.size()));
                for (const quint32 k : lm.triangles)
                    buffer += f32Bytes(lm.xy[2 * k]) + f32Bytes(lm.xy[2 * k + 1]) + f32Bytes(0);
                m.drawBuffer = buffer;
                Element level = Element::leaf(0x0001, u32Bytes(li));
                level.appendChild(m.encode());
                levels.appendChild(std::move(level));
            }
            if (g.hasQuad) {
                GeomMesh m;
                for (int i = 0; i < 4; ++i) {
                    m.positions << g.position[size_t(i)][0] << g.position[size_t(i)][1] << g.position[size_t(i)][2];
                    m.normals << 0 << 0 << 1;
                    m.uv1 << g.uv[size_t(i)][0] << g.uv[size_t(i)][1];
                }
                m.indices = {0, 1, 2, 0, 2, 3};
                m.hasUv1 = true;
                m.flags = 3; // AD§5.4.3
                Element level = Element::leaf(0x0001, u32Bytes(6));
                level.appendChild(m.encode());
                levels.appendChild(std::move(level));
            }
            if (!levels.children.empty())
                entry.appendChild(std::move(levels));
            if (g.hasBox)
                entry.appendChild(Element::leaf(0x0501, floats({g.box[0], g.box[1], g.box[2], g.box[3], g.box[4], g.box[5]})));
            item.appendChild(std::move(entry));
            list.appendChild(std::move(item));
        }
        font.appendChild(std::move(list));
    }
    // The pages, each followed by its `04B1 [u32 page, u8 present]`; two page slots at least.
    Element pagesHolder(0x04B0);
    for (qsizetype number = 0; number < std::max<qsizetype>(atlasPages.isEmpty() ? 0 : 2, atlasPages.size()); ++number) {
        const bool present = number < atlasPages.size() && !atlasPages[number].isEmpty();
        if (present) {
            Element pic(0x0591);
            pic.appendChild(Element::leaf(0x0594, u32Bytes(quint32(atlasWidth)) + u32Bytes(quint32(atlasHeight))));
            pic.appendChild(Element::leaf(0x0597, u32Bytes(GlAlpha)));
            Element pixels(0x0593);
            pixels.appendChild(Element::blobElement(atlasPages[number]));
            pic.appendChild(std::move(pixels));
            pic.appendChild(Element::leaf(0x059A, u32Bytes(quint32(atlasWidth)) + u32Bytes(quint32(atlasHeight))));
            Element holder592(0x0592);
            holder592.appendChild(std::move(pic));
            Element image(0x0590);
            image.appendChild(std::move(holder592));
            Element holder = Element::leaf(0x04B0, u32Bytes(quint32(number)));
            holder.appendChild(std::move(image));
            pagesHolder.appendChild(std::move(holder));
        }
        pagesHolder.appendChild(Element::leaf(0x04B1, u32Bytes(quint32(number)) + QByteArray(1, present ? char(1) : char(0))));
    }
    if (!pagesHolder.children.empty())
        font.appendChild(std::move(pagesHolder));
    if (hasStrip) {
        QByteArray strip;
        for (size_t i = 0; i < 4; ++i)
            strip += floats({stripUv[i][0], stripUv[i][1], 0, stripPosition[i][0], stripPosition[i][1], 0});
        font.appendChild(Element::leaf(0x04AE, strip));
    }
    if (!modifiers.isEmpty()) {
        Element items(0x04A2);
        for (const ClassicFontModifier &m : modifiers) {
            Element mod(0x04C3);
            mod.appendChild(Element::leaf(0x0623, stringBytes(m.name)));
            Element block(0x0624);
            QStringList names = m.values.keys();
            names.sort();
            for (const QString &n : std::as_const(names)) {
                block.appendChild(Element::leaf(0x062E, stringBytes(n)));
                block.appendChild(Element::leaf(0x0631, u32Bytes(1))); // FLOAT
                block.appendChild(Element::leaf(0x062A, f32Bytes(m.values.value(n))));
            }
            mod.appendChild(std::move(block));
            mod.appendChild(Element::leaf(0x0621, QByteArray(1, m.active ? char(1) : char(0))));
            Element one(0x0001);
            one.appendChild(std::move(mod));
            items.appendChild(std::move(one));
        }
        Element mid(0x04C2);
        mid.appendChild(std::move(items));
        Element outer(0x04A2);
        outer.appendChild(std::move(mid));
        font.appendChild(std::move(outer));
    }
    return font;
}

} // namespace obc::codec
