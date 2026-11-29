#include "ClipControl.h"

#include <QRegularExpression>

#include <cmath>

namespace obc::livein {

namespace {

ClipParams toParams(const native::ClipPlayerParams &p)
{
    ClipParams c;
    c.loopMode = p.loopMode;
    c.repeatMode = p.repeatMode;
    c.upscaleLuma = p.upscaleLuma;
    c.speed = p.speed;
    c.autorun = p.autorun;
    c.loopIn = p.loopIn;
    c.loopOut = p.loopOut;
    c.loopCount = p.loopCount;
    c.loopOnContinue = p.loopOnContinue;
    return c;
}

native::ClipPlayerParams fromParams(const ClipParams &c)
{
    native::ClipPlayerParams p;
    p.loopMode = c.loopMode;
    p.repeatMode = c.repeatMode;
    p.upscaleLuma = c.upscaleLuma;
    p.speed = c.speed;
    p.autorun = c.autorun;
    p.loopIn = c.loopIn;
    p.loopOut = c.loopOut;
    p.loopCount = c.loopCount;
    p.loopOnContinue = c.loopOnContinue;
    return p;
}

QString unquote(QString s)
{
    s = s.trimmed();
    if (s.size() >= 2 && s.front() == u'"' && s.back() == u'"')
        s = s.mid(1, s.size() - 2);
    return s;
}

} // namespace

std::optional<double> clipTimecodeSeconds(const QString &textIn, double fps)
{
    const QString text = textIn.trimmed();
    static const QRegularExpression tc(QStringLiteral("^(\\d+):(\\d+):(\\d+)[:;.](\\d+)$"));
    if (const auto m = tc.match(text); m.hasMatch())
        return m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble() + m.captured(4).toDouble() / (fps > 0 ? fps : 25);
    bool ok = false;
    const double v = text.toDouble(&ok);
    return ok ? std::optional<double>(v) : std::nullopt;
}

ClipControl::ClipControl(std::shared_ptr<ClipPlayerManager> players, Saved saved) : m_players(std::move(players)), m_saved(std::move(saved)) {}

bool ClipControl::available(int channel)
{
    return m_players->available(channel);
}

ClipLoad ClipControl::loadOf(const QString &name, double in, double out, const QString &scene) const
{
    ClipLoad l;
    l.name = unquote(name);
    ClipNameContext ctx;
    ctx.absoluteScene = scene;
    l.path = resolveClipName(l.name, m_players->paths(), ctx, &l.relative, &l.expanded);
    l.in = in;
    l.out = out;
    return l;
}

native::ClipMedia ClipControl::probe(const QString &name, const QString &scene)
{
    native::ClipMedia m;
    const ClipLoad l = loadOf(name, -1, -1, scene);
    if (l.path.isEmpty())
        return m;
    m.exists = true;
    const ClipInfo i = probeClip(l.path);
    if (!i.ok)
        return m;
    m.ok = true;
    m.frames = i.frames;
    m.fps = i.fps();
    m.still = i.still;
    m.info = clipInfoText(i);
    return m;
}

void ClipControl::load(int channel, const QString &name, double in, double out, const native::ClipPlayerParams &params, const QString &scene)
{
    m_players->load(channel, loadOf(name, in, out, scene), toParams(params));
}

void ClipControl::loadPending(int channel, const QString &name, double in, double out, const QString &scene)
{
    m_players->loadPending(channel, loadOf(name, in, out, scene));
}

void ClipControl::control(int channel, const QString &command, bool pending)
{
    if (pending)
        m_players->pendingControl(channel, command);
    else
        m_players->control(channel, command);
}

void ClipControl::setParams(int channel, const native::ClipPlayerParams &params)
{
    m_players->setParams(channel, toParams(params));
}

native::ClipPlayerParams ClipControl::params(int channel)
{
    return fromParams(m_players->params(channel));
}

void ClipControl::setInOut(int channel, double in, double out)
{
    m_players->setInOut(channel, in, out);
}

void ClipControl::cue(int channel, double seconds)
{
    m_players->cue(channel, seconds);
}

QString ClipControl::queue(int channel, const QString &verb, const QStringList &args, double frameRate, const QString &scene)
{
    // CL§2.2: INSERT <clip> [in loopin loopout loopcount out position=-1] | REPLACE <clip> [in out
    // position] | DELETE <pos> | MOVE <from> <to> | FLUSH | LIST.
    auto tc = [&](int i) { return clipTimecodeSeconds(args.value(i), frameRate).value_or(-1); };
    auto entry = [&](bool replace) {
        ClipQueueEntry e;
        e.name = unquote(args.value(0));
        e.in = args.size() > 1 ? tc(1) : -1;
        if (replace) {
            e.out = args.size() > 2 ? tc(2) : -1;
        } else {
            e.loopIn = args.size() > 2 ? tc(2) : -1;
            e.loopOut = args.size() > 3 ? tc(3) : -1;
            e.loopCount = args.size() > 4 ? args.value(4).toInt() : 0;
            e.out = args.size() > 5 ? tc(5) : -1;
        }
        Q_UNUSED(scene);
        return e;
    };
    if (verb == QLatin1String("INSERT")) {
        if (args.isEmpty())
            return QStringLiteral("ERROR:provided arguments do not match command");
        m_players->queueInsert(channel, entry(false), args.size() > 6 ? args.value(6).toInt() : -1);
        return {};
    }
    if (verb == QLatin1String("REPLACE")) {
        if (args.isEmpty())
            return QStringLiteral("ERROR:provided arguments do not match command");
        m_players->queueReplace(channel, entry(true), args.size() > 3 ? args.value(3).toInt() : 0);
        return {};
    }
    if (verb == QLatin1String("DELETE")) {
        m_players->queueDelete(channel, args.value(0).toInt());
        return {};
    }
    if (verb == QLatin1String("MOVE")) {
        if (args.size() < 2)
            return QStringLiteral("ERROR:provided arguments do not match command");
        m_players->queueMove(channel, args.value(0).toInt(), args.value(1).toInt());
        return {};
    }
    if (verb == QLatin1String("FLUSH")) {
        m_players->queueFlush(channel);
        return {};
    }
    if (verb == QLatin1String("LIST")) {
        // [I]: one `{name}` per entry, in play order.
        QStringList l;
        for (const ClipQueueEntry &e : m_players->queue(channel))
            l << u'{' + e.name + u'}';
        return l.join(u' ');
    }
    return QStringLiteral("ERROR:invalid command ") + verb;
}

QString ClipControl::read(int channel, const QString &what)
{
    const ClipPlayerStatus s = m_players->status(channel);
    const bool loaded = s.state != QLatin1String("EMPTY");
    if (what == QLatin1String("NAME"))
        return loaded ? (s.expanded.isEmpty() ? s.name : s.expanded) : QString();
    if (what == QLatin1String("NAME_RELATIVE"))
        return loaded ? s.relative : QString();
    if (what == QLatin1String("POSITION"))
        return QString::number(s.position);
    if (what == QLatin1String("LENGTH"))
        return QString::number(s.length);
    if (what == QLatin1String("STATUS"))
        return m_players->statusText(channel);
    if (what == QLatin1String("PLAYER"))
        return QStringLiteral("VML"); // the software player kind (EG "VML Clip Player") [I]
    if (what == QLatin1String("IN"))
        return s.fps > 0 ? QString::number(double(s.markIn) / s.fps, 'g', 12) : QStringLiteral("0");
    if (what == QLatin1String("OUT"))
        return s.fps > 0 && loaded ? QString::number(double(s.markOut) / s.fps, 'g', 12) : QStringLiteral("0");
    if (what == QLatin1String("STATE"))
        return s.state;
    if (what == QLatin1String("PENDING*NAME"))
        return s.pendingName;
    if (what == QLatin1String("LOADED"))
        return loaded ? QStringLiteral("1") : QStringLiteral("0");
    return {};
}

std::optional<QString> ClipControl::configGet(const QString &keyIn)
{
    // CP§4.1: OBC_CLIPIN*ROOT, *ALIASES, *CHANNELS, *BUFFER, *<n>*STATUS, *LIST "<subdir>".
    const QString key = keyIn.toUpper();
    const ClipPaths p = m_players->paths();
    if (key == QLatin1String("OBC_CLIPIN*ROOT"))
        return clipRootsText(p);
    if (key == QLatin1String("OBC_CLIPIN*ALIASES"))
        return clipAliasesText(p);
    if (key == QLatin1String("OBC_CLIPIN*CHANNELS"))
        return QString::number(m_players->channels());
    if (key == QLatin1String("OBC_CLIPIN*BUFFER"))
        return QString::number(m_players->bufferFrames());
    if (key == QLatin1String("OBC_CLIPIN*LOAD_ON_SCENE_LOAD"))
        return m_loadOnSceneLoad ? QStringLiteral("1") : QStringLiteral("0");
    if (key == QLatin1String("OBC_CLIPIN*DECODING"))
        return clipDecodingAvailable() ? QStringLiteral("1") : QStringLiteral("0");
    static const QRegularExpression status(QStringLiteral("^OBC_CLIPIN\\*([0-9]+)\\*STATUS$"));
    if (const auto m = status.match(key); m.hasMatch()) {
        const int n = m.captured(1).toInt();
        if (n < 1 || n > ClipChannels)
            return std::nullopt;
        return m_players->statusLine(n);
    }
    if (key.startsWith(QLatin1String("OBC_CLIPIN*LIST"))) {
        QString error;
        const QString sub = keyIn.mid(15).trimmed();
        const QString list = listClipDirectory(p, sub, &error);
        if (!error.isEmpty())
            return QStringLiteral("ERROR:") + error;
        return list;
    }
    return std::nullopt;
}

QString ClipControl::configSet(const QString &keyIn, const QString &valueIn)
{
    const QString key = keyIn.toUpper();
    const QString value = unquote(valueIn);
    ClipPaths p = m_players->paths();
    if (key == QLatin1String("OBC_CLIPIN*ROOT")) {
        p = parseClipPaths(value, clipAliasesText(p));
        m_players->setPaths(p);
        if (m_saved)
            m_saved(QStringLiteral("clipin.root"), value);
        return {};
    }
    if (key == QLatin1String("OBC_CLIPIN*ALIASES")) {
        p = parseClipPaths(clipRootsText(p), value);
        m_players->setPaths(p);
        if (m_saved)
            m_saved(QStringLiteral("clipin.aliases"), value);
        return {};
    }
    if (key == QLatin1String("OBC_CLIPIN*LOAD_ON_SCENE_LOAD")) {
        if (value != QLatin1String("0") && value != QLatin1String("1"))
            return QStringLiteral("0 or 1");
        m_loadOnSceneLoad = value == QLatin1String("1");
        if (m_saved)
            m_saved(QStringLiteral("clipin.loadOnSceneLoad"), m_loadOnSceneLoad ? QStringLiteral("true") : QStringLiteral("false"));
        return {};
    }
    if (key == QLatin1String("OBC_CLIPIN*CHANNELS") || key == QLatin1String("OBC_CLIPIN*BUFFER")) {
        bool ok = false;
        const int n = value.toInt(&ok);
        const bool channels = key.endsWith(QLatin1String("CHANNELS"));
        if (!ok || n < (channels ? 0 : 2) || n > (channels ? ClipChannels : 60))
            return channels ? QStringLiteral("channels: 0 … 32") : QStringLiteral("buffer: 2 … 60 frames");
        if (channels)
            m_players->setChannels(n);
        else
            m_players->setBufferFrames(n);
        if (m_saved)
            m_saved(channels ? QStringLiteral("clipin.channels") : QStringLiteral("clipin.buffer"), QString::number(n));
        return {};
    }
    return QStringLiteral("read only or unknown: ") + keyIn;
}

} // namespace obc::livein
