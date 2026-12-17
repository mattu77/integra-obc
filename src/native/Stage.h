// The stage model over the element tree (scene-runtime.md NR§7, S§12):
// the director tree in 0744, channels in their animated objects' 0223 lists,
// keys in 02AE, events in the directors' 02CE. Handles stay next to the
// elements (ContainerData::channels, Scene::directors).
#pragma once

#include "Runtime.h"

#include <QList>
#include <QSet>
#include <QString>

namespace obc::native::stage {

struct DirNode {
    Handle handle = 0;
    int index = 0;        // in Scene::directors and the 042F entries (0 = $root)
    int depth = 0;        // 1 = top level
    int parent = -1;      // index of the parent director (0 = $root)
    QString path;         // director-only index path: "0", "1/0" (S§12.3 02C0)
    QString namePath;     // "Second$Copy"
    Element *entry = nullptr; // 042F
    Element *dir = nullptr;   // 0429
    QList<int> children;
};

// The director tree of a scene; [0] is $root.
QList<DirNode> directors(Scene &s);
const DirNode *director(const QList<DirNode> &tree, Handle h);
const DirNode *directorByPath(const QList<DirNode> &tree, const QString &path);
// "Main" or "Second$Copy" (no leading $) → the director, or nullptr.
const DirNode *directorByName(const QList<DirNode> &tree, const QString &namePath);

// Rebuilds 0744 from a tree of entries (pre-order with child counts) and
// rewrites the 02C0 director paths of every channel when paths changed.
struct EditTree {
    struct Node {
        Element entry{0x042F};
        DirectorId id;
        QList<int> children;
    };
    QList<Node> nodes; // [0] = $root
};
EditTree editTree(Scene &s);
void commitTree(Runtime &rt, Scene &s, const EditTree &t);

// A channel found by handle.
struct ChannelRef {
    Container *container = nullptr;
    QString owner;
    int index = -1;       // among the 02A0 children of the owner's list
    Element *channel = nullptr; // 02A0; a sub-channel: its 02A9 (S§12.3 split form)
    ChannelId *id = nullptr;
    // A sub-channel of a split channel: the parent 02A0, its id, and the index among its subs.
    Element *parent = nullptr;
    ChannelId *parentId = nullptr;
    int sub = -1;
    bool valid() const { return channel != nullptr; }
    bool isSub() const { return parent != nullptr; }
    Element *top() const { return parent ? parent : channel; } // the 02A0 (director, class, property)
};
ChannelRef findChannel(Runtime &rt, Handle channel, bool forWrite);
// In stage order (runtime.md VR§5.3): the actors of a director in the order their first channel in
// it was created, a container's own channels (transformation) before its plugins' in list order, the
// channels of one plugin by name. A null path: every director's, each in that order.
QList<ChannelRef> channelsOf(Runtime &rt, Scene &s, const QString &directorPath);
// The class element of a channel 02A0; a sub-channel 02A9 is its own body.
Element *channelBody(Element *channel02A0);
// The sub-channels 02A9 of a split channel (empty: not split).
QList<Element *> subChannels(Element *channel02A0);
QString channelName(Element *channel02A0);
QString channelDirector(Element *channel02A0);
quint32 channelClassId(Element *channel02A0);
QString channelClassName(Element *channel02A0);
QString keyClassName(Element *channel02A0);
Element *keyList(Element *channel02A0); // 02AE
QList<Element *> keys(Element *channel02A0);
double keyTime(const Element *key);

// The animatable properties of a Live / Clip channel (clip-channels.md CL§4.1): the DVE
// floats (CChannelFloat, class 1) and Priority (CChannelInt), with their record fields.
struct MediaAnimProp {
    const char *property; // POS_X …
    const char *name;     // PosX …
    quint16 field;        // the record's element
    bool integer;
    float def;
};
const MediaAnimProp *mediaAnimProp(const QString &propertyOrName);
// A Live / Clip channel actor ("VIDEOIN<n>", "CLIPIN<n>"): its channel number, else 0.
int mediaActorChannel(const QString &actor, bool *clip = nullptr);

// The time of a director now (NR§7.4) and its channel-local time base
// (A§1.3: the director time includes its own and its ancestors' offsets).
double directorTime(Runtime &rt, Scene &s, Handle d);
double offsetChain(const QList<DirNode> &tree, const DirNode &d);
// Director length (A§3.3): the end of its last key, cached like the engine
// (recomputed on key adds/deletes and channel property changes).
// Action channels (S§12.7): the keys 05B0 of a channel 02CB, and the handles of a director's
// channels and keys, aligned with the elements (filled here on first use).
QList<Element *> actionKeys(Element *channel02CB);
QList<ActionId> &actionIds(Runtime &rt, Scene &s, const DirNode &d);
double directorLength(Runtime &rt, Scene &s, const DirNode &d, bool *infinite = nullptr, double *innerEnd = nullptr);
// Merged directors (merge-split-geometry.md MS§3.4): the directors that containers name as
// the director of their merged geometry.
QSet<Handle> mergedDirectors(Runtime &rt, const Scene &s);
// The length a run of `d` covers: its own, and the directors of a merged geometry in or
// below it (they have no clock of their own, MS§10).
double runLength(Runtime &rt, Scene &s, const QList<DirNode> &tree, const DirNode &d, bool *infinite = nullptr);
void touchLength(Scene &s, const QString &directorPath);

// Writes the values of `d`'s channels at its current time into the stored
// properties (NR§7.3; no dirty flag, A§5.10).
// Channel by channel in stage order; a script parameter's OnParameterChanged runs right after its
// channel's write, when the value changed (VR§5.3).
void evaluate(Runtime &rt, Scene &s, Handle d);
// One channel at its director's current time (a key edit, Keyframe.UpdateAnimation, VR§5.4), with
// the script callback per `mode`.
void evaluateChannel(Runtime &rt, Scene &s, Handle channel, ScriptHooks::Callback mode);
// Evaluates every running director whose time moved since the last call.
void evaluateRunning(Runtime &rt, Scene &s);
// The channels of one object under running directors, at their current time
// (NF§2.4: reads during playback, computed on demand for the object read).
// `owner` limits it to a read of that channel owner ("TRANSFORMATION", "ALPHA",
// "GEOM", "FUNCTION", "" = the container's own); null = every owner.
void evaluateObject(Runtime &rt, Scene &s, Container &k, const QString &owner = QString());
// Director clocks for the views.
// The director whose run moves `d`'s channels: `d` itself when it runs, else the nearest
// running director above it, else `d` (stopped).
Handle drivingDirector(Runtime &rt, const QList<DirNode> &tree, const Scene &s, const DirNode &d);
QList<DirectorClock> clocks(Runtime &rt, Scene &s);

} // namespace obc::native::stage
