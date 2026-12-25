// The stage (directors, actors, channels, keyframes, events) as read from the
// engine (specs/protocol/animation-commands.md §2–§7): reply parsers and the
// assembled model. Pure, no I/O; StageSession fills it.
#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <optional>

namespace obc::anim {

// --- reply parsers ------------------------------------------------------------

enum class RowKind { Director, Actor, SubObject, Channel };

// One brace group of `#S*STAGE GET ALL` (A§2.1).
struct StageRow {
    QString path;        // "1/0/3/0"
    int depth = 0;       // number of '/' in the path
    QString cls;         // CDirectorTree, CONTAINER, Rendercamera, ALPHA, CChannelFloat …
    QString handle;      // "#33083"
    QString name;        // display name
    int open = -1;       // -1 no children, 1 expanded, 0 collapsed [I]
    int rowNumber = 0;   // running number (ANIMATION OBJECT_CHANGED)
    int mark = 0;        // field 8 [I]
    RowKind kind = RowKind::Channel;
    QString parentPath() const;
};
QList<StageRow> parseStageAll(const QString &payload);
bool isActorClass(const QString &cls); // CONTAINER Rendercamera LIGHT SCENE

// `#d*DATA GET` → DIRECTOR offset time {name} ? ? direction autostart ? ? ? ? length flag (A§3.3)
struct DirectorData {
    double offset = 0;
    double time = 0;
    QString name;
    QString direction = QStringLiteral("NORMAL");
    bool autoStart = false;
    double length = 0;
    bool lastFlag = false; // 1 on an infinitely looping director [I]
    bool infinite() const { return length > 1e11; }
};
std::optional<DirectorData> parseDirectorData(const QString &payload);

// `#ch*DATA GET` (A§4.6)
struct ChannelData {
    QString cls;
    bool preSwing = false, postSwing = false, preLoop = false, postLoop = false;
    int preCount = 1, postCount = 1;
    bool preInfinite = false, postInfinite = false;
    QString loopType = QStringLiteral("LOOP_FROM_ZERO");
    bool hasPathFields = false; // CChannelPos
    bool closePath = false, autoRearrange = true;
};
std::optional<ChannelData> parseChannelData(const QString &payload);
// Loops and swings (RA§2.3) for the drawing: the key time shown at local time t, and the times
// where the repeated keys of `keyTimes` land, up to `until`.
double loopedTime(const ChannelData &d, double first, double last, double t);
QList<double> ghostKeyTimes(const ChannelData &d, const QList<double> &keyTimes, double until);

// One side of a BEZIER_HANDLE (A§5.7.1).
struct HandleSide {
    QString mode = QStringLiteral("SMOOTH"); // SMOOTH LINEAR JUMP
    double bias = 0;                         // degrees [I]
    double weight = 30;
};
struct BezierHandle {
    HandleSide left, right;
    QString lockMode = QStringLiteral("LOCKED"); // LOCKED SINGLE MIRROR
};
// "SMOOTH  0 50.000004  SMOOTH  -0 50.000004  LOCKED"
std::optional<BezierHandle> parseHandleData(const QString &payload);
QString handleDataText(const BezierHandle &h); // the same layout (for copy / tests)

// `KEYFRAME <class> {name} <time> …` (A§5.3)
struct KeyData {
    QString cls;      // CKeyframePos, CKeyframeFloat, CKeyframeEvent …
    QString name;
    double time = 0;  // key-local seconds
    QList<double> values; // the value: Pos/Rot/Scale x y z; Float/Int/Bool v; colours r g b [a]; Material diffuse r g b + alpha %
    double distance = 0;  // Pos: % along the path
    bool locked = true;   // Pos: "Manual Speed"
    int index = -1;       // Pos
    bool scaleLock = false;
    double min = 0, max = 0;
    bool hasRange = false;
    // Events
    QString eventType;      // STOP TAG PAUSE NEXT_SCENE LOCAL_STOP, or "-1"
    QString eventDirection; // BOTH NORMAL REVERSE; also the direction of a push-button key (TL§1.5)
    double pauseLength = 0;
};
std::optional<KeyData> parseKeyData(const QString &payload);

// `#d*EVENT GET` → {id time type …} (A§7)
struct EventEntry {
    QString handle; // "#33764"
    double time = 0;
    int typeCode = -1; // 0 STOP / LOCAL_STOP, 1 TAG, 3 PAUSE, -1 invalid
};
QList<EventEntry> parseEventList(const QString &payload);

// `#d*STATUS GET` → RUNNING|STOP <next-key> <time> (A§6.2)
struct DirectorStatus {
    bool running = false;
    double nextKey = 0;
    double time = 0;
};
std::optional<DirectorStatus> parseStatus(const QString &payload);

// `#S*STAGE*ANIMATION GET_DIRECTOR_DATA` (A§2.4): only used to map key
// handles to (channel handle, index).
struct BulkEntry {
    QString kind;   // DIRECTOR CONTAINER POSITION FLOAT …
    QString handle; // the row's object handle
    QList<QPair<QString, double>> keys; // ("#33066", 0.0) … (events for directors)
};
QList<BulkEntry> parseDirectorDataBulk(const QString &payload);

// `#S*STAGE GET_ALL_DIRECTORS` → {#h index-path name-path}
struct DirectorEntry {
    QString handle;
    QString indexPath;
    QString namePath; // "Alpha$Sub"
};
QList<DirectorEntry> parseAllDirectors(const QString &payload);

// --- the assembled model --------------------------------------------------------

struct Key {
    QString handle; // empty when the engine gave no handle (sub-directors, A§2.4): read-only
    KeyData data;
};

struct Event {
    QString handle;
    double time = 0;
    QString type = QStringLiteral("STOP");
    QString name;
    QString direction = QStringLiteral("BOTH");
    double pauseLength = 0;
};

struct Channel {
    QString handle;
    QString cls;
    QString name;
    int row = -1;          // index into rows()
    QString director;      // owning director handle
    QString actorHandle;   // actor row handle (container, camera, light, scene)
    QString actorClass;    // CONTAINER Rendercamera LIGHT SCENE
    QString actorName;
    QString subClass;      // "" (directly on the actor), ALPHA, EXPERT, GEOM_PLUGIN, SpotLight …
    QString subHandle;
    QString subName;
    ChannelData data;
    bool hasData = false;
    int splineCount = -1;  // GET_SPLINE_INFO first number
    QList<Key> keys;       // ordered by time (KEYN order)
    bool keysLoaded = false;
    // A split channel (S§12.3): the parent row's handle on each sub-channel (X Y Z, R G B A),
    // the sub-channels' handles on the parent, in stage order.
    QString parentChannel;
    QStringList subChannels;
    bool isSub() const { return !parentChannel.isEmpty(); }
    bool isAction() const { return cls == QLatin1String("CChannelAction"); }
    bool isEvent() const { return cls == QLatin1String("CChannelEvent"); }
    // A plugin button's channel (Toggle `out`, `switch_in` …, TL§1.5): keys with a direction, no value.
    bool isButton() const { return cls == QLatin1String("CVChannelPushButton"); }
};

struct Director {
    QString handle;
    QString name;
    QString parent;      // parent director handle, empty for top level
    QString namePath;    // "Alpha$Sub"
    int row = -1;
    DirectorData data;
    bool hasData = false;
    double innerEnd = 0; // INNER_END_TIME for infinite directors
    QList<Event> events;
};

class StageModel
{
public:
    void clear();
    // Rebuilds directors, actors and channels from GET ALL rows. Data, keys and
    // events of objects whose handle survives are kept until re-read.
    void setRows(const QList<StageRow> &rows);
    const QList<StageRow> &rows() const { return m_rows; }
    bool isEmpty() const { return m_rows.isEmpty(); }

    QStringList directorHandles() const;    // tree order
    QStringList topLevelDirectors() const;
    QStringList channelHandles() const;     // tree order
    QStringList channelsOf(const QString &director) const; // directly or in nested actors (not sub-directors)
    QStringList actorHandles() const;       // unique, CONTAINER actors only

    Director *director(const QString &h);
    const Director *director(const QString &h) const;
    Channel *channel(const QString &h);
    const Channel *channel(const QString &h) const;
    // Director of a row (the row itself for director rows).
    QString directorOfRow(int row) const;
    // Director whose name path is `p` ("Alpha$Sub").
    QString directorByPath(const QString &p) const;

    // Key lookup by handle: (channel, index).
    bool findKey(const QString &keyHandle, QString *channel, int *index) const;
    // Applies GET_DIRECTOR_DATA: key handles per channel (matched by channel
    // handle and key order, falling back to the time).
    void applyKeyHandles(const QList<BulkEntry> &bulk);

    // Director time base (A§1.3): offset of a director plus its parents [I].
    double totalOffset(const QString &director) const;
    double actorOffset(const QString &actorHandle) const { return m_actorOffsets.value(actorHandle, 0.0); }
    void setActorOffset(const QString &actorHandle, double v) { m_actorOffsets.insert(actorHandle, v); }

    // Director extent on the stage time line: start = offset, end = offset +
    // length (inner end for infinite directors).
    double directorEnd(const QString &director) const;

    // A short text that changes when structure or director data (except the
    // current time) changes: polling compares it (A§10.2 item 4).
    static QString signatureOf(const QString &getAllPayload, const QStringList &directorDataPayloads);

private:
    QList<StageRow> m_rows;
    QStringList m_directorOrder;
    QStringList m_channelOrder;
    QHash<QString, Director> m_directors;
    QHash<QString, Channel> m_channels;
    QHash<QString, double> m_actorOffsets;
};

// --- spline drawing (A§5.7, ui §4) [I] -----------------------------------------
//
// The engine's curve formula is not known (QUESTIONS.md M5-Q8). The mapping
// used here is derived from the engine's own TANGENTIAL presets: a float key
// with neighbours 100 → 0 → 50 one second apart got `±87.70939 750.00006`,
// i.e. bias = atan(slope in value/second) = atan(25) and weight = 30 / cos(bias).
// So a handle side reaches (weight·cos(bias)/100) of the segment in time and
// (weight·sin(bias)/100)·segment-duration in value. LINEAR sides aim at the
// neighbour (1/3 of the segment), JUMP holds the value. It is a preview; the
// engine's evaluation is the truth.
struct CurvePoint {
    double t = 0;
    double v = 0;
};
// Control points of the segment between key 0 (t0, v0, its right side) and
// key 1 (t1, v1, its left side).
void segmentControls(double t0, double v0, const HandleSide &right0, double t1, double v1, const HandleSide &left1,
                     CurvePoint *c1, CurvePoint *c2);
// Value at time t (t0 <= t <= t1) of that segment (the Bézier solved for t).
double segmentValueAt(double t0, double v0, const HandleSide &right0, double t1, double v1, const HandleSide &left1,
                      double t);
// Handle end point drawn in the spline editor for a key side (`dir` -1 left,
// +1 right) given the neighbouring segment duration.
CurvePoint handleEnd(double t, double v, const HandleSide &side, int dir, double segment);
// Inverse of handleEnd: bias and weight from a dragged end point.
HandleSide sideFromEnd(double t, double v, const CurvePoint &end, int dir, double segment, const QString &mode);

// Number of value curves for a channel class when GET_SPLINE_INFO is not known.
int defaultSplineCount(const QString &channelClass);
// Handle object(s) of a key class per curve (A§5.7.1): "HANDLE", "HANDLE_X",
// "SPEED_HANDLE", "HANDLE_R" … `curve` is 0-based.
QString handleObject(const QString &keyClass, int curve);
// Value of curve `curve` from a key's data (Pos: the distance %).
double curveValue(const KeyData &k, int curve);
// Label of a curve ("Rotation: X").
QString curveLabel(const QString &channelName, const QString &keyClass, int curve);

} // namespace obc::anim
