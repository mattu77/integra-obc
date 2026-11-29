// Live video inputs as scenes use them (specs/render/live-inputs.md LI§1–6):
// the 32 channel objects `#S*VIDEO*VIDEOIN*<n>` backed by the Live records of
// 06E4 (LI§3.4), the scene video globals (LI§2.6), the Media Asset manager
// `#S*MEDIA_ASSETS` (LI§2.5), the channel image objects (LI§2.2), the texture
// assignment of `BUILT_IN*IMAGE*LIVE<n>` (LI§2.1, §3.1, §3.2) and the
// hardware / configuration reads (LI§2.7, §2.8).
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Props.h"
#include "Templates.h"

#include "codec/LiveChannels.h"
#include "render/LiveInputs.h"

#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obc::native {

using namespace el;
using codec::MediaKind;

namespace {

const QStringList &targetNames()
{
    static const QStringList n{QStringLiteral("INACTIVE"), QStringLiteral("DVE"), QStringLiteral("TEXTURE"), QStringLiteral("HYBRID")};
    return n;
}

QString targetName(quint32 t)
{
    return t < 4 ? targetNames()[int(t)] : QStringLiteral("-1");
}

// Field kinds of the channel's property table (LI§2.4).
struct EnumField {
    const char *prop;
    quint16 id;      // record field (u32), or 0 for a key/value entry / block
    quint32 key;     // 0007 key (u32 value), 0: none
    const char *names; // index = stored value ("-": no name)
    const char *def;
};

const EnumField kEnums[] = {
    {"TRACKINGMODE", 0x1168, 0, "DVE_FOLLOWS_OBJECT OBJECT_FOLLOWS_DVE", "DVE_FOLLOWS_OBJECT"},
    {"CONTENT*ZOOM_MODE", 0x1162, 0, "ORIGINAL SCALE_TO_FILL SCALE_TO_FIT_MAX SCALE_TO_FIT_MIN", "SCALE_TO_FILL"},
    {"COLOR_BLEND_MODE", 0, 0x00010005, "DEFAULT ALPHA_BLEND PREMULTIPLIED_ALPHA", "ALPHA_BLEND"},
    {"KEY_BLEND_MODE", 0, 0x00010006, "DEFAULT ALPHA_BLEND PREMULTIPLIED_ALPHA", "ALPHA_BLEND"},
    {"REFLECTION_MODE", 0x1150, 0, "INACTIVE SIMPLE", "INACTIVE"},
    {"SHM_AUX*MODE", 0x1167, 0, "INACTIVE SEND - UNREAL", "INACTIVE"},
    {"SHM_AUX*TEXTURE", 0, 0x00010002, "DEFAULT ORIGINAL", "DEFAULT"},
};

struct FloatField {
    const char *prop;
    quint16 id;
    float def;
};

// Floats stored as they are (no clamp, LI§2.4 [V]).
const FloatField kFloats[] = {
    {"POS_X", 0x1103, 0},
    {"POS_Y", 0x1104, 0},
    {"SIZE_X", 0x1105, 100},
    {"SIZE_Y", 0x1106, 100},
    {"AUDIO_VOLUME", 0x110E, 100},
    {"CONTENT*POS_X", 0x1157, 50},
    {"CONTENT*POS_Y", 0x1158, 50},
    {"CONTENT*CENTER_X", 0x115B, 50},
    {"CONTENT*CENTER_Y", 0x115C, 50},
    {"CONTENT*SIZE_X", 0x1159, 100},
    {"CONTENT*SIZE_Y", 0x115A, 100},
    {"CONTENT*CROP_LEFT", 0x115D, 0},
    {"CONTENT*CROP_RIGHT", 0x115E, 0},
    {"CONTENT*CROP_TOP", 0x115F, 0},
    {"CONTENT*CROP_BOTTOM", 0x1160, 0},
    // The keyer fields of the static field table (LI§2.4, §3.4).
    {"KEYER_U", 0x111D, 0.8f},
    {"KEYER_V", 0x111E, 0.3f},
    {"KEYER_INNER_UV_DIAM", 0x111F, 0.1f},
    {"KEYER_OUTER_UV_DIAM", 0x1120, 0.3f},
    {"KEYER_COLOR_GAIN", 0x1121, 1},
    {"KEYER_COLOR_OFFSET", 0x1122, 0},
    {"KEYER_CYAN_GAIN", 0x1124, 0.8f},
    {"KEYER_MAGENTA_GAIN", 0x1125, 0.3f},
    {"KEYER_YELLOW_GAIN", 0x1126, 0.8f},
    {"KEYER_INNER_SHADOWS", 0x1128, 0.1f},
    {"KEYER_OUTER_SHADOWS", 0x1129, 0.7f},
    {"KEYER_SHADOWS_GAIN", 0x112B, 1},
    {"KEYER_SHADOWS_OFFSET", 0x112C, 0},
    {"KEYER_INNER_HIGHLIGHTS", 0x112F, 0.7f},
    {"KEYER_OUTER_HIGHLIGHTS", 0x112E, 0.2f},
    {"KEYER_HIGHLIGHTS_GAIN", 0x1130, 1},
    {"KEYER_HIGHLIGHTS_OFFSET", 0x1131, 0},
};

struct FlagField {
    const char *prop;
    quint16 id;
    quint32 key;
    quint8 def;
};

const FlagField kFlags[] = {
    {"ACTIVE", 0x113B, 0, 1},
    {"KEEP_ASPECT", 0x113C, 0, 0},
    {"CONTROLLED_ANIMATION", 0x1138, 0, 0},
    {"FORWARD_TRANSFORM*ACTIVE", 0x113D, 0, 0},
    {"BBOX*TRACK*ACTIVE", 0x1163, 0, 0},
    {"ALPHA*TRACK*ACTIVE", 0x1165, 0, 0},
    {"SHM_AUX*UNDISTORTED", 0, 0x00010001, 0},
};

struct ObjectField {
    const char *prop;
    quint16 id;
};

const ObjectField kObjects[] = {
    {"BBOX*TRACK*OBJECT", 0x1164},
    {"ALPHA*TRACK*OBJECT", 0x1166},
    {"FORWARD_TRANSFORM*OBJECT", 0x113E},
};

// Values without a known file field (LI§2.4 [?]): kept in the scene's side
// table under VIDEO*VIDEOIN*<n>*<prop> (NR§3.3: reported as not saved).
const Prop kSideProps[] = {
    {"NDI_AUX*MODE", Prop::Text, "INACTIVE"},
    {"PRIMARY_CC_MASTER_EXPOSURE", Prop::Vec3Short, "0 0 0"},
    {"PRIMARY_CC_MASTER_SATURATION", Prop::Vec3Short, "1 1 1"},
    {"PRIMARY_CC_MASTER_CONTRAST", Prop::Vec3Short, "1 1 1"},
    {"PRIMARY_CC_MASTER_LIFT", Prop::Float, "0"},
    {"PRIMARY_CC_MASTER_GAMMA", Prop::Float, "0"},
    {"PRIMARY_CC_MASTER_GAIN", Prop::Float, "1"},
    {"REFLECTION_OFFSET", Prop::Float, "0"},
    {"REFLECTION_EXTEND", Prop::Float, "300"},
    {"REFLECTION_PERSONSCALE", Prop::Float, "1"},
    {"REFLECTION_KEYSCALE", Prop::Float, "0.5"},
    {"REFLECTION_SINFACTORS", Prop::Vec2Short, "0 1"},
    {"REFLECTION_DAMPING", Prop::Float, "20"},
    {"REFLECTION_BRIGHTNESS", Prop::Float, "1"},
    {"KEYER_EXTERNAL_FOREGROUND_IS_LINEAR", Prop::Bool, "0"},
};

// Run-time values the engine does not save (LI§2.4, §3.4): prefix LIVE_RT* in
// the side table (not reported as unsaved).
const QString kRuntime = QStringLiteral("LIVE_RT*");

Element *ensureLeaf(Element *rec, quint16 id, const QByteArray &payload)
{
    if (Element *e = kid(rec, id))
        return e;
    // Missing in an older record (LI§3.4): inserted before the object trailer.
    const int t = indexOf(rec, 0x2101);
    Element &e = t >= 0 ? rec->insertChild(rec->partOfChild(t), Element::leaf(id, payload)) : rec->appendChild(Element::leaf(id, payload));
    return &e;
}

Element *ensureTable(Element *rec, quint32 key, const QByteArray &payload)
{
    if (Element *v = tableValue(rec, key))
        return v;
    Element entry = Element::leaf(0x0007, u32Bytes(key));
    entry.appendChild(Element::leaf(0x0410, payload));
    const int t = indexOf(rec, 0x2101);
    Element &e = t >= 0 ? rec->insertChild(rec->partOfChild(t), std::move(entry)) : rec->appendChild(std::move(entry));
    return e.child(0x0410);
}

float f32Div100(float v) { return v / 100.f; }

// The engine's float maths of the _SCREEN values (LI§2.4: 7.25 % of 1080 → 78.299995).
float pct(float v, float total) { return f32Div100(v) * total; }

} // namespace

// The record of a Live / Clip picture (Live n, 32 + Clip n) in the scene's own document.
static Element *liveRecord(Scene &s, int picture)
{
    return codec::mediaChannelRecord(s.document(), codec::pictureKind(picture), codec::pictureChannel(picture));
}

// The side key of a picture's TARGET (its `-1` reading).
static QString targetSideKey(int picture)
{
    const MediaKind k = codec::pictureKind(picture);
    return QStringLiteral("VIDEO*%1*%2*TARGET")
        .arg(k == MediaKind::Image ? QStringLiteral("IMAGECHANNEL")
             : k == MediaKind::Clip ? QStringLiteral("CLIPIN")
             : k == MediaKind::Gfx  ? QStringLiteral("GFX")
                                    : QStringLiteral("VIDEOIN"))
        .arg(codec::pictureChannel(picture));
}

void Commands::mediaTextureUser(Scene &s, int picture)
{
    Element *rec = liveRecord(s, picture);
    if (!rec || s.side.contains(targetSideKey(picture)) || getU32(kid(rec, 0x1102)) != codec::TargetInactive)
        return; // DVE, TEXTURE and HYBRID stay as they are [I]
    setU32(ensureLeaf(rec, 0x1102, u32Bytes(0)), codec::TargetTexture);
}

int liveTextureChannel(const Container &k)
{
    return codec::mediaPictureOfImageName(getString(path(&k.get().el, {0x0322, 0x0770, 0x078B, 0x0778})));
}

// --- #S*VIDEO -----------------------------------------------------------------------------

Reply Commands::sceneVideo(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    if (steps.value(0) == QLatin1String("VIDEOIN") || steps.value(0) == QLatin1String("CLIPIN")) {
        const bool clip = steps.value(0) == QLatin1String("CLIPIN");
        if (clip && steps.size() == 2 && steps[1] == QLatin1String("INFO"))
            return clipInfo(s, c); // CL§2.6
        if (clip && steps.size() == 2 && steps[1] == QLatin1String("CONTROL"))
            return fail(why::arguments()); // `#S*VIDEO*CLIPIN*CONTROL SWAP` [V]
        if (steps.size() < 2)
            return fail(why::invalidCommand(v));
        bool okn = false;
        const int n = steps[1].toInt(&okn);
        if (!okn)
            return fail(why::invalidCommand(v));
        if (n < 1 || n > 32)
            return fail(why::outOfRange());
        return liveChannel(s, n, c, first + 2, clip ? MediaKind::Clip : MediaKind::Live);
    }
    if ((prop == QLatin1String("NO_VIDEOIN_CHANNELS") || prop == QLatin1String("NO_CLIPIN_CHANNELS")) && get)
        return ok(QStringLiteral("32"));
    if (prop == QLatin1String("NO_CLIPOUT_CHANNELS") && get)
        return ok(QStringLiteral("1")); // CL§7: clip output (recording) is out of scope
    if (prop == QLatin1String("NO_DVE_TARGETS") && get) {
        // The active entries of the DVE list with Background and Foreground (GMA§2.5 [V]: 2 fresh,
        // 3 with one Live DVE, 1 with Background INACTIVE; LI§2.5: 5 with one of four inactive).
        int n = 0;
        for (const MediaEntry &e : mediaList(s, QStringLiteral("DVE")))
            n += e.active ? 1 : 0;
        return ok(QString::number(n));
    }
    if (std::optional<Reply> r = sceneVideoGlobal(s, prop, c))
        return *r;
    // Legacy per-input scene settings `#S*VIDEO*<n>*MODE|FORMAT` (LI§2.6), not changed.
    if (steps.size() == 2 && get) {
        bool okn = false;
        steps[0].toInt(&okn);
        if (okn && steps[1] == QLatin1String("MODE"))
            return ok(QStringLiteral("PROGRESSIVE"));
        if (okn && steps[1] == QLatin1String("FORMAT"))
            return ok(QStringLiteral("RGB"));
    }
    Q_UNUSED(set);
    return fail(why::invalidCommand(v));
}

QString Commands::liveChannelData(Scene &s, int n, MediaKind kind)
{
    // LI§2.4 DATA: the leading fields and the _SCREEN values; the others as measured [?]. An
    // Image channel (IC§2 [V]): the same layout with the FORMAT word and a trailing `{-1 -1 1}` [?].
    const bool image = kind == MediaKind::Image;
    auto g = [&](const char *p) {
        ParsedCommand q = ParsedCommand::parse(image ? QStringLiteral("%1*IMAGECHANNEL*%2*%3 GET").arg(loc(s.handle)).arg(n).arg(QLatin1String(p))
                                                     : QStringLiteral("%1*VIDEO*VIDEOIN*%2*%3 GET").arg(loc(s.handle)).arg(n).arg(QLatin1String(p)));
        return liveChannel(s, n, q, image ? 3 : 4, kind).payload;
    };
    QStringList f{QString::number(n - 1), g("TARGET"), g("POS_X"), g("POS_Y"), g("SIZE_X"), g("SIZE_Y")};
    for (const char *p : {"CROP_LEFT", "CROP_RIGHT", "CROP_TOP", "CROP_BOTTOM", "ALPHA", "PRIORITY"})
        f << g(p);
    f << QStringLiteral("0") << g("ACTIVE") << QStringLiteral("{}") << QStringLiteral("{}") << QStringLiteral("{}") << QStringLiteral("{}")
      << (image ? (g("FORMAT") == QLatin1String("1") ? QStringLiteral("RGBA") : QStringLiteral("RGB")) : QStringLiteral("RGBA"))
      << g("AUDIO_VOLUME") << g("KEYING_MODE") << QStringLiteral("0") << QStringLiteral("{}");
    f << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("0") << QStringLiteral("1") << QStringLiteral("0") << QStringLiteral("0")
      << QStringLiteral("0") << g("KEEP_ASPECT") << QStringLiteral("0");
    for (const char *p : {"POS_X_SCREEN", "POS_Y_SCREEN", "SIZE_X_SCREEN", "SIZE_Y_SCREEN"})
        f << g(p);
    f << g("CROP_DATA_SCREEN").split(u' ');
    f << QStringLiteral("-1") << QStringLiteral("0") << QStringLiteral("{}") << QStringLiteral("{}") << QStringLiteral("0") << g("CENTER_X")
      << g("CENTER_Y") << g("CENTER_X_SCREEN") << g("CENTER_Y_SCREEN");
    if (image)
        f << QStringLiteral("{-1 -1 1}");
    return f.join(u' ');
}

Reply Commands::liveChannel(Scene &s, int n, ParsedCommand &c, int first, MediaKind kind)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const bool clip = kind == MediaKind::Clip;
    const bool gfx = kind == MediaKind::Gfx; // the common part of a GFX record (gfx-channels.md GFX§2.1)
    const bool image = kind == MediaKind::Image; // the common part of an Image channel record (image-channels.md IC§2)
    const QString token = image ? QStringLiteral("IMAGECHANNEL") : gfx ? QStringLiteral("GFX") : clip ? QStringLiteral("CLIPIN") : QStringLiteral("VIDEOIN");
    const QString defaultName =
        (image ? QStringLiteral("IMAGECHANNEL%1") : gfx ? QStringLiteral("GFX%1") : clip ? QStringLiteral("Clip%1") : QStringLiteral("Live%1")).arg(n);
    Element *rec = codec::mediaChannelRecord(s.document(), kind, n);
    const QString sideKey = QStringLiteral("VIDEO*%1*%2*%3").arg(token).arg(n).arg(prop);
    const QString rtKey = kRuntime + sideKey;
    // An Image channel's default is its record's place among the 148 (IC§2 [V]: 113 … 144).
    const quint32 defaultPriority = quint32(image ? codec::ImageDefaultPriorityBase + n : codec::pictureOf(kind, n));
    // The stage (CL§4.1): channels and keys of the channel's actor (its record's 0223). Not
    // for an Image channel (IC§2 names no stage command).
    if (!image
        && ((v == QLatin1String("CREATE_ANIMATION_CHANNEL") && steps.isEmpty())
            || (steps.value(0) == QLatin1String("ANIMATION") && !steps.value(1).startsWith(QLatin1String("LOOP"))))) {
        Container *a = m_rt.actor(s, token + QString::number(n), true);
        if (!a)
            return fail(why::notAvailable());
        return animationOf(*a, QString(), c, first);
    }
    // The clip player's properties and commands (CL§2.2–§2.6).
    if (clip)
        if (std::optional<Reply> r = clipChannel(s, n, c, first))
            return *r;
    auto changed = [&] { m_rt.globalsChanged(s); };
    auto writable = [&]() -> Element * { return rec; };
    const QSize out = m_rt.outputSize.isValid() ? m_rt.outputSize : QSize(1920, 1080);
    const float W = float(out.width()), H = float(out.height());

    // "Never send" commands (LI§2.4): accepted, no effect.
    static const QStringList never{QStringLiteral("CONTROL"), QStringLiteral("FREEZE"), QStringLiteral("UNFREEZE"), QStringLiteral("KEYER_ADJUST"),
                                   QStringLiteral("KEYER_AUTO_ADJUST"), QStringLiteral("TAKE_SNAPSHOT"), QStringLiteral("SAVE_LUMLOOKUP"),
                                   QStringLiteral("SAVE_UVLOOKUP"), QStringLiteral("KEYER_PARAMS_SHM")};
    if (never.contains(v) || never.contains(prop) || prop.startsWith(QLatin1String("KEYER_SAMPLE")) || (prop == QLatin1String("LEASE") && set))
        return ok();
    if (steps.isEmpty())
        return fail(why::invalidCommand(v));

    // Read-only values (LI§2.4, §2.9). AVAILABLE: OBC's renderer configuration gives the channel a source.
    if (get) {
        if (image) {
            // IC§2 [V]: ID n − 1, AVAILABLE 1, RESOLUTION the output size whatever the image.
            if (prop == QLatin1String("ID"))
                return ok(QString::number(n - 1));
            if (prop == QLatin1String("AVAILABLE"))
                return ok(QStringLiteral("1"));
            if (prop == QLatin1String("RESOLUTION"))
                return ok(QStringLiteral("%1 %2").arg(out.width()).arg(out.height()));
            if (prop == QLatin1String("DATA"))
                return ok(liveChannelData(s, n, MediaKind::Image));
            if (prop == QLatin1String("OBJECT_ID"))
                return ok(loc(m_rt.mediaChannelHandle(s.handle, codec::pictureOf(MediaKind::Image, n))));
        }
        if (prop == QLatin1String("ID"))
            return ok(QStringLiteral("0"));
        if (prop == QLatin1String("AVAILABLE"))
            return ok((clip ? clipAvailable(n) : render::live::isConfigured(n)) ? QStringLiteral("1") : QStringLiteral("0"));
        if (prop == QLatin1String("RESOLUTION")) {
            // A Clip channel without a player: 0 0 (CL§1.4 [V]); with one, the output size (AUTO, [D]).
            const QSize r = clip ? (clipAvailable(n) ? (m_rt.outputSize.isValid() ? m_rt.outputSize : QSize(1920, 1080)) : QSize(0, 0))
                                 : render::live::resolution(n);
            return ok(QStringLiteral("%1 %2").arg(r.width()).arg(r.height()));
        }
        if (prop == QLatin1String("DATA"))
            return ok(gfx ? gfxChannelData(s, n) : clip ? clipChannelData(s, n) : liveChannelData(s, n));
        if (prop == QLatin1String("HAS_CLIP_CAPABILITY"))
            return ok(clip ? QStringLiteral("1") : QStringLiteral("0"));
        static const QHash<QString, QString> fixed{{QStringLiteral("NDICHANNEL"), QString()}, {QStringLiteral("URL"), QString()},
                                                   {QStringLiteral("LEASE"), QStringLiteral("Invalid")}, {QStringLiteral("REPEAT_MODE"), QStringLiteral("0")},
                                                   {QStringLiteral("FREE_DEVICES"), QString()}, {QStringLiteral("FROZEN"), QStringLiteral("0")},
                                                   {QStringLiteral("MOUSE_SAMPLING"), QStringLiteral("0")},
                                                   {QStringLiteral("HAS_CLIP_CAPABILITY"), QStringLiteral("0")}};
        if (auto it = fixed.constFind(prop); it != fixed.cend())
            return ok(*it);
    }
    if (set && (prop == QLatin1String("NDICHANNEL") || prop == QLatin1String("URL") || prop == QLatin1String("REPEAT_MODE")
                || prop == QLatin1String("FREE_DEVICES") || prop == QLatin1String("MOUSE_SAMPLING")))
        return ok(); // hardware / deprecated (CR): accepted, no effect

    // TARGET (LI§1.2): enums by name only; anything else reads back -1 and is
    // not saved (the file keeps INACTIVE, LI§2 note).
    if (prop == QLatin1String("TARGET")) {
        if (get)
            return ok(s.side.contains(sideKey) ? s.side.value(sideKey) : targetName(getU32(kid(rec, 0x1102))));
        if (set) {
            const int t = int(targetNames().indexOf(c.args.value(0)));
            if (rec)
                setU32(ensureLeaf(writable(), 0x1102, u32Bytes(0)), t < 0 ? 0 : quint32(t));
            if (t < 0)
                s.side.insert(sideKey, QStringLiteral("-1"));
            else
                s.side.remove(sideKey);
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("KEYING_MODE")) {
        // Stored (LUMA → 2), but GET answers INACTIVE without the keyer licence (LI§2.4).
        if (get)
            return ok(QStringLiteral("INACTIVE"));
        if (set) {
            static const QStringList modes{QStringLiteral("INACTIVE"), QStringLiteral("CHROMA"), QStringLiteral("LUMA"), QStringLiteral("MZONE"),
                                           QStringLiteral("LV"), QStringLiteral("EXTERNAL"), QStringLiteral("COLOR_DIFFERENCE"),
                                           QStringLiteral("EXTERNAL_PROCESSED_FOREGROUND")};
            const int m = int(modes.indexOf(c.args.value(0)));
            if (m >= 0 && rec) {
                setU32(ensureLeaf(writable(), 0x1110, u32Bytes(0)), quint32(m));
                changed();
            }
            return ok();
        }
    }
    if (prop == QLatin1String("FORMAT")) {
        // GET answers the number; SET takes RGB / RGBA (LI§2.4).
        if (get)
            return ok(s.side.contains(sideKey) ? s.side.value(sideKey) : QString::number(qint32(getU32(kid(rec, 0x110D)))));
        if (set) {
            const QString a = c.args.value(0);
            const int f = a == QLatin1String("RGB") ? 0 : a == QLatin1String("RGBA") ? 1 : -1;
            if (rec)
                setU32(ensureLeaf(writable(), 0x110D, u32Bytes(0)), f < 0 ? 0 : quint32(f));
            if (f < 0)
                s.side.insert(sideKey, QStringLiteral("-1"));
            else
                s.side.remove(sideKey);
            changed();
            return ok();
        }
    }
    for (const EnumField &e : kEnums) {
        if (prop != QLatin1String(e.prop))
            continue;
        const QStringList names = QString::fromLatin1(e.names).split(u' ');
        Element *el = e.id ? kid(rec, e.id) : tableValue(rec, e.key);
        const bool blend = e.key == 0x00010005 || e.key == 0x00010006;
        const QString def = gfx && blend ? QStringLiteral("PREMULTIPLIED_ALPHA") : QString::fromLatin1(e.def); // GFX§1.5
        if (get) {
            if (s.side.contains(sideKey))
                return ok(s.side.value(sideKey));
            if (!el)
                return ok(def);
            const quint32 x = getU32(el);
            return ok(x < quint32(names.size()) && names[int(x)] != QLatin1String("-") ? names[int(x)] : QStringLiteral("-1"));
        }
        if (set) {
            const int x = c.args.value(0) == QLatin1String("-") ? -1 : int(names.indexOf(c.args.value(0)));
            // An Image channel takes ALPHA_BLEND | PREMULTIPLIED_ALPHA only (IC§2 [V]).
            if (image && blend && x != 1 && x != 2)
                return fail(QStringLiteral("provided arguments invalid"));
            if (rec) {
                const quint32 d = quint32(std::max<qsizetype>(0, names.indexOf(def)));
                Element *w = e.id ? ensureLeaf(writable(), e.id, u32Bytes(d)) : ensureTable(writable(), e.key, u32Bytes(d));
                setU32(w, x < 0 ? d : quint32(x));
            }
            if (x < 0)
                s.side.insert(sideKey, QStringLiteral("-1"));
            else
                s.side.remove(sideKey);
            changed();
            return ok();
        }
    }
    // KEYER_COLOR_MODE (1180, u32 at byte 88) and PRIMARY_CC_MODE (1181, byte 4) (LI§2.4).
    if (prop == QLatin1String("KEYER_COLOR_MODE") || prop == QLatin1String("PRIMARY_CC_MODE")) {
        const bool keyer = prop == QLatin1String("KEYER_COLOR_MODE");
        const QStringList names = keyer ? QStringList{QStringLiteral("GREENSCREEN"), QStringLiteral("BLUESCREEN"), QStringLiteral("EXTERNAL_MATTE")}
                                        : QStringList{QStringLiteral("OFF"), QStringLiteral("MASTER")};
        Element *block = kid(rec, keyer ? 0x1180 : 0x1181);
        const int at = keyer ? 88 : 4;
        if (get) {
            if (s.side.contains(sideKey))
                return ok(s.side.value(sideKey));
            const QByteArray p = block ? block->payload() : QByteArray();
            const quint32 x = p.size() >= at + 4 ? qFromLittleEndian<quint32>(p.constData() + at) : 0;
            return ok(x < quint32(names.size()) ? names[int(x)] : QStringLiteral("-1"));
        }
        if (set) {
            const int x = int(names.indexOf(c.args.value(0)));
            if (block && x >= 0) {
                QByteArray p = block->payload();
                if (p.size() >= at + 4) {
                    p.replace(at, 4, u32Bytes(quint32(x)));
                    block->setPayload(p);
                }
                s.side.remove(sideKey);
            } else if (x < 0) {
                s.side.insert(sideKey, QStringLiteral("-1"));
#ifndef OBC_ENGINE_DATA
            } else if (!block) {
                // A record without the block (it is opaque but for this value, and OBC's own
                // templates do not write it): the value is kept for the session.
                s.side.insert(sideKey, names[x]);
#endif
            }
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("AUX_OUTPUT*TARGET")) {
        // Only AUTO is known (LI§2.4, LI-Q9); other names read back -1.
        if (get)
            return ok(s.side.value(sideKey, QStringLiteral("AUTO")));
        if (set) {
            if (c.args.value(0) == QLatin1String("AUTO"))
                s.side.remove(sideKey);
            else
                s.side.insert(sideKey, QStringLiteral("-1"));
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("NDI_AUX*MODE")) {
        if (get)
            return ok(QStringLiteral("INACTIVE")); // SET SEND stays INACTIVE (LI§2.4 [V])
        if (set)
            return ok();
    }

    // CHANNEL_NAME (113A): spaces → `_`, empty → noname.
    if (prop == QLatin1String("CHANNEL_NAME")) {
        if (get)
            return ok(rec && kid(rec, 0x113A) ? getString(kid(rec, 0x113A)) : defaultName);
        if (set) {
            QString name = c.args.join(u' ');
            name.replace(u' ', u'_');
            if (name.isEmpty())
                name = QStringLiteral("noname");
            if (rec)
                setString(ensureLeaf(writable(), 0x113A, stringBytes(QString())), name);
            changed();
            return ok();
        }
    }
    // PRIORITY (110C): an integer, not clamped.
    if (prop == QLatin1String("PRIORITY")) {
        if (get)
            return ok(QString::number(qint32(getU32(kid(rec, 0x110C), defaultPriority))));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            if (!x || c.args.size() != 1)
                return fail(c.args.size() != 1 ? why::arguments() : why::internal());
            if (rec)
                setU32(ensureLeaf(writable(), 0x110C, u32Bytes(defaultPriority)), quint32(qint32(*x)));
            changed();
            return ok();
        }
    }
    for (const FlagField &f : kFlags) {
        if (prop != QLatin1String(f.prop))
            continue;
        Element *el = f.id ? kid(rec, f.id) : tableValue(rec, f.key);
        if (get)
            return ok(QString::number(el ? getU8(el) : f.def));
        if (set) {
            // Only 1 sets (KEEP_ASPECT SET 2 → 0, LI§2.4).
            const auto x = fmt::number(c.args.value(0));
            if (rec) {
                Element *w = f.id ? ensureLeaf(writable(), f.id, QByteArray(1, char(f.def))) : ensureTable(writable(), f.key, QByteArray(1, char(f.def)));
                setU8(w, x && *x == 1 ? 1 : 0);
            }
            changed();
            return ok();
        }
    }
    // Tracking objects: the container's tree path in the file, `#c name` on the wire (LI§2.4, §3.4).
    for (const ObjectField &o : kObjects) {
        if (prop != QLatin1String(o.prop))
            continue;
        if (get) {
            const QString p = getString(kid(rec, o.id));
            Container *k = p.isEmpty() ? nullptr : m_rt.byPath(s, p);
            return ok(k ? QStringLiteral("%1 %2").arg(loc(k->handle), getString(kid(&k->get().el, 0x0317))) : QString());
        }
        if (set) {
            Container *k = c.args.isEmpty() ? nullptr : containerOf(c.args.value(0));
            if (!c.args.isEmpty() && !c.args.value(0).isEmpty() && (!k || k->scene != s.handle))
                return fail(why::invalidParameter());
            const QString p = k ? m_rt.pathOf(*k) : QString();
            if (rec) {
                if (o.id == 0x113E && p.isEmpty()) {
                    removeChildren(rec, 0x113E); // only written when set (LI§3.4)
                } else if (o.id == 0x113E && !kid(rec, 0x113E)) {
                    const int at = indexOf(rec, 0x113D);
                    rec->insertChild(at >= 0 ? rec->partOfChild(at) + 1 : rec->partOfChild(std::max(0, indexOf(rec, 0x2101))),
                                     Element::leaf(0x113E, stringBytes(p)));
                } else {
                    setString(ensureLeaf(writable(), o.id, stringBytes(QString())), p);
                }
            }
            changed();
            return ok();
        }
    }
    // ALPHA (110B): clamped 0 … 100.
    if (prop == QLatin1String("ALPHA")) {
        if (get)
            return ok(fmt::shortFloat(getF32(kid(rec, 0x110B), 100)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            if (rec)
                setF32(ensureLeaf(writable(), 0x110B, f32Bytes({100})), std::clamp(*f, 0.f, 100.f));
            changed();
            return ok();
        }
    }
    // CENTER_X / CENTER_Y: `SET <f> [NO_LOCK_POS|LOCK_POS]`, clamped 0 … 100; LOCK_POS
    // keeps the picture in place: POS += (C_new − C_old) · SIZE / 100 (LI§2.4).
    if (prop == QLatin1String("CENTER_X") || prop == QLatin1String("CENTER_Y")) {
        const bool x = prop.endsWith(u'X');
        const quint16 cid = x ? 0x1153 : 0x1154, pid = x ? 0x1103 : 0x1104, sid = x ? 0x1105 : 0x1106;
        if (get)
            return ok(fmt::shortFloat(getF32(kid(rec, cid), 0)));
        if (set) {
            const auto f = fmt::number(c.args.value(0));
            if (!f)
                return fail(why::internal());
            const QString mode = c.args.value(1);
            if (c.args.size() > 2 || (!mode.isEmpty() && mode != QLatin1String("LOCK_POS") && mode != QLatin1String("NO_LOCK_POS")))
                return fail(why::arguments());
            if (rec) {
                const float old = getF32(kid(rec, cid), 0);
                const float now = std::clamp(float(*f), 0.f, 100.f);
                setF32(ensureLeaf(writable(), cid, f32Bytes({0})), now);
                if (mode == QLatin1String("LOCK_POS")) {
                    const float size = getF32(kid(rec, sid), 100);
                    const float pos = getF32(kid(rec, pid), 0);
                    // In double, stored as f32 (7.25 + 33 · 43 / 100 → 21.44 exactly as the engine's file).
                    setF32(ensureLeaf(writable(), pid, f32Bytes({0})), float(double(pos) + (double(now) - double(old)) * double(size) / 100.0));
                }
            }
            changed();
            return ok();
        }
    }
    // CROP_LEFT/RIGHT/TOP/BOTTOM (% of the DVE size): a single value > 100 → 100; when the
    // pair passes 100 the value being set is reduced to 100 − other; negative kept (LI§2.4).
    static const char *const crops[] = {"CROP_LEFT", "CROP_RIGHT", "CROP_TOP", "CROP_BOTTOM"};
    for (int i = 0; i < 4; ++i) {
        const QString name = QLatin1String(crops[i]);
        const bool screen = prop == name + QStringLiteral("_SCREEN");
        if (prop != name && !screen)
            continue;
        const quint16 id = quint16(0x1107 + i), other = quint16(0x1107 + (i ^ 1));
        const float sizePx = i < 2 ? pct(getF32(kid(rec, 0x1105), 100), W) : pct(getF32(kid(rec, 0x1106), 100), H);
        if (get)
            return ok(fmt::shortFloat(screen ? pct(getF32(kid(rec, id), 0), sizePx) : getF32(kid(rec, id), 0)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            float val = screen ? (sizePx != 0 ? *f / sizePx * 100.f : 0.f) : *f;
            val = std::min(val, 100.f);
            const float o = getF32(kid(rec, other), 0);
            if (val + o > 100.f)
                val = 100.f - o;
            if (rec)
                setF32(ensureLeaf(writable(), id, f32Bytes({0})), val);
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("CROP_DATA") && get) {
        QList<float> l;
        for (int i = 0; i < 4; ++i)
            l << getF32(kid(rec, quint16(0x1107 + i)), 0);
        return ok(fmt::shortList(l));
    }
    if (prop == QLatin1String("CROP_DATA_SCREEN") && get) {
        const float sx = pct(getF32(kid(rec, 0x1105), 100), W), sy = pct(getF32(kid(rec, 0x1106), 100), H);
        QList<float> l;
        for (int i = 0; i < 4; ++i)
            l << pct(getF32(kid(rec, quint16(0x1107 + i)), 0), i < 2 ? sx : sy);
        return ok(fmt::shortList(l));
    }
    // The _SCREEN forms of POS, SIZE, CENTER: pixels of the output (LI§2.4 [V]).
    static const struct {
        const char *prop;
        quint16 id;
        bool y;
        float def;
    } screens[] = {{"POS_X_SCREEN", 0x1103, false, 0},    {"POS_Y_SCREEN", 0x1104, true, 0},     {"SIZE_X_SCREEN", 0x1105, false, 100},
                   {"SIZE_Y_SCREEN", 0x1106, true, 100}, {"CENTER_X_SCREEN", 0x1153, false, 0}, {"CENTER_Y_SCREEN", 0x1154, true, 0}};
    for (const auto &sc : screens) {
        if (prop != QLatin1String(sc.prop))
            continue;
        const float total = sc.y ? H : W;
        if (get)
            return ok(fmt::shortFloat(pct(getF32(kid(rec, sc.id), sc.def), total)));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            float val = *f / total * 100.f;
            if (sc.id == 0x1153 || sc.id == 0x1154)
                val = std::clamp(val, 0.f, 100.f);
            if (rec)
                setF32(ensureLeaf(writable(), sc.id, f32Bytes({sc.def})), val);
            changed();
            return ok();
        }
    }
    for (const FloatField &f : kFloats) {
        if (prop != QLatin1String(f.prop))
            continue;
        if (get)
            return ok(fmt::shortFloat(getF32(kid(rec, f.id), f.def)));
        if (set) {
            QString r;
            const auto x = parseFloat(c.args, &r);
            if (!x)
                return fail(r);
            if (rec)
                setF32(ensureLeaf(writable(), f.id, f32Bytes({f.def})), *x);
            changed();
            return ok();
        }
    }
    // CONTENT*BORDER*COLOR / ALPHA: 1161 = <2006 <2007 [4, 0]> <2008 <0005 rgba f32>>> (LI§2.4).
    if (prop == QLatin1String("CONTENT*BORDER*COLOR") || prop == QLatin1String("CONTENT*BORDER*ALPHA")) {
        Element *b = path(rec, {0x1161, 0x2006, 0x2008, 0x0005});
        std::array<float, 4> rgba{0, 0, 0, 1};
        if (b) {
            const QByteArray bytes = b->hasBlob ? b->blob : b->payload();
            if (bytes.size() >= 16)
                std::memcpy(rgba.data(), bytes.constData(), 16);
        }
        const bool alpha = prop.endsWith(QLatin1String("ALPHA"));
        if (get)
            return ok(alpha ? fmt::shortFloat(rgba[3] * 100.f) : fmt::shortList({rgba[0], rgba[1], rgba[2]}));
        if (set) {
            QString r;
            if (alpha) {
                const auto x = parseFloat(c.args, &r);
                if (!x)
                    return fail(r);
                rgba[3] = *x / 100.f;
            } else {
                const auto x = parseFloats(c.args, 3, &r);
                if (!x)
                    return fail(r);
                for (int i = 0; i < 3; ++i)
                    rgba[size_t(i)] = (*x)[i];
            }
            if (b) {
                QByteArray bytes(16, '\0');
                std::memcpy(bytes.data(), rgba.data(), 16);
                if (b->hasBlob)
                    b->blob = bytes;
                else
                    b->setPayload(bytes);
            }
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("CONTENT*DATA") && get) {
        // `<idx> <TARGET> POS CENTER SIZE CROP { r g b } <border alpha> <zoom>` (LI§2.4 [V]).
        auto g = [&](const char *p) {
            ParsedCommand q = ParsedCommand::parse(gfx || image ? QStringLiteral("%1*%2*%3*%4 GET").arg(loc(s.handle), token).arg(n).arg(QLatin1String(p))
                                                                : QStringLiteral("%1*VIDEO*%2*%3*%4 GET").arg(loc(s.handle), token).arg(n).arg(QLatin1String(p)));
            return liveChannel(s, n, q, gfx || image ? 3 : 4, kind).payload;
        };
        QStringList f{QString::number(n - 1), g("TARGET")};
        for (const char *p : {"CONTENT*POS_X", "CONTENT*POS_Y", "CONTENT*CENTER_X", "CONTENT*CENTER_Y", "CONTENT*SIZE_X", "CONTENT*SIZE_Y",
                              "CONTENT*CROP_LEFT", "CONTENT*CROP_RIGHT", "CONTENT*CROP_TOP", "CONTENT*CROP_BOTTOM"})
            f << g(p);
        f << QStringLiteral("{ %1 }").arg(g("CONTENT*BORDER*COLOR")) << g("CONTENT*BORDER*ALPHA") << g("CONTENT*ZOOM_MODE");
        return ok(f.join(u' '));
    }
    if (prop == QLatin1String("KEYER_DATA") && get) {
        auto f = [&](quint16 id, float def) { return fmt::fixed(getF32(kid(rec, id), def)); };
        auto b = [&](quint16 id) { return QString::number(getU8(kid(rec, id))); };
        auto u = [&](quint16 id, quint32 def) { return QString::number(getU32(kid(rec, id), def)); };
        QStringList l{f(0x111D, 0.8f), f(0x111E, 0.3f), f(0x111F, 0.1f), f(0x1120, 0.3f), f(0x1121, 1), f(0x1122, 0)};
        QStringList m{f(0x1124, 0.8f), f(0x1125, 0.3f), f(0x1126, 0.8f), b(0x1127), f(0x1128, 0.1f), f(0x1129, 0.7f), f(0x112B, 1), f(0x112C, 0),
                      b(0x112D), f(0x112F, 0.7f), f(0x112E, 0.2f), f(0x1130, 1), f(0x1131, 0), u(0x1136, 10), u(0x1137, 10), QStringLiteral("10"),
                      QStringLiteral("10"), fmt::fixed(1)};
        return ok(u' ' + l.join(u' ') + QStringLiteral("  OFF  ") + m.join(u' '));
    }
    // Delays (LI§2.4): from the configuration; SET accepted, GET 0 without hardware.
    static const QStringList delays{QStringLiteral("VIDEODELAYDVE"), QStringLiteral("VIDEODELAYTEXTURE"), QStringLiteral("AUDIODELAYDVE"),
                                    QStringLiteral("AUDIODELAYTEXTURE"), QStringLiteral("VBIDELAYDVE"), QStringLiteral("VBIDELAYTEXTURE")};
    if (delays.contains(prop)) {
        if (get)
            return ok(QStringLiteral("0"));
        if (set)
            return ok();
    }
    if (prop == QLatin1String("DELAY_AFTER_INPUTGRAPH")) {
        // GET returns the set value; not saved (LI§2.4, §3.4).
        if (get)
            return ok(s.side.value(rtKey, QStringLiteral("0")));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            if (!x)
                return fail(why::internal());
            s.side.insert(rtKey, QString::number(qint64(*x)));
            return ok();
        }
    }
    if (prop == QLatin1String("CHANNEL_VOLUME")) {
        // `GET <ch>` / `SET <ch> <vol>` (LI§2.4 [?]): run time only.
        const QString key = rtKey + u'*' + c.args.value(0);
        if (get)
            return ok(s.side.value(key, QStringLiteral("100")));
        if (set) {
            if (c.args.size() != 2)
                return fail(why::arguments());
            s.side.insert(key, fmt::shortDouble(fmt::number(c.args.value(1)).value_or(0)));
            return ok();
        }
    }
    if (const Prop *p = findProp(kSideProps, prop)) {
        bool ch = false;
        Reply r = sideProperty(*p, s.side, sideKey, c, &ch);
        if (ch)
            changed();
        return r;
    }
    if (prop.startsWith(QLatin1String("KEYER_")) && (get || set)) {
        // The other keyer fields (about 40, LI§2.4 [?]): kept as set, not drawn.
        if (get)
            return ok(s.side.value(sideKey, QStringLiteral("0")));
        s.side.insert(sideKey, c.args.join(u' '));
        changed();
        return ok();
    }
    return fail(why::invalidCommand(v));
}

// --- the scene video globals (ui/global-media-assets.md GMA§2, §3) ---------------------------

namespace {

// A leaf of the 06E4 header (1000); one missing in an older document is put before the
// channel list 1004 [I].
Element *headerLeaf(Scene &s, quint16 id, const QByteArray &def)
{
    Element *h = codec::mediaHeader(s.document());
    if (!h)
        return nullptr;
    if (Element *e = kid(h, id))
        return e;
    const int at = indexOf(h, 0x1004);
    Element &e = at >= 0 ? h->insertChild(h->partOfChild(at), Element::leaf(id, def)) : h->appendChild(Element::leaf(id, def));
    return &e;
}

// The targets and the priority: both copies (1000/100x and 06AD/07E0/07E1…07E3, GMA§3.1).
void setGraphicsField(Scene &s, quint16 headerId, quint16 legacyId, qint32 v)
{
    setU32(headerLeaf(s, headerId, u32Bytes(0)), quint32(v));
    if (Element *l = kid(codec::legacyVideoBlock(s.document()), legacyId))
        setU32(l, quint32(v));
}

QString graphicsTargetName(qint32 t)
{
    return t == codec::GraphicsInactive ? QStringLiteral("INACTIVE") : t == codec::GraphicsDve ? QStringLiteral("DVE") : QStringLiteral("-1");
}

// SHOW_INPUT_CHANNELS / HARDCUT: 1, ON, TRUE set; anything else (0, OFF, 7) clears (GMA§2.2 [V]).
bool onWord(const QString &a)
{
    if (a.compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0 || a.compare(QLatin1String("TRUE"), Qt::CaseInsensitive) == 0)
        return true;
    const auto n = fmt::number(a);
    return n && *n == 1;
}

QString listOf(const QString &prefix, int count, const QString &first = {})
{
    QStringList l;
    if (!first.isEmpty())
        l << first;
    for (int i = 1; i <= count; ++i)
        l << prefix + QString::number(i);
    return l.join(u',');
}

} // namespace

std::optional<Reply> Commands::sceneVideoGlobal(Scene &s, const QString &prop, ParsedCommand &c)
{
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const codec::SceneVideoGlobals g = codec::decodeSceneVideoGlobals(s.document());
    auto changed = [&] { m_rt.globalsChanged(s); };
    auto oneArg = [&]() -> std::optional<QString> {
        if (c.args.size() != 1)
            return std::nullopt;
        return c.args[0];
    };
    if (prop == QLatin1String("GLOBAL*VBI_CHANNEL")) {
        // GMA§2.1: LIVE<n> / CLIP<n> unchecked, STREAM<k> → LIVE<k+8>, anything else INVALID.
        if (get) {
            if (g.vbiKind == QLatin1String("INVALID"))
                return ok(g.vbiKind);
            return ok(g.vbiKind + QString::number(qint64(g.vbiChannel) + 1));
        }
        if (v == QLatin1String("LIST"))
            return ok(listOf(QStringLiteral("LIVE"), 32) + u',' + listOf(QStringLiteral("CLIP"), 32));
        if (set) {
            const auto a = oneArg();
            if (!a)
                return fail(why::arguments());
            static const QRegularExpression chan(QStringLiteral("^(LIVE|CLIP)(-?\\d*)$")), stream(QStringLiteral("^STREAM(\\d+)$"));
            QString kind = QStringLiteral("INVALID");
            qint32 n = -1;
            if (const auto m = chan.match(*a); m.hasMatch()) {
                kind = m.captured(1);
                n = m.captured(2).toInt() - 1; // `LIVE` alone: LIVE0
            } else if (const auto m2 = stream.match(*a); m2.hasMatch()) {
                kind = QStringLiteral("LIVE");
                n = m2.captured(1).toInt() + 8 - 1;
            }
            setU32(headerLeaf(s, 0x1005, u32Bytes(0)), quint32(n));
            Element *k = headerLeaf(s, 0x100A, stringBytes(QStringLiteral("LIVE")));
            setString(k, kind);
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("GLOBAL*GFX_OUT_CHANNEL")) {
        // GMA§2.4: GFX1 … GFX32, else INACTIVE; the warning while the channel is not a texture.
        if (get) {
            if (g.gfxOut < 0)
                return ok(QStringLiteral("INACTIVE"));
            const int n = g.gfxOut + 1;
            const quint32 t = getU32(kid(codec::mediaChannelRecord(s.document(), MediaKind::Gfx, n), 0x1102));
            QString out = QStringLiteral("GFX%1").arg(n);
            if (t != codec::TargetTexture)
                out += QStringLiteral(" { ERROR {Channel not set to Texture}}");
            return ok(out);
        }
        if (v == QLatin1String("LIST"))
            return ok(listOf(QStringLiteral("GFX"), 32, QStringLiteral("INACTIVE")));
        if (set) {
            if (c.args.isEmpty())
                return fail(why::arguments());
            const int n = codec::gfxChannelOfImageName(QString(c.args[0]).startsWith(QLatin1String("GFX")) ? c.args[0] : QString());
            setU32(headerLeaf(s, 0x1008, u32Bytes(0xFFFFFFFF)), quint32(n > 0 ? n - 1 : -1));
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("GLOBAL*SHOW_INPUT_CHANNELS") || prop == QLatin1String("GLOBAL*SHOW_TARGA_CHANNELS")) {
        // GMA§2.2: one value, SHOW_TARGA_CHANNELS the deprecated alias.
        if (get)
            return ok(g.showDveChannels ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            const auto a = oneArg();
            if (!a)
                return fail(why::arguments());
            setU8(headerLeaf(s, 0x1007, QByteArray(1, '\1')), onWord(*a) ? 1 : 0);
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("HARDCUT")) {
        // GMA§2.5 [V]: SET accepted, GET stays 0, not saved (GMA-Q3).
        if (get)
            return ok(QStringLiteral("0"));
        if (set)
            return oneArg() ? ok() : fail(why::arguments());
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("BACKGROUND_GRAPHICS_TARGET") || prop == QLatin1String("FOREGROUND_GRAPHICS_TARGET")) {
        // GMA§2.5: INACTIVE (0) / DVE (1); any other word stores −1.
        const bool bg = prop.startsWith(u'B');
        if (get)
            return ok(graphicsTargetName(bg ? g.backgroundTarget : g.foregroundTarget));
        if (set) {
            const auto a = oneArg();
            if (!a)
                return fail(why::arguments());
            const qint32 t = *a == QLatin1String("INACTIVE") ? codec::GraphicsInactive : *a == QLatin1String("DVE") ? codec::GraphicsDve : -1;
            setGraphicsField(s, bg ? 0x1001 : 0x1002, bg ? 0x07E1 : 0x07E2, t);
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("FOREGROUND_GRAPHICS_PRIORITY")) {
        // GMA§2.5: the Foreground's place in the DVE order, not clamped.
        if (get)
            return ok(QString::number(g.foregroundPriority));
        if (set) {
            QString r;
            const auto f = parseFloat(c.args, &r);
            if (!f)
                return fail(r);
            setGraphicsField(s, 0x1003, 0x07E3, qint32(std::trunc(double(*f))));
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    return std::nullopt;
}

void videoFieldsForSave(Scene &s, Element *doc)
{
    if (!doc)
        return;
    if (!s.v4) {
        // Background = 1, then every entry in list order (GMA§3.2: Foreground 2 alone, Live3 = 2
        // and Foreground 3 with Live3 as DVE); Background / Foreground counted whatever their
        // target [I].
        const QList<MediaEntry> l = dveSequence(s, true);
        for (int i = 1; i < l.size(); ++i) {
            const quint32 pos = quint32(i + 1);
            if (l[i].id == QLatin1String("FOREGROUND")) {
                setU32(kid(codec::mediaHeader(doc), 0x1003), pos);
                setU32(kid(codec::legacyVideoBlock(doc), 0x07E3), pos);
            } else if (Element *r = codec::mediaChannelRecord(doc, l[i].kind, l[i].channel)) {
                setU32(kid(r, 0x110C), pos);
            }
        }
    }
    // The legacy per-channel list: target 07F2 and priority 07FD of each Live channel.
    if (Element *list = kid(codec::legacyVideoBlock(doc), 0x07E4)) {
        QList<Element *> entries;
        for (Element &e : list->children)
            if (e.id == 0x0001)
                entries << &e;
        for (int n = 1; n <= 32; ++n) {
            const int i = codec::legacyLiveEntry(n);
            const Element *rec = codec::mediaChannelRecord(doc, MediaKind::Live, n);
            Element *entry = i >= 0 && i < entries.size() ? kid(entries[i], 0x07F0) : nullptr;
            if (!rec || !entry)
                continue;
            if (Element *t = kid(entry, 0x07F2); t && kid(rec, 0x1102))
                setU32(t, getU32(kid(rec, 0x1102)));
            if (Element *p = kid(entry, 0x07FD); p && kid(rec, 0x110C))
                setU32(p, getU32(kid(rec, 0x110C)));
        }
    }
}

// --- the scene image zones #S*BACKGROUND|FOREGROUND|AUX|DEPTH*IMAGE (GMA§2.6, §3.1) ----------

namespace {

const char *const kStereoModes = "NONE CONFIG OVER_UNDER_LEFT_TOP OVER_UNDER_RIGHT_TOP SIDE_BY_SIDE_LEFT_FIRST SIDE_BY_SIDE_RIGHT_FIRST";

// 078B of a zone's texture, made before 078A when missing (the parts texture's order, S§9).
Element *zoneHolder(Element *tex)
{
    if (!tex)
        return nullptr;
    if (Element *h = kid(tex, 0x078B))
        return h;
    int at = indexOf(tex, 0x078A);
    if (at < 0)
        at = indexOf(tex, 0x2101);
    Element &h = at >= 0 ? tex->insertChild(tex->partOfChild(at), Element(0x078B)) : tex->appendChild(Element(0x078B));
    return &h;
}

void setZoneFlag(Scene &s, codec::ImageZone z, bool on)
{
    Element *f = path(s.document(), {0x06B0, 0x06B0, 0x0691});
    if (!f)
        return;
    quint16 v = u16(f->payload());
    const quint16 bit = codec::imageZoneBit(z);
    v = on ? quint16(v | bit) : quint16(v & ~bit);
    f->setPayload(u16Bytes(v));
}

} // namespace

Reply Commands::sceneImageZone(Scene &s, codec::ImageZone zone, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first); // <ZONE> IMAGE …
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const QStringList rest = steps.mid(2);
    const QString prop = rest.join(u'*');
    // The short form `#S*BACKGROUND*IMAGE SET|GET` exists for the Background only [V].
    if (rest.isEmpty() && zone != codec::ImageZone::Background)
        return fail(why::invalidCommand(v));
    const quint16 slot = codec::imageZoneSlot(zone);
    Element *tex = path(s.document(), {slot, 0x0770});
    const codec::SceneImageZone z = codec::decodeImageZone(s.document(), zone);
    auto changed = [&] { m_rt.globalsChanged(s); };
    if (rest.isEmpty() || prop == QLatin1String("IMAGE")) {
        if (get) {
            if (!z.hasImage)
                return ok();
            if (z.hasRef) {
                const codec::AssetId id = z.imageRef < quint32(s.references.size()) ? s.references[int(z.imageRef)] : codec::AssetId();
                const AssetEntry e = m_rt.assets.value(id);
                QString p = e.path.isEmpty() ? e.name : e.path;
                if (p.startsWith(u'/'))
                    p.remove(0, 1);
                return id.isNull() ? ok() : ok(QStringLiteral("IMAGE*") + p);
            }
            const Handle h = z.picture ? m_rt.liveImageHandle(z.picture) : m_rt.builtInImageHandle(z.builtIn);
            return ok(QStringLiteral("IMAGE*#%1").arg(h));
        }
        if (v == QLatin1String("RESET")) {
            // Removes the image; ACTIVE stays (GMA§2.6 [V]).
            if (tex)
                removeChildren(tex, 0x078B);
            changed();
            return ok();
        }
        if (set) {
            if (c.args.isEmpty())
                return fail(why::arguments());
            const QString arg = fmt::engineString(c.raw);
            if (arg.isEmpty())
                return fail(QStringLiteral("Location parameter"));
            if (!tex)
                return fail(why::notAvailable());
            if (arg.startsWith(QLatin1String("BUILT_IN*IMAGE*"))) {
                // A media asset: its name in 078B/0778; the channel's TARGET is not touched (GMA§2.6 [V]).
                Element *holder = zoneHolder(tex);
                removeChildren(holder, 0x0004);
                removeChildren(holder, 0x0778);
                holder->appendChild(Element::leaf(0x0778, stringBytes(arg)));
                changed();
                return ok();
            }
            const auto id = assetIdOf(arg);
            if (!id)
                return fail(arg.startsWith(QLatin1String("IMAGE*")) ? QStringLiteral("parameter is invalid location ") : why::invalidParameter());
            const Handle sh = s.handle;
            return withAssets({*id}, [sh, slot, id](Commands &cmd) -> Reply {
                Runtime &rt = cmd.rt();
                Scene *sc = rt.scene(sh);
                if (!sc || !rt.assets.contains(*id))
                    return fail(QStringLiteral("could not load image"));
                Element *t = path(sc->document(), {slot, 0x0770});
                Element *holder = zoneHolder(t);
                if (!holder)
                    return fail(why::notAvailable());
                const int before = int(getU32(kid(holder, 0x0004), 0xFFFFFFFF));
                const bool same = kid(holder, 0x0004) && before >= 0 && before < sc->references.size() && sc->references[before] == *id;
                removeChildren(holder, 0x0778);
                const int ref = cmd.referenceIndex(*sc, *id);
                if (!kid(holder, 0x0004))
                    holder->appendChild(Element::leaf(0x0004, u32Bytes(0)));
                setU32(kid(holder, 0x0004), quint32(ref));
                rt.globalsChanged(*sc);
                if (!same)
                    cmd.loadingInformation(*id, "IMAGE");
                return ok();
            });
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("NAME") && get) {
        if (!z.hasImage)
            return ok(QStringLiteral("<texture>"));
        if (z.hasRef) {
            const codec::AssetId id = z.imageRef < quint32(s.references.size()) ? s.references[int(z.imageRef)] : codec::AssetId();
            return ok(m_rt.assets.value(id).name);
        }
        // LIVE1, CLIP2, GFX1; another built-in (BACKGROUND …) reads empty [V].
        return ok(z.picture || z.gfx ? z.builtIn.mid(15) : QString());
    }
    if (prop == QLatin1String("ACTIVE")) {
        // CR "Is the … image active": bit of 0691, default 0; independent of the image (GMA§2.6).
        if (get)
            return ok(z.active ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            static const Prop p{"ACTIVE", Prop::Bool, "0"};
            QString r;
            const auto val = parseValue(p, c, &r);
            if (!val)
                return fail(r);
            setZoneFlag(s, zone, *val == QLatin1String("1"));
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("STEREO_MODE")) {
        const QStringList names = QString::fromLatin1(kStereoModes).split(u' ');
        if (get)
            return ok(z.stereoMode < quint32(names.size()) ? names[int(z.stereoMode)] : QStringLiteral("-1"));
        if (set) {
            if (c.args.size() != 1)
                return fail(why::arguments());
            const int i = int(names.indexOf(c.args[0]));
            Element *e = kid(tex, 0x078A);
            if (!e && tex) {
                const int at = indexOf(tex, 0x078D);
                e = at >= 0 ? &tex->insertChild(tex->partOfChild(at), Element::leaf(0x078A, u32Bytes(0))) : &tex->appendChild(Element::leaf(0x078A, u32Bytes(0)));
            }
            setU32(e, i < 0 ? 0xFFFFFFFF : quint32(i));
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    return fail(why::invalidCommand(v));
}

// --- #S*MEDIA_ASSETS (LI§2.5) ---------------------------------------------------------------

QList<MediaEntry> mediaEntries(Scene &s)
{
    QList<MediaEntry> out;
    for (MediaKind kind : {MediaKind::Live, MediaKind::Clip, MediaKind::Gfx, MediaKind::Super, MediaKind::Image, MediaKind::Aux}) {
        const codec::MediaKindInfo &k = codec::mediaKindInfo(kind);
        for (int i = 1; i <= k.count; ++i) {
            const Element *r = codec::mediaChannelRecord(s.document(), kind, i);
            if (!r)
                continue;
            MediaEntry e;
            e.kind = kind;
            e.channel = i;
            e.id = QString::fromLatin1(k.id) + QString::number(i);
            e.name = getString(kid(r, 0x113A));
            e.target = getU32(kid(r, 0x1102));
            e.active = getU8(kid(r, 0x113B), 1) != 0;
            e.priority = qint32(getU32(kid(r, 0x110C)));
            // The 4th field (LI-Q3): the keying mode GET for channels ("INACTIVE"), "GFX" for GFX [V].
            // An Image channel: its kind (IC§2 [V]).
            e.fourth = kind == MediaKind::Gfx ? QStringLiteral("GFX") : kind == MediaKind::Image ? QStringLiteral("IMAGECHANNEL") : QStringLiteral("INACTIVE");
            out.append(e);
        }
    }
    return out;
}

QList<MediaEntry> dveSequence(Scene &s, bool all)
{
    // Background first, the DVE / HYBRID channels by ascending PRIORITY, the Foreground at
    // its FOREGROUND_GRAPHICS_PRIORITY (after the channels of the same or a lower priority,
    // GMA§2.5 [V order with 300; I placement]); a graphics target other than DVE leaves its
    // entry out (GMA§2.5 [V]) unless `all`.
    const codec::SceneVideoGlobals g = codec::decodeSceneVideoGlobals(s.document());
    QList<MediaEntry> out;
    MediaEntry bg;
    bg.id = QStringLiteral("BACKGROUND");
    bg.name = QStringLiteral("Background");
    bg.special = true;
    bg.priority = 1;
    if (all || g.backgroundGraphics())
        out.append(bg);
    QList<MediaEntry> ch;
    for (const MediaEntry &e : mediaEntries(s))
        if (e.target == codec::TargetDve || e.target == codec::TargetHybrid)
            ch.append(e);
    std::stable_sort(ch.begin(), ch.end(), [](const MediaEntry &a, const MediaEntry &b) { return a.priority < b.priority; });
    MediaEntry fg = bg;
    fg.id = QStringLiteral("FOREGROUND");
    fg.name = QStringLiteral("Foreground");
    fg.priority = g.foregroundPriority;
    int at = int(ch.size());
    for (int i = 0; i < ch.size(); ++i)
        if (ch[i].priority > fg.priority) {
            at = i;
            break;
        }
    if (all || g.foregroundGraphics())
        ch.insert(at, fg);
    out += ch;
    return out;
}

QList<MediaEntry> mediaList(Scene &s, const QString &list)
{
    QList<MediaEntry> out;
    const QList<MediaEntry> all = mediaEntries(s);
    if (list == QLatin1String("DVE"))
        return dveSequence(s, false);
    for (const MediaEntry &e : all) {
        const bool take = list == QLatin1String("TEXTURE") ? (e.target == codec::TargetTexture || e.target == codec::TargetHybrid)
                        : list == QLatin1String("HYBRID")  ? e.target == codec::TargetHybrid
                        : list == QLatin1String("INACTIVE") ? e.target == codec::TargetInactive
                                                            : false;
        if (take)
            out.append(e);
    }
    // The TEXTURE list has the Image channels first, before the Live entries (IC§2 [V]).
    if (list == QLatin1String("TEXTURE"))
        std::stable_partition(out.begin(), out.end(), [](const MediaEntry &e) { return e.kind == MediaKind::Image; });
    return out;
}

static QString entryText(const MediaEntry &e)
{
    return QStringLiteral("{ %1 %2 \"%3\" \"%4\" %5 }")
        .arg(e.id)
        .arg(e.active ? 1 : 0)
        .arg(e.name, e.special ? QString() : e.fourth)
        .arg(e.target == codec::TargetHybrid ? 1 : 0);
}

// The uuid of the scene a GFX record references (1801, GFX§3.2), empty without one.
static QString gfxRecordUuid(Scene &s, int n)
{
    const codec::GfxBlock b = codec::decodeGfxBlock(codec::mediaChannelRecord(s.document(), MediaKind::Gfx, n));
    if (!b.hasScene || b.sceneRef >= quint32(s.references.size()))
        return {};
    return s.references[int(b.sceneRef)].toEngineString(true);
}

QString mediaChannelLines(Runtime &rt, Scene &s, int firstIndex)
{
    // OVERVIEW*H_DATA lines of the used channels (LI§2.5 [V]): `{ 1/<k> LIVE <name> <ID> <TARGET> <4th>  { }  }`;
    // a GFX channel also with a scene (GFX§2.6 [V]), its scene's row below it.
    QString out;
    int k = firstIndex;
    for (const MediaEntry &e : mediaEntries(s)) {
        const bool gfxScene = e.kind == MediaKind::Gfx && !gfxRecordUuid(s, e.channel).isEmpty();
        if (e.target == codec::TargetInactive && !gfxScene)
            continue;
        const QString kind = QString::fromLatin1(codec::mediaKindInfo(e.kind).id);
        out += QStringLiteral("{ 1/%1 %2 %3 %4 %5 %6  { }  }\n").arg(++k).arg(kind, e.name, e.id, targetName(e.target), e.fourth);
        if (e.kind == MediaKind::Gfx)
            if (Scene *t = rt.scene(rt.gfx[size_t(e.channel)].instance))
                out += QStringLiteral("{ 1/%1/1 SCENE %2 %3 { } { } %4 }\n")
                           .arg(k)
                           .arg(t->name.isEmpty() ? Commands::loc(t->handle) : t->name, t->uuid.isEmpty() ? fmt::nullUuid() : t->uuid, Commands::loc(t->handle));
    }
    return out;
}

Reply Commands::mediaAssets(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    static const QStringList lists{QStringLiteral("DVE"), QStringLiteral("TEXTURE"), QStringLiteral("HYBRID"), QStringLiteral("INACTIVE")};
    const QString S = s.uuid.isEmpty() ? loc(s.handle) : s.uuid;
    if (steps.size() == 2 && lists.contains(steps[0]) && steps[1] == QLatin1String("DATA") && get) {
        const QList<MediaEntry> l = mediaList(s, steps[0]);
        QStringList parts;
        for (const MediaEntry &e : l)
            parts << entryText(e);
        if (steps[0] == QLatin1String("HYBRID")) {
            // The engine lists every hybrid entry twice (LI§2.5 [V]).
            QString out;
            for (const QString &p : std::as_const(parts))
                out += p + QStringLiteral("   ") + p + QStringLiteral("  ");
            return ok(out);
        }
        return ok(parts.join(u' '));
    }
    if (prop == QLatin1String("OVERVIEW*DATA") && get) {
        QString out;
        for (const MediaEntry &e : mediaEntries(s))
            if (e.target != codec::TargetInactive)
                out += QStringLiteral("{ %1 %2 \"%3\" \"%4\" %5 %6  } \n")
                           .arg(S, e.id, e.name, e.fourth, targetName(e.target), e.kind == MediaKind::Gfx ? gfxRecordUuid(s, e.channel) : e.name);
        return ok(out);
    }
    if (prop == QLatin1String("AVAILABLE") && get) {
        // Every name, also those in use (LI§2.5 [V]).
        const QString kind = c.args.value(0);
        QString out;
        auto add = [&](MediaKind k) {
            const codec::MediaKindInfo &i = codec::mediaKindInfo(k);
            for (int n = 1; n <= i.count; ++n)
                out += QString::fromLatin1(i.id) + QString::number(n) + u' ';
        };
        if (kind.isEmpty() || kind == QLatin1String("ALL")) {
            for (MediaKind k : {MediaKind::Gfx, MediaKind::Clip, MediaKind::Live, MediaKind::Super, MediaKind::Image, MediaKind::Aux})
                add(k);
            out += QStringLiteral("BACKGROUND FOREGROUND ");
        } else if (kind == QLatin1String("LIVE")) {
            add(MediaKind::Live);
        } else if (kind == QLatin1String("CLIP")) {
            add(MediaKind::Clip);
        } else if (kind == QLatin1String("GFX")) {
            add(MediaKind::Gfx);
        } else if (kind == QLatin1String("SUPERCHANNEL")) {
            add(MediaKind::Super);
        } else if (kind == QLatin1String("IMAGECHANNEL")) {
            add(MediaKind::Image);
        } else if (kind == QLatin1String("AUX")) {
            add(MediaKind::Aux);
        }
        return ok(out);
    }
    if (steps.size() == 1 && lists.mid(0, 3).contains(steps[0])) {
        const QString list = steps[0];
        if (v == QLatin1String("MULTI_SELECT"))
            return ok();
        if (v == QLatin1String("ADD")) {
            // Accepted with `<s> [<pos>] AFTER|BEFORE`; it changes nothing (LI§2.5 [V], LI-Q2).
            const QString last = c.args.value(c.args.size() - 1);
            if (c.args.size() < 2 || (last != QLatin1String("AFTER") && last != QLatin1String("BEFORE")))
                return fail(why::arguments());
            return ok();
        }
        if (v == QLatin1String("DELETE_ENTRY")) {
            const auto i = fmt::number(c.args.value(0));
            if (!i || c.args.size() != 1)
                return fail(why::arguments());
            const QList<MediaEntry> l = mediaList(s, list);
            const int idx = int(*i);
            if (idx < 0 || idx >= l.size() || l[idx].special)
                return ok();
            const MediaEntry &e = l[idx];
            // TARGET → INACTIVE [V]; a hybrid keeps its other use [I].
            quint32 t = codec::TargetInactive;
            if (e.target == codec::TargetHybrid && list == QLatin1String("DVE"))
                t = codec::TargetTexture;
            else if (e.target == codec::TargetHybrid && list == QLatin1String("TEXTURE"))
                t = codec::TargetDve;
            if (Element *r = codec::mediaChannelRecord(s.document(), e.kind, e.channel))
                setU32(ensureLeaf(r, 0x1102, u32Bytes(0)), t);
            s.side.remove(targetSideKey(codec::pictureOf(e.kind, e.channel)));
            m_rt.globalsChanged(s);
            return ok();
        }
        if (v == QLatin1String("MOVE_ENTRY") && list == QLatin1String("DVE")) {
            // `<from> <to> AFTER|BEFORE`; the priorities renumbered from 1 in list order (LI§2.5 [V]).
            const QString where = c.args.value(2);
            if (c.args.size() != 3 || (where != QLatin1String("AFTER") && where != QLatin1String("BEFORE")))
                return fail(why::arguments());
            const auto from = fmt::number(c.args.value(0)), to = fmt::number(c.args.value(1));
            if (!from || !to)
                return fail(why::arguments());
            QList<MediaEntry> l = mediaList(s, list);
            const int f = int(*from), t = int(*to);
            // Background stays first; the Foreground moves like a channel (GMA§2.5, AG "the
            // Foreground can be reordered") [I].
            const bool hasBg = !l.isEmpty() && l.first().id == QLatin1String("BACKGROUND");
            if (f < 0 || f >= l.size() || t < 0 || t >= l.size() || f == t || l[f].id == QLatin1String("BACKGROUND"))
                return ok();
            const MediaEntry moved = l[f];
            const MediaEntry anchor = l[t];
            l.removeAt(f);
            int at = 0;
            for (int i = 0; i < l.size(); ++i)
                if (l[i].id == anchor.id)
                    at = i;
            at += where == QLatin1String("AFTER") ? 1 : 0;
            at = std::clamp(at, hasBg ? 1 : 0, int(l.size()));
            l.insert(at, moved);
            // Renumbered from 1 in list order, Background = 1 (LI§2.5 [V]).
            const int base = hasBg ? 1 : 2;
            for (int i = hasBg ? 1 : 0; i < l.size(); ++i) {
                const quint32 pos = quint32(i + base);
                if (l[i].id == QLatin1String("FOREGROUND"))
                    setGraphicsField(s, 0x1003, 0x07E3, qint32(pos));
                else if (Element *r = codec::mediaChannelRecord(s.document(), l[i].kind, l[i].channel))
                    setU32(ensureLeaf(r, 0x110C, u32Bytes(0)), pos);
            }
            m_rt.globalsChanged(s);
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    // DVE_CHANNEL*<i>*<PROP>, TEXTURE_CHANNEL*…, HYBRID_CHANNEL*… by 0-based list index (LI§2.5).
    if (steps.size() >= 3 && (steps[0] == QLatin1String("DVE_CHANNEL") || steps[0] == QLatin1String("TEXTURE_CHANNEL")
                              || steps[0] == QLatin1String("HYBRID_CHANNEL"))) {
        const QString list = steps[0].left(steps[0].indexOf(u'_'));
        bool okn = false;
        const int i = steps[1].toInt(&okn);
        auto notInit = [&] {
            return fail(QStringLiteral("Property ") + steps[0] + QStringLiteral("*%1... has not been initialized yet with location: ") + steps[1]);
        };
        if (!okn)
            return list == QLatin1String("DVE") ? notInit() : fail(why::invalidCommand(v));
        const QList<MediaEntry> l = mediaList(s, list);
        if (i < 0 || i >= l.size())
            return notInit();
        const MediaEntry &e = l[i];
        const QString rest = steps.mid(2).join(u'*');
        if (e.special) {
            if (get && rest == QLatin1String("CHANNEL_NAME"))
                return ok(e.name);
            if (get && rest == QLatin1String("TARGET"))
                return ok(QStringLiteral("INACTIVE")); // Foreground [V]
            if (get && rest == QLatin1String("ACTIVE"))
                return ok(QStringLiteral("1"));
            return fail(why::invalidCommand(v));
        }
        if (e.kind == MediaKind::Gfx) {
            ParsedCommand d = c;
            d.steps = QStringList{loc(s.handle), QStringLiteral("GFX"), QString::number(e.channel)} + steps.mid(2);
            return gfxChannel(s, d, 1);
        }
        if (e.kind == MediaKind::Image) {
            ParsedCommand d = c;
            d.steps = QStringList{loc(s.handle), QStringLiteral("IMAGECHANNEL"), QString::number(e.channel)} + steps.mid(2);
            return imageChannel(s, d, 1);
        }
        if (e.kind == MediaKind::Live || e.kind == MediaKind::Clip) {
            ParsedCommand d = c;
            const bool clip = e.kind == MediaKind::Clip;
            d.steps = QStringList{loc(s.handle), QStringLiteral("VIDEO"), clip ? QStringLiteral("CLIPIN") : QStringLiteral("VIDEOIN"), QString::number(e.channel)}
                      + steps.mid(2);
            return liveChannel(s, e.channel, d, 4, e.kind);
        }
        // Other kinds: the common fields, read only (LI§1.3: kept, not implemented).
        if (get && rest == QLatin1String("CHANNEL_NAME"))
            return ok(e.name);
        if (get && rest == QLatin1String("TARGET"))
            return ok(targetName(e.target));
        if (get && rest == QLatin1String("ACTIVE"))
            return ok(e.active ? QStringLiteral("1") : QStringLiteral("0"));
        if (get && rest == QLatin1String("PRIORITY"))
            return ok(QString::number(e.priority));
        return fail(why::notAvailable());
    }
    if (prop == QLatin1String("OVERVIEW*H_DATA") && get)
        return ok(mediaOverview(m_rt, s)); // with the channel lines (mediaChannelLines)
    return fail(why::invalidCommand(v));
}

// --- the channel image objects (LI§2.2) ---------------------------------------------------

Reply Commands::liveImageObject(int n, ParsedCommand &c, int first)
{
    const QString prop = c.steps.mid(first).join(u'*');
    if (c.verb != QLatin1String("GET"))
        return fail(why::invalidCommand(c.verb));
    const Handle h = m_rt.liveImageHandle(n);
    if (prop == QLatin1String("NAME"))
        return ok(codec::mediaShortName(n));
    if (prop == QLatin1String("LOCATION_PATH"))
        return ok(QStringLiteral("IMAGE*") + loc(h));
    if (prop == QLatin1String("OBJECT_TYPE"))
        return ok(QStringLiteral("PICTURE"));
    if (prop == QLatin1String("UUID"))
        return ok(fmt::nullUuid());
    if (prop == QLatin1String("SIZE")) {
        const QSize r = codec::pictureKind(n) == MediaKind::Clip ? QSize(1920, 1080) : render::live::resolution(n);
        return ok(QStringLiteral("%1 %2").arg(r.width()).arg(r.height()));
    }
    return fail(why::invalidCommand(c.verb));
}

// --- texture assignment (LI§2.1, §3.1) ----------------------------------------------------

Reply Commands::assignLiveTexture(Container &k, int n, bool imageSet)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    Element *rec = liveRecord(*s, n);
    const quint32 target = getU32(kid(rec, 0x1102));
    if (imageSet && target == codec::TargetDve)
        return fail(QStringLiteral("Media asset is already used as DVE!"));
    Element *c = &k.mut().el;
    if (!model::has(c, 0x0322)) {
        // The parts texture with its edits reverted (NP§4.3), as for an image.
        const Element *tpl = m_rt.templates().partsContainer(QStringLiteral("parts_v3b"), QStringLiteral("tex"));
        if (!tpl || !tpl->child(0x0322))
            return fail(why::notAvailable());
        const int f = c->childIndex(0x0323);
        c->insertChild(c->partOfChild(f + 1), *tpl->child(0x0322));
        Element *t = path(c, {0x0322, 0x0770});
        setU32(kid(t, 0x077F), 1);
        setU32(kid(t, 0x0780), 0x2901);
        const float zero[2] = {0, 0};
        setVec(kid(t, 0x077A), zero, 2);
    }
    setU8(kid(c, 0x0323), 1);
    // 078B holds the name (0778) instead of a reference (0004) (LI§3.1).
    Element *holder = path(c, {0x0322, 0x0770, 0x078B});
    if (!holder)
        return fail(why::notAvailable());
    removeChildren(holder, 0x0004);
    removeChildren(holder, 0x0778);
    holder->appendChild(Element::leaf(0x0778, stringBytes(codec::mediaImageName(n))));
    ContainerData &d = k.mut();
    if (!d.objects.contains(QStringLiteral("TEXTURE")))
        renewObject(m_rt, k, QStringLiteral("TEXTURE"), Obj::Texture);
    d.objects.insert(QStringLiteral("IMAGE"), m_rt.liveImageHandle(n));
    if (imageSet && rec && target != codec::TargetHybrid) {
        setU32(ensureLeaf(rec, 0x1102, u32Bytes(0)), codec::TargetTexture);
        s->side.remove(targetSideKey(n));
        m_rt.globalsChanged(*s);
    }
    m_rt.containerChanged(k);
    return ok();
}

bool Commands::writeLiveSlot(Container &k, Element *slotValue, int n, bool *refused)
{
    // <0410 <0006 class 0x0126> <0770 <0007 [1] <0410 "LIVE<n>">>>> (LI§3.2); TARGET → TEXTURE.
    Scene *s = m_rt.scene(k.scene);
    Element *rec = s ? liveRecord(*s, n) : nullptr;
    const quint32 target = getU32(kid(rec, 0x1102));
    if (target == codec::TargetDve) {
        *refused = true; // as `IMAGE SET` (LI§2.1 [I] for the slot form)
        return false;
    }
    *refused = false;
    if (!slotValue)
        return false;
    slotValue->children.clear();
    slotValue->parts.clear();
    QByteArray h(6, '\0');
    qToLittleEndian<quint32>(codec::MediaAssetSlotClass, h.data() + 2);
    slotValue->appendChild(Element::leaf(0x0006, h));
    Element t(0x0770);
    Element entry = Element::leaf(0x0007, u32Bytes(1));
    entry.appendChild(Element::leaf(0x0410, stringBytes(codec::mediaShortName(n))));
    t.appendChild(std::move(entry));
    slotValue->appendChild(std::move(t));
    if (rec && target != codec::TargetHybrid) {
        setU32(ensureLeaf(rec, 0x1102, u32Bytes(0)), codec::TargetTexture);
        s->side.remove(targetSideKey(n));
        m_rt.globalsChanged(*s);
    }
    return true;
}

// The classic texture's reads of a Live channel (LI§2.2); nullopt: not one of them.
std::optional<Reply> Commands::liveTextureRead(Container &k, const QString &prop)
{
    const int n = liveTextureChannel(k);
    if (n <= 0)
        return std::nullopt;
    const Handle h = m_rt.liveImageHandle(n);
    if (prop == QLatin1String("IMAGE"))
        return ok(QStringLiteral("IMAGE*") + loc(h));
    if (prop == QLatin1String("NAME") || prop == QLatin1String("IMAGE*NAME"))
        return ok(codec::mediaShortName(n));
    if (prop == QLatin1String("IMAGE*OBJECT_ID"))
        return ok(loc(h));
    if (prop == QLatin1String("INFO")) {
        // `1920 1080 0` for a Clip channel even with RESOLUTION 0 0 (CL§1.4 [V]).
        const QSize r = codec::pictureKind(n) == MediaKind::Clip ? QSize(1920, 1080) : render::live::resolution(n);
        return ok(QStringLiteral("%1 %2 0").arg(r.width()).arg(r.height()));
    }
    if (prop == QLatin1String("DATA")) {
        // LI§2.2 [V]: the texture's values with the channel handle and its name in braces.
        auto g = [&](const char *p) {
            ParsedCommand q = ParsedCommand::parse(QStringLiteral("%1*TEXTURE*%2 GET").arg(loc(k.handle), QLatin1String(p)));
            return classicTexture(k, q, 2).payload;
        };
        const Element *t = path(&k.get().el, {0x0322, 0x0770});
        const auto pos = getVec(kid(t, 0x077A), 2), rot = getVec(kid(t, 0x077C), 3), scl = getVec(kid(t, 0x077D), 2, {1, 1, 1, 1});
        const auto cen = getVec(kid(t, 0x0772), 2);
        const QString nums = QStringList{fmt::fixed(pos[0]), fmt::fixed(pos[1]), fmt::fixed(rot[0]), fmt::fixed(rot[1]), fmt::fixed(rot[2]),
                                         fmt::fixed(scl[0]), fmt::fixed(scl[1]), fmt::fixed(cen[0]), fmt::fixed(cen[1]), fmt::fixed(0)}
                                 .join(u' ');
        return ok(QStringLiteral("%1  %2  %3 %4  %5  %6   %7  %8  %9 {%10}  {} {}  %11  QUALITY  %12   NO NO  1   0   0   %13   0  0   %14   %15")
                      .arg(nums, g("EFFECT_TYPE"), g("ACTIVE"), fmt::fixed(g("BLEND_VALUE").toDouble()), g("MAPPING"), g("ENVIRONMENT"), g("QUALITY"),
                           g("WRAP"), loc(h))
                      .arg(codec::mediaShortName(n))
                      .arg(g("COMBINE"), g("COMPRESSION"), g("SOURCE_UNIT"), g("DISPLAY_COMPONENT"),
                           [&] {
                               const auto col = getVec(kid(t, 0x078E), 4, {1, 1, 1, 1});
                               return fmt::fixedList({col[0], col[1], col[2], col[3]});
                           }()));
    }
    return std::nullopt;
}

// --- MAIN / CONFIGURATION reads (LI§2.7, §2.8) ------------------------------------------

std::optional<Reply> Commands::liveMainRead(ParsedCommand &c)
{
    if (c.verb != QLatin1String("GET"))
        return std::nullopt;
    const QString loc = c.location;
    static const QHash<QString, QString> hw{
        {QStringLiteral("MAIN*HARDWARE*NUMBER_VIDEOIN_CHANNELS"), QStringLiteral("32")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_VIDEO_INPUTS"), QStringLiteral("148")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_LIVEIN_CHANNELS"), QStringLiteral("32")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_CLIPIN_CHANNELS"), QStringLiteral("32")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_STREAMIN_CHANNELS"), QStringLiteral("16")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_GFX_CHANNELS"), QStringLiteral("32")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_SUPER_CHANNELS"), QStringLiteral("16")},
        {QStringLiteral("MAIN*HARDWARE*NUMBER_IMAGE_CHANNELS"), QStringLiteral("32")},
        {QStringLiteral("MAIN*HARDWARE*SUPPORTED_INPUT_TYPES"), QStringLiteral("{ Inactive }")},
        {QStringLiteral("MAIN*HARDWARE*VIDEO_OUTPUT"), QStringLiteral("VIDEO_HARDWARE_DEFAULT")},
    };
    if (auto it = hw.constFind(loc); it != hw.cend())
        return ok(*it);
    if (!loc.startsWith(QLatin1String("CONFIGURATION*")))
        return std::nullopt;
    const QString key = loc.mid(14);
    if (key == QLatin1String("VIDEO*INPUT_TEXTURE_INACTIVE_MODE"))
        return ok(render::live::inactiveMode() == render::live::InactiveMode::Transparent ? QStringLiteral("1") : QStringLiteral("0"));
    static const QRegularExpression input(QStringLiteral("^VIDEO\\*INPUT(\\d+)$")), alpha(QStringLiteral("^VIDEO\\*INPUT\\*(\\d+)\\*CONTAINS_ALPHA$")),
        active(QStringLiteral("^LIVE\\*INPUT\\*(\\d+)\\*ACTIVE$")), target(QStringLiteral("^SCENE_DEFAULTS\\*(?:LIVE|VIDEO)_CHANNEL_TARGET\\*(\\d+)$")),
        prio(QStringLiteral("^SCENE_DEFAULTS\\*(?:LIVE|VIDEO)_CHANNEL_PRIORITY\\*(\\d+)$")), chan(QStringLiteral("^CHANNELS\\*LIVEIN_(\\d+)\\*(.+)$"));
    if (input.match(key).hasMatch())
        return ok(QStringLiteral("AUTO"));
    if (alpha.match(key).hasMatch())
        return ok(QStringLiteral("0"));
    if (active.match(key).hasMatch())
        return ok(QStringLiteral("1"));
    if (target.match(key).hasMatch())
        return ok(QStringLiteral("INACTIVE"));
    // GFX§2.6, §5.4: the new-scene defaults of the GFX channels (`*33` answers too [V]).
    static const QRegularExpression gfxTarget(QStringLiteral("^SCENE_DEFAULTS\\*GFX_CHANNEL_TARGET\\*(\\d+)$")),
        gfxPrio(QStringLiteral("^SCENE_DEFAULTS\\*GFX_CHANNEL_PRIORITY\\*(\\d+)$"));
    if (gfxTarget.match(key).hasMatch())
        return ok(QStringLiteral("INACTIVE"));
    if (const auto m = gfxPrio.match(key); m.hasMatch())
        return ok(QString::number(codec::GfxPictureBase + m.captured(1).toInt()));
    if (key == QLatin1String("COMMUNICATION*GFX_CHANNEL_TCP_PORT") || key == QLatin1String("COMMUNICATION*SUPER_CHANNEL_TCP_PORT"))
        return ok(QStringLiteral("NONE")); // no ports in the in-process backend
    if (const auto m = prio.match(key); m.hasMatch())
        return ok(m.captured(1));
    if (key == QLatin1String("VIDEO*DELAY"))
        return ok(QStringLiteral("2"));
    if (key == QLatin1String("SCENE_DEFAULTS*VIDEO_CHANNEL_PRIORITY_VALUES")) {
        // LI§2.8 [V]: the 148 default priorities in record order.
        QStringList v;
        for (int i = 1; i <= 8; ++i)
            v << QString::number(i);
        for (int i = 33; i <= 48; ++i)
            v << QString::number(i);
        for (int i = 9; i <= 24; ++i)
            v << QString::number(i);
        for (int i = 65; i <= 80; ++i)
            v << QString::number(i);
        for (int i = 97; i <= 104; ++i)
            v << QString::number(i);
        for (int i = 113; i <= 128; ++i)
            v << QString::number(i);
        while (v.size() < 148)
            v << QStringLiteral("1");
        return ok(v.join(QStringLiteral("   ")));
    }
    if (const auto m = chan.match(key); m.hasMatch()) {
        // The engine's per-channel keys (LI§2.8 [V]), its defaults: the original's page mirrored read only.
        const int n = m.captured(1).toInt();
        static const QHash<QString, QString> d{
            {QStringLiteral("TYPE"), QStringLiteral("Inactive")}, {QStringLiteral("VIDEOSYSTEM"), QStringLiteral("AUTO")},
            {QStringLiteral("COLORIMETRY"), QStringLiteral("AUTO")}, {QStringLiteral("BPC"), QStringLiteral("8")},
            {QStringLiteral("CONTAINSALPHA"), QStringLiteral("0")}, {QStringLiteral("CONNECTOR"), QStringLiteral("2")},
            {QStringLiteral("VIDEODELAYDVE"), QStringLiteral("2")}, {QStringLiteral("VIDEODELAYTEXTURE"), QStringLiteral("4")},
            {QStringLiteral("AUDIOENABLE"), QStringLiteral("1")}, {QStringLiteral("AUDIOCHANNELS"), QStringLiteral("2_channels")},
            {QStringLiteral("AUDIODELAYDVE"), QStringLiteral("4")}, {QStringLiteral("AUDIODELAYTEXTURE"), QStringLiteral("4")},
            {QStringLiteral("VBIENABLE"), QStringLiteral("0")}, {QStringLiteral("VBIDELAYDVE"), QStringLiteral("4")},
            {QStringLiteral("VBIDELAYTEXTURE"), QStringLiteral("4")}, {QStringLiteral("DELAYAFTERINPUTGRAPH"), QStringLiteral("0")},
            {QStringLiteral("MULTICONNECTORMODE"), QString()}, {QStringLiteral("3GLEVELB"), QStringLiteral("0")},
            {QStringLiteral("ALLOWSUPERBLACK"), QStringLiteral("1")}, {QStringLiteral("ALLOWSUPERWHITE"), QStringLiteral("1")},
            {QStringLiteral("CHROMACLIPPING"), QStringLiteral("0")}, {QStringLiteral("KEYAPPLYOFFSET"), QStringLiteral("0")},
            {QStringLiteral("KEYUPSCALELUMA"), QStringLiteral("1")}, {QStringLiteral("KEYINVERTLUMA"), QStringLiteral("0")},
            {QStringLiteral("BRIGHTNESS"), QStringLiteral("0.00")}, {QStringLiteral("LUMAGAIN"), QStringLiteral("1.00")},
            {QStringLiteral("HUE"), QStringLiteral("0.00")}, {QStringLiteral("SATURATION"), QStringLiteral("1.00")},
            {QStringLiteral("NDICHANNEL"), QStringLiteral("None")}, {QStringLiteral("REDUNDANCY"), QStringLiteral("0")},
            {QStringLiteral("ENABLEDSTATE"), QStringLiteral("0")}, {QStringLiteral("RTP*URL"), QStringLiteral("0.0.0.0")},
            {QStringLiteral("RTP*NICADDRESS"), QStringLiteral("0.0.0.0")}, {QStringLiteral("RTP*REMOTEURL"), QStringLiteral("0.0.0.0")},
            {QStringLiteral("RTP*SRCUDPPORT"), QStringLiteral("0")}, {QStringLiteral("RTP*CONNECTIONMODE"), QStringLiteral("LISTENER")},
            {QStringLiteral("RTP*SECONDSTOWAITFORCONNECTION"), QStringLiteral("10")}, {QStringLiteral("RTP*MILLISECONDSOFLATENCY"), QStringLiteral("120")},
            {QStringLiteral("RTP*ACCESSUNITALIGNEDINPUT"), QStringLiteral("1")}, {QStringLiteral("RTP*DISABLEAVSYNC"), QStringLiteral("1")},
            {QStringLiteral("RTP*USESWDECODING"), QStringLiteral("0")},
            {QStringLiteral("DATA"), QStringLiteral("{\"DefaultValues\":{\"Modifiable\":true,\"Tooltip\":\"\",\"TriggerRefresh\":false}}")},
        };
        const QString k = m.captured(2);
        if (k == QLatin1String("SHMKEY"))
            return ok(QStringLiteral("viz_in_01_%1").arg(n, 2, 10, QLatin1Char('0')));
        if (auto it = d.constFind(k); it != d.cend())
            return ok(*it);
        return fail(why::invalidCommand(c.verb));
    }
    return std::nullopt;
}

} // namespace obc::native
