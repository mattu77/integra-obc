#include "LiveChannels.h"

#include <QtEndian>

#include <cmath>
#include <cstring>

namespace obc::codec {

namespace {

const MediaKindInfo kKinds[] = {
    {MediaKind::Live, 0x1100, 32, "LIVE", "LIVE"},
    {MediaKind::Clip, 0x1200, 32, "CLIP", "CLIP"},
    {MediaKind::Gfx, 0x1800, 32, "GFX", "GFX"},
    {MediaKind::Super, 0x18FF, 16, "SUPERCHANNEL", "SUPERCHANNEL"},
    {MediaKind::Image, 0x18D0, 32, "IMAGECHANNEL", "IMAGECHANNEL"},
    {MediaKind::Aux, 0x18E0, 4, "AUX", "AUX"},
};

float f32(const Element *e, float fb)
{
    if (!e)
        return fb;
    const QByteArray p = e->payload();
    if (p.size() < 4)
        return fb;
    float f = 0;
    std::memcpy(&f, p.constData(), 4);
    return f;
}

quint32 u32(const Element *e, quint32 fb)
{
    if (!e)
        return fb;
    const QByteArray p = e->payload();
    return p.size() >= 4 ? qFromLittleEndian<quint32>(p.constData()) : fb;
}

quint8 u8(const Element *e, quint8 fb)
{
    if (!e)
        return fb;
    const QByteArray p = e->payload();
    return p.isEmpty() ? fb : quint8(p[0]);
}

double f64(const Element *e, double fb)
{
    if (!e)
        return fb;
    const QByteArray p = e->payload();
    if (p.size() < 8)
        return fb;
    double d = 0;
    std::memcpy(&d, p.constData(), 8);
    return d;
}

QByteArray f64Bytes(double d)
{
    QByteArray b(8, '\0');
    std::memcpy(b.data(), &d, 8);
    return b;
}

QByteArray u32Le(quint32 v)
{
    QByteArray b(4, '\0');
    qToLittleEndian<quint32>(v, b.data());
    return b;
}

QByteArray strBytes(const QString &s)
{
    const QByteArray u = s.toUtf8();
    QByteArray b(2, '\0');
    qToLittleEndian<quint16>(quint16(u.size()), b.data());
    return b + u;
}

QString str(const Element *e)
{
    if (!e)
        return {};
    const QByteArray p = e->payload();
    if (p.size() < 2)
        return {};
    const int n = qFromLittleEndian<quint16>(p.constData());
    return QString::fromUtf8(p.mid(2, n));
}

} // namespace

const MediaKindInfo &mediaKindInfo(MediaKind k)
{
    return kKinds[int(k)];
}

const MediaKindInfo *mediaKindOfRecord(quint16 recordId)
{
    for (const MediaKindInfo &k : kKinds)
        if (k.record == recordId)
            return &k;
    return nullptr;
}

const Element *mediaChannelList(const Element *doc)
{
    return doc ? doc->path({0x06B0, 0x06B0, 0x06E4, 0x1000, 0x1004}) : nullptr;
}

Element *mediaChannelList(Element *doc)
{
    return doc ? doc->path({0x06B0, 0x06B0, 0x06E4, 0x1000, 0x1004}) : nullptr;
}

const Element *mediaChannelRecord(const Element *doc, MediaKind kind, int n)
{
    const Element *list = mediaChannelList(doc);
    if (!list || n < 1)
        return nullptr;
    const quint16 id = mediaKindInfo(kind).record;
    int i = 0;
    for (const Element &w : list->children) {
        if (w.id != 0x1009)
            continue;
        const Element *r = w.child(id);
        if (r && ++i == n)
            return r;
    }
    return nullptr;
}

Element *mediaChannelRecord(Element *doc, MediaKind kind, int n)
{
    return const_cast<Element *>(mediaChannelRecord(static_cast<const Element *>(doc), kind, n));
}

int pictureOf(MediaKind kind, int channel)
{
    if (channel < 1 || channel > 32)
        return 0;
    switch (kind) {
    case MediaKind::Live:
        return channel;
    case MediaKind::Clip:
        return ClipPictureBase + channel;
    case MediaKind::Gfx:
        return GfxPictureBase + channel;
    case MediaKind::Image:
        return ImagePictureBase + channel;
    default:
        return 0;
    }
}

MediaKind pictureKind(int picture)
{
    return picture > ImagePictureBase ? MediaKind::Image
           : picture > GfxPictureBase ? MediaKind::Gfx
           : picture > ClipPictureBase ? MediaKind::Clip
                                       : MediaKind::Live;
}

int pictureChannel(int picture)
{
    return picture > ImagePictureBase ? picture - ImagePictureBase
           : picture > GfxPictureBase ? picture - GfxPictureBase
           : picture > ClipPictureBase ? picture - ClipPictureBase
                                       : picture;
}

ClipBlock decodeClipBlock(const Element *r)
{
    ClipBlock b;
    if (!r)
        return b;
    b.autorun = u8(r->child(0x1201), 0) != 0;
    b.name = str(r->child(0x1202));
    b.in = f64(r->child(0x1203), 0);
    b.out = f64(r->child(0x1204), 0);
    b.flag1205 = u8(r->child(0x1205), 1);
    b.upscaleLuma = u8(r->child(0x1207), 0) != 0;
    b.speed = f64(r->child(0x1208), 1);
    b.u1209 = u8(r->child(0x1209), 0);
    b.loopIn = f64(r->child(0x120A), 0);
    b.loopOut = f64(r->child(0x120B), ClipUnsetLoopOut);
    b.loopCount = u32(r->child(0x120C), 0);
    b.repeatMode = u32(r->child(0x120D), 0);
    return b;
}

LiveChannelSettings decodeLiveRecord(const Element *r, int channel, MediaKind kind)
{
    LiveChannelSettings s;
    s.kind = kind;
    s.channel = channel;
    const bool clip = kind == MediaKind::Clip;
    const bool gfx = kind == MediaKind::Gfx;
    const bool image = kind == MediaKind::Image; // IC§2: IMAGECHANNEL<n>, priority 112 + n, ALPHA_BLEND
    s.name = (image ? QStringLiteral("IMAGECHANNEL%1") : gfx ? QStringLiteral("GFX%1") : clip ? QStringLiteral("Clip%1") : QStringLiteral("Live%1"))
                 .arg(channel);
    s.priority = image ? ImageDefaultPriorityBase + channel : gfx ? GfxPictureBase + channel : clip ? ClipPictureBase + channel : channel;
    s.keepAspect = gfx; // GFX§1.5: KEEP_ASPECT 1 by default
    s.colorBlend = s.keyBlend = gfx ? 2 : 1;
    if (!r)
        return s;
    if (image)
        s.image = str(r->child(0x18D1)); // IC§3: absent = no image
    if (clip)
        s.clip = decodeClipBlock(r);
    s.animation = r->child(0x0223);
    auto f = [r](quint16 id, float fb) { return f32(r->child(id), fb); };
    s.target = u32(r->child(0x1102), TargetInactive);
    s.active = u8(r->child(0x113B), 1) != 0;
    if (const Element *n = r->child(0x113A))
        s.name = str(n);
    s.priority = qint32(u32(r->child(0x110C), quint32(s.priority)));
    s.posX = f(0x1103, 0);
    s.posY = f(0x1104, 0);
    s.centerX = f(0x1153, 0);
    s.centerY = f(0x1154, 0);
    s.sizeX = f(0x1105, 100);
    s.sizeY = f(0x1106, 100);
    for (int i = 0; i < 4; ++i)
        s.crop[size_t(i)] = f(quint16(0x1107 + i), 0);
    s.contentPos = {f(0x1157, 50), f(0x1158, 50)};
    s.contentCenter = {f(0x115B, 50), f(0x115C, 50)};
    s.contentSize = {f(0x1159, 100), f(0x115A, 100)};
    for (int i = 0; i < 4; ++i)
        s.contentCrop[size_t(i)] = f(quint16(0x115D + i), 0);
    s.zoomMode = u32(r->child(0x1162), 1);
    if (const Element *b = r->path({0x1161, 0x2006, 0x2008, 0x0005})) {
        const QByteArray bytes = b->hasBlob ? b->blob : b->payload();
        if (bytes.size() >= 16)
            for (int i = 0; i < 4; ++i)
                std::memcpy(&s.border[size_t(i)], bytes.constData() + 4 * i, 4);
    }
    s.alpha = f(0x110B, 100);
    s.keepAspect = u8(r->child(0x113C), gfx ? 1 : 0) != 0;
    s.format = u32(r->child(0x110D), 0);
    s.forceKey = u8(r->child(0x1139), 0) != 0;
    s.controlledAnimation = u8(r->child(0x1138), 0) != 0;
    for (const Element &e : r->children) {
        if (e.id != 0x0007)
            continue;
        const QByteArray k = e.payload();
        const quint32 key = k.size() == 4 ? qFromLittleEndian<quint32>(k.constData()) : 0;
        if (key == 0x00010005)
            s.colorBlend = u32(e.child(0x0410), s.colorBlend);
        else if (key == 0x00010006)
            s.keyBlend = u32(e.child(0x0410), s.keyBlend);
    }
    return s;
}

GfxBlock decodeGfxBlock(const Element *r)
{
    GfxBlock b;
    if (!r)
        return b;
    if (const Element *ref = r->path({0x1801, 0x0004})) {
        b.hasScene = true;
        b.sceneRef = u32(ref, 0);
    }
    b.camera = qint32(u32(r->child(0x1804), 0));
    b.width = u32(r->child(0x1802), 0);
    b.height = u32(r->child(0x1803), 0);
    b.lensDistortion = u8(r->child(0x1805), 0) != 0;
    b.cubeMap = u8(r->child(0x1806), 0) != 0;
    b.cubeResolution = u32(r->child(0x1807), 2048);
    if (const Element *f = r->child(0x1808))
        b.cubeFaces = str(f);
    for (const Element &e : r->children) {
        if (e.id != 0x0007)
            continue;
        const QByteArray k = e.payload();
        const quint32 key = k.size() == 4 ? qFromLittleEndian<quint32>(k.constData()) : 0;
        if (key == 0x00000001)
            b.requestedFormat = str(e.child(0x0410));
        else if (key == 0x00030000)
            b.winmask = u8(e.child(0x0410), 1) != 0;
    }
    return b;
}

QString gfxImageName(int channel)
{
    return QStringLiteral("BUILT_IN*IMAGE*GFX%1").arg(channel);
}

QList<LiveChannelSettings> decodeLiveChannels(const Element *doc)
{
    QList<LiveChannelSettings> out;
    out.reserve(32);
    for (int n = 1; n <= 32; ++n)
        out.append(decodeLiveRecord(mediaChannelRecord(doc, MediaKind::Live, n), n));
    return out;
}

QList<LiveChannelSettings> decodeMediaChannels(const Element *doc)
{
    QList<LiveChannelSettings> out = decodeLiveChannels(doc);
    for (int n = 1; n <= 32; ++n)
        out.append(decodeLiveRecord(mediaChannelRecord(doc, MediaKind::Clip, n), n, MediaKind::Clip));
    for (int n = 1; n <= 32; ++n)
        out.append(decodeLiveRecord(mediaChannelRecord(doc, MediaKind::Gfx, n), n, MediaKind::Gfx));
    for (int n = 1; n <= 32; ++n)
        out.append(decodeLiveRecord(mediaChannelRecord(doc, MediaKind::Image, n), n, MediaKind::Image));
    return out;
}

namespace {

int channelOfImageName(QStringView name, QStringView prefix)
{
    QStringView t = name.trimmed();
    if (t.size() >= 2 && t.front() == u'"' && t.back() == u'"')
        t = t.mid(1, t.size() - 2);
    if (t.startsWith(u"BUILT_IN*IMAGE*"))
        t = t.mid(15);
    if (!t.startsWith(prefix))
        return 0;
    const QStringView num = t.mid(prefix.size());
    bool ok = false;
    const int n = num.toInt(&ok);
    return ok && n >= 1 && n <= 32 && !num.startsWith(u'+') && !num.startsWith(u'0') ? n : 0;
}

} // namespace

int clipChannelOfImageName(QStringView name)
{
    return channelOfImageName(name, u"CLIP");
}

int gfxChannelOfImageName(QStringView name)
{
    return channelOfImageName(name, u"GFX");
}

int imageChannelOfImageName(QStringView name)
{
    return channelOfImageName(name, u"IMAGECHANNEL");
}

// --- scene video globals and image zones (GMA§3.1) ------------------------------------------

const Element *mediaHeader(const Element *doc)
{
    return doc ? doc->path({0x06B0, 0x06B0, 0x06E4, 0x1000}) : nullptr;
}

Element *mediaHeader(Element *doc)
{
    return doc ? doc->path({0x06B0, 0x06B0, 0x06E4, 0x1000}) : nullptr;
}

const Element *legacyVideoBlock(const Element *doc)
{
    return doc ? doc->path({0x06B0, 0x06B0, 0x06AD, 0x07E0}) : nullptr;
}

Element *legacyVideoBlock(Element *doc)
{
    return doc ? doc->path({0x06B0, 0x06B0, 0x06AD, 0x07E0}) : nullptr;
}

int legacyLiveEntry(int live)
{
    if (live < 1 || live > 32)
        return -1;
    return live <= 2 ? live - 1 : live + 1;
}

SceneVideoGlobals decodeSceneVideoGlobals(const Element *doc)
{
    SceneVideoGlobals g;
    const Element *h = mediaHeader(doc);
    if (!h)
        return g;
    g.backgroundTarget = qint32(u32(h->child(0x1001), 1));
    g.foregroundTarget = qint32(u32(h->child(0x1002), 1));
    g.foregroundPriority = qint32(u32(h->child(0x1003), 300));
    g.vbiChannel = qint32(u32(h->child(0x1005), 0));
    if (const Element *k = h->child(0x100A))
        g.vbiKind = str(k);
    g.showDveChannels = u8(h->child(0x1007), 1) != 0;
    g.gfxOut = qint32(u32(h->child(0x1008), 0xFFFFFFFF));
    return g;
}

quint16 imageZoneSlot(ImageZone z)
{
    static const quint16 ids[] = {0x0697, 0x069A, 0x6606, 0x06FE};
    return ids[int(z)];
}

quint16 imageZoneBit(ImageZone z)
{
    static const quint16 bits[] = {0x0040, 0x0020, 0x1000, 0x0800};
    return bits[int(z)];
}

SceneImageZone decodeImageZone(const Element *doc, ImageZone z)
{
    SceneImageZone out;
    if (!doc)
        return out;
    if (const Element *f = doc->path({0x06B0, 0x06B0, 0x0691})) {
        const QByteArray p = f->payload();
        const quint16 flags = p.size() >= 2 ? qFromLittleEndian<quint16>(p.constData()) : 0;
        out.active = (flags & imageZoneBit(z)) != 0;
    }
    const Element *t = doc->path({imageZoneSlot(z), 0x0770});
    if (!t)
        return out;
    out.stereoMode = u32(t->child(0x078A), 0);
    if (const Element *holder = t->child(0x078B)) {
        out.hasImage = true;
        if (const Element *r = holder->child(0x0004)) {
            out.hasRef = true;
            out.imageRef = u32(r, 0);
        } else if (const Element *n = holder->child(0x0778)) {
            out.builtIn = str(n);
            out.picture = mediaPictureOfImageName(out.builtIn);
            out.gfx = gfxChannelOfImageName(out.builtIn);
        }
    }
    return out;
}

int mediaPictureOfImageName(QStringView name)
{
    if (const int n = liveChannelOfImageName(name))
        return n;
    if (const int n = clipChannelOfImageName(name))
        return ClipPictureBase + n;
    if (const int n = gfxChannelOfImageName(name))
        return GfxPictureBase + n;
    if (const int n = imageChannelOfImageName(name))
        return ImagePictureBase + n;
    return 0;
}

QString mediaShortName(int picture)
{
    if (picture > ImagePictureBase)
        return QStringLiteral("IMAGECHANNEL%1").arg(picture - ImagePictureBase);
    if (picture > GfxPictureBase)
        return QStringLiteral("GFX%1").arg(picture - GfxPictureBase);
    return picture > ClipPictureBase ? QStringLiteral("CLIP%1").arg(picture - ClipPictureBase) : QStringLiteral("LIVE%1").arg(picture);
}

QString mediaImageName(int picture)
{
    return QStringLiteral("BUILT_IN*IMAGE*") + mediaShortName(picture);
}

int liveChannelOfImageName(QStringView name)
{
    QStringView t = name.trimmed();
    if (t.size() >= 2 && t.front() == u'"' && t.back() == u'"')
        t = t.mid(1, t.size() - 2);
    if (t.startsWith(u"BUILT_IN*IMAGE*"))
        t = t.mid(15);
    if (!t.startsWith(u"LIVE"))
        return 0;
    bool ok = false;
    const int n = t.mid(4).toInt(&ok);
    return ok && n >= 1 && n <= 32 && !t.mid(4).startsWith(u'+') && !t.mid(4).startsWith(u'0') ? n : 0;
}

QString liveImageName(int channel)
{
    return QStringLiteral("BUILT_IN*IMAGE*LIVE%1").arg(channel);
}

QString mediaAssetSlotName(const Element *v)
{
    if (!v)
        return {};
    const Element *h = v->child(0x0006);
    if (!h)
        return {};
    const QByteArray p = h->payload();
    if (p.size() != 6 || qFromLittleEndian<quint32>(p.constData() + 2) != MediaAssetSlotClass)
        return {};
    const Element *t = v->child(0x0770);
    if (!t)
        return {};
    for (const Element &e : t->children) {
        if (e.id != 0x0007)
            continue;
        const QByteArray k = e.payload();
        if (k.size() == 4 && qFromLittleEndian<quint32>(k.constData()) == 1)
            return str(e.child(0x0410));
    }
    return {};
}

// --- stage clip keys (CL§4) ---------------------------------------------------------------

double ClipKey::naturalLength() const
{
    if (loopCount < 0 && loopValid())
        return ClipKeyUnsetLoopOut;
    if (!loopValid() || loopCount == 0)
        return end - start;
    // Before the loop + (count + 1) loop parts + after it, summed in this order: the engine's
    // saved lengths to the bit (CL§4.4 [V]: 2.4, 2.8000000000000003, 2.2 of obc_cl_d/e/h).
    const double li = effectiveLoopIn(), lo = effectiveLoopOut();
    return (li - start) + (double(loopCount + 1) * (lo - li) + (end - lo));
}

ClipKey decodeClipKey(const Element *k)
{
    ClipKey c;
    if (!k)
        return c;
    c.name = str(k->child(0x05BF));
    c.time = f64(k->child(0x05C6), 0);
    c.clip = str(k->child(0x05CB));
    c.start = f64(k->child(0x05CC), 0);
    c.end = f64(k->child(0x05CD), 3);
    c.length = f64(k->child(0x05CE), c.end - c.start);
    c.u05CF = u32(k->child(0x05CF), c.clip.isEmpty() ? 3 : 1);
    c.beforeBlack = u8(k->child(0x05DD), 0) != 0;
    c.afterBlack = u8(k->child(0x05DE), 1) != 0;
    c.u05DF = u8(k->child(0x05DF), 0);
    c.loopIn = f64(k->child(0x05F1), c.start);
    c.loopOut = f64(k->child(0x05F2), ClipKeyUnsetLoopOut);
    c.loopCount = qint32(u32(k->child(0x05F3), 0));
    c.lock = u8(k->child(0x05F4), 0) != 0;
    return c;
}

void writeClipKey(Element *k, const ClipKey &c)
{
    // CL§4.4: the file order; unknown children (none known) are dropped.
    k->children.clear();
    k->parts.clear();
    k->appendChild(Element::leaf(0x05BF, strBytes(c.name)));
    k->appendChild(Element::leaf(0x05C6, f64Bytes(c.time)));
    k->appendChild(Element::leaf(0x05CB, strBytes(c.clip)));
    k->appendChild(Element::leaf(0x05CC, f64Bytes(c.start)));
    k->appendChild(Element::leaf(0x05CD, f64Bytes(c.end)));
    k->appendChild(Element::leaf(0x05CE, f64Bytes(c.length)));
    k->appendChild(Element::leaf(0x05CF, u32Le(c.u05CF)));
    k->appendChild(Element::leaf(0x05DD, QByteArray(1, char(c.beforeBlack))));
    k->appendChild(Element::leaf(0x05DE, QByteArray(1, char(c.afterBlack))));
    k->appendChild(Element::leaf(0x05DF, QByteArray(1, char(c.u05DF))));
    k->appendChild(Element::leaf(0x05F1, f64Bytes(c.loopIn)));
    k->appendChild(Element::leaf(0x05F2, f64Bytes(c.loopOut)));
    k->appendChild(Element::leaf(0x05F3, u32Le(quint32(c.loopCount))));
    k->appendChild(Element::leaf(0x05F4, QByteArray(1, char(c.lock))));
}

Element newClipKeyElement(const ClipKey &c)
{
    Element k(0x05C9);
    writeClipKey(&k, c);
    return k;
}

QList<ClipKeyChannel> decodeClipKeyChannels(const Element *list)
{
    QList<ClipKeyChannel> out;
    if (!list)
        return out;
    for (const Element &ch : list->children) {
        if (ch.id != 0x02A0 || u32(&ch, 0) != ClipChannelClass)
            continue;
        ClipKeyChannel c;
        c.director = str(ch.child(0x02C0));
        if (const Element *body = ch.child(0x02BF))
            if (const Element *keys = body->child(0x02AE))
                for (const Element &k : keys->children)
                    if (k.id == 0x05C9)
                        c.keys.append(decodeClipKey(&k));
        out.append(c);
    }
    return out;
}

double clipKeyClipTime(const ClipKey &k, double u)
{
    if (u < 0)
        u = 0;
    const double natural = k.naturalLength();
    // A locked key longer than its portion plays the portion again (CL§4.3).
    if (k.lock && natural > 0 && natural < ClipKeyUnsetLoopOut * 0.5 && u >= natural)
        u = std::fmod(u, natural);
    const double li = k.effectiveLoopIn(), lo = k.effectiveLoopOut();
    const double first = lo - k.start;
    if (!k.loopValid() || u < first)
        return std::min(k.start + u, std::max(k.start, k.end));
    double rest = u - first;
    const double loop = lo - li;
    if (loop > 0 && k.loopCount != 0) {
        if (k.loopCount < 0 || rest < double(k.loopCount) * loop)
            return li + std::fmod(rest, loop);
        rest -= double(k.loopCount) * loop;
    }
    return std::min(lo + rest, std::max(lo, k.end));
}

ClipKeyFrame clipKeyFrameAt(const QList<ClipKey> &keys, double t)
{
    ClipKeyFrame f;
    if (keys.isEmpty())
        return f;
    auto frameOf = [&](int i, double clipTime) {
        ClipKeyFrame r;
        r.kind = keys[i].clip.isEmpty() ? ClipKeyFrame::Black : ClipKeyFrame::Frame;
        r.key = i;
        r.clip = keys[i].clip;
        r.clipTime = clipTime;
        return r;
    };
    auto black = [] {
        ClipKeyFrame r;
        r.kind = ClipKeyFrame::Black;
        return r;
    };
    // The last frame of a key's portion (its END, or the loop's end for an endless loop).
    auto lastOf = [&](int i) { return std::max(keys[i].start, keys[i].end - 1e-6); };
    for (int i = 0; i < keys.size(); ++i) {
        const ClipKey &k = keys[i];
        const double end = k.time + k.duration();
        if (t < k.time) {
            if (i == 0)
                return k.beforeBlack ? black() : frameOf(0, k.start);
            // A gap between key i−1 and key i: the Black Rules (CL§4.3).
            if (!k.beforeBlack)
                return frameOf(i, k.start);
            if (!keys[i - 1].afterBlack)
                return frameOf(i - 1, lastOf(i - 1));
            return black();
        }
        if (t < end && (i + 1 >= keys.size() || t < keys[i + 1].time))
            return frameOf(i, clipKeyClipTime(k, t - k.time));
    }
    const int last = int(keys.size()) - 1;
    const double lastEnd = keys[last].time + keys[last].duration();
    if (t >= lastEnd)
        return keys[last].afterBlack ? black() : frameOf(last, lastOf(last));
    return frameOf(last, clipKeyClipTime(keys[last], t - keys[last].time));
}

qint32 engineSavedLoopCount(const ClipKey &k, double fps)
{
    // [I] CL§4.4: the end time snapped to output frames, the length taken from the f32 key
    // time, the count recomputed with truncation.
    if (k.loopCount <= 0 || !k.loopValid())
        return k.loopCount;
    const double loop = k.effectiveLoopOut() - k.effectiveLoopIn();
    if (loop <= 0)
        return k.loopCount;
    const double t = double(float(k.time));
    const double timeEnd = std::round((t + k.duration()) * fps) / fps;
    const double length = timeEnd - t;
    return qint32(std::floor((length - (k.end - k.start)) / loop));
}

} // namespace obc::codec
