#include "StageData.h"

#include "PropertyValues.h"
#include "engine/ReplyParser.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace obc::anim {

namespace {

double num(const ReplyValue &v, double def = 0)
{
    const std::optional<double> d = pv::parseNumber(v.toString());
    return d ? *d : def;
}

bool flag(const ReplyValue &v)
{
    return num(v) != 0;
}

QString handleOf(const QString &s)
{
    const QString t = s.trimmed();
    if (t.isEmpty())
        return {};
    return t.startsWith(u'#') ? t : u'#' + t;
}

constexpr double kDeg = std::numbers::pi / 180.0;

} // namespace

// ---------------------------------------------------------------------------
// GET ALL

QString StageRow::parentPath() const
{
    const qsizetype i = path.lastIndexOf(u'/');
    return i < 0 ? QString() : path.left(i);
}

bool isActorClass(const QString &cls)
{
    return cls == QLatin1String("CONTAINER") || cls == QLatin1String("Rendercamera") || cls == QLatin1String("LIGHT")
           || cls == QLatin1String("SCENE");
}

QList<StageRow> parseStageAll(const QString &payload)
{
    QList<StageRow> out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.size() < 4)
            continue;
        StageRow r;
        r.path = g[0].toString();
        r.depth = int(r.path.count(u'/'));
        r.cls = g[1].toString();
        r.handle = handleOf(g[2].toString());
        r.name = g[3].toString();
        r.open = g[4].toInt();
        r.rowNumber = g[6].toInt();
        r.mark = g[7].toInt();
        if (r.cls == QLatin1String("CDirectorTree"))
            r.kind = RowKind::Director;
        else if (r.cls.startsWith(QLatin1String("CChannel")) || r.cls.startsWith(QLatin1String("CVChannel")))
            r.kind = RowKind::Channel; // CVChannelPushButton (TL§1.5), CVChannelTarga3200Clip (CL§4.1)
        else if (isActorClass(r.cls))
            r.kind = RowKind::Actor;
        else
            r.kind = RowKind::SubObject;
        out << r;
    }
    return out;
}

// ---------------------------------------------------------------------------
// DATA layouts

std::optional<DirectorData> parseDirectorData(const QString &payload)
{
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    if (v.size() < 13 || v[0].toString() != QLatin1String("DIRECTOR"))
        return std::nullopt;
    DirectorData d;
    d.offset = num(v[1]);
    d.time = num(v[2]);
    d.name = v[3].toString();
    d.direction = v[6].toString();
    d.autoStart = flag(v[7]);
    d.length = num(v[12]);
    d.lastFlag = v.size() > 13 && flag(v[13]);
    return d;
}

std::optional<ChannelData> parseChannelData(const QString &payload)
{
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    if (v.size() < 10 || !v[0].toString().startsWith(QLatin1String("CChannel")))
        return std::nullopt;
    ChannelData c;
    c.cls = v[0].toString();
    c.preSwing = flag(v[1]);
    c.postSwing = flag(v[2]);
    c.preLoop = flag(v[3]);
    c.postLoop = flag(v[4]);
    c.preCount = v[5].toInt();
    c.postCount = v[6].toInt();
    c.preInfinite = flag(v[7]);
    c.postInfinite = flag(v[8]);
    c.loopType = v[9].toString();
    if (v.size() >= 12) {
        c.hasPathFields = true;
        c.closePath = flag(v[10]);
        c.autoRearrange = flag(v[11]);
    }
    return c;
}

std::optional<BezierHandle> parseHandleData(const QString &payload)
{
    const QStringList w = payload.split(u' ', Qt::SkipEmptyParts);
    if (w.size() < 7)
        return std::nullopt;
    BezierHandle h;
    const auto l = pv::parseNumber(w[1]), lw = pv::parseNumber(w[2]), r = pv::parseNumber(w[4]),
               rw = pv::parseNumber(w[5]);
    if (!l || !lw || !r || !rw)
        return std::nullopt;
    h.left = {w[0], *l, *lw};
    h.right = {w[3], *r, *rw};
    h.lockMode = w[6];
    return h;
}

QString handleDataText(const BezierHandle &h)
{
    return QStringLiteral("%1  %2 %3  %4  %5 %6  %7")
        .arg(h.left.mode, pv::num(h.left.bias), pv::num(h.left.weight), h.right.mode, pv::num(h.right.bias),
             pv::num(h.right.weight), h.lockMode);
}

std::optional<KeyData> parseKeyData(const QString &payload)
{
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    if (v.size() < 4 || v[0].toString() != QLatin1String("KEYFRAME"))
        return std::nullopt;
    KeyData k;
    k.cls = v[1].toString();
    k.name = v[2].toString();
    k.time = num(v[3]);
    QList<ReplyValue> rest = v.mid(4);
    auto at = [&rest](qsizetype i) { return i < rest.size() ? num(rest[i]) : 0.0; };
    const QString &c = k.cls;
    if (c == QLatin1String("CKeyframePos")) {
        k.distance = at(0);
        k.locked = at(2) != 0;
        k.index = int(at(3));
        k.values = {at(4), at(5), at(6)};
    } else if (c == QLatin1String("CKeyframeRot")) {
        k.values = {at(1), at(2), at(3)};
    } else if (c == QLatin1String("CKeyframeScale")) {
        k.values = {at(0), at(1), at(2)};
        k.scaleLock = at(3) != 0;
    } else if (c == QLatin1String("CKeyframeFloat") || c == QLatin1String("CKeyframeInt")) {
        k.values = {at(0)};
        if (rest.size() >= 3) {
            k.min = at(1);
            k.max = at(2);
            k.hasRange = k.max > k.min;
        }
    } else if (c == QLatin1String("CKeyframeBool")) {
        k.values = {at(0)};
    } else if (c == QLatin1String("CKeyframeColorRGBA")) {
        k.values = {at(0), at(1), at(2), at(3)};
    } else if (c == QLatin1String("CKeyframeColorRGB")) {
        k.values = {at(0), at(1), at(2)};
    } else if (c == QLatin1String("CKeyframeMaterial")) {
        // ambient(3) diffuse(3) specular(3) emission(3) shininess alpha% 0
        k.values = {at(3), at(4), at(5), at(13)};
    } else if (c == QLatin1String("CVKeyframePushButton")) {
        // A plugin button's key: a time and a direction, no value (TL§1.5 [V]).
        k.eventDirection = rest.value(0).toString();
    } else if (c == QLatin1String("CKeyframeEvent")) {
        k.eventType = rest.value(0).toString();
        k.eventDirection = rest.value(1).toString();
        k.pauseLength = at(2);
    } else {
        for (const ReplyValue &r : std::as_const(rest))
            if (const auto d = pv::parseNumber(r.toString()))
                k.values << *d;
    }
    return k;
}

QList<EventEntry> parseEventList(const QString &payload)
{
    QList<EventEntry> out;
    const QList<ReplyValue> top = ReplyParser::parse(payload);
    if (top.isEmpty())
        return out;
    const ReplyValue &g = top.first();
    const QList<ReplyValue> items = g.isList() ? g.items : top;
    for (qsizetype i = 0; i + 2 < items.size(); i += 3) {
        EventEntry e;
        e.handle = handleOf(items[i].toString());
        e.time = num(items[i + 1]);
        e.typeCode = items[i + 2].toInt();
        out << e;
    }
    return out;
}

std::optional<DirectorStatus> parseStatus(const QString &payload)
{
    const QStringList w = payload.split(u' ', Qt::SkipEmptyParts);
    if (w.size() < 3)
        return std::nullopt;
    DirectorStatus s;
    if (w[0] == QLatin1String("RUNNING"))
        s.running = true;
    else if (w[0] != QLatin1String("STOP"))
        return std::nullopt;
    const auto n = pv::parseNumber(w[1]), t = pv::parseNumber(w[2]);
    if (!n || !t)
        return std::nullopt;
    s.nextKey = *n;
    s.time = *t;
    return s;
}

QList<BulkEntry> parseDirectorDataBulk(const QString &payload)
{
    QList<BulkEntry> out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.size() < 5)
            continue;
        BulkEntry e;
        e.kind = g[0].toString();
        // Names are not quoted: the handle is the first "#…" word after the path.
        qsizetype h = -1;
        for (qsizetype i = 2; i < g.size(); ++i) {
            if (!g[i].isList() && g[i].toString().startsWith(u'#')) {
                h = i;
                break;
            }
        }
        if (h < 0)
            continue;
        e.handle = g[h].toString();
        const ReplyValue &keys = g[h + 2];
        if (keys.isList()) {
            const QList<ReplyValue> &k = keys.items;
            // channels: id time …; directors (events): id time type …
            const int stride = e.kind == QLatin1String("DIRECTOR") ? 3 : e.kind == QLatin1String("ACTION") ? 4 : 2;
            for (qsizetype i = 0; i + 1 < k.size(); i += stride)
                e.keys.append({handleOf(k[i].toString()), num(k[i + 1])});
        }
        out << e;
    }
    return out;
}

QList<DirectorEntry> parseAllDirectors(const QString &payload)
{
    QList<DirectorEntry> out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList() || g.size() < 3)
            continue;
        out.append({handleOf(g[0].toString()), g[1].toString(), g[2].toString()});
    }
    return out;
}

// ---------------------------------------------------------------------------
// StageModel

void StageModel::clear()
{
    m_rows.clear();
    m_directorOrder.clear();
    m_channelOrder.clear();
    m_directors.clear();
    m_channels.clear();
    m_actorOffsets.clear();
}

void StageModel::setRows(const QList<StageRow> &rows)
{
    QHash<QString, Director> oldDirs = m_directors;
    QHash<QString, Channel> oldChans = m_channels;
    m_rows = rows;
    m_directors.clear();
    m_channels.clear();
    m_directorOrder.clear();
    m_channelOrder.clear();
    QHash<QString, int> byPath;
    for (int i = 0; i < m_rows.size(); ++i)
        byPath.insert(m_rows[i].path, i);
    auto parentRow = [&](int i) { return byPath.value(m_rows[i].parentPath(), -1); };
    for (int i = 0; i < m_rows.size(); ++i) {
        const StageRow &r = m_rows[i];
        if (r.kind == RowKind::Director) {
            Director d = oldDirs.value(r.handle);
            d.handle = r.handle;
            d.name = r.name;
            d.row = i;
            d.parent.clear();
            int p = parentRow(i);
            while (p >= 0 && m_rows[p].kind != RowKind::Director)
                p = parentRow(p);
            if (p >= 0)
                d.parent = m_rows[p].handle;
            d.namePath = d.parent.isEmpty() ? r.name : m_directors.value(d.parent).namePath + u'$' + r.name;
            m_directors.insert(r.handle, d);
            m_directorOrder << r.handle;
        } else if (r.kind == RowKind::Channel) {
            Channel c = oldChans.value(r.handle);
            c.handle = r.handle;
            c.cls = r.cls;
            c.name = r.name;
            c.row = i;
            c.subClass.clear();
            c.subHandle.clear();
            c.subName.clear();
            c.actorHandle.clear();
            c.actorClass.clear();
            c.actorName.clear();
            c.director.clear();
            c.parentChannel.clear();
            c.subChannels.clear();
            int p = parentRow(i);
            if (p >= 0 && m_rows[p].kind == RowKind::Channel) {
                // A sub-channel of a split channel: the parent's actor, sub-object and director.
                if (auto it = m_channels.find(m_rows[p].handle); it != m_channels.end()) {
                    it->subChannels << r.handle;
                    c.parentChannel = it->handle;
                    c.actorHandle = it->actorHandle;
                    c.actorClass = it->actorClass;
                    c.actorName = it->actorName;
                    c.subClass = it->subClass;
                    c.subHandle = it->subHandle;
                    c.subName = it->subName;
                    c.director = it->director;
                }
                m_channels.insert(r.handle, c);
                m_channelOrder << r.handle;
                continue;
            }
            if (p >= 0 && m_rows[p].kind == RowKind::SubObject) {
                c.subClass = m_rows[p].cls;
                c.subHandle = m_rows[p].handle;
                c.subName = m_rows[p].name;
                p = parentRow(p);
            }
            if (p >= 0 && m_rows[p].kind == RowKind::Actor) {
                c.actorHandle = m_rows[p].handle;
                c.actorClass = m_rows[p].cls;
                c.actorName = m_rows[p].name;
                p = parentRow(p);
            }
            while (p >= 0 && m_rows[p].kind != RowKind::Director)
                p = parentRow(p);
            if (p >= 0)
                c.director = m_rows[p].handle;
            m_channels.insert(r.handle, c);
            m_channelOrder << r.handle;
        }
    }
}

QStringList StageModel::directorHandles() const
{
    return m_directorOrder;
}

QStringList StageModel::topLevelDirectors() const
{
    QStringList out;
    for (const QString &h : m_directorOrder)
        if (m_directors.value(h).parent.isEmpty())
            out << h;
    return out;
}

QStringList StageModel::channelHandles() const
{
    return m_channelOrder;
}

QStringList StageModel::channelsOf(const QString &director) const
{
    QStringList out;
    for (const QString &h : m_channelOrder)
        if (m_channels.value(h).director == director)
            out << h;
    return out;
}

QStringList StageModel::actorHandles() const
{
    QStringList out;
    for (const StageRow &r : m_rows)
        if (r.kind == RowKind::Actor && r.cls == QLatin1String("CONTAINER") && !out.contains(r.handle))
            out << r.handle;
    return out;
}

Director *StageModel::director(const QString &h)
{
    auto it = m_directors.find(h);
    return it == m_directors.end() ? nullptr : &it.value();
}

const Director *StageModel::director(const QString &h) const
{
    auto it = m_directors.constFind(h);
    return it == m_directors.constEnd() ? nullptr : &it.value();
}

Channel *StageModel::channel(const QString &h)
{
    auto it = m_channels.find(h);
    return it == m_channels.end() ? nullptr : &it.value();
}

const Channel *StageModel::channel(const QString &h) const
{
    auto it = m_channels.constFind(h);
    return it == m_channels.constEnd() ? nullptr : &it.value();
}

QString StageModel::directorOfRow(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return {};
    QString path = m_rows[row].path;
    for (;;) {
        for (const StageRow &r : m_rows)
            if (r.path == path && r.kind == RowKind::Director)
                return r.handle;
        const qsizetype i = path.lastIndexOf(u'/');
        if (i < 0)
            return {};
        path = path.left(i);
    }
}

QString StageModel::directorByPath(const QString &p) const
{
    for (const QString &h : m_directorOrder)
        if (m_directors.value(h).namePath == p)
            return h;
    return {};
}

bool StageModel::findKey(const QString &keyHandle, QString *channel, int *index) const
{
    if (keyHandle.isEmpty())
        return false;
    for (auto it = m_channels.constBegin(); it != m_channels.constEnd(); ++it) {
        for (int i = 0; i < it->keys.size(); ++i) {
            if (it->keys[i].handle == keyHandle) {
                if (channel)
                    *channel = it.key();
                if (index)
                    *index = i;
                return true;
            }
        }
    }
    return false;
}

void StageModel::applyKeyHandles(const QList<BulkEntry> &bulk)
{
    for (const BulkEntry &e : bulk) {
        Channel *c = channel(e.handle);
        if (!c || e.keys.isEmpty())
            continue;
        if (e.keys.size() == c->keys.size()) {
            for (int i = 0; i < c->keys.size(); ++i)
                c->keys[i].handle = e.keys[i].first;
            continue;
        }
        // Different counts: match by time (6 decimals in the bulk reply).
        QList<bool> used(e.keys.size(), false);
        for (Key &k : c->keys) {
            for (int j = 0; j < e.keys.size(); ++j) {
                if (!used[j] && std::abs(e.keys[j].second - k.data.time) < 5e-4) {
                    k.handle = e.keys[j].first;
                    used[j] = true;
                    break;
                }
            }
        }
    }
}

double StageModel::totalOffset(const QString &director) const
{
    double off = 0;
    QString h = director;
    int guard = 0;
    while (!h.isEmpty() && guard++ < 64) {
        const Director *d = this->director(h);
        if (!d)
            break;
        off += d->data.offset;
        h = d->parent;
    }
    return off;
}

double StageModel::directorEnd(const QString &director) const
{
    const Director *d = this->director(director);
    if (!d)
        return 0;
    const double len = d->data.infinite() ? d->innerEnd : d->data.length;
    return totalOffset(director) + len;
}

QString StageModel::signatureOf(const QString &getAllPayload, const QStringList &directorDataPayloads)
{
    QString s = getAllPayload.trimmed();
    for (const QString &p : directorDataPayloads) {
        QStringList w = p.split(u' ', Qt::SkipEmptyParts);
        if (w.size() > 2)
            w.removeAt(2); // the current time changes while playing
        s += u'|' + w.join(u' ');
    }
    return s;
}

// ---------------------------------------------------------------------------
// Loops and swings for the drawing: the renderer's rule (render/Animation.cpp mapLoopTime)

double loopedTime(const ChannelData &d, double first, double last, double t)
{
    const double base = d.loopType == QLatin1String("LOOP_FROM_FIRST_KEYFRAME") ? first : 0.0;
    const double p = last - base;
    if (p <= 0)
        return t;
    const auto phase = [&] {
        double tau = std::fmod(t - base, p);
        if (tau < 0)
            tau += p;
        return std::abs(tau - p) < 1e-9 ? 0.0 : tau;
    };
    if (t > last) {
        if (d.postLoop) {
            if (!d.postInfinite && t - last > d.postCount * p + 1e-9)
                return last;
            const double tau = phase();
            if (d.postSwing && qint64(std::floor((t - base) / p + 1e-9)) % 2 == 1)
                return last - tau;
            return base + tau;
        }
        if (d.postSwing)
            return t <= last + p ? last - (t - last) : base;
        return t;
    }
    if (t < first) {
        if (d.preLoop) {
            if (t < 0 || (!d.preInfinite && first - t > d.preCount * p + 1e-9))
                return first;
            return base + phase();
        }
        if (d.preSwing)
            return t >= first - (last - first) ? first + (first - t) : last;
        return t;
    }
    return t;
}

QList<double> ghostKeyTimes(const ChannelData &d, const QList<double> &keyTimes, double until)
{
    QList<double> out;
    if (keyTimes.isEmpty())
        return out;
    const double first = keyTimes.first(), last = keyTimes.last();
    const double base = d.loopType == QLatin1String("LOOP_FROM_FIRST_KEYFRAME") ? first : 0.0;
    const double p = last - base;
    if (p <= 1e-9)
        return out;
    constexpr int Most = 4096; // an infinite loop is cut at `until` already; this bounds a tiny period
    if (d.postLoop) {
        for (int n = 1; n <= (d.postInfinite ? Most : d.postCount) && base + n * p <= until; ++n)
            for (double k : keyTimes)
                out << (d.postSwing && n % 2 == 1 ? base + n * p + last - k : k + n * p);
    } else if (d.postSwing) {
        for (double k : keyTimes)
            out << 2 * last - k;
    }
    if (d.preLoop && base == first) { // from zero the time before the first key is the period's
        for (int n = 1; n <= (d.preInfinite ? Most : d.preCount) && last - n * p >= 0; ++n)
            for (double k : keyTimes)
                if (k - n * p >= 0)
                    out << k - n * p;
    } else if (d.preSwing) {
        for (double k : keyTimes)
            if (2 * first - k >= 0)
                out << 2 * first - k;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Spline drawing [I]

namespace {

CurvePoint sideControl(double t, double v, const HandleSide &s, int dir, double seg, double otherT, double otherV)
{
    if (s.mode == QLatin1String("LINEAR"))
        return {t + (otherT - t) / 3.0, v + (otherV - v) / 3.0};
    if (s.mode == QLatin1String("JUMP"))
        return {t + dir * seg / 3.0, v};
    const double b = s.bias * kDeg;
    double frac = s.weight * std::cos(b) / 100.0;
    double dv = s.weight * std::sin(b) / 100.0 * seg;
    if (frac > 1.0) { // keep the curve a function of time, keep the tangent direction
        dv /= frac;
        frac = 1.0;
    }
    frac = std::max(0.0, frac);
    return {t + dir * frac * seg, v + dv};
}

double bez(double p0, double p1, double p2, double p3, double u)
{
    const double m = 1 - u;
    return m * m * m * p0 + 3 * m * m * u * p1 + 3 * m * u * u * p2 + u * u * u * p3;
}

} // namespace

void segmentControls(double t0, double v0, const HandleSide &right0, double t1, double v1, const HandleSide &left1,
                     CurvePoint *c1, CurvePoint *c2)
{
    const double seg = std::max(1e-9, t1 - t0);
    *c1 = sideControl(t0, v0, right0, +1, seg, t1, v1);
    *c2 = sideControl(t1, v1, left1, -1, seg, t0, v0);
}

double segmentValueAt(double t0, double v0, const HandleSide &right0, double t1, double v1, const HandleSide &left1,
                      double t)
{
    if (t <= t0)
        return v0;
    if (t >= t1)
        return v1;
    if (right0.mode == QLatin1String("JUMP"))
        return v0;
    CurvePoint c1, c2;
    segmentControls(t0, v0, right0, t1, v1, left1, &c1, &c2);
    double lo = 0, hi = 1;
    for (int i = 0; i < 48; ++i) {
        const double mid = (lo + hi) / 2;
        if (bez(t0, c1.t, c2.t, t1, mid) < t)
            lo = mid;
        else
            hi = mid;
    }
    const double u = (lo + hi) / 2;
    return bez(v0, c1.v, c2.v, v1, u);
}

CurvePoint handleEnd(double t, double v, const HandleSide &side, int dir, double segment)
{
    const double b = side.bias * kDeg;
    const double seg = std::max(1e-9, segment);
    return {t + dir * side.weight * std::cos(b) / 100.0 * seg, v + side.weight * std::sin(b) / 100.0 * seg};
}

HandleSide sideFromEnd(double t, double v, const CurvePoint &end, int dir, double segment, const QString &mode)
{
    const double seg = std::max(1e-9, segment);
    const double dt = std::max(1e-6, (end.t - t) * dir);
    const double dv = end.v - v;
    HandleSide s;
    s.mode = mode;
    s.bias = std::atan2(dv, dt) / kDeg;
    s.weight = 100.0 * std::hypot(dt, dv) / seg;
    return s;
}

int defaultSplineCount(const QString &cls)
{
    if (cls == QLatin1String("CChannelPos") || cls == QLatin1String("CChannelFloat"))
        return 1;
    if (cls == QLatin1String("CChannelRot") || cls == QLatin1String("CChannelScale")
        || cls == QLatin1String("CChannelColorRGB"))
        return 3;
    if (cls == QLatin1String("CChannelColorRGBA"))
        return 4;
    return 0;
}

QString handleObject(const QString &keyClass, int curve)
{
    if (keyClass == QLatin1String("CKeyframePos"))
        return QStringLiteral("SPEED_HANDLE");
    if (keyClass == QLatin1String("CKeyframeRot") || keyClass == QLatin1String("CKeyframeScale"))
        return QStringLiteral("HANDLE_") + QLatin1Char("XYZ"[std::clamp(curve, 0, 2)]);
    if (keyClass == QLatin1String("CKeyframeColorRGBA") || keyClass == QLatin1String("CKeyframeColorRGB"))
        return QStringLiteral("HANDLE_") + QLatin1Char("RGBA"[std::clamp(curve, 0, 3)]);
    return QStringLiteral("HANDLE");
}

double curveValue(const KeyData &k, int curve)
{
    if (k.cls == QLatin1String("CKeyframePos"))
        return k.distance;
    return k.values.value(curve);
}

QString curveLabel(const QString &channelName, const QString &keyClass, int curve)
{
    if (keyClass == QLatin1String("CKeyframePos"))
        return channelName + QStringLiteral(": speed (distance %)");
    if (keyClass == QLatin1String("CKeyframeRot") || keyClass == QLatin1String("CKeyframeScale"))
        return channelName + QStringLiteral(": ") + QLatin1Char("XYZ"[std::clamp(curve, 0, 2)]);
    if (keyClass == QLatin1String("CKeyframeColorRGBA") || keyClass == QLatin1String("CKeyframeColorRGB"))
        return channelName + QStringLiteral(": ") + QLatin1Char("RGBA"[std::clamp(curve, 0, 3)]);
    return channelName;
}

} // namespace obc::anim
