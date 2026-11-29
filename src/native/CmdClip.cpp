// Clip channels as scenes use them (specs/render/clip-channels.md CL§1–§4): the clip
// player part of `#S*VIDEO*CLIPIN*<n>` (the common media-asset part is CmdLive.cpp's,
// CL§1.4), the clip block 1201 … 120D of the Clip records (CL§3.2), `INFO GET`
// (CL§2.6), the scene's clip settings (CL§2.7), the configuration reads (CL§2.8),
// OBC's `CONFIGURATION*OBC_CLIPIN*…` keys (clip-players.md CP§4) and the stage clip
// keys `CVKeyframeTarga3200Clip` (CL§4). Without a player for the channel
// (ClipPlayerControl) the replies are those the original gave with its channels
// INACTIVE; with one they come from OBC's player.
#include "ClipPlayerControl.h"
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Props.h"
#include "Stage.h"

#include "codec/LiveChannels.h"

#include <QRegularExpression>
#include <QtEndian>

#include <cmath>
#include <cstring>

namespace obc::native {

using namespace el;
using codec::MediaKind;

namespace {

// The clip block's file order (CL§3.2) and defaults.
struct ClipField {
    quint16 id;
    QByteArray def;
};

QByteArray f64Of(double d)
{
    QByteArray b(8, '\0');
    std::memcpy(b.data(), &d, 8);
    return b;
}

const QList<ClipField> &clipFields()
{
    static const QList<ClipField> f{
        {0x1201, QByteArray(1, '\0')},     {0x1202, QByteArray(2, '\0')},       {0x1203, f64Of(0)},
        {0x1204, f64Of(0)},                {0x1205, QByteArray(1, '\1')},       {0x1207, QByteArray(1, '\0')},
        {0x1208, f64Of(1)},                {0x1209, QByteArray(1, '\0')},       {0x120A, f64Of(0)},
        {0x120B, f64Of(codec::ClipUnsetLoopOut)}, {0x120C, u32Bytes(0)},        {0x120D, u32Bytes(0)},
    };
    return f;
}

// A clip-block field, inserted in its file place when an older record lacks it.
Element *clipLeaf(Element *rec, quint16 id)
{
    if (!rec)
        return nullptr;
    if (Element *e = kid(rec, id))
        return e;
    const QList<ClipField> &fields = clipFields();
    QByteArray def;
    int after = -1;
    for (const ClipField &f : fields) {
        if (f.id == id) {
            def = f.def;
            break;
        }
        if (const int i = indexOf(rec, f.id); i >= 0)
            after = i;
    }
    int at = after >= 0 ? after + 1 : indexOf(rec, 0x0223);
    if (at < 0)
        at = indexOf(rec, 0x2101);
    Element &e = at >= 0 ? rec->insertChild(rec->partOfChild(at), Element::leaf(id, def)) : rec->appendChild(Element::leaf(id, def));
    return &e;
}

double f64(const Element *e, double def)
{
    if (!e)
        return def;
    const QByteArray p = e->payload();
    if (p.size() < 8)
        return def;
    double d = 0;
    std::memcpy(&d, p.constData(), 8);
    return d;
}

// Timecodes (CL§2.3): `hh:mm:ss:ff` at the output frame rate.
struct Tc {
    double h = 0, m = 0, s = 0, f = 0;
};
std::optional<Tc> parseTc(const QString &textIn)
{
    const QString text = textIn.trimmed();
    static const QRegularExpression re(QStringLiteral("^(\\d+):(\\d+):(\\d+)[:;.](\\d+)$"));
    const auto m = re.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    return Tc{m.captured(1).toDouble(), m.captured(2).toDouble(), m.captured(3).toDouble(), m.captured(4).toDouble()};
}

// A channel's timecode in seconds as the engine stores it: whole seconds plus frames ×
// f32(1 / rate) (CL§3.2: 0:03 → 0.11999999731779099, 1:11 → 1.4399999901652336 [V]).
std::optional<double> channelSeconds(const QString &text, double fps)
{
    if (const auto t = parseTc(text))
        return t->h * 3600 + t->m * 60 + t->s + t->f * double(float(1.0 / fps));
    return std::nullopt;
}

// A stage key's timecode in seconds (CL§4.4: 0:05 → 0.2 exactly [V]).
std::optional<double> keySeconds(const QString &text, double fps)
{
    if (const auto t = parseTc(text))
        return t->h * 3600 + t->m * 60 + t->s + t->f / fps;
    return std::nullopt;
}

QString tcText(double seconds, double fps)
{
    const int rate = std::max(1, int(std::lround(fps)));
    qint64 frames = qint64(std::llround(std::max(0.0, seconds) * fps));
    const qint64 ff = frames % rate;
    qint64 secs = frames / rate;
    const qint64 ss = secs % 60, mm = (secs / 60) % 60, hh = secs / 3600;
    return QStringLiteral("%1:%2:%3:%4").arg(hh, 2, 10, QLatin1Char('0')).arg(mm, 2, 10, QLatin1Char('0')).arg(ss, 2, 10, QLatin1Char('0')).arg(ff, 2, 10, QLatin1Char('0'));
}

const QStringList &repeatNames()
{
    static const QStringList n{QStringLiteral("NONE"), QStringLiteral("FIELD"), QStringLiteral("FRAME")};
    return n;
}

QString repeatName(quint32 v)
{
    return v < 3 ? repeatNames()[int(v)] : QStringLiteral("NONE");
}

bool loopOutUnset(double v)
{
    return v >= 1e300 || v >= codec::ClipUnsetLoopOut * 0.5;
}

QString unquoted(QString s)
{
    s = s.trimmed();
    if (s.size() >= 2 && s.front() == u'"' && s.back() == u'"')
        s = s.mid(1, s.size() - 2);
    return s;
}

QString rtKey(int n, const char *what)
{
    return QStringLiteral("LIVE_RT*CLIPIN*%1*%2").arg(n).arg(QLatin1String(what));
}

} // namespace

bool Commands::clipAvailable(int n) const
{
    ClipPlayerControl *pc = m_in.clipPlayerControl();
    return pc && pc->available(n);
}

QString Commands::clipSceneName(const Scene &s) const
{
    QString folder = s.folder;
    if (!folder.startsWith(u'/'))
        folder.prepend(u'/');
    if (!folder.endsWith(u'/'))
        folder += u'/';
    return s.name.isEmpty() ? QString() : folder + s.name;
}

// The player settings of channel n as the scene holds them (CL§2.3, §3.2).
static ClipPlayerParams sceneParams(Scene &s, int n)
{
    const Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Clip, n);
    const codec::ClipBlock b = codec::decodeClipBlock(rec);
    ClipPlayerParams p;
    p.autorun = b.autorun;
    p.repeatMode = int(b.repeatMode);
    p.upscaleLuma = b.upscaleLuma;
    p.speed = b.speed;
    p.loopMode = s.side.value(rtKey(n, "LOOP_MODE")) == QLatin1String("1");
    p.loopOnContinue = s.side.value(rtKey(n, "LOOP_ON_CONTINUE")) == QLatin1String("1");
    p.loopIn = b.loopIn;
    p.loopOut = loopOutUnset(b.loopOut) ? -1 : b.loopOut;
    p.loopCount = s.side.contains(rtKey(n, "LOOPCOUNT")) ? s.side.value(rtKey(n, "LOOPCOUNT")).toInt() : int(qint32(b.loopCount));
    return p;
}

QString Commands::clipChannelData(Scene &s, int n)
{
    // CL§2.4: the clip layout; the common fields from the same GETs as Live.
    auto g = [&](const char *p) {
        ParsedCommand q = ParsedCommand::parse(QStringLiteral("%1*VIDEO*CLIPIN*%2*%3 GET").arg(loc(s.handle)).arg(n).arg(QLatin1String(p)));
        return liveChannel(s, n, q, 4, MediaKind::Clip).payload;
    };
    Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Clip, n);
    const codec::ClipBlock b = codec::decodeClipBlock(rec);
    ClipPlayerControl *pc = m_in.clipPlayerControl();
    const QString given = clipAvailable(n) ? b.name : s.side.value(rtKey(n, "NAME"));
    QString expanded = given;
    if (pc && expanded.startsWith(QLatin1String("<clip_root>"), Qt::CaseInsensitive)) {
        QString root = pc->configGet(QStringLiteral("OBC_CLIPIN*ROOT")).value_or(QString()).section(u';', 0, 0);
        if (!root.isEmpty() && !root.endsWith(u'/'))
            root += u'/';
        expanded = root + expanded.mid(11);
    }
    QStringList f{QString::number(n - 1), g("TARGET"), g("POS_X"), g("POS_Y"), g("SIZE_X"), g("SIZE_Y")};
    for (const char *p : {"CROP_LEFT", "CROP_RIGHT", "CROP_TOP", "CROP_BOTTOM", "ALPHA", "PRIORITY", "ACTIVE"})
        f << g(p);
    f << QString::number(b.autorun ? 1 : 0) << u'{' + expanded + u'}' << QStringLiteral("00:00:00:00") << QStringLiteral("00:00:00:00")
      << QStringLiteral("00:00:00:00") << QStringLiteral("RGBA") << g("AUDIO_VOLUME") << g("KEYING_MODE") << QStringLiteral("0") << u'{' + given + u'}'
      << QString::number(b.flag1205) << QStringLiteral("0") << QString::number(b.upscaleLuma ? 1 : 0) << QString::number(b.speed, 'f', 3)
      << repeatName(b.repeatMode);
    f << QStringLiteral("0 0 0 0 0 0 0 0 0 0 0 0 -1 0 {} {} 0 0 0 0 0");
    return f.join(u' ');
}

std::optional<Reply> Commands::clipChannel(Scene &s, int n, ParsedCommand &c, int first)
{
    QStringList steps = c.steps.mid(first);
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    bool pending = false;
    if (steps.value(0) == QLatin1String("PENDING")) {
        pending = true;
        steps.removeFirst();
    }
    // The deprecated CLIP_* names (CL§2.2): routed to the new ones.
    static const QStringList aliased{QStringLiteral("CONTROL"), QStringLiteral("NAME"),      QStringLiteral("CUE"),        QStringLiteral("IN"),
                                     QStringLiteral("OUT"),     QStringLiteral("LENGTH"),    QStringLiteral("POSITION"),   QStringLiteral("LOOP_MODE"),
                                     QStringLiteral("REPEAT_MODE"), QStringLiteral("SPEED"), QStringLiteral("UPSCALE_LUMA"), QStringLiteral("AUTORUN"),
                                     QStringLiteral("NAME_B2B"), QStringLiteral("NAME_RELATIVE")};
    if (steps.value(0).startsWith(QLatin1String("CLIP_")) && aliased.contains(steps[0].mid(5)))
        steps[0] = steps[0].mid(5);
    const QString prop = steps.join(u'*');
    Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Clip, n);
    ClipPlayerControl *pc = m_in.clipPlayerControl();
    const bool avail = pc && pc->available(n);
    const double fps = m_rt.frameRate > 0 ? m_rt.frameRate : 25;
    const QString scene = clipSceneName(s);
    auto changed = [&] { m_rt.globalsChanged(s); };
    auto pushParams = [&] {
        if (avail)
            pc->setParams(n, sceneParams(s, n));
    };
    auto zeroTc = [] { return ok(QStringLiteral("00:00:00:00")); };
    auto boolArg = [&] {
        const auto x = fmt::number(c.args.value(0));
        return x && *x == 1;
    };

    if (pending) {
        // CL§2.3: the pending player's values (not stored); other names are not pending ones.
        static const QStringList valid{QStringLiteral("CUE"),       QStringLiteral("IN"),          QStringLiteral("OUT"),     QStringLiteral("INOUT"),
                                       QStringLiteral("LOOP_MODE"), QStringLiteral("NAME"),        QStringLiteral("REPEAT_MODE"), QStringLiteral("SPEED"),
                                       QStringLiteral("SUPPORT"),   QStringLiteral("UPSCALE_LUMA"), QStringLiteral("CONTROL"),   QStringLiteral("QUEUE")};
        if (!valid.contains(steps.value(0)) || steps.size() > 1)
            return fail(why::invalidCommand(v));
        if (prop == QLatin1String("NAME")) {
            if (get)
                return ok(avail ? pc->read(n, QStringLiteral("PENDING*NAME")) : QString());
            if (set) {
                const QString name = unquoted(c.args.value(0));
                if (avail) {
                    const double in = c.args.size() >= 3 ? channelSeconds(c.args.value(1), fps).value_or(-1) : -1;
                    const double out = c.args.size() >= 3 ? channelSeconds(c.args.value(2), fps).value_or(-1) : -1;
                    pc->loadPending(n, name, in, out, scene);
                }
                return ok(); // not stored (CL§3.2 [V]: Clip21 of obc_cl_c unchanged)
            }
        }
        if (prop == QLatin1String("CONTROL")) {
            static const QStringList verbs{QStringLiteral("PLAY"),  QStringLiteral("PAUSE"), QStringLiteral("CONTINUE"), QStringLiteral("STOP"),
                                           QStringLiteral("FLUSH"), QStringLiteral("SWAP"),  QStringLiteral("SWAP_EOF")};
            if (!verbs.contains(v))
                return fail(why::invalidCommand(v));
            if (avail)
                pc->control(n, v, true);
            return ok();
        }
        if (prop == QLatin1String("SUPPORT") && get)
            return ok(avail ? QStringLiteral("1") : QStringLiteral("0"));
        if (prop == QLatin1String("QUEUE"))
            return ok();
        if (get) {
            if (prop == QLatin1String("INOUT"))
                return ok(QStringLiteral("00:00:00:00 00:00:00:00"));
            if (prop == QLatin1String("CUE") || prop == QLatin1String("IN") || prop == QLatin1String("OUT"))
                return zeroTc();
            if (prop == QLatin1String("REPEAT_MODE"))
                return ok(QStringLiteral("NONE"));
            return ok(QStringLiteral("0"));
        }
        if (set) {
            if (prop == QLatin1String("INOUT") || prop == QLatin1String("CUE"))
                return ok(c.args.join(u' '));
            if (prop == QLatin1String("IN") || prop == QLatin1String("OUT"))
                return zeroTc();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }

    // --- load ----------------------------------------------------------------------------
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(avail ? pc->read(n, QStringLiteral("NAME")) : QString());
        if (v == QLatin1String("CUE")) {
            // Append to the queue (AG "Video Clip Queue Commands").
            if (avail)
                pc->queue(n, QStringLiteral("INSERT"), c.args, fps, scene);
            return ok();
        }
        if (!set)
            return fail(why::invalidCommand(v));
        const QString name = unquoted(c.args.value(0));
        const std::optional<double> in = c.args.size() >= 3 ? channelSeconds(c.args.value(1), fps) : std::nullopt;
        const std::optional<double> out = c.args.size() >= 3 ? channelSeconds(c.args.value(2), fps) : std::nullopt;
        if (!rec)
            return ok();
        const quint32 target = getU32(kid(rec, 0x1102));
        // The media library reads the clip's length (works without a player, CL§2.6 [V]).
        const ClipMedia media = pc && !name.isEmpty() ? pc->probe(name, scene) : ClipMedia{};
        const double length = media.ok && !media.still ? media.length() : codec::ClipUnboundedOut;
        if (!avail && target != codec::TargetInactive) {
            // A channel in use without a player: the load fails (CL-Q2 [I] from obc_cl_b Clip1).
            Element *flag = clipLeaf(rec, 0x1205);
            if (getU8(flag) == 0)
                setF64(clipLeaf(rec, 0x1208), 0);
            setU8(flag, 0);
            s.side.remove(rtKey(n, "NAME"));
            changed();
            return ok();
        }
        setF64(clipLeaf(rec, 0x1203), in ? *in : 0.0); // the in point of the new clip (CL§3.2 [V obc_cl_b Clip5])
        setF64(clipLeaf(rec, 0x1204), out ? *out : length);
        // A load resets SPEED and UPSCALE_LUMA (CL§3.2 [I] from obc_cl_b Clip5: both set before
        // its CLIP_NAME SET, neither saved; REPEAT_MODE and AUTORUN kept).
        setF64(clipLeaf(rec, 0x1208), 1.0);
        setU8(clipLeaf(rec, 0x1207), 0);
        if (avail) {
            setString(clipLeaf(rec, 0x1202), name); // CL-Q1 [I]: the name as given
            setU8(clipLeaf(rec, 0x1205), media.ok ? 1 : 0);
            pc->load(n, name, in.value_or(-1), out.value_or(-1), sceneParams(s, n), scene);
        } else if (getU8(kid(rec, 0x1201)) != 0) {
            // AUTORUN asks the missing player to play: the load fails, the name goes (CL-Q2 [I] from
            // obc_cl_b Clip5: 1205 = 0 and DATA without a name, the length read).
            setU8(clipLeaf(rec, 0x1205), 0);
            s.side.remove(rtKey(n, "NAME"));
        } else {
            s.side.insert(rtKey(n, "NAME"), name);
        }
        changed();
        return ok();
    }
    if (prop == QLatin1String("NAME_RELATIVE") && get)
        return ok(avail ? pc->read(n, QStringLiteral("NAME_RELATIVE")) : QString());
    if (prop == QLatin1String("NAME_B2B")) {
        if (get)
            return ok(avail ? pc->read(n, QStringLiteral("PENDING*NAME")) : QString());
        if (set) {
            // Back to back [I]: the pending player, swapped at the end of the active clip.
            if (avail) {
                const double in = c.args.size() >= 3 ? channelSeconds(c.args.value(1), fps).value_or(-1) : -1;
                const double out = c.args.size() >= 3 ? channelSeconds(c.args.value(2), fps).value_or(-1) : -1;
                pc->loadPending(n, unquoted(c.args.value(0)), in, out, scene);
                pc->control(n, QStringLiteral("PLAY"), true);
                pc->control(n, QStringLiteral("SWAP_EOF"), true);
            }
            return ok();
        }
    }

    // --- transport -------------------------------------------------------------------------
    if (prop == QLatin1String("CONTROL")) {
        static const QStringList verbs{QStringLiteral("PLAY"),  QStringLiteral("PAUSE"),     QStringLiteral("CONTINUE"), QStringLiteral("STOP"),
                                       QStringLiteral("FLUSH"), QStringLiteral("INC_FRAME"), QStringLiteral("DEC_FRAME")};
        if (v == QLatin1String("REPLAY")) {
            // Listed with an argument (CL§2.2 [V]): without one refused.
            if (c.args.isEmpty())
                return fail(why::arguments());
            if (avail) {
                pc->cue(n, 0);
                pc->control(n, QStringLiteral("PLAY"), false);
            }
            return ok();
        }
        if (!verbs.contains(v))
            return fail(why::invalidCommand(v));
        if (avail)
            pc->control(n, v, false);
        return ok();
    }
    if (prop == QLatin1String("QUEUE")) {
        static const QStringList verbs{QStringLiteral("INSERT"), QStringLiteral("REPLACE"), QStringLiteral("DELETE"),
                                       QStringLiteral("MOVE"),   QStringLiteral("FLUSH"),   QStringLiteral("LIST")};
        if (!verbs.contains(v))
            return fail(why::invalidCommand(v));
        if (!avail)
            return ok();
        const QString r = pc->queue(n, v, c.args, fps, scene);
        return r.startsWith(QLatin1String("ERROR:")) ? fail(r.mid(6)) : ok(r);
    }
    if (prop == QLatin1String("ANIMATION*LOOPCONTROL")) {
        if (v != QLatin1String("STOP") && v != QLatin1String("FLUSH"))
            return fail(why::invalidCommand(v));
        if (avail) {
            ClipPlayerParams p = pc->params(n);
            if (v == QLatin1String("STOP"))
                p.loopCount = 0; // the loop part ends, the clip plays to its out point
            else {
                p.loopIn = 0;
                p.loopOut = -1;
                p.loopCount = 0;
            }
            pc->setParams(n, p);
        }
        return ok();
    }

    // --- stored settings (CL§3.2) -------------------------------------------------------
    if (prop == QLatin1String("AUTORUN")) {
        if (get)
            return ok(QString::number(getU8(kid(rec, 0x1201))));
        if (set) {
            setU8(clipLeaf(rec, 0x1201), boolArg() ? 1 : 0);
            pushParams();
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("REPEAT_MODE")) {
        // GET answers NONE without a player whatever was set; the file keeps it (CL§2.3 [V]).
        if (get)
            return ok(avail ? repeatName(getU32(kid(rec, 0x120D))) : QStringLiteral("NONE"));
        if (set) {
            const QString a = c.args.value(0);
            int x = int(repeatNames().indexOf(a));
            if (x < 0 && (a == QLatin1String("0") || a == QLatin1String("1") || a == QLatin1String("2")))
                x = a.toInt();
            if (x >= 0 && rec) {
                setU32(clipLeaf(rec, 0x120D), quint32(x));
                pushParams();
                changed();
            }
            return ok();
        }
    }
    if (prop == QLatin1String("UPSCALE_LUMA")) {
        if (get)
            return ok(avail ? QString::number(getU8(kid(rec, 0x1207))) : QStringLiteral("0"));
        if (set) {
            setU8(clipLeaf(rec, 0x1207), boolArg() ? 1 : 0);
            pushParams();
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("SPEED")) {
        if (get)
            return ok(avail ? fmt::shortDouble(f64(kid(rec, 0x1208), 1)) : QStringLiteral("0"));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            if (!x)
                return fail(why::internal());
            setF64(clipLeaf(rec, 0x1208), *x);
            pushParams();
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("LOOP_MODE") || prop == QLatin1String("LOOP_ON_CONTINUE_AT_START_OR_END") || prop == QLatin1String("REPLAY_MODE")) {
        // Not stored (CL§2.3 [V]): the player's.
        const QString key = rtKey(n, prop == QLatin1String("LOOP_MODE") ? "LOOP_MODE" : prop == QLatin1String("REPLAY_MODE") ? "REPLAY_MODE" : "LOOP_ON_CONTINUE");
        if (get)
            return ok(avail ? s.side.value(key, QStringLiteral("0")) : QStringLiteral("0"));
        if (set) {
            s.side.insert(key, boolArg() ? QStringLiteral("1") : QStringLiteral("0"));
            pushParams();
            return ok();
        }
    }
    if (prop == QLatin1String("ANIMATION*LOOPIN") || prop == QLatin1String("ANIMATION*LOOPOUT")) {
        const bool in = prop.endsWith(QLatin1String("IN"));
        const quint16 id = in ? 0x120A : 0x120B;
        if (get) {
            const double x = f64(kid(rec, id), in ? 0 : codec::ClipUnsetLoopOut);
            return ok(!in && loopOutUnset(x) ? QStringLiteral("00:00:00:00") : tcText(x, fps));
        }
        if (set) {
            const auto x = channelSeconds(c.args.value(0), fps);
            if (!x)
                return fail(why::arguments());
            setF64(clipLeaf(rec, id), *x);
            // The count goes into the file together with the loop out point (CL§3.2 [V]).
            if (!in && s.side.contains(rtKey(n, "LOOPCOUNT")))
                setU32(clipLeaf(rec, 0x120C), quint32(s.side.value(rtKey(n, "LOOPCOUNT")).toInt()));
            pushParams();
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("ANIMATION*LOOPCOUNT")) {
        if (get)
            return ok(s.side.contains(rtKey(n, "LOOPCOUNT")) ? s.side.value(rtKey(n, "LOOPCOUNT")) : QString::number(qint32(getU32(kid(rec, 0x120C)))));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            if (!x)
                return fail(why::internal());
            const qint32 count = qint32(*x);
            s.side.insert(rtKey(n, "LOOPCOUNT"), QString::number(count));
            // "Needs to be set before Loop In/Out": alone it marks 120B (DBL_MAX) [V].
            const double out = f64(kid(rec, 0x120B), codec::ClipUnsetLoopOut);
            if (loopOutUnset(out))
                setF64(clipLeaf(rec, 0x120B), std::numeric_limits<double>::max());
            else
                setU32(clipLeaf(rec, 0x120C), quint32(count));
            pushParams();
            changed();
            return ok();
        }
    }
    if (prop == QLatin1String("INOUT")) {
        if (get) {
            if (!avail)
                return ok(QStringLiteral("00:00:00:00 00:00:00:00"));
            return ok(tcText(pc->read(n, QStringLiteral("IN")).toDouble(), fps) + u' ' + tcText(pc->read(n, QStringLiteral("OUT")).toDouble(), fps));
        }
        if (set) {
            const auto a = channelSeconds(c.args.value(0), fps), b = channelSeconds(c.args.value(1), fps);
            if (!a || !b || c.args.size() != 2)
                return fail(why::arguments());
            setF64(clipLeaf(rec, 0x1203), *a);
            setF64(clipLeaf(rec, 0x1204), *b);
            if (avail)
                pc->setInOut(n, *a, *b);
            changed();
            return ok(c.args.join(u' ')); // the pair echoed (CL§2.3 [V])
        }
    }
    if (prop == QLatin1String("IN") || prop == QLatin1String("OUT")) {
        // Player values only (`IN SET` alone changes no file field, CL§2.3 [V]).
        const bool in = prop == QLatin1String("IN");
        if (get)
            return avail ? ok(tcText(pc->read(n, in ? QStringLiteral("IN") : QStringLiteral("OUT")).toDouble(), fps)) : zeroTc();
        if (set) {
            const auto x = channelSeconds(c.args.value(0), fps);
            if (!x)
                return fail(why::arguments());
            if (!avail)
                return zeroTc(); // the player's value: none (CL§2.3 [V])
            pc->setInOut(n, in ? *x : -1, in ? -1 : *x);
            return ok(tcText(pc->read(n, in ? QStringLiteral("IN") : QStringLiteral("OUT")).toDouble(), fps));
        }
    }
    if (prop == QLatin1String("CUE")) {
        if (get)
            return ok(s.side.value(rtKey(n, "CUE"), QStringLiteral("00:00:00:00")));
        if (set) {
            const auto x = channelSeconds(c.args.value(0), fps);
            if (!x)
                return fail(why::arguments());
            s.side.insert(rtKey(n, "CUE"), c.args.value(0));
            if (avail)
                pc->cue(n, *x);
            return ok(c.args.value(0));
        }
    }
    if (get) {
        if (prop == QLatin1String("POSITION") || prop == QLatin1String("LENGTH"))
            return ok(avail ? pc->read(n, prop) : QStringLiteral("0"));
        if (prop == QLatin1String("STATUS") || prop == QLatin1String("PLAYER"))
            return ok(avail ? pc->read(n, prop) : QString());
    }
    return std::nullopt;
}

Reply Commands::clipInfo(Scene &s, ParsedCommand &c)
{
    // CL§2.6: `INFO GET <path>`; a leading number is a file name, two arguments with a
    // leading number are refused (internal error) [V].
    if (c.verb != QLatin1String("GET"))
        return fail(why::invalidCommand(c.verb));
    if (c.args.isEmpty())
        return ok();
    if (c.args.size() >= 2 && fmt::number(c.args.value(0)))
        return fail(why::internal());
    ClipPlayerControl *pc = m_in.clipPlayerControl();
    if (!pc)
        return ok();
    const ClipMedia m = pc->probe(unquoted(c.args.value(0)), clipSceneName(s));
    return ok(m.ok ? m.info : QString());
}

// --- the scene's clip settings (CL§2.7) ------------------------------------------------------

std::optional<Reply> Commands::clipSceneSetting(Scene &s, ParsedCommand &c, int first)
{
    const QString prop = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    Element *doc = s.document();
    if (prop == QLatin1String("RESET_CLIP_CHANNELS_ON_SET_SCENE")) {
        if (v == QLatin1String("GET"))
            return ok(QString::number(getU8(kid(doc, 0x06F8))));
        if (v == QLatin1String("SET")) {
            Element *e = kid(doc, 0x06F8);
            if (!e && doc) {
                // Missing in an older document: after 06CA, else before the trailer [I].
                int at = indexOf(doc, 0x06CA);
                at = at >= 0 ? at + 1 : indexOf(doc, 0x2101);
                e = at >= 0 ? &doc->insertChild(doc->partOfChild(at), Element::leaf(0x06F8, QByteArray(1, '\0')))
                            : &doc->appendChild(Element::leaf(0x06F8, QByteArray(1, '\0')));
            }
            const auto x = fmt::number(c.args.value(0));
            setU8(e, x && *x == 1 ? 1 : 0);
            m_rt.touch(s);
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop != QLatin1String("RESERVED_CLIPCHANNELS"))
        return std::nullopt;
    // `0007` key 0xA7 → 0410 "2 9 33 " (channel numbers, trailing space) [V].
    Element *value = tableValue(doc, 0xA7);
    QList<int> list;
    for (const QString &t : getString(value).split(u' ', Qt::SkipEmptyParts))
        list << t.toInt();
    if (v == QLatin1String("GET")) {
        QString out;
        for (int n : std::as_const(list))
            out += QStringLiteral("Clip%1 ").arg(n);
        return ok(out);
    }
    // Names CLIP<i> / Clip<i>, several arguments or one quoted list; not range-checked [V].
    QStringList names;
    for (const QString &a : c.args)
        names += a.split(u' ', Qt::SkipEmptyParts);
    QList<int> given;
    static const QRegularExpression re(QStringLiteral("^(?:CLIP|Clip)(\\d+)$"));
    for (const QString &nm : std::as_const(names)) {
        const auto m = re.match(nm);
        if (!m.hasMatch())
            return fail(QStringLiteral("invalid clip channel name %1. Please use \"CLIP{i}\" or \"Clip{i}\"").arg(nm));
        given << m.captured(1).toInt();
    }
    if (v == QLatin1String("SET"))
        list = given;
    else if (v == QLatin1String("ADD")) {
        for (int n : std::as_const(given))
            if (!list.contains(n))
                list << n;
    } else if (v == QLatin1String("REMOVE")) {
        for (int n : std::as_const(given))
            list.removeAll(n);
    } else {
        return fail(why::invalidCommand(v));
    }
    QString text;
    for (int n : std::as_const(list))
        text += QString::number(n) + u' ';
    if (!value && doc) {
        Element entry = Element::leaf(0x0007, u32Bytes(0xA7));
        entry.appendChild(Element::leaf(0x0410, stringBytes(QString())));
        const int t = indexOf(doc, 0x2101);
        Element &e = t >= 0 ? doc->insertChild(doc->partOfChild(t), std::move(entry)) : doc->appendChild(std::move(entry));
        value = e.child(0x0410);
    }
    setString(value, text);
    m_rt.touch(s);
    return ok();
}

// --- configuration and hardware reads (CL§2.8) and OBC's keys (CP§4.1) -------------------

std::optional<Reply> Commands::clipMainRead(ParsedCommand &c)
{
    const QString location = c.location;
    const bool get = c.verb == QLatin1String("GET");
    ClipPlayerControl *pc = m_in.clipPlayerControl();
    if (location.startsWith(QLatin1String("CONFIGURATION*OBC_CLIPIN"))) {
        // OBC's own keys (CP§4.1): the players' clip roots, aliases, channels, per-channel status, browsing.
        if (!pc)
            return fail(why::notAvailable());
        const QString key = location.mid(14);
        if (get) {
            QString k = key;
            if (k.toUpper() == QLatin1String("OBC_CLIPIN*LIST"))
                k += u' ' + unquoted(c.raw);
            const std::optional<QString> r = pc->configGet(k);
            if (!r)
                return fail(why::invalidCommand(c.verb));
            return r->startsWith(QLatin1String("ERROR:")) ? fail(r->mid(6)) : ok(*r);
        }
        if (c.verb == QLatin1String("SET")) {
            const QString e = pc->configSet(key, fmt::engineString(c.raw));
            return e.isEmpty() ? ok() : fail(e);
        }
        return fail(why::invalidCommand(c.verb));
    }
    if (!get)
        return std::nullopt;
    if (location == QLatin1String("MAIN*HARDWARE*SUPPORTED_CLIP_INPUT_SYSTEMS"))
        return ok(QStringLiteral("{ INACTIVE AUTO SDi HD720p HD1080i HD1080p UHD2160p }"));
    if (location == QLatin1String("MAIN*HARDWARE*NUMBER_CLIPOUT_CHANNELS"))
        return ok(QStringLiteral("1"));
    if (!location.startsWith(QLatin1String("CONFIGURATION*")))
        return std::nullopt;
    const QString key = location.mid(14);
    if (key == QLatin1String("VIDEO*CLIP_DATA_DIRECTORY")) {
        // The first clip root, native separators with a trailing one (the engine's form).
        QString root = pc ? pc->configGet(QStringLiteral("OBC_CLIPIN*ROOT")).value_or(QString()).section(u';', 0, 0) : QString();
        if (!root.isEmpty() && !root.endsWith(u'/'))
            root += u'/';
#if defined(Q_OS_WIN)
        root.replace(u'/', u'\\');
#endif
        return ok(root);
    }
    if (key == QLatin1String("VIDEO*CLIPIGNOREHIRESLORES"))
        return ok(QStringLiteral("0"));
    if (key == QLatin1String("VIDEO*CLIP_TIMECODE_TYPE"))
        return ok(QStringLiteral("DEFAULT"));
    if (key == QLatin1String("CHANNELS*HW_PROPS_CLIPIN"))
        return ok();
    static const QRegularExpression target(QStringLiteral("^SCENE_DEFAULTS\\*CLIP_CHANNEL_TARGET\\*(\\d+)$")),
        prio(QStringLiteral("^SCENE_DEFAULTS\\*CLIP_CHANNEL_PRIORITY\\*(\\d+)$")), chan(QStringLiteral("^CHANNELS\\*CLIPIN_(\\d+)\\*(.+)$"));
    if (target.match(key).hasMatch())
        return ok(QStringLiteral("INACTIVE"));
    if (const auto m = prio.match(key); m.hasMatch())
        return ok(QString::number(codec::ClipPictureBase + m.captured(1).toInt()));
    if (const auto m = chan.match(key); m.hasMatch()) {
        // The engine's "Video Input: Clip Input" page (CL§2.8): an inactive channel answers
        // as measured; a channel with an OBC player as a VML channel with the defaults [I].
        const int n = m.captured(1).toInt();
        const QString k = m.captured(2);
        static const QHash<QString, QString> d{
            {QStringLiteral("VIDEOSYSTEM"), QStringLiteral("AUTO")},     {QStringLiteral("PLAYER"), QStringLiteral("1")},
            {QStringLiteral("PIPELINESIZE"), QStringLiteral("20")},      {QStringLiteral("TEXTUREMANAGERSIZE"), QStringLiteral("0")},
            {QStringLiteral("VIDEODELAYDVE"), QStringLiteral("0")},      {QStringLiteral("VIDEODELAYTEXTURE"), QStringLiteral("0")},
            {QStringLiteral("VBIENABLE"), QStringLiteral("0")},          {QStringLiteral("VBIDELAYDVE"), QStringLiteral("0")},
            {QStringLiteral("VBIDELAYTEXTURE"), QStringLiteral("1")},    {QStringLiteral("AUDIOENABLE"), QStringLiteral("1")},
            {QStringLiteral("AUDIODELAYDVE"), QStringLiteral("4")},      {QStringLiteral("AUDIODELAYTEXTURE"), QStringLiteral("4")},
            {QStringLiteral("CONTAINSALPHA"), QStringLiteral("0")},      {QStringLiteral("UPSCALELUMA"), QStringLiteral("0")},
            {QStringLiteral("SHAPED"), QStringLiteral("0")},             {QStringLiteral("REPEATMODE"), QStringLiteral("0")},
            {QStringLiteral("REVERSEFIELDS"), QStringLiteral("0")},      {QStringLiteral("LOOPMODE"), QStringLiteral("0")},
            {QStringLiteral("PENDINGSUPPORT"), QStringLiteral("1")},     {QStringLiteral("MODEONLOADERROR"), QStringLiteral("None")},
            {QStringLiteral("PROXYSUPPORT"), QStringLiteral("0")},       {QStringLiteral("REACTIVATIONDELAY"), QStringLiteral("0")},
            {QStringLiteral("DELAYAFTERINPUTGRAPH"), QStringLiteral("0")}, {QStringLiteral("WATCHFOLDER"), QString()},
            {QStringLiteral("CONTENT"), QString()},                      {QStringLiteral("PARAMETER_STATES"), QString()},
        };
        if (!d.contains(k))
            return fail(why::invalidCommand(c.verb));
        const bool active = n >= 1 && n <= 32 && clipAvailable(n);
        if (k == QLatin1String("VIDEOSYSTEM"))
            return ok(active ? QStringLiteral("AUTO") : QStringLiteral("INACTIVE"));
        if (!active)
            return fail(QStringLiteral("Clip Input channel %1 is not available.").arg(n));
        return ok(d.value(k));
    }
    return std::nullopt;
}

// --- scene loads (clip_load_on_scene_load, CL§1.3, §5.3) ----------------------------------

void Commands::loadSceneClips(Scene &s)
{
    ClipPlayerControl *pc = m_in.clipPlayerControl();
    if (!pc || pc->configGet(QStringLiteral("OBC_CLIPIN*LOAD_ON_SCENE_LOAD")).value_or(QStringLiteral("1")) != QLatin1String("1"))
        return;
    const bool reset = getU8(kid(s.document(), 0x06F8)) != 0;
    for (int n = 1; n <= 32; ++n) {
        const Element *rec = codec::mediaChannelRecord(s.document(), MediaKind::Clip, n);
        const codec::ClipBlock b = codec::decodeClipBlock(rec);
        if (b.name.isEmpty() || !pc->available(n))
            continue;
        // "Play on": the same clip already in the player keeps playing; "Reset" restarts it [I].
        if (!reset && pc->read(n, QStringLiteral("LOADED")) == QLatin1String("1") && pc->read(n, QStringLiteral("NAME")).endsWith(b.name.section(u'>', -1)))
            continue;
        pc->load(n, b.name, b.in > 0 ? b.in : -1, b.out > 0 && b.out < codec::ClipUnboundedOut ? b.out : -1, sceneParams(s, n), clipSceneName(s));
    }
}

// --- stage clip keys (CL§4) ---------------------------------------------------------------

Reply Commands::clipKeyObject(Scene &s, Container &k, Handle chHandle, Handle keyHandle, ParsedCommand &c, int first)
{
    stage::ChannelRef r = stage::findChannel(m_rt, chHandle, false);
    if (!r.valid())
        return fail(why::notInitialized());
    const int idx = int(r.id->keys.indexOf(keyHandle));
    const QList<Element *> ks = stage::keys(r.channel);
    if (idx < 0 || idx >= ks.size())
        return fail(why::notInitialized());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    const double fps = m_rt.frameRate > 0 ? m_rt.frameRate : 25;
    codec::ClipKey key = codec::decodeClipKey(ks[idx]);
    const QString loopClipKey = QStringLiteral("CLIPKEY*%1*LOOP_CLIP").arg(keyHandle);
    auto write = [&](const codec::ClipKey &nk) {
        stage::ChannelRef w = stage::findChannel(m_rt, chHandle, true);
        const QList<Element *> wk = stage::keys(w.channel);
        if (idx < wk.size())
            codec::writeClipKey(wk[idx], nk);
        m_rt.containerChanged(k);
    };
    // The length follows the clip portion unless locked (CL§4.2); the director length is
    // not recomputed by key edits (cached at key adds, CL-Q8 [V]).
    auto relength = [fps](codec::ClipKey &nk) {
        if (nk.lock)
            return;
        nk.length = nk.naturalLength();
        // CL§4.4 rule: where the original's truncating recount would lose a loop, 1e-9 s more so
        // that it counts the same [I, CL-Q3]; elsewhere the original's own length (bytes as it saves).
        if (nk.loopCount > 0 && codec::engineSavedLoopCount(nk, fps) < nk.loopCount)
            nk.length += 1e-9;
    };
    // TIME_END in seconds (DATA): snapped to output frames once a clip is set [V].
    auto timeEnd = [&](const codec::ClipKey &x) {
        const double te = x.time + x.length;
        return x.clip.isEmpty() ? te : std::round(te * fps) / fps;
    };
    auto clipLength = [&](const QString &clip) -> std::optional<double> {
        ClipPlayerControl *pc = m_in.clipPlayerControl();
        if (!pc || clip.isEmpty())
            return std::nullopt;
        const ClipMedia m = pc->probe(clip, clipSceneName(s));
        if (!m.ok || m.still)
            return std::nullopt;
        return m.length();
    };

    if (prop == QLatin1String("DATA") && get) {
        return ok(QStringLiteral("KEYFRAME CVKeyframeTarga3200Clip {%1} %2 1 {%3} %4 %5 %6 %7 %8 %9 3 %10 %11 %12 %13")
                      .arg(key.name, fmt::fixedN(key.time, 14), key.clip, tcText(key.start, fps), tcText(key.end, fps), tcText(key.length, fps))
                      .arg(key.beforeBlack ? 1 : 0)
                      .arg(key.afterBlack ? 1 : 0)
                      .arg(fmt::fixedN(timeEnd(key), 14))
                      .arg(key.loopCount)
                      .arg(tcText(key.effectiveLoopIn(), fps), tcText(key.effectiveLoopOut(), fps))
                      .arg(key.lock ? 1 : 0));
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("CVKeyframeTarga3200Clip"));
    if (prop == QLatin1String("TIME")) {
        if (get)
            return ok(fmt::shortDouble(key.time));
        if (set) {
            const double t = fmt::time(c.args.value(0), m_rt.fieldRate);
            key.time = double(float(std::max(0.0, t))); // the f32 key time widened (CL§4.4)
            write(key);
            return ok();
        }
    }
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(key.name);
        if (set) {
            key.name = c.args.join(u' ');
            write(key);
            return ok();
        }
    }
    if (prop == QLatin1String("CLIPNAME")) {
        if (get)
            return ok(key.clip);
        if (set || v == QLatin1String("CUE")) {
            // SET reads the clip's length (works without a player): END := length (CL§4.2 [V]).
            key.clip = unquoted(c.raw);
            key.u05CF = key.clip.isEmpty() ? 3 : 1;
            const bool following = !key.loopValid();
            if (const auto len = clipLength(key.clip))
                key.end = *len;
            if (following && !key.clip.isEmpty()) {
                key.loopIn = key.start; // the loop points follow the portion (stored so, CL§4.4 [V])
                key.loopOut = key.end;
            }
            relength(key);
            write(key);
            return ok();
        }
    }
    struct TcField {
        const char *name;
        double codec::ClipKey::*member;
    };
    static const TcField tcs[] = {{"START", &codec::ClipKey::start}, {"END", &codec::ClipKey::end}, {"LOOPIN", &codec::ClipKey::loopIn},
                                  {"LOOPOUT", &codec::ClipKey::loopOut}};
    for (const TcField &f : tcs) {
        if (prop != QLatin1String(f.name))
            continue;
        const bool isStart = f.member == &codec::ClipKey::start, isEnd = f.member == &codec::ClipKey::end;
        const bool isLoopIn = f.member == &codec::ClipKey::loopIn, isLoopOut = f.member == &codec::ClipKey::loopOut;
        const double current = isLoopOut ? key.effectiveLoopOut() : key.*(f.member);
        if (get)
            return ok(tcText(current, fps));
        // SET keeps the key's length; ADD and RESET take it from the portion again (CL§4.2 [V]: START
        // SET 0:05 left DURATION 2:00, START ADD / RESET and END RESET recomputed it).
        auto apply = [&](double value, bool recompute) {
            const bool following = !key.loopValid();
            key.*(f.member) = value;
            // While no loop is defined LOOPIN / LOOPOUT follow START / END (CL§4.2 [V]).
            if (isStart && following)
                key.loopIn = value;
            if (isEnd && following && key.loopOutSet())
                key.loopOut = value;
            if (recompute)
                relength(key);
            write(key);
        };
        if (set) {
            const auto x = keySeconds(c.args.value(0), fps);
            if (!x)
                return fail(why::arguments());
            apply(*x, false);
            return ok(c.args.value(0));
        }
        if (v == QLatin1String("ADD")) {
            const auto d = keySeconds(c.args.value(0), fps);
            if (!d)
                return fail(why::arguments());
            // In whole output frames: the reply is `<new tc> <new − old s>` [V].
            const qint64 frames = qint64(std::llround(current * fps)) + qint64(std::llround(*d * fps));
            const double now = keySeconds(tcText(double(frames) / fps, fps), fps).value_or(current);
            apply(now, true);
            return ok(QStringLiteral("%1 %2").arg(tcText(now, fps), fmt::shortDouble(now - current)));
        }
        if (v == QLatin1String("RESET")) {
            if (isStart)
                apply(0, true);
            else if (isEnd)
                apply(clipLength(key.clip).value_or(3.0), true);
            else if (isLoopIn)
                apply(key.start, true);
            else if (isLoopOut)
                apply(codec::ClipKeyUnsetLoopOut, true);
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    if (prop == QLatin1String("DURATION") && get)
        return ok(tcText(key.length, fps));
    if (prop == QLatin1String("TIME_END")) {
        if (get)
            return ok(tcText(key.time + key.length, fps));
        if (set) {
            const auto x = keySeconds(c.args.value(0), fps);
            if (!x)
                return fail(why::arguments());
            // With LOCK_CLIP_LENGTH the key's length; else recomputed from the clip later (CL§4.2 [V]).
            if (key.lock) {
                key.length = std::max(0.0, *x - key.time);
                write(key);
            }
            return ok();
        }
    }
    if (prop == QLatin1String("LOCK_CLIP_LENGTH") || prop == QLatin1String("BEFORE_START_SHOW_BLACK") || prop == QLatin1String("AFTER_END_SHOW_BLACK")) {
        bool codec::ClipKey::*m = prop == QLatin1String("LOCK_CLIP_LENGTH") ? &codec::ClipKey::lock
                                  : prop == QLatin1String("BEFORE_START_SHOW_BLACK") ? &codec::ClipKey::beforeBlack
                                                                                    : &codec::ClipKey::afterBlack;
        if (get)
            return ok(key.*m ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            key.*m = x && *x == 1;
            write(key);
            return ok();
        }
    }
    if (prop == QLatin1String("LOOPCOUNT")) {
        if (get)
            return ok(QString::number(key.loopCount));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            if (!x)
                return fail(why::internal());
            key.loopCount = qint32(*x);
            relength(key);
            write(key);
            return ok();
        }
    }
    if (prop == QLatin1String("LOOPVALIDITY") && get)
        return ok(key.loopValid() ? QStringLiteral("1") : QStringLiteral("0"));
    if (prop == QLatin1String("LOOPCONTROL"))
        return v == QLatin1String("STOP") || v == QLatin1String("FLUSH") ? ok() : fail(why::invalidCommand(v));
    if (prop == QLatin1String("LOOP_CLIP")) {
        // Unreliable on the original (CL-Q3): the value set in this session, else 05DF; 1 for an empty key [I].
        if (get)
            return ok(s.side.value(loopClipKey, key.clip.isEmpty() ? QStringLiteral("1") : QString::number(key.u05DF)));
        if (set) {
            const auto x = fmt::number(c.args.value(0));
            s.side.insert(loopClipKey, x && *x == 1 ? QStringLiteral("1") : QStringLiteral("0"));
            return ok();
        }
    }
    // Everything else (DELETE, MOVE, SELECT …) as for any key.
    m_clipKeyFallback = true;
    const Reply out = keyObject(s, k, chHandle, keyHandle, c, first);
    m_clipKeyFallback = false;
    return out;
}

} // namespace obc::native
