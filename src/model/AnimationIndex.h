// Which properties are animated (specs/protocol/animation-commands.md §4.5,
// §11.1). There is no per-property engine query: the index is built from
// `#S*STAGE GET ALL` (the StageModel) and answers, for an editor field,
//  - not animatable / not animated / animated / keyed at the director's
//    current time / animated only in other directors;
//  - the channel and the key at that time.
// Field → channel resolution follows the §4.3 table: the channel name is
// normalize(PROPERTY) (lower case, '_' removed), except the classic scene
// light colour, whose channel is called "Material"; plugin parameters match
// exactly. Pure (no I/O), shared by every editor (one per scene).
#pragma once

#include "AnimTime.h"
#include "StageData.h"

#include <QObject>
#include <QString>
#include <QStringList>

namespace obc::anim {

// One animatable property of one target.
struct AnimField {
    QString scene;    // "#S"
    QString owner;    // the CREATE_ANIMATION_CHANNEL owner: "#12*TRANSFORMATION", "#12", "#12*ALPHA",
                      // "#12*MATERIAL_DEFINITION", "#12*LIGHT", "#12*EXPERT", "#12*GEOM",
                      // "#12*FUNCTION*Coco", "#S*CAMERA3", "#S*LIGHT1", "#S"
    QString property; // CREATE argument ("POSITION", "BASE_COLOR") or plugin parameter ("width")
    bool plugin = false; // plugin parameter: created through CHANNEL_FORCED (A§4.2 B)
    QString label;    // for tooltips and status texts
    bool operator==(const AnimField &o) const
    {
        return scene == o.scene && owner == o.owner && property == o.property && plugin == o.plugin;
    }
    bool valid() const { return !owner.isEmpty() && !property.isEmpty(); }
    // The property's own location (its current value): "#12*TRANSFORMATION*POSITION".
    QString valueLocation() const;
};

// Where the channel of a field lives in the stage tree.
struct FieldPlace {
    bool ok = false;
    QString actorClass;  // CONTAINER Rendercamera LIGHT SCENE
    QString actorHandle; // CONTAINER: "#12"
    QString actorName;   // Rendercamera "Camera3", LIGHT "Light1" [I]
    QString subKind;     // "" (on the actor), ALPHA, EXPERT, GEOM_PLUGIN, LIGHT (V4 light class row), FUNCTION
    QString subName;     // FUNCTION: the plugin name [I]
    QString channelName; // exact name when known from the §4.3 table, else the property
    bool exact = false;  // match the channel name exactly (plugins)
};
FieldPlace placeOf(const AnimField &f);
// The engine's channel name for a property (A§4.3), empty when not in the table.
QString knownChannelName(const AnimField &f);
// normalize(): lower case, '_' removed.
QString normalizeChannelName(const QString &s);

enum class FieldState {
    NotAnimatable,
    NotAnimated,        // no channel in the active director (nor anywhere)
    AnimatedElsewhere,  // channels only in other directors
    Animated,           // a channel in the active director, no key at the current time
    Keyed,              // a key at the current time
};

struct FieldStatus {
    FieldState state = FieldState::NotAnimated;
    QString channel;          // channel in the active director
    QString key;              // key at the current time (handle; may be empty if unknown)
    int keyIndex = -1;
    double localTime = 0;     // director time − offsets − actor offset
    QStringList otherDirectors; // directors holding a channel for this field
    const Key *keyData = nullptr;
};

class AnimationIndex : public QObject
{
    Q_OBJECT
public:
    explicit AnimationIndex(QObject *parent = nullptr);

    // The model is owned by the StageSession; the index only reads it.
    void setModel(const StageModel *model) { m_model = model; }
    const StageModel *model() const { return m_model; }
    void setRate(const FieldRate &r) { m_rate = r; }
    const FieldRate &rate() const { return m_rate; }
    void setActiveDirector(const QString &d) { m_active = d; }
    QString activeDirector() const { return m_active; }
    // Stage time of each director (incl. its offset), from polls and seeks.
    void setDirectorTime(const QString &d, double t) { m_times.insert(d, t); }
    double directorTime(const QString &d) const { return m_times.value(d, 0.0); }
    void clearTimes() { m_times.clear(); }

    // Channels of the field, in any director (tree order).
    QStringList channelsFor(const AnimField &f) const;
    // The channel of the field in `director`, or empty.
    QString channelIn(const AnimField &f, const QString &director) const;
    FieldStatus status(const AnimField &f) const;
    FieldStatus status(const AnimField &f, const QString &director, double directorStageTime) const;
    // Key times of a field's channel in the active director (stage time) for
    // previous / next key navigation.
    QList<double> keyTimes(const AnimField &f) const;

    // Called by the session after a re-read or a time change.
    void notifyChanged() { emit changed(); }

signals:
    void changed();

private:
    bool channelMatches(const Channel &c, const AnimField &f, const FieldPlace &p) const;

    const StageModel *m_model = nullptr;
    FieldRate m_rate;
    QString m_active;
    QHash<QString, double> m_times;
};

} // namespace obc::anim
