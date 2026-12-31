// The live model behind the native interpreter (specs/native/scene-runtime.md,
// cited NR§n): handles, scenes, containers over the element tree, undo
// instances, the dirty flag, the director clocks and the feeds to the views.
//
// The element tree is the document (NR§1): a container owns its `0300`
// element (with every property object and channel in place) in a
// copy-on-write ContainerData, so an undo snapshot or a view delta is a
// shared pointer and a step costs what it changed (NF§2.5). The scene keeps
// the rest of the `0690` document; the `07C0` tree is assembled from the
// containers when a save or a renderer needs the whole document.
#pragma once

#include "ViewFeed.h"

#include "codec/AssetId.h"
#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"

#include <QElapsedTimer>
#include <QSize>
#include <QHash>
#include <QImage>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace obc::render {
class DataFieldTable;
class PreparedChannel;
} // namespace obc::render

namespace obc::native {

using Handle = qint64;
using codec::Element;

class SceneMirror;
class Templates;

// What a handle names (NR§2.1).
enum class Obj : quint8 {
    None,
    Scene,
    Container,
    Geometry,          // GEOM*#g (the geometry object)
    GeometryPlugin,    // the geometry plugin instance (GEOM_PLUGIN stage rows)
    Material,          // classic material MATERIAL*#m
    MaterialDefinition,// V4 material MATERIAL_DEFINITION*#md
    TextureImage,      // an image in use (TEXTURE_IMAGE*#t, IMAGE*#t)
    Texture,           // the classic texture object of a container
    Light,             // V4 container light
    Alpha,
    Key,
    Expert,
    ActionChannel,     // an action channel of a director (container = the director)
    ActionKey,         // a key of one (container = the director)
    GlobalIllum,
    Script,            // container or scene script holder (CVScript)
    SubsceneWrapper,
    Function,          // a function plugin instance
    Shader,
    Animation,
    Globals,           // scene globals (CVSceneGlobals)
    Background,        // the background material
    SceneLight,        // #S*LIGHT<n> object
    SceneLightMaterial,
    Camera,            // #S*CAMERA<n> object
    Layer,
    Stage,
    Director,
    Channel,
    Keyframe,
    Event,
    View,              // EDITOR*n
    BuiltInObject,     // an object of a container built-in (a Texture Slot's slot, R4H§10)
    ImportTask,        // IMPORTER*TASKS NEW: a font import task (AD§5.5, R2k)
};

// A channel's identity next to its element (NR§4.2: handles survive undo).
struct ChannelId {
    Handle handle = 0;
    QList<Handle> keys; // aligned with the keys in the channel's 02AE list
    // The sub-channels of a split channel (S§12.3: the 02A9 children of the body's 02D8,
    // X Y Z or R G B [A]), aligned with them; each a float channel with its own key handles.
    QList<ChannelId> subs;
    // When the channel joined its director (VR§5.3 stage order: an actor's place in a director is
    // that of its first channel there): a Scene::joinSequence number and the director path it was
    // taken in; 0: not seen yet (a loaded or re-inserted channel joins when stage::channelsOf
    // first sees it, in tree order). Restored with the data by undo.
    quint64 joined = 0;
    QString joinedPath;
};

// Gives every list of channel ids (and their sub-channel lists) storage of its own.
inline void detachChannelIds(QList<ChannelId> &ids)
{
    ids.detach();
    for (ChannelId &id : ids) {
        id.keys.detach();
        detachChannelIds(id.subs);
    }
}
inline void detachChannelIds(QHash<QString, QList<ChannelId>> &channels)
{
    channels.detach();
    for (auto it = channels.begin(); it != channels.end(); ++it)
        detachChannelIds(it.value());
}

// The copy-on-write unit of a container.
struct ContainerData {
    Element el{0x0300};                          // the 0300 element
    QHash<QString, Handle> objects;              // slot ("GEOM", "MATERIAL_DEFINITION", "FUNCTION*Coco") → handle
    QHash<QString, QList<ChannelId>> channels;   // owner ("TRANSFORMATION", "ALPHA", "GEOM", "FUNCTION*Coco", "") → ids
    QHash<QString, QString> side;                // NR§3.3: values of properties whose file field is unknown
    quint64 version = 0;                         // a new value on every mut() (caches of derived reads)
    // Merge / split (merge-split-geometry.md MS§3.4, §7.2): the merged director of this
    // container's geometry tree (0: none), and the deactivated-reference state (MS§5).
    Handle mergedDirector = 0;
    bool referenceDeactivated = false;
};

struct Container {
    Handle handle = 0;
    Handle scene = 0;
    Container *parent = nullptr;
    QList<Container *> children;
    // The container tree of a merged geometry (MS§3.3): its roots have `innerRoot` set and
    // this container as `parent`, but are not rows of the scene tree.
    QList<Container *> inner;
    bool innerRoot = false;
    std::shared_ptr<ContainerData> data;
    bool open = true; // tree expansion: run time only, not undoable (T-35)
    // The Changes generations in which this container is already listed as a
    // value change (Runtime::containerValuesChanged: one hash insert per publish).
    quint64 viewValuesQueued = 0, mirrorQueued = 0, viewParamQueued = 0;
    QString viewParamQueuedName; // the parameter listed in viewParamQueued
    int transformCopyIndex = -1; // a hint: the index of slot 26 in the element (script writes)
    // The last numeric plugin parameter written by Commands::setPluginNumber,
    // valid while (data, version) stay: script writes every field.
    struct ParamHint {
        const ContainerData *data = nullptr;
        quint64 version = 0;
        QString slot, name;
        QByteArray nameUtf8;
        codec::Element *value = nullptr;
        quint8 kind = 0; // 1 float, 2 int, 3 radio / list, 4 bool
        bool hasRange = false;
        double min = 0, max = 0;
        int options = 0;
    } paramHint;
    // The value elements of the transformation (both copies) and alpha,
    // resolved once per (data, version): script reads and writes every field
    // and the views' value deltas (model::valueSlots).
    struct ValueSlots {
        const ContainerData *data = nullptr;
        quint64 version = 0;
        codec::Element *tf[4] = {};   // position, rotation, scaling, center (07B0)
        codec::Element *copyRoot = nullptr; // the slot-26 copy (07B0), or null
        bool copyInSync = false;            // the copy equals the transformation (bytes) when resolved
        codec::Element *copy[4] = {}; // the same in the copy
        codec::Element *alpha = nullptr; // 0302 0220 0226
        bool hasAlpha = false;           // 0302 present (Container.Alpha is not Null)
        bool hasGeometry = false;        // model::hasGeometry (Container.Geometry is not Null)
        Handle geometryPlugin = 0;       // objects["GEOM_PLUGIN"] (Geometry.PluginInstance)
    } valueSlots;
    // A scene-level animation actor (A§2.1: "CAMERA<n>", "LIGHT<n>", "SCENE"):
    // not in the tree; its element holds the actor's channel list 0223, kept in
    // sync with the camera / light / document element (Runtime::syncActor).
    QString actor;
    double evaluatedStamp = -1; // stage::evaluateObject: the running directors' times last written
    double evaluatedQuick = -1; // … and the run-clock field + run states of that check
    const ContainerData *evaluatedData = nullptr;
    // TREE GET_EX details of this container for (data, version) (NF§1: cheap polls).
    const ContainerData *detailsOf = nullptr;
    quint64 detailsVersion = 0;
    QString details;

    // Prepared animation channels (render::PreparedChannel) by a hash of the
    // channel element (stage::evaluate, evaluateObject).
    QHash<size_t, std::shared_ptr<const render::PreparedChannel>> prepared;
    // … and by channel element while the data and its version stay (no
    // serialization per evaluation: animated script parameters every field).
    const ContainerData *preparedData = nullptr;
    quint64 preparedVersion = 0;
    QHash<const codec::Element *, const render::PreparedChannel *> preparedByElement;

    const ContainerData &get() const { return *data; }
    // The data for writing: cloned first when an undo step or a view holds it.
    ContainerData &mut()
    {
        mutValues();
        data->version = nextVersion();
        return *data;
    }
    // For writes of evaluated animation values only: the channels and every
    // other cached derivation stay valid.
    ContainerData &mutValues()
    {
        if (data.use_count() > 1) {
            data = std::make_shared<ContainerData>(*data);
            // The copy's channel ids get storage of their own now: a later write to either copy
            // must not detach the other's lists, which stage::channelsOf caches point into.
            detachChannelIds(data->channels);
            data->version = nextVersion(); // (data, version) identifies the content (channel caches)
        }
        return *data;
    }
    static quint64 nextVersion()
    {
        static quint64 versions = 0;
        return ++versions;
    }
};

// One structure-and-data picture of a scene's tree (tree brackets, NR§4.1).
struct TreeSnapshot {
    struct Node {
        Handle handle = 0;
        Handle parent = 0;
        std::shared_ptr<ContainerData> data;
        bool open = true;
        bool inner = false; // a root of the parent's geometry tree (Container::innerRoot)
    };
    QList<Node> nodes; // pre-order (a container's geometry tree before its children)
};

struct ActionId {
    Handle handle = 0;
    QList<Handle> keys; // aligned with the keys (02AE)
};

struct DirectorId {
    Handle handle = 0;
    QList<Handle> events; // aligned with the event keys (02CE/02AE)
    QList<ActionId> actions; // aligned with the action channels (042B), filled on first use
};

// The playback state of a director (NR§7.4); the time is a pure function of
// the steady clock, so GETs and the render thread agree.
struct DirectorRun {
    double time = 0;     // when stopped; the base time when running
    qint64 baseNs = 0;
    int direction = 0;   // 0 stopped, ±1 running
    double stopAt = std::numeric_limits<double>::quiet_NaN();
    bool reverse = false; // the last START / CONTINUE direction
    double evaluatedAt = std::numeric_limits<double>::quiet_NaN(); // NR§7.3: values written for this time
    double actionFrom = std::numeric_limits<double>::quiet_NaN(); // the time action keys were fired up to; NaN: none pending
    int actionEntry = 0; // the run's first pass: 1 a CONTINUE, 2 a START, whose first key fires too (A§4.8)
};

struct StageSnapshot {
    Element stage{0x0740};
    QList<DirectorId> directors;
    QList<TreeSnapshot::Node> containers; // channels live in the containers
};

// An undo step (NR§4).
struct RestoreUnit {
    enum Kind { ContainerState, SceneTree, Stage, SceneElement, SceneSide, RenderEngine };
    Kind kind = ContainerState;
    QString cls;         // reply class (NC§8): CONTAINER, POSXYZ, SCENETREE, CStage, …
    QString location;    // "#c*TRANSFORMATION*POSITION", "#md"
    QStringList remembered;
    Handle scene = 0;
    Handle container = 0;
    std::shared_ptr<ContainerData> before, after;          // ContainerState
    std::shared_ptr<TreeSnapshot> treeBefore, treeAfter;   // SceneTree
    std::shared_ptr<StageSnapshot> stageBefore, stageAfter;// Stage
    QList<quint16> elementPath;                            // SceneElement: path below 0690
    int elementIndex = 0;                                  // nth child for list members (cameras, lights)
    std::shared_ptr<Element> elBefore, elAfter;
    QHash<QString, QString> sideBefore, sideAfter;         // SceneSide (with SceneElement)
    int engineBefore = -1, engineAfter = -1;               // RenderEngine: 3 / 4
    // SceneElement: further children of 0690 restored with it (an image zone's slot 0697 …,
    // 06F8; GMA§2.6), null when absent.
    QList<quint16> docIds;
    QList<std::shared_ptr<Element>> docBefore, docAfter;
};

struct UndoStep {
    QString label;
    QString text;        // STATE GET text (with the object name, NR§4.4)
    QList<RestoreUnit> units;
    bool sameOrder = false; // a merge / split step: redo applies and answers in the undo's order (MS§5)
};

struct UndoInstance {
    QString name;
    QList<UndoStep> steps;
    int position = 0; // steps done
};

struct ViewRecord;
struct Scene;

// What the runtime tells the VizScript bridge (ScriptBridge.h): objects that
// go away, and animated script parameters written by the stage evaluator
// (runtime.md VR§5.3).
class ScriptHooks
{
public:
    virtual ~ScriptHooks() = default;
    virtual void containerGone(Handle container) = 0;
    // An animated script parameter written by the evaluator (VR§5.3, §5.4): stored at once and,
    // by `mode`, OnParameterChanged called before the next channel is written. True: a callback
    // ran (the scene may have changed under the caller).
    enum class Callback { IfChanged, Always, Never };
    virtual bool parameterWritten(Container &k, const QByteArray &name, double value, Callback mode) = 0;
    // A geometry changed (VR§4.6): its text (GEOM*TEXT SET, Geometry.Text), else one of its
    // plugin parameters to a new value; OnGeometryChanged of the subscribers, synchronously.
    virtual void geometryChanged(Container &k, bool text) = 0;
    // Animated script parameters (owner "SCRIPT" of the channel lists).
    struct ParameterInfo {
        int kind = 0; // 1 FLOAT, 2 INT, 3 BOOL (S§8.5 types), 0 none
        double min = 0, max = 0, value = 0;
    };
    virtual ParameterInfo parameter(const Container &k, const QString &name) = 0;
    virtual void channelCreated(Container &k, const QString &name) = 0;
    // EDITING / RUNNING / RUN_TIME_ERROR of a holder (the tree icon SCRIPT*<status>).
    virtual QString statusWord(Handle owner) = 0;
};

struct Scene {
    Scene();
    ~Scene();
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;
    Handle handle = 0;
    QString uuid;          // "<…>"; empty: never saved
    QString name;          // stored name; empty: never saved
    QString folder;        // "/vizartist-qt-test"
    bool session = true;   // made or loaded for editing (SCENE INFO session=1)
    int muxSession = 0;    // the scope that loaded it (ClientContext::muxSession, O5§5.2)
    bool isTemplate = false; // subscene template copy (channel=1); also a GFX channel's private clone
    int gfxChannel = 0;      // a GFX channel's private clone of a scene (gfx-channels.md GFX§1.3): its channel
    quint64 changeStamp = 0; // grows with every change Runtime is told of (the GFX producer's rebuilds)
    Handle templateHost = 0; // the scene whose subscene this template serves
    bool dirty = false;
    bool v4 = true;
    bool readOnly = false;
    codec::AssetItem stored; // units of the loaded blob or the template (NP§2.1)
    QString versionText;   // "<saved-by>" field of VERSION GET

    Element root{0};       // stream root → 0690 (07C0 holds an empty tree; containers below)
    QList<Container *> roots;
    QList<codec::AssetId> references; // link list 2 as loaded / assigned (NP§2.4)
    // Image channels (specs/render/image-channels.md IC§4.2, §4.3): per channel (1 … 32) the
    // IMAGE string whose resolution was started, and the hub image the channel shows — the
    // last one that became resident (a newly set image replaces it only once it is loaded).
    QHash<int, QString> imageRequested;
    QHash<int, codec::AssetId> channelImages;

    // Fixed objects.
    Handle globals = 0, background = 0, stageHandle = 0, script = 0, scriptPlugin = 0, scriptInstance = 0;
    QList<Handle> cameras;      // 16
    QList<Handle> lights;       // 8
    QList<Handle> lightMaterials;
    QList<Handle> layers;       // 4
    QList<Container *> actors;  // scene-level animation actors (Container::actor)
    QList<DirectorId> directors; // aligned with the 042F entries of 0744 (pre-order, $root first)
    QHash<Handle, DirectorRun> runs;
    Handle currentDirector = 0;
    bool autoStarted = false; // its AUTO_START directors ran when it was first shown
    // The time each director's channels were last evaluated at, on the scale of the run that
    // evaluated them (its own, or a director's above it): what a standing director's clock
    // tells the views (stage::clocks).
    QHash<Handle, double> evaluatedTimes;
    quint64 joinSequence = 0; // ChannelId::joined

    QHash<QString, double> directorLengths; // cached like the engine's (A§3.3)
    struct Extent {
        bool infinite = false;
        double innerEnd = 0;
    };
    QHash<QString, Extent> directorExtents; // the rest of a length computation, same lifetime
    quint64 contentRevision = 0;            // every content change (Runtime::touch)
    // SceneSource::frozen, by container and plugin; an entry of a plugin that is on again does nothing.
    QHash<std::pair<Handle, QString>, std::shared_ptr<const codec::Element>> frozenFunctions;
    QByteArray stageAllKey;                 // STAGE GET ALL reuse (CmdStage.cpp)
    QString stageAll;
    // stage::mergedDirectors per structural revision (asked for every clock publish).
    mutable quint64 mergedDirectorsRevision = 0;
    mutable QSet<Handle> mergedDirectorsCache;
    Handle controlTree = 0;                 // the `CVControlTree #n` object of merge / split undo replies (MS§5), made on first use
    Handle markedChannel = 0;               // GET ALL field 8 (the last channel whose keys were deleted)

    // Run-time state (NR§3.2).
    int currentCamera = 1;
    QList<Handle> edited;       // EDITED_OBJECTS: containers, primary first
    int editedCamera = 0;       // EDITED_OBJECTS is camera n (1-based), 0 = none
    QString mergeStyle = QStringLiteral("NEW");
    QHash<QString, QString> side; // NR§3.3 scene-level values (globals, cameras, lights)

    // Search state (T-37 … T-39).
    QList<Handle> searchHits;
    int searchCursor = -1;
    int searchCount = 0;

    // Revisions and change sets: one set for the interpreter's mirror, one
    // for the view feeds (each consumer clears its own).
    quint64 revision = 1;       // structural revision
    bool structureDirty = true; // the next delta batch carries a rebuild
    struct Changes {
        // A new value on every clear (Container::valuesQueued: already listed).
        quint64 generation = nextGeneration();
        static quint64 nextGeneration()
        {
            static quint64 g = 0;
            return ++g;
        }
        QSet<Handle> containers;
        QSet<Handle> values;       // only transformation / alpha values changed (ViewDelta::Values)
        QList<QPair<Handle, QString>> geometryParams; // only these numeric geometry plugin parameters changed (repeats possible)
        QSet<int> cameras, lights; // 0-based
        bool globals = false;
        bool isEmpty() const
        {
            return containers.isEmpty() && values.isEmpty() && geometryParams.isEmpty() && cameras.isEmpty() && lights.isEmpty() && !globals;
        }
        void clear() { *this = Changes{}; }
    };
    Changes mirrorChanges, viewChanges;
    std::unique_ptr<SceneMirror> mirror; // the interpreter thread's derived-read mirror
    bool mirrorStale = true;
    QList<codec::AssetItem> assets;      // referenced items fetched so far
    QHash<QString, Handle> images;       // image uuid → its TEXTURE_IMAGE handle (shared, P§5.2)
    QHash<QString, Handle> fonts;        // FONT / FONT_FACE uuid → its `#f` (GEOM*FONT GET, MA-1)

    Element *document() { return root.child(0x0690); }
};

// One face of the font library (AD§5.2, TV§3.5): the columns of `FONT_LIBRARY*FONT_FACE SEARCH`.
struct FontLibraryFace {
    QString face, family, style, file, fileName, hash;
    QString row() const { return QStringList{face, family, style, file, fileName, hash}.join(u'\t'); }
};

// A Viz Engine font import task (AD§5.5): IMPORTER*TASKS NEW "<file>" → #t.
struct FontImportTask {
    QString file;
    QString location = QStringLiteral("Fonts"); // DB_LOCATION (the engine's default)
    QString name;                               // DB_NAME (default: DB_NAME_SUGGESTION)
    QList<QPair<QString, QString>> faces;       // family, style per face of the file
    // After START:
    QString fileStatus;                          // IMPORT_RESULT*FONT_FILE STATUS
    QList<QString> resultFaces;                  // "<face uuid>\t<family>\t<style>"
};

// An FBX scene import task (specs/protocol/fbx-import.md FX§1.2): IMPORTER*TASKS NEW "<file>.fbx" → #t.
struct FbxImportTask {
    QString file;     // the local file
    QString wireFile; // FILE_PATH as given
    QString taskName; // TASK_NAME
    QString location; // DB_LOCATION as set (GET answers it with a trailing slash)
    QString name;     // DB_NAME
    bool v4 = true, textures = true, skinning = true;
    bool replaceTexture = true, replaceTransform = true, log = false, progress = false;
    // OBC extensions (FX "OBC extensions"), all off by default.
    bool obcAxes = false, obcUnits = false, obcVertexColors = false, obcVisibility = false, obcAllTakes = false;
};

struct HandleRef {
    Obj kind = Obj::None;
    Handle scene = 0;
    Handle container = 0; // owning container (objects, channels, keys)
    QString slot;         // ContainerData::objects key; for keys the channel handle as text
    int index = -1;       // camera / light / layer number (1-based), view number
};

// An image or other asset that commands reference by uuid.
struct AssetEntry {
    codec::AssetId id;
    QString name;
    QString path;   // "vizartist-qt-test/obc_ni_img_031710" (without the leading /)
    int type = 0;
    QSize size;     // images
    std::optional<codec::AssetItem> item;
};

// The tree of a geometry asset as the commands see it (AD§3.3; R2i).
struct GeometryInfo {
    quint32 kind = 0;
    bool plugin = false, tree = false;
    struct Row {
        QString path; // "1/2" inside the geometry
        QString name;
        bool children = false;
    };
    QList<Row> rows;
};

// One of the 32 engine-global GFX channels (gfx-channels.md GFX§8.2, user decision 2026-11-20:
// GFX channels are engine-global like Live and Clip channels). The scene shown is a private
// clone of a hub scene (or an existing scene by handle); the render settings are those the
// last scene that assigned or edited the channel stored in its record.
struct GfxChannelState {
    Handle instance = 0;        // the scene rendered (0: none)
    QString locationPath;       // "SCENE*<path>" when assigned by path (GET_OBJECT_LOCATION_PATH)
    Handle owner = 0;           // the scene whose record pushed the settings
    QHash<QString, Handle> clones; // scene uuid → its private clone (re-assigning reuses it, GFX§1.3)
    qint32 camera = 0;          // −1 MAIN_SCENE, 0 AUTO, 1 … 16
    QSize size;                 // the texture size; invalid: the output size
    bool forceKey = false;
    bool controlled = false;
    QString requestedFormat = QStringLiteral("default");
    // What publishGfx() last handed the renderers (GfxScenes).
    Handle sentInstance = 0;
    quint64 sentStamp = 0, sentRevision = 0;
    QString sentSettings;
    QList<DirectorClock> sentClocks;
};

class Runtime
{
public:
    Runtime();
    ~Runtime();

    // Handles (NR§2.1): unique for the runtime's lifetime, from 10001.
    Handle allocate(Obj kind, Handle scene, Handle container = 0, const QString &slot = {}, int index = -1);
    void bind(Handle h, Obj kind, Handle scene, Handle container = 0, const QString &slot = {}, int index = -1);
    void release(Handle h) { m_handles.remove(h); }
    void releaseChannel(const ChannelId &id); // the channel's, its keys' and its sub-channels' handles
    const HandleRef *ref(Handle h) const;
    // The image object of a Live / Clip channel's picture (live-inputs.md LI§2.2, §2.3;
    // picture = Live n or 32 + Clip n): one handle per picture for the runtime's lifetime,
    // shared by every scene (`IMAGE*#h`).
    Handle liveImageHandle(int picture);
    int liveImageChannel(Handle h) const { return m_liveImageChannels.value(h); }
    // The image object of another built-in media asset (GFX<n>, …) shown on a scene image
    // zone (GMA§2.6 `IMAGE*#h`): one handle per name.
    Handle builtInImageHandle(const QString &name);
    // The channel object of a scene's Live / Clip channel (`#S*VIDEO*VIDEOIN|CLIPIN*<n>`, a
    // stage actor row, clip-channels.md CL§4.1): one handle per scene and picture.
    Handle mediaChannelHandle(Handle scene, int picture);
    // The scene and picture of such a handle (picture 0: not one).
    QPair<Handle, int> mediaChannelOf(Handle h) const { return m_mediaChannelOf.value(h); }
    Handle peekNext() const { return m_next; }

    Scene *scene(Handle h) const;
    // Counts container removals: a Container* cached with the count it was
    // seen at is still alive while the count is unchanged (script property slots).
    quint64 containersRemoved = 0;
    Container *container(Handle h) const;
    QList<Scene *> scenes() const;
    Scene *addScene(std::unique_ptr<Scene> s);
    void removeScene(Handle h);

    // Containers.
    Container *createContainer(Scene &s, std::shared_ptr<ContainerData> data, Handle handle = 0);
    void destroyContainer(Container *c); // with its subtree; releases the handles
    void registerObjects(Container &c);  // binds the handles of data.objects and channels
    void releaseObjects(const Container &c);
    // `withInner`: also the containers inside merged geometries (after their owner).
    QList<Container *> preorder(const Scene &s, bool withInner = false) const;
    // The containers of `owner`'s geometry tree in pre-order; `nested`: also the trees of
    // merged containers inside it.
    QList<Container *> innerPreorder(const Container &owner, bool nested = true) const;
    // The scene-tree container whose geometry (at any depth) holds `c`; null for a tree row.
    Container *geometryOwner(const Container &c) const;
    // The nearest container whose geometry tree holds `c` (its `inner` list at some depth).
    Container *innerOwner(const Container &c) const;
    // The 0300 element the views get: `c`'s element with its geometry tree filled in from the
    // live inner containers (MS§10; absolute director paths, marked 7F07).
    Element viewElement(const Container &c) const;
    // The tree in pre-order, then the scene-level actors: every channel owner.
    QList<Container *> stageObjects(const Scene &s) const;
    // A scene-level actor ("CAMERA3", "LIGHT1", "SCENE"), created on demand.
    Container *actor(Scene &s, const QString &name, bool create);
    // The element an actor's channels belong to (camera 0270, light 05E0, document 0690).
    Element *actorElement(Scene &s, const QString &name);
    // Writes the actor's channel list back into its element.
    void syncActor(Scene &s, Container &actor);
    Container *byPath(const Scene &s, const QString &path) const; // "2/1", 1-based
    QString pathOf(const Container &c) const;                    // "2/1"
    // Container parameters (S§8.5 type 16, `CONTAINER|T0/…`). Inside a merged geometry Viz
    // stores them relative to the geometry's tree (its inner roots are T0/1, T0/2 …; MS-6):
    // resolved there first, then from the scene's roots; a scene path steps into a merged
    // container's tree. `refOf` writes the form a parameter of `context` stores.
    Container *resolveRef(const Scene &s, const Container *context, const QString &ref) const;
    QString refOf(const Container *context, const Container &target) const;
    static const Container *treeHolder(const Container &c); // the owner of the merged tree c is in, or null
    QList<Container *> &siblings(Scene &s, Container *c);
    int indexOf(Scene &s, const Container *c);

    // Snapshots.
    std::shared_ptr<TreeSnapshot> snapshotTree(const Scene &s) const;
    void restoreTree(Scene &s, const TreeSnapshot &snap, int *added = nullptr, int *removed = nullptr);
    std::shared_ptr<StageSnapshot> snapshotStage(Scene &s) const;
    void restoreStage(Scene &s, const StageSnapshot &snap);

    // Change tracking (dirty flag NR§5, view deltas NF§2.2).
    void touch(Scene &s);                         // content changed: dirty
    void containerChanged(Container &c, bool dirty = true);
    // Only the transformation vectors or the alpha value of `c` changed (script
    // writes, transformation SETs): the views get a compact value delta.
    void containerValuesChanged(Container &c, bool dirty = true);
    // Only the numeric geometry plugin parameter `name` of `c` changed.
    void containerParamChanged(Container &c, const QString &name, bool dirty = true);
    // A director wrote an animated plugin parameter (geometry, function, shader)
    // of `c`: only the interpreter's mirror follows. The views animate the same
    // channel from the director clocks themselves (LiveScene::applyAnimation), so
    // no view delta is sent; a full container delta per channel and frame was
    // the cost of scenes with many animated plugin values.
    void containerAnimated(Container &c);
    void structureChanged(Scene &s, bool dirty = true);
    void cameraChanged(Scene &s, int index, bool dirty = true); // 0-based
    void lightChanged(Scene &s, int index, bool dirty = true);
    void globalsChanged(Scene &s, bool dirty = true);

    // The whole document with the tree assembled (saves, mirrors).
    Element assembleRoot(const Scene &s, QList<Handle> *preorderHandles = nullptr) const;
    std::shared_ptr<const SceneSource> sceneSource(Scene &s) const;
    // The cached item `id` and everything it references go to the scene's items: the view and
    // program renderers read nothing else (a FONT needs its BASE_FONT, a face its FONT_FILE).
    void addAssetClosure(Scene &s, const codec::AssetId &id) const;
    SceneMirror &mirror(Scene &s); // the interpreter thread's mirror, up to date
    // Commands the interpreter mirror's plugins posted (CMND.post_command, SCEN.set_image_property;
    // THIS_SCENE resolved to the scene), run by Commands after the command that caused them.
    QStringList pluginCommands;
    // The answer to a command a mirror plugin executes (CMND.execute_command, SKA§22): set by the
    // Commands that runs the plugin's callback (functionParamChanged); errors the plugins report
    // (CMND.report_error) while it runs.
    std::function<QString(const QString &)> pluginExecute;
    // The image of an IMAGE reference for a plugin's ASST resolve_image (LiveScene::InterpreterLink::image).
    std::function<QImage(const QString &)> pluginImage;
    QString pluginError;
    // Plugin callbacks running (a mirror being used must not be destroyed meanwhile: a structure
    // change moves it here until the outermost callback returns).
    int pluginCallbacks = 0;
    std::vector<std::unique_ptr<SceneMirror>> retiredMirrors;
    // The DataPool field table of this engine (PC4C§10): shared by the interpreter mirrors of every
    // open scene (group = the scene handle), used on the interpreter thread only. A scene whose
    // mirror was retired is rebuilt when one of its fields is assigned; closing it releases its fields.
    std::shared_ptr<render::DataFieldTable> dataFields;
    // Control plugins renamed by FieldRenamer (`field_id SET_QUIET`, PC3§10): function handle → the
    // id the plugin is still registered with its ControlObject under.
    QHash<Handle, QString> registeredFieldIds;

    // Undo instances per client (NC§1.4 X1): name → instance.
    QHash<QString, UndoInstance> instances;

    // Asset entries by id (images, scenes referenced by uuid).
    QHash<codec::AssetId, AssetEntry> assets;
    QHash<codec::AssetId, std::shared_ptr<const GeometryInfo>> geometryInfo; // by asset (R2i)
    QHash<Handle, FontImportTask> importTasks; // R2k
    // The font library (TV§3.5): the faces of the asset database as last read; empty optional:
    // not read (the first SEARCH / LIST reads it; FONT_LIBRARY UPDATE reads it again, CLEAR
    // and a font import of this renderer drop it).
    std::optional<QList<FontLibraryFace>> fontLibrary;
    QHash<Handle, FbxImportTask> fbxTasks;     // FX§1.2
    QHash<QString, Handle> geometryTreeHandles; // "<container>/<inner path>" → the handle GEOM*TREE lists

    // Views (EDITOR*n).
    struct View {
        int number = 1;
        // A scene editor of a GUI (EDITOR*n: gets the EDIT_CONTAINER broadcasts
        // of NC§7); false for the program channel's layer views (PO§3.3).
        bool editor = true;
        Handle scene = 0;
        ViewState state;
        std::shared_ptr<ViewFeed> feed;
        QHash<QString, bool> flags;
        bool stateDirty = true;
        quint64 sentRevision = 0;
        Handle sentScene = 0;
        Handle hover = 0;          // DROP highlight (V-05)
        QSize pixels{1920, 1080};  // device pixels, reported by the widget
        ViewState sentState;
        QList<DirectorClock> sentClocks;
    };
    QList<View> views;
    View *view(int number);
    View &ensureView(int number); // Views.cpp
    void removeView(int number);  // Views.cpp (EDITOR*n CLOSE, SG§5.2)
    View *viewShowing(Handle scene);
    // Publishes the pending changes of every shown scene to its view feed.
    void publish();
    // The command being executed (Interpreter::execute sets it): named by the
    // debug line of the first dirty flip of a scene (obc.native, debug).
    static QString currentCommand;

    Templates &templates() const { return *m_templates; }
    ScriptHooks *scripts = nullptr; // the VizScript bridge of the interpreter
    // Above 0: key edits change the key only (script Keyframe writes, VR§5.4), no re-evaluation.
    int keyEditsOnly = 0;
    QElapsedTimer clock;   // the steady clock of the director runs
    qint64 steadyOffsetNs = 0; // steadyNowNs() − clock.nsecsElapsed() (the views' time base)
    double fieldRate = 50; // of the output format (A§1.2)
    double frameRate = 25; // frames per second of the output (timecodes `hh:mm:ss:ff`, clip-channels.md CL§2.3)
    // The output format's frame (the views' output frame and camera aspect).
    QSize outputSize{1920, 1080};
    double outputAspect = 16.0 / 9.0;

    // The 32 GFX channels of this engine (index 1 … 32; 0 unused); their scenes are drawn by the
    // renderers that show them (GfxChannels.h).
    std::array<GfxChannelState, 33> gfx;
    // The GFX channels whose scene, directly or through other channels, uses channel n
    // (a cycle: not drawn, GFX§8.2.3).
    bool gfxCycle(int n) const;
    // The GFX channels a scene uses (TARGET ≠ INACTIVE, or an image zone).
    QList<int> gfxUses(const Scene &s) const;
    // Hands the renderers (GfxScenes) every channel's scene, settings and clocks that changed (from publish()).
    void publishGfx();
    bool gfxRendering = true; // false: nothing is handed over (tests of the commands alone)

private:
    QHash<Handle, HandleRef> m_handles;
    QHash<int, Handle> m_liveImages;           // channel → handle
    QHash<Handle, int> m_liveImageChannels;    // handle → channel
    QHash<QString, Handle> m_builtInImages;    // GFX1 … → handle
    QHash<QPair<Handle, int>, Handle> m_mediaChannels; // (scene, picture) → handle
    QHash<Handle, QPair<Handle, int>> m_mediaChannelOf;
    QHash<Handle, Scene *> m_sceneIndex;
    QHash<Handle, Container *> m_containers;
    std::vector<std::unique_ptr<Scene>> m_scenes;
    std::unordered_map<Handle, std::unique_ptr<Container>> m_containerStore;
    Handle m_next = 10001;
    std::unique_ptr<Templates> m_templates;
    QHash<int, std::shared_ptr<const SceneSource>> m_gfxSources; // the last source handed per channel
};

// The index-th (0-based) `item` child of the document list `list` (cameras
// 06A9/0270, lights 06A0/05E0).
const Element *sceneListItem(Scene &s, quint16 list, quint16 item, int index);

} // namespace obc::native
