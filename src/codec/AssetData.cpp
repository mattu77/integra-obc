#include "AssetData.h"

#include "Bytes.h"

#include <QtEndian>

#include <cmath>
#include <cstring>
#include <limits>

namespace obc::codec {

namespace {

const Element *ckid(const Element *e, quint16 id)
{
    return e ? e->child(id) : nullptr;
}

QByteArray stringPayload(const Element *e)
{
    if (!e)
        return {};
    const QByteArray p = e->payload();
    if (p.size() < 2 || readU16(p.constData()) != p.size() - 2)
        return {};
    return p.mid(2);
}

QByteArray string16(const QByteArray &s)
{
    QByteArray b(2, '\0');
    b[0] = char(s.size() & 0xff);
    b[1] = char((s.size() >> 8) & 0xff);
    return b + s;
}

Element trailer() // ES§6.6, empty lists
{
    Element t(0x2101);
    t.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    Element tail(0x3FFC);
    Element list(0x2003);
    list.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    tail.appendChild(std::move(list));
    Element out(0);
    out.appendChild(std::move(t));
    out.appendChild(Element::leaf(0x3FFB, QByteArray(1, '\0')));
    out.appendChild(std::move(tail));
    return out;
}

bool decodePicture(const Element *p, ImagePicture *out, QString *error)
{
    if (!p) {
        if (error)
            *error = QStringLiteral("no picture element 0591");
        return false;
    }
    const QByteArray size = p->child(0x0594) ? p->child(0x0594)->payload() : QByteArray();
    const QByteArray fmt = p->child(0x0597) ? p->child(0x0597)->payload() : QByteArray();
    const Element *blob = ckid(ckid(p, 0x0593), Element::BlobId);
    if (size.size() != 8 || fmt.size() != 4 || !blob || !blob->hasBlob) {
        if (error)
            *error = QStringLiteral("picture without size, format or pixels");
        return false;
    }
    out->width = readU32(size.constData());
    out->height = readU32(size.constData() + 4);
    out->glFormat = readU32(fmt.constData());
    out->pixels = blob->blob;
    return true;
}

Element encodePicture(const ImagePicture &pic)
{
    Element p(0x0591);
    QByteArray size(8, '\0');
    writeU32(size.data(), pic.width);
    writeU32(size.data() + 4, pic.height);
    p.appendChild(Element::leaf(0x0594, size));
    p.appendChild(Element::leaf(0x0597, u32Bytes(pic.glFormat)));
    Element px(0x0593);
    px.appendChild(Element::blobElement(pic.pixels));
    p.appendChild(std::move(px));
    p.appendChild(Element::leaf(0x059A, QByteArray(8, '\0')));
    return p;
}

template<typename T> QList<T> arrayOf(const Element *holder) // <X <2003 <2004 [n,0]> <2005 <0005 …>>>>
{
    QList<T> out;
    const Element *blob = ckid(ckid(ckid(holder, 0x2003), 0x2005), Element::BlobId);
    if (!blob || !blob->hasBlob)
        return out;
    const qsizetype n = blob->blob.size() / qsizetype(sizeof(T));
    out.resize(n);
    std::memcpy(out.data(), blob->blob.constData(), size_t(n) * sizeof(T));
    return out;
}

const Element *findFirst(const Element &e, quint16 id, int *count)
{
    const Element *first = nullptr;
    for (const Element &c : e.children) {
        if (c.id == id) {
            ++*count;
            if (!first)
                first = &c;
        }
        if (const Element *f = findFirst(c, id, count); f && !first)
            first = f;
    }
    return first;
}

} // namespace

// --- images -------------------------------------------------------------------------

int ImagePicture::bytesPerPixel() const
{
    switch (glFormat) {
    case GlRgba: return 4;
    case GlRgb: return 3;
    case GlLuminance: return 1;
    case GlAlpha: return 1;
    case GlLuminanceAlpha: return 2;
    case GlRgba32F: return 16;
    case GlRgb32F: return 12;
    case GlRgba16F: return 8;
    case GlRgb16F: return 6;
    default: return 0;
    }
}

int ImagePicture::channels() const
{
    switch (glFormat) {
    case GlRgba:
    case GlRgba32F:
    case GlRgba16F: return 4;
    case GlRgb:
    case GlRgb32F:
    case GlRgb16F: return 3;
    case GlLuminance: return 1;
    case GlAlpha: return 1;
    case GlLuminanceAlpha: return 2;
    default: return 0;
    }
}

bool ImagePicture::isFloat() const
{
    return glFormat == GlRgba32F || glFormat == GlRgb32F || glFormat == GlRgba16F || glFormat == GlRgb16F;
}

namespace {
float halfToFloat(quint16 h)
{
    const int e = (h >> 10) & 0x1f, m = h & 0x3ff;
    const float sign = (h & 0x8000) ? -1.f : 1.f;
    if (e == 0)
        return sign * std::ldexp(float(m), -24);
    if (e == 31)
        return m ? std::numeric_limits<float>::quiet_NaN() : sign * std::numeric_limits<float>::infinity();
    return sign * std::ldexp(float(m | 0x400), e - 25);
}
} // namespace

float ImagePicture::channel(qsizetype i, int c) const
{
    const int bpp = bytesPerPixel(), n = channels();
    const char *p = pixels.constData() + i * bpp;
    if (glFormat == GlRgba32F || glFormat == GlRgb32F) {
        float f;
        std::memcpy(&f, p + c * 4, 4);
        return qFromLittleEndian(f);
    }
    if (glFormat == GlRgba16F || glFormat == GlRgb16F) {
        quint16 h;
        std::memcpy(&h, p + c * 2, 2);
        h = qFromLittleEndian(h);
        return halfToFloat(h);
    }
    return n ? float(quint8(p[c])) / 255.f : 0.f;
}

bool ImagePicture::isValid() const
{
    const int bpp = bytesPerPixel();
    return bpp && width && height && pixels.size() == qsizetype(width) * height * bpp;
}

QByteArray ImagePicture::rowTopDown(quint32 y) const
{
    const qsizetype stride = qsizetype(width) * bytesPerPixel();
    if (!isValid() || y >= height)
        return {};
    return pixels.mid(qsizetype(height - 1 - y) * stride, stride);
}

std::optional<ImageAsset> ImageAsset::decode(const Element &root, QString *error)
{
    const Element *img = root.child(0x0590);
    if (!img) {
        if (error)
            *error = QStringLiteral("no image element 0590");
        return std::nullopt;
    }
    ImageAsset a;
    a.name = stringPayload(img->child(0x0599));
    if (!decodePicture(ckid(img->child(0x0592), 0x0591), &a.picture, error))
        return std::nullopt;
    const quint16 ids[3] = {0x0B5B, 0x0B5C, 0x0B65};
    for (int i = 0; i < 3; ++i)
        if (const Element *e = img->child(ids[i]); e && e->payloadSize() == 4)
            a.compression[i] = readU32(e->payload().constData());
    if (const Element *list = img->child(0x0B5F))
        for (const Element &l : list->children) {
            if (l.id != 0x0B61)
                continue;
            ImageMipLevel m;
            const QByteArray sz = l.child(0x0B63) ? l.child(0x0B63)->payload() : QByteArray();
            if (sz.size() == 8) {
                m.width = readU32(sz.constData());
                m.height = readU32(sz.constData() + 4);
            }
            m.unitName = stringPayload(l.child(0x0B64));
            a.levels.append(m);
        }
    return a;
}

std::optional<ImageMipLevel> decodeMipLevelUnit(const Element &root)
{
    const Element *l = root.child(0x0B61);
    if (!l)
        return std::nullopt;
    ImageMipLevel m;
    const QByteArray sz = l->child(0x0B63) ? l->child(0x0B63)->payload() : QByteArray();
    if (sz.size() == 8) {
        m.width = readU32(sz.constData());
        m.height = readU32(sz.constData() + 4);
    }
    const Element *blob = ckid(l->child(0x0B64), Element::BlobId);
    if (!blob || !blob->hasBlob)
        return std::nullopt;
    m.data = blob->blob;
    return m;
}

std::optional<ImageAsset> ImageAsset::decodeUnits(const std::function<QByteArray(const QByteArray &)> &unit, QString *error)
{
    const ParseResult pr = ElementStream::parse(unit("Data"));
    if (!pr.ok) {
        if (error)
            *error = pr.error;
        return std::nullopt;
    }
    std::optional<ImageAsset> a = decode(pr.root, error);
    if (!a)
        return a;
    for (ImageMipLevel &m : a->levels) {
        const ParseResult lp = ElementStream::parse(unit(m.unitName));
        if (lp.ok)
            if (auto lv = decodeMipLevelUnit(lp.root))
                m.data = lv->data;
    }
    return a;
}

QByteArray ImageAsset::encodeData(const QByteArray &name, const ImagePicture &picture)
{
    Element img(0x0590);
    img.appendChild(Element::leaf(0x0599, string16(name)));
    Element holder(0x0592);
    holder.appendChild(encodePicture(picture));
    img.appendChild(std::move(holder));
    img.appendChild(Element::leaf(0x0598, u32Bytes(1)));
    img.appendChild(Element::leaf(0x0B00, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B03, u32Bytes(ImagePicture::GlRgb)));
    img.appendChild(Element::leaf(0x0B5B, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B5C, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B65, u32Bytes(0)));
    img.appendChild(Element::leaf(0x0B60, QByteArray(2, '\0')));
    Element t = trailer();
    for (Element &c : t.children)
        img.appendChild(std::move(c));
    Element root(0);
    root.appendChild(std::move(img));
    return ElementStream::serialize(root);
}

// --- meshes -------------------------------------------------------------------------

std::optional<MeshData> MeshData::decode(const Element &geometryRoot)
{
    MeshData m;
    const Element *mesh = findFirst(geometryRoot, 0x0750, &m.meshCount);
    if (!mesh)
        return std::nullopt;
    m.indices = arrayOf<quint32>(mesh->child(0x0755));
    m.positions = arrayOf<float>(mesh->child(0x0756));
    m.normals = arrayOf<float>(mesh->child(0x0757));
    m.tangents = arrayOf<float>(mesh->child(0x0758));
    m.texcoords = arrayOf<float>(mesh->child(0x075A));
    return m;
}

// --- materials ----------------------------------------------------------------------

std::optional<MaterialAsset> MaterialAsset::decode(QByteArrayView dataUnit, QString *error)
{
    ParseResult pr = ElementStream::parse(dataUnit);
    if (!pr.ok) {
        if (error)
            *error = pr.error;
        return std::nullopt;
    }
    MaterialAsset a;
    a.root = std::make_unique<Element>(std::move(pr.root));
    Element *m = a.root->child(0x0600);
    if (!m) {
        if (error)
            *error = QStringLiteral("no material element 0600");
        return std::nullopt;
    }
    a.material = decodeMaterialObject(m);
    return a;
}

QByteArray MaterialAsset::encode()
{
    writeMaterialObject(material);
    return ElementStream::serialize(*root);
}

// --- icons --------------------------------------------------------------------------

std::optional<IconImage> IconImage::decode(const Element &root)
{
    // V§5.3 shows the document root 0690; icons of images have 0590 (C-I4).
    const Element *h = nullptr;
    for (const Element &top : root.children)
        if ((h = top.child(0x0003)))
            break;
    if (!h)
        return std::nullopt;
    const QByteArray p = h->payload();
    ByteReader r(p);
    IconImage icon;
    icon.format = r.string16();
    const quint32 len = r.u32();
    icon.width = r.u16();
    icon.height = r.u16();
    const Element *blob = h->child(Element::BlobId);
    if (!r.ok() || !blob || !blob->hasBlob)
        return std::nullopt;
    icon.data = blob->blob;
    if (quint32(icon.data.size()) != len)
        return std::nullopt;
    return icon;
}

std::optional<TransparentIcon> TransparentIcon::decode(const Element &root)
{
    const Element *dims = root.child(0x20D2);
    const Element *blob = ckid(root.child(0x20D1), Element::BlobId);
    if (!dims || dims->payloadSize() != 8 || !blob || !blob->hasBlob)
        return std::nullopt;
    TransparentIcon t;
    const QByteArray d = dims->payload();
    t.width = readU32(d.constData());
    t.height = readU32(d.constData() + 4);
    t.pixels = blob->blob;
    return t;
}

} // namespace obc::codec
