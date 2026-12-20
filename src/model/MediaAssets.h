// The Media Asset manager of a scene (specs/render/live-inputs.md LI§2.5, §5):
// the DVE / Texture / Hybrid lists, the Live channel's commands as LI§2.4
// specifies them (exact syntax), the drops of a Live asset (LI§2.1, LI-Q1) and
// the channel source keys of an OBC renderer (live-sources.md LS§4). No widgets.
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class CommandBackend;

namespace media {

// The channels this model edits are numbered as the renderer's pictures: Live n → n,
// Clip n → 32 + n (clip-channels.md CL§1.4); every `channel` below is such a number.
constexpr int ClipPictureBase = 32;
constexpr int GfxPictureBase = 64; // GFX n → 64 + n (gfx-channels.md GFX§8.2: engine-global like Live)
constexpr int ImagePictureBase = 96; // Image n → 96 + n (image-channels.md IC§4.1)
inline bool isImage(int picture) { return picture > ImagePictureBase; }
inline bool isGfx(int picture) { return picture > GfxPictureBase && picture <= ImagePictureBase; }
inline bool isClip(int picture) { return picture > ClipPictureBase && picture <= GfxPictureBase; }
inline int clipChannel(int picture) { return picture - ClipPictureBase; }
inline int gfxChannel(int picture) { return picture - GfxPictureBase; }
inline int imageChannel(int picture) { return picture - ImagePictureBase; }

// One entry of a `*DATA` list: `{ <ID> <active 0|1> "<name>" "<s>" <hybrid 0|1> }`.
struct Entry {
    QString id;      // LIVE3, BACKGROUND, CLIP2 …
    bool active = true;
    QString name;    // CHANNEL_NAME
    QString fourth;  // the 4th field (LI-Q3)
    bool hybrid = false;
    bool special() const { return id == QLatin1String("BACKGROUND") || id == QLatin1String("FOREGROUND"); }
    int liveChannel() const; // the picture number (Live n, 32 + Clip n), 0 for other kinds
    bool operator==(const Entry &o) const = default;
};

// A list reply; the HYBRID list's doubled entries (LI§2.5 [V]) are listed once.
QList<Entry> parseList(const QString &payload);
// "LIVE7" / "BUILT_IN*IMAGE*LIVE7" → 7, "CLIP2" / "BUILT_IN*IMAGE*CLIP2" → 34, "GFX3" → 67,
// "IMAGECHANNEL4" → 100; 0 otherwise.
int liveChannelOf(const QString &id);
QString liveAssetId(int channel); // BUILT_IN*IMAGE*LIVE<n> / BUILT_IN*IMAGE*CLIP<n − 32> / …GFX<n − 64> / …IMAGECHANNEL<n − 96>
QString channelLabel(int channel); // Live7 / Clip2 / GFX3 / Image 4
// The icon of a channel's kind (live-input, clip-input, gfx-channel, image-channel).
QString channelIcon(int channel);

// Commands (LI§2.4, §2.5; CL§2).
QString channelLocation(const QString &scene, int channel); // #S*VIDEO*VIDEOIN*<n> / #S*VIDEO*CLIPIN*<n − 32> / #S*GFX*<n − 64> / #S*IMAGECHANNEL*<n − 96>
QString targetSet(const QString &scene, int channel, const QString &target);
QString propertySet(const QString &scene, int channel, const QString &property, const QString &value);
QString propertyGet(const QString &scene, int channel, const QString &property);
QString nameSet(const QString &scene, int channel, const QString &name); // CHANNEL_NAME (quoted)
QString centerSet(const QString &scene, int channel, bool x, double value, bool lockPos); // `SET <f> LOCK_POS|NO_LOCK_POS`
QString deleteEntry(const QString &scene, const QString &list, int index);
QString moveEntry(const QString &scene, int from, int to, bool after);
QString listGet(const QString &scene, const QString &list);
// The target a DVE drop / "Add as DVE" gives (INACTIVE → DVE, TEXTURE → HYBRID), and
// "Add as Hybrid" (anything → HYBRID).
QString dveTargetFor(const QString &current);
// `#S*VIDEO*BACKGROUND_GRAPHICS_TARGET` / `…FOREGROUND…` (GMA§2.5).
QString graphicsTargetLocation(const QString &scene, bool foreground);
// BUILT_IN*IMAGE*BACKGROUND → 0, …FOREGROUND → 1, anything else −1 (the Built Ins "Channel" folder).
int graphicsEntryOf(const QString &id);
// A Live asset dropped on a container (LI§2.1, the OBC rule of LI-Q1): V3 the classic
// texture, V4 an unlit Phong with the channel in its COLOR slot (as an image drop).
QStringList textureDrop(int container, int channel, bool v4);

// The properties the Media Asset panel shows (LI§5): name, read-only flag, group.
struct PanelField {
    const char *property;
    const char *label;
    const char *group; // Transformation, Content, Keyer, Color Correction, Talent Reflection, SHM Aux
    enum Kind { Float, Bool, Enum, Text, Color } kind;
    const char *enums = nullptr;
    const char *def = nullptr; // a number field's default (a click on its label resets to it); null: none
};
const QList<PanelField> &panelFields();
// How an Enum field's command value is shown ("SCALE_TO_FILL" → "Scale to fill").
QString enumLabel(const QString &value);
// The GFX tab's properties (gfx-channels.md GFX§7, §8.6), read with the panel's for a GFX channel.
QStringList gfxProperties();
// The Image tab's properties (image-channels.md IC§5), read with the panel's for an Image channel.
QStringList imageProperties();
// How an Image channel's IMAGE string is shown (IC§5): a hub path without its `IMAGE*`, any
// other string as stored.
QString imageDisplayName(const QString &image);

} // namespace media

// The lists of the current scene and the channel edits, each in an undo bracket.
class MediaAssetSession : public QObject
{
    Q_OBJECT
public:
    explicit MediaAssetSession(CommandBackend *link, QObject *parent = nullptr);
    void setScene(const QString &scene);
    QString scene() const { return m_scene; }
    void refresh();
    const QList<media::Entry> &list(const QString &name) const; // DVE, TEXTURE, HYBRID
    bool liveInputs() const; // an OBC renderer with sources (capability live-inputs)
    bool clipPlayers() const; // an OBC renderer with clip players (capability clip-channels)

    void setTarget(int channel, const QString &target);
    void addAsDve(int channel);    // TARGET DVE, or HYBRID for a texture channel
    void addAsHybrid(int channel);
    void remove(const QString &list, int index);
    void move(int from, int to, bool after);
    // The Background / Foreground entries of the DVE list (ui/global-media-assets.md GMA§2.5,
    // GMA-Q2): delete → `#S*VIDEO*<BACKGROUND|FOREGROUND>_GRAPHICS_TARGET SET INACTIVE`, the
    // entry dragged back from the Built Ins "Channel" folder → `SET DVE`.
    void setGraphicsTarget(bool foreground, bool dve);
    void setActive(int channel, bool on);
    void rename(int channel, const QString &name);
    void setProperty(int channel, const QString &property, const QString &value, const QString &label = {});
    void setCenter(int channel, bool x, double value, bool lockPos);
    // A dragged value (the number fields): one undo step from beginGesture to endGesture, the
    // values in between sent as they come.
    void beginGesture(int channel, const QString &label);
    void gestureProperty(const QString &property, const QString &value);
    void gestureCenter(bool x, double value, bool lockPos);
    void endGesture();
    bool gestureActive() const { return m_gestureChannel != 0; }
    // A GFX channel's scene (GFX§8.6): assign (`<uuid>` / `SCENE*<path>`; empty clears), the scene
    // shown (its handle and name), the play controls on it (`SHOW 0.0`, START, STOP, CONTINUE).
    void setGfxScene(int channel, const QString &scene);
    // The Live / Clip / GFX channels on the scene's image zones (Background, Foreground, Aux;
    // GMA§2.6): they keep TARGET INACTIVE and are in no MEDIA_ASSETS list, so they are read
    // from the zones, as list "ZONES" (Entry: id = LIVE1 / CLIP2 / GFX3, name = the zone label,
    // fourth = the zone, active = the zone's Active). Clear → `<zone>*IMAGE*IMAGE RESET`.
    void setZoneActive(const QString &zone, bool on);
    void clearZone(const QString &zone);
    // An Image channel's image (image-channels.md IC§5): `IMAGE SET <uuid>` (also `IMAGE*<path>`),
    // empty clears (`IMAGE SET`); one undo step on the channel object.
    void setImage(int channel, const QString &image);
    // The name and the pixel size of the hub image an IMAGE string names (`<uuid>*NAME GET`,
    // `*SIZE GET`; the path form by its path): empty / invalid when it is not known.
    void readImageInfo(const QString &image, std::function<void(const QString &name, const QString &size)> done);
    void readGfxScene(int channel, std::function<void(const QString &instance, const QString &name)> done);
    void gfxStage(int channel, const QString &verb);
    // Reads the panel's properties of a channel (`done` with property → value).
    void readChannel(int channel, std::function<void(const QHash<QString, QString> &)> done);
    // The source status line of each channel with a source (OBC renderer): Live channels
    // CONFIGURATION*OBC_LIVEIN*<n>*STATUS, Clip channels CONFIGURATION*OBC_CLIPIN*<n>*STATUS.
    void readStatus(const QList<int> &channels, std::function<void(const QHash<int, QString> &)> done);

signals:
    void changed();
    void error(const QString &text);

private:
    void edit(int channel, const QString &label, const QStringList &commands);
    QPointer<CommandBackend> m_link;
    QString m_scene;
    QHash<QString, QList<media::Entry>> m_lists;
    int m_generation = 0;
    int m_gestureChannel = 0;
};

} // namespace obc
