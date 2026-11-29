#include "ImageExport.h"

#include <QBuffer>
#include <QHash>
#include <QImage>
#include <QImageWriter>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace obc::render::imgexport {

int Pixels::bytesPerPixel() const
{
    switch (kind) {
    case Kind::Gray: return 1;
    case Kind::GrayAlpha: return 2;
    case Kind::Rgb: return 3;
    case Kind::Rgba:
    case Kind::Rgbe: return 4;
    }
    return 0;
}

bool Pixels::isValid() const
{
    return width > 0 && height > 0 && data.size() == qsizetype(width) * height * bytesPerPixel();
}

std::optional<Format> formatOf(const QString &token)
{
    static const struct {
        const char *word;
        Format format;
    } words[] = {{"tiff", Format::Tiff}, {"tif", Format::Tiff}, {"bmp", Format::Bmp}, {"sgi", Format::Sgi},
                 {"jpg", Format::Jpeg},  {"jpeg", Format::Jpeg}, {"psd", Format::Psd}, {"tga", Format::Tga},
                 {"xpm", Format::Xpm},   {"hdr", Format::Hdr},  {"png", Format::Png}};
    for (const auto &w : words)
        if (token.compare(QLatin1String(w.word), Qt::CaseInsensitive) == 0)
            return w.format;
    return std::nullopt;
}

QString fileName(const QString &filename, const QString &format)
{
    const QString ext = u'.' + format;
    if (filename.endsWith(ext, Qt::CaseInsensitive))
        return filename;
    return filename + ext;
}

void floatToRgbe(float r, float g, float b, uchar out[4])
{
    r = std::isfinite(r) && r > 0 ? r : 0.f;
    g = std::isfinite(g) && g > 0 ? g : 0.f;
    b = std::isfinite(b) && b > 0 ? b : 0.f;
    const float v = std::max(r, std::max(g, b));
    if (v < 1e-32f) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    int e = 0;
    const float scale = std::frexp(v, &e) * 256.f / v;
    out[0] = uchar(std::min(255.f, r * scale));
    out[1] = uchar(std::min(255.f, g * scale));
    out[2] = uchar(std::min(255.f, b * scale));
    out[3] = uchar(std::clamp(e + 128, 0, 255));
}

Pixels fromPicture(const codec::ImagePicture &pic)
{
    Pixels p;
    if (!pic.isValid() || pic.width > 0x7fffffffu || pic.height > 0x7fffffffu)
        return p;
    p.width = int(pic.width);
    p.height = int(pic.height);
    if (pic.isFloat()) {
        p.kind = Kind::Rgbe;
        p.data.resize(qsizetype(p.width) * p.height * 4);
        auto *out = reinterpret_cast<uchar *>(p.data.data());
        for (int y = 0; y < p.height; ++y) {
            const qsizetype base = qsizetype(p.height - 1 - y) * p.width;
            for (int x = 0; x < p.width; ++x, out += 4)
                floatToRgbe(pic.channel(base + x, 0), pic.channel(base + x, 1), pic.channel(base + x, 2), out);
        }
        return p;
    }
    switch (pic.glFormat) {
    case codec::ImagePicture::GlRgba: p.kind = Kind::Rgba; break;
    case codec::ImagePicture::GlRgb: p.kind = Kind::Rgb; break;
    case codec::ImagePicture::GlLuminance: p.kind = Kind::Gray; break;
    default: return Pixels();
    }
    const qsizetype stride = qsizetype(p.width) * p.bytesPerPixel();
    p.data.resize(stride * p.height);
    for (int y = 0; y < p.height; ++y)
        std::memcpy(p.data.data() + y * stride, pic.pixels.constData() + qsizetype(p.height - 1 - y) * stride, size_t(stride));
    return p;
}

namespace {

enum class Layout { G = 1, GA = 2, RGB = 3, RGBA = 4 };

// The pixels in another channel layout, top row first: gray is repeated into
// colour, a missing alpha is 255, a dropped alpha leaves the colour unchanged
// (IX§4.1: no blending).
QByteArray as(const Pixels &p, Layout layout)
{
    const int n = int(layout), bpp = p.bytesPerPixel();
    if (n == bpp)
        return p.data;
    const qsizetype count = qsizetype(p.width) * p.height;
    QByteArray out(count * n, Qt::Uninitialized);
    const auto *s = reinterpret_cast<const uchar *>(p.data.constData());
    auto *d = reinterpret_cast<uchar *>(out.data());
    const bool gray = p.isGray(), alpha = p.hasAlpha();
    for (qsizetype i = 0; i < count; ++i, s += bpp, d += n) {
        const uchar a = alpha ? s[bpp - 1] : 255;
        switch (layout) {
        case Layout::G:
            d[0] = s[0]; // only asked for gray pictures
            break;
        case Layout::GA:
            d[0] = s[0];
            d[1] = a;
            break;
        case Layout::RGB:
        case Layout::RGBA:
            d[0] = s[0];
            d[1] = gray ? s[0] : s[1];
            d[2] = gray ? s[0] : s[2];
            if (layout == Layout::RGBA)
                d[3] = a;
            break;
        }
    }
    return out;
}

Layout nativeLayout(const Pixels &p)
{
    return Layout(p.bytesPerPixel());
}

void put16le(QByteArray &b, quint16 v)
{
    char t[2];
    qToLittleEndian(v, t);
    b.append(t, 2);
}
void put32le(QByteArray &b, quint32 v)
{
    char t[4];
    qToLittleEndian(v, t);
    b.append(t, 4);
}
void put16be(QByteArray &b, quint16 v)
{
    char t[2];
    qToBigEndian(v, t);
    b.append(t, 2);
}
void put32be(QByteArray &b, quint32 v)
{
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

// --- png (IX§4.2: 8 bit, colour type 0 / 4 / 2 / 6, not interlaced) -------------------

quint32 crc32(const QByteArray &bytes)
{
    static const std::array<quint32, 256> table = [] {
        std::array<quint32, 256> t{};
        for (quint32 n = 0; n < 256; ++n) {
            quint32 c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    quint32 c = 0xFFFFFFFFu;
    for (char ch : bytes)
        c = table[(c ^ quint8(ch)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void pngChunk(QByteArray &out, const char type[4], const QByteArray &body)
{
    put32be(out, quint32(body.size()));
    QByteArray typed(type, 4);
    typed += body;
    out += typed;
    put32be(out, crc32(typed));
}

std::optional<QByteArray> png(const Pixels &p)
{
    static const quint8 colourType[] = {0, 0, 4, 2, 6}; // by channel count
    const int bpp = p.bytesPerPixel();
    const qsizetype stride = qsizetype(p.width) * bpp;
    // Adaptive filtering: per row the filter with the smallest sum of absolute residuals.
    QByteArray raw;
    raw.reserve((stride + 1) * p.height);
    const QByteArray zeros(stride, '\0');
    QByteArray candidate(stride, Qt::Uninitialized), best(stride, Qt::Uninitialized);
    for (int y = 0; y < p.height; ++y) {
        const auto *cur = reinterpret_cast<const uchar *>(p.data.constData()) + y * stride;
        const auto *up = y ? cur - stride : reinterpret_cast<const uchar *>(zeros.constData());
        int bestFilter = 0;
        quint64 bestScore = ~quint64(0);
        for (int filter = 0; filter < 5; ++filter) {
            auto *out = reinterpret_cast<uchar *>(candidate.data());
            quint64 score = 0;
            for (qsizetype i = 0; i < stride; ++i) {
                const int a = i >= bpp ? cur[i - bpp] : 0, b = up[i], c = i >= bpp ? up[i - bpp] : 0;
                int predicted = 0;
                switch (filter) {
                case 1: predicted = a; break;
                case 2: predicted = b; break;
                case 3: predicted = (a + b) / 2; break;
                case 4: {
                    const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
                    predicted = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                    break;
                }
                default: break;
                }
                out[i] = uchar(cur[i] - predicted);
                score += quint64(std::abs(int(qint8(out[i]))));
            }
            if (score < bestScore) {
                bestScore = score;
                bestFilter = filter;
                best.swap(candidate);
            }
        }
        raw.append(char(bestFilter));
        raw.append(best);
    }
    const QByteArray z = qCompress(raw, 9); // 4 length bytes, then the zlib stream
    if (z.size() <= 4)
        return std::nullopt;
    QByteArray out("\x89PNG\r\n\x1a\n", 8);
    QByteArray ihdr;
    put32be(ihdr, quint32(p.width));
    put32be(ihdr, quint32(p.height));
    ihdr.append(char(8));
    ihdr.append(char(colourType[bpp]));
    ihdr.append(3, '\0'); // deflate, adaptive filtering, no interlace
    pngChunk(out, "IHDR", ihdr);
    pngChunk(out, "IDAT", z.mid(4));
    pngChunk(out, "IEND", {});
    return out;
}

// --- tga (uncompressed, type 2 / 3, origin bottom-left, no footer) ---------------------

std::optional<QByteArray> tga(const Pixels &p)
{
    if (p.width > 0xFFFF || p.height > 0xFFFF)
        return std::nullopt;
    // Gray + alpha loses its alpha (IX§4.1).
    const Layout layout = p.isGray() ? Layout::G : nativeLayout(p);
    const int n = int(layout);
    const QByteArray px = as(p, layout);
    QByteArray out;
    out.reserve(18 + px.size());
    out.append(char(0));              // no id
    out.append(char(0));              // no colour map
    out.append(char(n == 1 ? 3 : 2)); // gray / true colour
    out.append(5, '\0');              // colour map specification
    put16le(out, 0);                  // x origin
    put16le(out, 0);                  // y origin
    put16le(out, quint16(p.width));
    put16le(out, quint16(p.height));
    out.append(char(n * 8));
    out.append(char(n == 4 ? 0x08 : 0x00)); // alpha bits; bottom-left origin
    const qsizetype stride = qsizetype(p.width) * n;
    for (int y = p.height - 1; y >= 0; --y) {
        const auto *s = reinterpret_cast<const uchar *>(px.constData()) + y * stride;
        if (n == 1) {
            out.append(reinterpret_cast<const char *>(s), stride);
            continue;
        }
        for (int x = 0; x < p.width; ++x, s += n) {
            out.append(char(s[2]));
            out.append(char(s[1]));
            out.append(char(s[0]));
            if (n == 4)
                out.append(char(s[3]));
        }
    }
    return out;
}

// --- bmp (24 bpp BI_RGB; 32 bpp V4 BI_BITFIELDS with alpha; 8 bpp gray palette) --------

std::optional<QByteArray> bmp(const Pixels &p)
{
    const Layout layout = p.hasAlpha() ? Layout::RGBA : p.isGray() ? Layout::G : Layout::RGB;
    const int n = int(layout);
    const QByteArray px = as(p, layout);
    const qsizetype stride = qsizetype(p.width) * n;
    const qsizetype padded = (stride + 3) & ~qsizetype(3);
    const quint32 headerSize = n == 4 ? 108 : 40;
    const quint32 paletteSize = n == 1 ? 1024 : 0;
    const quint64 imageSize = quint64(padded) * quint64(p.height);
    const quint64 offset = 14 + headerSize + paletteSize;
    if (offset + imageSize > 0xFFFFFFFFull)
        return std::nullopt;
    QByteArray out;
    out.reserve(qsizetype(offset + imageSize));
    out.append("BM", 2);
    put32le(out, quint32(offset + imageSize));
    put32le(out, 0);
    put32le(out, quint32(offset));
    put32le(out, headerSize);
    put32le(out, quint32(p.width));
    put32le(out, quint32(p.height)); // positive: bottom-up
    put16le(out, 1);
    put16le(out, quint16(n * 8));
    put32le(out, n == 4 ? 3 : 0); // BI_BITFIELDS / BI_RGB
    put32le(out, quint32(imageSize));
    put32le(out, 2925); // pixels per metre, as the original writes
    put32le(out, 2925);
    put32le(out, n == 1 ? 256 : 0);
    put32le(out, 0);
    if (n == 4) {
        put32le(out, 0x00FF0000u);
        put32le(out, 0x0000FF00u);
        put32le(out, 0x000000FFu);
        put32le(out, 0xFF000000u);
        put32le(out, 0x73524742u); // LCS_sRGB
        out.append(36 + 12, '\0'); // endpoints, gamma
    }
    if (n == 1)
        for (int i = 0; i < 256; ++i) {
            out.append(3, char(i));
            out.append(char(0));
        }
    for (int y = p.height - 1; y >= 0; --y) {
        const auto *s = reinterpret_cast<const uchar *>(px.constData()) + y * stride;
        if (n == 1) {
            out.append(reinterpret_cast<const char *>(s), stride);
        } else {
            for (int x = 0; x < p.width; ++x, s += n) {
                out.append(char(s[2]));
                out.append(char(s[1]));
                out.append(char(s[0]));
                if (n == 4)
                    out.append(char(s[3]));
            }
        }
        out.append(padded - stride, '\0');
    }
    return out;
}

// --- tiff (little-endian, one uncompressed strip, chunky, 8 bits per sample) -----------

std::optional<QByteArray> tiff(const Pixels &p)
{
    const int n = p.bytesPerPixel();
    const quint64 dataSize = quint64(p.data.size());
    if (dataSize > 0xFFFF0000ull)
        return std::nullopt;
    QByteArray out;
    out.reserve(p.data.size() + 256);
    out.append("II", 2);
    put16le(out, 42);
    const quint32 ifdAt = quint32((8 + dataSize + 1) & ~quint64(1));
    put32le(out, ifdAt);
    out += p.data;
    if (out.size() & 1)
        out.append('\0');

    struct Entry {
        quint16 tag, type;
        quint32 count, value;
    };
    enum { Short = 3, Long = 4 };
    const bool alpha = p.hasAlpha();
    const int entryCount = alpha ? 11 : 10;
    const quint32 bitsAt = ifdAt + 2 + quint32(entryCount) * 12 + 4; // the BitsPerSample array, when it does not fit
    QList<Entry> entries{
        {256, Long, 1, quint32(p.width)},
        {257, Long, 1, quint32(p.height)},
        {258, Short, quint32(n), n == 1 ? 8u : n == 2 ? (8u | 8u << 16) : bitsAt},
        {259, Short, 1, 1},                // no compression
        {262, Short, 1, p.isGray() ? 1u : 2u}, // BlackIsZero / RGB
        {273, Long, 1, 8},                 // the strip
        {277, Short, 1, quint32(n)},
        {278, Long, 1, quint32(p.height)},
        {279, Long, 1, quint32(dataSize)},
        {284, Short, 1, 1},                // chunky
    };
    if (alpha)
        entries.append({338, Short, 1, 2}); // unassociated alpha: the colour is not premultiplied (IX§6)
    put16le(out, quint16(entries.size()));
    for (const Entry &e : entries) {
        put16le(out, e.tag);
        put16le(out, e.type);
        put32le(out, e.count);
        put32le(out, e.value);
    }
    put32le(out, 0); // no further directory
    if (n > 2)
        for (int i = 0; i < n; ++i)
            put16le(out, 8);
    return out;
}

// --- sgi (verbatim, one byte per channel, rows bottom-up, one plane per channel) -------

std::optional<QByteArray> sgi(const Pixels &p)
{
    if (p.width > 0xFFFF || p.height > 0xFFFF)
        return std::nullopt;
    // Gray + alpha is written with the gray repeated in three colour channels (IX§4.1).
    const Layout layout = p.kind == Kind::Gray ? Layout::G : p.hasAlpha() ? Layout::RGBA : Layout::RGB;
    const int n = int(layout);
    const QByteArray px = as(p, layout);
    QByteArray out;
    out.reserve(512 + px.size());
    put16be(out, 474);
    out.append(char(0)); // verbatim
    out.append(char(1)); // bytes per channel
    put16be(out, n == 1 ? 2 : 3);
    put16be(out, quint16(p.width));
    put16be(out, quint16(p.height));
    put16be(out, quint16(n));
    put32be(out, 0);
    put32be(out, 255);
    out.append(4 + 80, '\0'); // unused, empty image name
    put32be(out, 0);          // normal colour map
    out.append(404, '\0');
    const qsizetype stride = qsizetype(p.width) * n;
    for (int c = 0; c < n; ++c)
        for (int y = p.height - 1; y >= 0; --y) {
            const char *s = px.constData() + y * stride + c;
            for (int x = 0; x < p.width; ++x, s += n)
                out.append(*s);
        }
    return out;
}

// --- psd (version 1, 8 bit, RGB or Grayscale, a flat raw picture) -----------------------

std::optional<QByteArray> psd(const Pixels &p)
{
    if (p.width > 30000 || p.height > 30000)
        return std::nullopt;
    const int n = p.bytesPerPixel();
    QByteArray out;
    out.reserve(40 + p.data.size());
    out.append("8BPS", 4);
    put16be(out, 1);
    out.append(6, '\0');
    put16be(out, quint16(n));
    put32be(out, quint32(p.height));
    put32be(out, quint32(p.width));
    put16be(out, 8);
    put16be(out, p.isGray() ? 1 : 3); // Grayscale / RGB
    put32be(out, 0);                  // colour mode data
    put32be(out, 0);                  // image resources
    put32be(out, 0);                  // layers and masks
    put16be(out, 0);                  // raw
    const qsizetype count = qsizetype(p.width) * p.height;
    for (int c = 0; c < n; ++c) {
        const char *s = p.data.constData() + c;
        for (qsizetype i = 0; i < count; ++i, s += n)
            out.append(*s);
    }
    return out;
}

// --- jpg (baseline JFIF, quality 98, 4:4:4, gray as one component; alpha dropped) ------

std::optional<QByteArray> jpeg(const Pixels &p)
{
    if (p.width > 0xFFFF || p.height > 0xFFFF)
        return std::nullopt;
    const Layout layout = p.isGray() ? Layout::G : Layout::RGB;
    const int n = int(layout);
    const QByteArray px = as(p, layout);
    QImage img(p.width, p.height, n == 1 ? QImage::Format_Grayscale8 : QImage::Format_RGB888);
    if (img.isNull())
        return std::nullopt;
    const qsizetype stride = qsizetype(p.width) * n;
    for (int y = 0; y < p.height; ++y)
        std::memcpy(img.scanLine(y), px.constData() + y * stride, size_t(stride));
    img.setDotsPerMeterX(2835); // 72 dpi
    img.setDotsPerMeterY(2835);
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "jpeg");
    writer.setQuality(kJpegQuality); // Qt's writer does not subsample chroma at this quality
    if (!writer.write(img))
        return std::nullopt;
    return buffer.data();
}

// --- xpm (XPM3, two characters per pixel, at most 256 colours, `None`) ------------------

struct Counted {
    quint32 rgb = 0;
    quint32 count = 0;
};

// Median cut: `colours` (distinct) into at most `limit` groups; `colours` is
// reordered, the result gives each group as [begin, end).
std::vector<std::pair<int, int>> medianCut(std::vector<Counted> &colours, int limit)
{
    struct Box {
        int begin, end, channel, extent;
    };
    auto measure = [&](int begin, int end) {
        Box b{begin, end, 0, 0};
        for (int c = 0; c < 3; ++c) {
            int lo = 255, hi = 0;
            for (int i = begin; i < end; ++i) {
                const int v = (colours[size_t(i)].rgb >> (16 - 8 * c)) & 0xFF;
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            if (hi - lo > b.extent) {
                b.extent = hi - lo;
                b.channel = c;
            }
        }
        return b;
    };
    std::vector<Box> boxes{measure(0, int(colours.size()))};
    while (int(boxes.size()) < limit) {
        int pick = -1;
        for (int i = 0; i < int(boxes.size()); ++i)
            if (boxes[size_t(i)].end - boxes[size_t(i)].begin > 1 && (pick < 0 || boxes[size_t(i)].extent > boxes[size_t(pick)].extent))
                pick = i;
        if (pick < 0)
            break;
        const Box b = boxes[size_t(pick)];
        const int shift = 16 - 8 * b.channel;
        std::sort(colours.begin() + b.begin, colours.begin() + b.end, [shift](const Counted &x, const Counted &y) {
            const quint32 vx = (x.rgb >> shift) & 0xFF, vy = (y.rgb >> shift) & 0xFF;
            return vx != vy ? vx < vy : x.rgb < y.rgb;
        });
        quint64 total = 0;
        for (int i = b.begin; i < b.end; ++i)
            total += colours[size_t(i)].count;
        quint64 seen = 0;
        int cut = b.begin + 1;
        for (int i = b.begin; i < b.end - 1; ++i) {
            seen += colours[size_t(i)].count;
            cut = i + 1;
            if (seen * 2 >= total)
                break;
        }
        boxes[size_t(pick)] = measure(b.begin, cut);
        boxes.push_back(measure(cut, b.end));
    }
    std::vector<std::pair<int, int>> out;
    for (const Box &b : boxes)
        out.emplace_back(b.begin, b.end);
    return out;
}

std::optional<QByteArray> xpm(const Pixels &p)
{
    const QByteArray px = as(p, Layout::RGBA);
    const qsizetype count = qsizetype(p.width) * p.height;
    const auto *s = reinterpret_cast<const uchar *>(px.constData());
    // Alpha is thresholded: transparent pixels share one `None` entry.
    const bool alpha = p.hasAlpha();
    bool anyNone = false;
    QHash<quint32, quint32> histogram;
    for (qsizetype i = 0; i < count; ++i) {
        const uchar *q = s + i * 4;
        if (alpha && q[3] < kXpmAlphaThreshold) {
            anyNone = true;
            continue;
        }
        ++histogram[quint32(q[0]) << 16 | quint32(q[1]) << 8 | q[2]];
    }
    std::vector<Counted> colours;
    colours.reserve(size_t(histogram.size()));
    for (auto it = histogram.cbegin(); it != histogram.cend(); ++it)
        colours.push_back({it.key(), it.value()});
    std::sort(colours.begin(), colours.end(), [](const Counted &a, const Counted &b) { return a.rgb < b.rgb; });

    const int limit = kXpmMaxColours - (anyNone ? 1 : 0);
    QList<quint32> palette;
    QHash<quint32, int> indexOf;
    if (int(colours.size()) <= limit) {
        for (const Counted &c : colours) {
            indexOf.insert(c.rgb, int(palette.size()));
            palette.append(c.rgb);
        }
    } else {
        const auto groups = medianCut(colours, limit);
        for (const auto &[begin, end] : groups) {
            quint64 sum[3] = {0, 0, 0}, n = 0;
            for (int i = begin; i < end; ++i) {
                const Counted &c = colours[size_t(i)];
                sum[0] += quint64((c.rgb >> 16) & 0xFF) * c.count;
                sum[1] += quint64((c.rgb >> 8) & 0xFF) * c.count;
                sum[2] += quint64(c.rgb & 0xFF) * c.count;
                n += c.count;
                indexOf.insert(c.rgb, int(palette.size()));
            }
            palette.append(quint32((sum[0] + n / 2) / n) << 16 | quint32((sum[1] + n / 2) / n) << 8 | quint32((sum[2] + n / 2) / n));
        }
    }
    const int noneIndex = anyNone ? int(palette.size()) : -1;
    const int entries = int(palette.size()) + (anyNone ? 1 : 0);

    // Key characters: printable ASCII without the quote and the backslash.
    static const QByteArray keys = [] {
        QByteArray k;
        for (char c = ' '; c <= '~'; ++c)
            if (c != '"' && c != '\\')
                k.append(c);
        return k;
    }();
    auto key = [](int index, char out[2]) {
        out[0] = keys[index % keys.size()];
        out[1] = keys[index / keys.size()];
    };

    QByteArray out;
    out.reserve(count * 2 + qsizetype(p.height) * 4 + entries * 16 + 128);
    out += "/* XPM */\nstatic char *[] = {\n/* columns rows colors chars-per-pixel */\n";
    out += '"' + QByteArray::number(p.width) + ' ' + QByteArray::number(p.height) + ' ' + QByteArray::number(entries) + " 2\",\n";
    char k[2];
    for (int i = 0; i < int(palette.size()); ++i) {
        key(i, k);
        out += '"';
        out.append(k, 2);
        out += " c #" + QByteArray::number(palette[i] | 0x1000000u, 16).mid(1).toUpper() + "\",\n";
    }
    if (anyNone) {
        key(noneIndex, k);
        out += '"';
        out.append(k, 2);
        out += " c None\",\n";
    }
    out += "/* pixels */\n";
    for (int y = 0; y < p.height; ++y) {
        out += '"';
        const uchar *q = s + qsizetype(y) * p.width * 4;
        for (int x = 0; x < p.width; ++x, q += 4) {
            const bool none = alpha && q[3] < kXpmAlphaThreshold;
            key(none ? noneIndex : indexOf.value(quint32(q[0]) << 16 | quint32(q[1]) << 8 | q[2]), k);
            out.append(k, 2);
        }
        out += y + 1 < p.height ? "\",\n" : "\"\n";
    }
    out += "};\n";
    return out;
}

// --- hdr (IX§4.3: the Radiance header, then the four stored bytes per pixel, flat) ------

std::optional<QByteArray> hdr(const Pixels &p)
{
    if (p.bytesPerPixel() != 4)
        return std::nullopt; // RGB, gray, gray + alpha: the export fails
    QByteArray out = "#?RGBE\nFORMAT=32-bit_rle_rgbe\n\n-Y " + QByteArray::number(p.height) + " +X " + QByteArray::number(p.width) + '\n';
    out += p.data;
    return out;
}

} // namespace

std::optional<QByteArray> encode(const Pixels &p, Format format)
{
    if (!p.isValid())
        return std::nullopt;
    switch (format) {
    case Format::Png: return png(p);
    case Format::Tga: return tga(p);
    case Format::Bmp: return bmp(p);
    case Format::Tiff: return tiff(p);
    case Format::Sgi: return sgi(p);
    case Format::Psd: return psd(p);
    case Format::Jpeg: return jpeg(p);
    case Format::Xpm: return xpm(p);
    case Format::Hdr: return hdr(p);
    }
    return std::nullopt;
}

} // namespace obc::render::imgexport
