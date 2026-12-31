// The verb tables of the native interpreter (internal to obcnative). One
// Commands object runs one command for one client; the groups of
// command-coverage.md are spread over Cmd*.cpp files.
#pragma once

#include "Format.h"
#include "Interpreter.h"
#include "Runtime.h"

#include "codec/GeometryData.h"
#include "codec/LiveChannels.h"
#include "render/Geometry.h"
#include "render/RenderMath.h"

#include <QImage>
#include <QStringList>

class QImage;

namespace obc::pluginhost {
class InstanceRecord;
}
namespace obc::render {
struct ScreenBox;
}

namespace obc::native {

class Catalog;
struct PluginClass;

// Shared helpers of the groups.
QString sceneInfoLine(const Scene &s);              // one SCENE INFO line (S-09)
QString mediaOverview(Runtime &rt, const Scene &s); // MEDIA_ASSETS*OVERVIEW*H_DATA (S-17)
void closeScene(Runtime &rt, Scene &s);
std::shared_ptr<ContainerData> freshContainer(Runtime &rt);
Container *copySubtree(Runtime &rt, Scene &dst, const Container &src, Container *parent, int index);
QString treeRows(Runtime &rt, const Scene &s, const QList<Container *> &roots, bool all, bool details, bool label, bool openAlways);
render::Mat4d localMatrixOf(const Element *container);
// A container's measured frame (script/object-model.md VO§2.2.1): box(c), its local box (own
// geometry if active ∪ the active children's boxes through their local matrices, empty: invalid),
// W(c), its world matrix (the centres included), and Π(c), the product of the scalings of the
// container and its ancestors. One implementation for `#c*BOUNDING_BOX GET` and the script members;
// always from the live model (deviation D7).
struct ContainerFrame {
    render::BoundingBox box;
    render::Mat4d world = render::Mat4d::identity();
    render::Vec3d scaling{1, 1, 1};
};
ContainerFrame containerFrame(Runtime &rt, Scene &s, const Container &k);
QString channelClassOf(Runtime &rt, Handle channel);
QString keyClassOf(Runtime &rt, Handle key);
QString v4LightClassName(quint32 classId); // "SpotLight" … (R4L§7)
UndoInstance &instanceFor(Runtime &rt, ClientContext &client);
void renewObject(Runtime &rt, Container &k, const QString &slot, Obj kind);
void dropObject(Runtime &rt, Container &k, const QString &slot);
void dropChannels(Runtime &rt, Container &k, const QString &owner);
// Keeps a fetched asset in the runtime's cache (image sizes decoded).
void cacheItem(Runtime &rt, const codec::AssetItem &it);
// An icon unit stream with its JPEG replaced by `image` (CmdArchive.cpp).
QByteArray iconStreamWith(const QByteArray &stream, const QImage &image);
// A TransparentIcon unit stream with its pixels replaced by `image` (RGBA, scaled to the unit's
// size, or with `ownSize` the unit takes the image's size).
QByteArray transparentIconStreamWith(const QByteArray &stream, const QImage &image, bool ownSize = false);
// The classic material slot with the default material (CmdSlots.cpp).
bool installClassicMaterial(Runtime &rt, Container &k);
// The value (0410) of container slot `key` for writing (CmdSlots.cpp). A saved
// scene can hold an empty slot's table entry without its value, or no entry: it
// is filled from the new-container template first, as TREE CREATE makes it.
Element *writableSlot(Runtime &rt, Container &k, quint32 key);
// Stage pieces shared with merge / split (CmdStage.cpp): a director's event key list
// (042A › 02CE › 02AE) and a new director entry 042F from the parts scene.
Element *eventList(Element *dir);
Element newDirectorEntry(Runtime &rt, const QString &name);
// Custom geometry (CmdGeometry.cpp, R2i): the parsed tree of a geometry asset
// (cached in the runtime) and the asset a container references.
std::shared_ptr<const GeometryInfo> geometryInfo(Runtime &rt, const codec::AssetId &id);
codec::AssetId geometryReference(Runtime &rt, const Container &k);

// FBX import helpers (CmdChannel.cpp, CmdGeometry.cpp, CmdArchive.cpp).
Element importChannelElement(Runtime &rt, quint32 classId, quint16 body, const QString &name, const QString &property, const QString &dirPath);
Element importKeyElement(Runtime &rt, quint32 classId, quint16 keyId);
// The split form of a channel (S§12.3, FX§8.2): the parent body's 02A6 −1, 02D7 1 and 02D8
// (u32 axes, then 1 per axis; returned emptied for the axes), and one empty sub-channel 02A9.
Element *splitFields(Element *body, int axes);
Element splitAxisElement(Runtime &rt, const QString &name, const QString &dirPath, bool colour);
Element inlineMeshGeometry(const codec::GeomMesh &base, const codec::GeomMesh &level0);
std::optional<codec::AssetItem> importImageItem(Runtime &rt, const QImage &image, const QString &name);

// Media assets of a scene (live-inputs.md LI§2.5, CmdLive.cpp): the 148 channel records of 06E4.
struct MediaEntry {
    codec::MediaKind kind = codec::MediaKind::Live;
    int channel = 0;      // 1-based within its kind
    QString id;           // LIVE1, CLIP3, BACKGROUND …
    QString name;         // CHANNEL_NAME
    QString fourth;       // the list entries' 4th field (LI-Q3)
    quint32 target = 0;
    bool active = true;
    qint32 priority = 0;
    bool special = false; // Background / Foreground
};
QList<MediaEntry> mediaEntries(Scene &s);
// DVE (Background, channels by PRIORITY, Foreground), TEXTURE, HYBRID or INACTIVE.
QList<MediaEntry> mediaList(Scene &s, const QString &list);
// The DVE order (Background, channels and Foreground by priority); `all`: Background and
// Foreground also with a graphics target other than DVE (GMA§2.5, §3.2).
QList<MediaEntry> dveSequence(Scene &s, bool all);
// The save's form of the scene video fields in `doc0690` (a copy of the scene's document):
// a V3 save stores the DVE list positions as the priorities (GMA§3.2 [V]); the legacy list
// 07E4 follows the Live records' TARGET and PRIORITY (GMA§3.1).
void videoFieldsForSave(Scene &s, Element *doc0690);
// The OVERVIEW*H_DATA lines of the channels in use, numbered after `firstIndex`.
QString mediaChannelLines(Runtime &rt, Scene &s, int firstIndex);
// The Live channel of a container's classic texture (078B/0778, LI§3.1), 0 for none.
int liveTextureChannel(const Container &k);

// A command split as the engine reads it: `<location> <verb> [args]` (L§).
struct ParsedCommand {
    QString text;       // as received (after the id)
    bool meta = false;  // '@' location
    QString location;   // without the '@'
    QStringList steps;  // location split on '*'
    QString verb;
    QString raw;        // everything after "<verb> " (raw-string SETs, P§1.5)
    QStringList args;   // tokenized arguments

    static ParsedCommand parse(const QString &command);
};

// Reasons of NC§1.3, verbatim.
namespace why {
inline QString invalidCommand(const QString &verb) { return QStringLiteral("invalid command ") + verb; }
inline QString atLocation(const QString &kind) { return QStringLiteral(" at location <%1>").arg(kind); }
inline const QString outOfRange() { return QStringLiteral("location is out of range"); }
inline const QString arguments() { return QStringLiteral("provided arguments do not match command"); }
inline const QString internal() { return QStringLiteral("internal error"); }
inline const QString notInitialized() { return QStringLiteral("Property #%1 has not been intialized, or it is invalid location"); }
inline const QString invalidParameter() { return QStringLiteral("invalid parameter "); }
inline const QString notAvailable() { return QStringLiteral("not available in OBC native backend"); }
inline const QString invalidLocation() { return QStringLiteral("invalid location"); }
} // namespace why

// A font file by its extension (.ttf .otf .ttc .pfb): FONT IMPORT, GET_IMPORTABLE_FILES FONT.
bool isFontFile(const QString &file);
// `CONFIGURATION*<key> GET` as the native backend answers it (CmdMain.cpp, CF-01).
QString engineConfigValue(const QString &key);

inline Reply fail(const QString &reason) { return Reply{{}, true, reason}; }
inline Reply ok(const QString &payload = {}) { return Reply::ok(payload); }

namespace stage {
struct DirNode;
}

class Commands
{
public:
    // Fires the action keys the running directors passed since the last call; the commands run.
    int runDirectorActions(qint64 nowNs);
    Commands(Interpreter &in, ClientContext &client);
    Interpreter::Outcome run(const QString &command);
    // The same for a command already split (the script fast path, VR§7).
    Interpreter::Outcome run(ParsedCommand &c);

    // Helpers shared by the groups.
    Runtime &rt() { return m_rt; }
    // S-15: switches the scene's render pipeline (the three template fields
    // of NP§4.2); content is kept. Returns false when nothing changed.
    bool setRenderEngine(Scene &s, bool v4);
    Interpreter &interp() { return m_in; }
    ClientContext &client() { return m_client; }
    void broadcast(const QString &payload) { emit m_in.broadcast(payload); }
    void command(const QString &text) { broadcast(QStringLiteral("COMMAND ") + text); }
    const Catalog &catalog() const;
    QString viewLocation() const; // "EDITOR*1" of the first native view
    // "COMMAND EDITOR*<n> <rest>" for every view (the engine addresses its
    // scene editors; none exist before the first view, B-03).
    void viewCommand(const QString &rest);
    UndoInstance *currentInstance();
    // "#123" ↔ 123
    static QString loc(Handle h) { return u'#' + QString::number(h); }
    static Handle handleOf(const QString &token, bool *ok = nullptr);

    // Resolution (NR§2.2).
    Scene *sceneOf(const QString &token); // "#S", "SCENE*#S", "\"#S\""
    Container *containerOf(const QString &token);
    // Pending bracket state of this client (U-01 … U-04).
    struct Bracket {
        int rememberDepth = 0;
        QString rememberLabel;
        QStringList rememberLocations;
        QList<RestoreUnit> pending; // before-states, after-states filled at END
        int treeDepth = 0;
        QString treeLabel;
        Handle treeScene = 0;
        std::shared_ptr<TreeSnapshot> treeBefore;
        QHash<Handle, std::shared_ptr<TreeSnapshot>> treeScenes; // per session scene
        QHash<Handle, std::shared_ptr<StageSnapshot>> treeStages; // scenes whose stage a merge / split changed (MS§5)
        Handle treeContainer = 0; // the container of that merge / split
        QString firstName; // the object name for the undo text (NR§4.4)
    };
    Bracket &bracket();

private:
    Reply dispatch(ParsedCommand &c);

    // Groups (one file each).
    Reply mainGroup(ParsedCommand &c);         // CmdMain.cpp: MAIN, CONFIGURATION, DATABASE, KEY2, TRIO, RENDERER, …
    Reply builtInGroup(ParsedCommand &c);      // BUILT_IN*<KIND>*<Name>…, GET_BUILT_IN_GROUPS, DISPLAY_NAME
    Reply sceneVerb(ParsedCommand &c, Interpreter::Outcome *async); // CmdScene.cpp: SCENE NEW/LOAD/SAVE/…
    Reply sceneObject(Scene &s, ParsedCommand &c, int first);       // #S*… properties
    Reply undoGroup(ParsedCommand &c);         // CmdUndo.cpp
    Reply treeObject(Scene &s, ParsedCommand &c, int first);        // CmdTree.cpp: #S*TREE …
    Reply containerObject(Container &k, ParsedCommand &c, int first);
    Reply viewObject(int number, ParsedCommand &c, int first);      // CmdView.cpp
    Reply stageObject(Scene &s, ParsedCommand &c, int first);       // CmdStage.cpp
    Reply handleObject(Handle h, const HandleRef &r, ParsedCommand &c, int first);
    Reply assetObject(const QString &uuid, ParsedCommand &c, int first);
    Reply archiveGroup(ParsedCommand &c, Interpreter::Outcome *async); // CmdArchive.cpp
    Reply archiveStore(ParsedCommand &c);
    Reply archiveImport(ParsedCommand &c);
    Reply importGroup(ParsedCommand &c, Interpreter::Outcome *async);  // CmdArchive.cpp
    Reply imageExport(ParsedCommand &c);                               // CmdArchive.cpp (image-export.md IX§2)
    Reply obcExport(ParsedCommand &c);                                 // CmdExport.cpp (obc-export.md OX§2)
    Reply importerGroup(ParsedCommand &c);                             // CmdFonts.cpp (AD§5.5)
    Reply importTaskObject(Handle h, ParsedCommand &c, int first);     // CmdFonts.cpp
    Reply fontImport(ParsedCommand &c);                                // CmdFonts.cpp: FONT IMPORT (AD§5.3, §5.4)
    Reply fontLibraryGroup(ParsedCommand &c);                          // CmdFonts.cpp: FONT_LIBRARY … (AD§5.2, TV§3.5)
    Reply fontFaceObject(const codec::AssetId &id, ParsedCommand &c, int first); // CmdFonts.cpp: FONT_FACE*<uuid>*… (TV§3.5)
    Reply fbxTaskObject(Handle h, ParsedCommand &c, int first);        // CmdFbxImport.cpp (FX§1.2)
    Reply fbxImport(FbxImportTask task, const QString &wireFile, bool sceneImportRoute); // FX§1.2, §1.3
    Reply databaseGroup(ParsedCommand &c, Interpreter::Outcome *async);

public:
    // Container property groups (CmdProps.cpp, CmdMaterial.cpp, CmdPlugin.cpp).
    Reply transformation(Container &k, ParsedCommand &c, int first);
    Reply propertySlot(Container &k, const QString &kind, ParsedCommand &c, int first);
    Reply rendererShaderPlugin(Container &k, ParsedCommand &c, int first);     // #c*RENDERER_SHADER_PLUGIN (SKA§34.4)
    Reply rendererShaderOfMaterial(Container &k, ParsedCommand &c, int first); // #m*RENDERER_SHADER_PLUGIN…
    // P-03, `#dst*<path> SET #src*<path>` (a property icon dropped on another container): the
    // property of `src` at `path` ("GEOM", "EXTRUSION", "FUNCTION*<Name>", …) with its settings
    // replaces that of `k`; its animation channels stay with the source (CmdSlots.cpp).
    static bool isCopyableProperty(const QString &path);
    Reply copyProperty(Container &k, const QString &path, const Container &src);
    Reply geometry(Container &k, ParsedCommand &c, int first);
    Reply classicMaterial(Container &k, ParsedCommand &c, int first, Element *material, const QString &icon);
    Reply materialDefinition(Container &k, ParsedCommand &c, int first);
    Reply classicTexture(Container &k, ParsedCommand &c, int first);
    Reply v4Light(Container &k, ParsedCommand &c, int first);
    Reply builtIn(Container &k, const QString &kind, ParsedCommand &c, int first); // ALPHA KEY EXPERT GI
    // SHADOW_CASTER, SHADOW_RECEIVER, LIGHT_LAYER_PLUGIN, MASKING_PLUGIN, TEXTURE_SLOT_PLUGIN (render/v4/r2h.md R4H).
    Reply v4BuiltIn(Container &k, const QString &kind, ParsedCommand &c, int first);
    // B4f global built-ins (specs/plugins/b4f.md PB4F, CmdGlobalBuiltins.cpp): GLOW, CLIPPER_TARGET,
    // LOOK_AT, PRIORITY, WINDOW_MASK, PROJECTOR, PROJECTION_TARGET, INSTANCING_PLUGIN,
    // INSTANCING_PRODUCER_PLUGIN, VIRTUAL_WINDOW; Key's 05A0 fields; the scene clipper planes.
    static bool isGlobalBuiltIn(const QString &kind);
    Reply globalBuiltIn(Container &k, const QString &kind, ParsedCommand &c, int first);
    Reply keyBuiltIn(Container &k, ParsedCommand &c, int first);
    Reply sceneClipper(Scene &s, int n, ParsedCommand &c, int first);
    Reply plugin(Container &k, const QString &slot, ParsedCommand &c, int first);  // GEOM plugin, FUNCTION*<N>, SHADER
    // Live video inputs (live-inputs.md, CmdLive.cpp).
    Reply sceneVideo(Scene &s, ParsedCommand &c, int first);              // #S*VIDEO*…
    // The scene video globals of the Global Media Assets panel and the graphics targets
    // (ui/global-media-assets.md GMA§2.1–§2.5): `prop` below #S*VIDEO; nullopt: not one.
    std::optional<Reply> sceneVideoGlobal(Scene &s, const QString &prop, ParsedCommand &c);
    // #S*GFX*<n>… (gfx-channels.md GFX§2, CmdGfx.cpp): the scene's record of the engine-global
    // channel n, the channel's scene (SET_OBJECT …) and the locations forwarded into it.
    Reply gfxChannel(Scene &s, ParsedCommand &c, int first);
    QString gfxChannelData(Scene &s, int n);
    // The GFX block properties (GFX§2.3); nullopt: not one of them.
    std::optional<Reply> gfxProperty(Scene &s, int n, ParsedCommand &c, const QString &prop);
    Reply gfxSetObject(Scene &s, int n, ParsedCommand &c);
    // The record's render settings become the global channel's (the scene is its owner).
    void pushGfxSettings(Scene &s, int n);
    // After a scene load: the scenes its GFX records reference go into the global channels.
    void loadSceneGfx(Scene &s);
    // Puts scene `id` (cached) into global channel n (its private clone); 0 on failure.
    Handle gfxInstance(int n, const codec::AssetId &id, bool broadcastLoading);
    // The CONTROLLED_ANIMATION channels follow a scene's stage verb (GFX§8.2.6).
    void gfxControlledStage(Scene &s, const QString &verb);
    // #S*IMAGECHANNEL*<n>… (image-channels.md IC§2, CmdImageChannel.cpp): IMAGE GET / SET /
    // SETBGL, IMAGECHANNEL_DATA and the common part (liveChannel with the Image defaults).
    Reply imageChannel(Scene &s, ParsedCommand &c, int first);
    QString imageChannelImage(Scene &s, int n); // the record's 18D1 (IC§3)
    // Resolves the IMAGE strings of the scene's records that changed (a SET, a load, an undo)
    // to the hub images its channels show (Scene::channelImages, IC§4.2, §4.3); `settled`
    // runs once when channel `waited` shows what its string names.
    void syncImageChannels(Scene &s, int waited = 0, std::function<void()> settled = {});
    // A Live / Clip / GFX channel named as an Image channel's image: an unused one becomes a
    // texture (IC§2 [V]).
    void mediaTextureUser(Scene &s, int picture);
    // The image drop zones #S*BACKGROUND|FOREGROUND|AUX|DEPTH*IMAGE… (GMA§2.6); `first` at the
    // zone token; `steps` from there.
    Reply sceneImageZone(Scene &s, codec::ImageZone zone, ParsedCommand &c, int first);
    // #S*VIDEO*VIDEOIN*<n>*… and #S*VIDEO*CLIPIN*<n>*… (the common part, LI§2.4; CL§1.4).
    Reply liveChannel(Scene &s, int n, ParsedCommand &c, int first, codec::MediaKind kind = codec::MediaKind::Live);
    QString liveChannelData(Scene &s, int n, codec::MediaKind kind = codec::MediaKind::Live);
    // Clip channels (clip-channels.md, CmdClip.cpp): the player part of #S*VIDEO*CLIPIN*<n>
    // (nullopt: a common property), DATA, INFO GET, the scene's clip settings, the
    // configuration reads, the stage clip keys.
    std::optional<Reply> clipChannel(Scene &s, int n, ParsedCommand &c, int first);
    QString clipChannelData(Scene &s, int n);
    Reply clipInfo(Scene &s, ParsedCommand &c);
    bool clipAvailable(int n) const;
    std::optional<Reply> clipSceneSetting(Scene &s, ParsedCommand &c, int first);
    std::optional<Reply> clipMainRead(ParsedCommand &c);
    Reply clipKeyObject(Scene &s, Container &k, Handle chHandle, Handle keyHandle, ParsedCommand &c, int first);
    // Loads every scene's stored clip names into the players (clip_load_on_scene_load, CL§1.3).
    void loadSceneClips(Scene &s);
    QString clipSceneName(const Scene &s) const;
    bool m_clipKeyFallback = false; // clipKeyObject hands a generic key command to keyObject
    Reply mediaAssets(Scene &s, ParsedCommand &c, int first);             // #S*MEDIA_ASSETS*…
    Reply liveImageObject(int channel, ParsedCommand &c, int first);      // #h of a channel's image
    // `#c*IMAGE SET` (imageSet: TARGET → TEXTURE, refused for a DVE) or `#c*TEXTURE*IMAGE SET`.
    Reply assignLiveTexture(Container &k, int channel, bool imageSet);
    // `IMAGE SET BUILT_IN*IMAGE*DYNAMIC_TEXTURE` / `…*DYNAMIC_SCENE` (dynamic-texture.md DT§1) and
    // `#c*TEXTURE*IMAGE*DYNAMIC*…` (DT§2; nullopt: not such a property).
    Reply assignDynamicTexture(Container &k, bool scene);
    std::optional<Reply> dynamicTextureProps(Container &k, const QString &prop, ParsedCommand &c);
    // A V4 slot value made the Live form (LI§3.2); `refused`: the channel is a DVE.
    bool writeLiveSlot(Container &k, Element *slotValue, int channel, bool *refused);
    std::optional<Reply> liveTextureRead(Container &k, const QString &prop);
    std::optional<Reply> liveMainRead(ParsedCommand &c);
    // TRANSFORMATION*<V> SET (axis −1) and TRANSFORMATION*<V>*<axis> SET / SET_RELATIVE
    // (V: 0 position, 1 rotation, 2 scaling, 3 center).
    Reply transformationSet(Container &k, int memberIndex, int axis, bool relative, const QStringList &args);
    void commitTransform(Container &k);        // after an edit of the transformation: the copy (S§6.2) and the views
    void commitTransformVectors(Container &k); // the same after writes of the four vectors only
    // `<slot>*<name> SET <x>` for a numeric parameter (FLOAT, INT, BOOL, …)
    // without the command text (script writes); false when the parameter is
    // not numeric or not there (the caller sends the command instead).
    bool setPluginNumber(Container &k, const QString &slot, const QString &name, double x);
    bool setGeometryNumber(Container &k, const QByteArray &nameUtf8, double x); // the same for "GEOM"
    Reply script(Container *k, Scene &s, ParsedCommand &c, int first);
    // <scene>*MAP, GLOBAL*MAP, VIZ_COMMUNICATION*MAP (VC§6): a shared-memory map.
    Reply sharedMap(qint64 handle, ParsedCommand &c);
    Reply subscene(Container &k, ParsedCommand &c, int first, Interpreter::Outcome *async);
    Reply animationOf(Container &k, const QString &owner, ParsedCommand &c, int first); // *ANIMATION*…, CREATE_ANIMATION_CHANNEL
    Reply namedKey(Container &k, const QString &owner, const QString &channel, const QString &key, ParsedCommand &c, const QStringList &rest);
    Reply channelObject(Scene &s, Container &k, Handle ch, ParsedCommand &c, int first);
    Reply keyObject(Scene &s, Container &k, Handle ch, Handle key, ParsedCommand &c, int first);
    Reply directorObject(Scene &s, Handle d, ParsedCommand &c, int first);
    Reply eventObject(Scene &s, Handle d, Handle ev, ParsedCommand &c, int first);
    Reply camera(Scene &s, int n, ParsedCommand &c, int first);
    // Classic material fields (NC§12.1) of a 0600 element; `changed` for the
    // ICON_CHANGED rule. sceneMaterial(): the background / scene-light form
    // with the trailing-space broadcast (B-07).
    Reply classicMaterialProps(Element *material, const QString &prop, ParsedCommand &c, bool *changed);
    Reply sceneMaterial(Scene &s, Element *material, Handle icon, const QString &prop, ParsedCommand &c);
    Reply sceneLight(Scene &s, int n, ParsedCommand &c, int first);

    // Screen Transformations (CmdScreen.cpp, ST§n): `list` is one container or
    // the selection (`selection`: the selection object's forms only, ST§2.3).
    struct ScreenTarget;
    Reply screenTransform(Scene &s, const QList<Container *> &list, ParsedCommand &c, const QStringList &steps, bool selection);
    bool screenTarget(Scene &s, const QList<Container *> &list, ScreenTarget &t);
    void screenMove(ScreenTarget &t, const render::Vec3d &delta);
    void screenScale(ScreenTarget &t, double fx, double fy);
    QSize screenImageSize(ScreenTarget &t);
    QString screenStatus(ScreenTarget &t, const render::ScreenBox &b);

    // World matrices from the element model (X5) and the ACCUM_TRANS_MOVE rule.
    render::Mat4d worldMatrixOf(const Container &k);
    void keepWorld(Container &k, const render::Mat4d &world);
    Reply assignClassicTexture(Container &k, ParsedCommand &c); // P-13
    Reply setImage(ParsedCommand &c); // SET_IMAGE (OBC internal, PTS§6)
    void functionParamChanged(Container &k, const QString &plugin, const QString &param, bool invoke = false, int sceneEvent = 0);
    void functionAdded(Container &k, const QString &plugin);
    void controlPluginAdded(Container &k, const QString &name);
    void storeBack(Container &k, const QString &slot, const pluginhost::InstanceRecord &p);
    // The values the function `plugin` of `k` wrote into containers become the stored ones (PL§3.5).
    void storeFunctionResults(Container &k, const QString &plugin);
    // A geometry plugin's parameter was SET or its button pressed (2DRibbon's side effects, Reset
    // and UpdateCommand, PRB§9): prepareGeometryNotify() before the value is stored (the
    // interpreter mirror's instance still has the old values), geometryParamChanged() after it
    // (on_param_changed / on_button there; every value the plugin wrote is stored back).
    bool geometryNotifies(const Container &k) const;
    void prepareGeometryNotify(Container &k);
    void geometryParamChanged(Container &k, const QString &param, bool invoke = false);
    void storeBackGeometry(Container &k, const pluginhost::InstanceRecord &p);
    // Scene plugins (CmdPlugin.cpp; Presets, PC3§11): `<scene>*FUNCTION*<Name>*<param>` GET / SET /
    // INVOKE on the stored instance, hosted in the interpreter mirror like a container function.
    Reply sceneFunction(Scene &s, const QString &name, ParsedCommand &c, int first);
    void sceneFunctionParamChanged(Scene &s, const QString &plugin, const QString &param, bool invoke = false);
    void scenePluginAdded(Scene &s, const QString &name);

    // Assets (CmdAssets.cpp): `then` runs once every id is cached (at once,
    // or later through the outcome's async continuation).
    Reply withAssets(const QList<codec::AssetId> &ids, std::function<Reply(Commands &)> then);
    std::optional<codec::AssetId> assetIdOf(const QString &token);
    // The decoded image of an IMAGE reference (`IMAGE*/<folder>/<name>` or a uuid), loaded from the
    // asset store when needed (waits like assetIdOf); null when it does not resolve (PB4J§11).
    QImage imageOf(const QString &reference);
    Handle imageHandle(Scene &s, const codec::AssetId &id);
    Handle fontHandle(Scene &s, const codec::AssetId &id);
    int referenceIndex(Scene &s, const codec::AssetId &id);
    Reply assignFontFace(Container &k, ParsedCommand &c, int first, int end); // R2k; records [first, end), end < 0: the whole text
    Reply textFaceList(Scene &s, const codec::Element *table); // CmdFonts.cpp: #c*GEOM*FONT_FACE LIST (TV§3.2)
    Reply assignClassicFont(Handle container, const codec::AssetId &id); // MA-1 (CmdPlugin.cpp)
    // Classic text effects (CmdClassicText.cpp; text-effects.md TE§2–§8): the properties below
    // `#c*GEOM*` of a classic text; nullopt: not one of them.
    std::optional<Reply> classicText(Container &k, ParsedCommand &c, const QStringList &steps);
    Reply assignClassicShadowFont(Handle container, const codec::AssetId &id); // DROP_SHADOW*FONT SET (TE§2.1)
    void loadingInformation(const codec::AssetId &id, const char *kind);
    Reply assignSubscene(Handle container, const codec::AssetId &id);
    Reply assignGeometry(Handle container, const codec::AssetId &id);        // CmdGeometry.cpp
    // Material assets (CmdMaterialAssets.cpp, QUESTIONS MA-1 … MA-5):
    // `#c*MATERIAL SET <uuid>` (a new embedded copy), `#c*MATERIAL_DEFINITION
    // SET <uuid>` (linked), and the pool forms `MATERIAL SAVE_AS "#m" "/f/n"`,
    // `MATERIAL_DEFINITION SAVE_AS "#d" "/f/n"` → <uuid>.
    Reply assignMaterialAsset(Handle container, const codec::AssetId &id, bool definition);
    Reply poolMaterialSaveAs(ParsedCommand &c, bool definition);
    // A loaded scene's slot-1 references to MD assets (S§6.2) become linked
    // in-memory definitions (the asset's 0600, @LINK); unresolved ones stay.
    void expandMaterialReferences(Scene &s);
    // Scene save (Persistence): the slot-1 value of a linked, unedited
    // definition as the reference <0004 [i]> into s.references; false when
    // the container's definition is local or edited.
    bool materialReferenceValue(Scene &s, const Container &k, codec::Element *slotValue);
    // A save's form of a shader instance `inst` (0A80, of the saved copy) of container `k`
    // (PSH§2.4 [V]): a container reference that names no container is written empty, and a hosted
    // class's save-time numbers (PARM.set_saved_number: SoftMask's tracked centre) replace the values.
    void shaderSaveValues(Scene &s, Container &k, codec::Element *inst);
    Reply saveMaterialAsset(Container &k, const QString &target, bool definition);
    std::optional<Reply> customGeometry(Container &k, ParsedCommand &c, int first);
    // Merge / split (CmdMerge.cpp; merge-split-geometry.md MS§3, §4) and the geometry
    // asset save of the pool forms `GEOM SAVE_TO_DATABASE|SAVE_AS "#g" "/f/n"` (MS§7.1).
    Reply mergeContainer(Container &k, ParsedCommand &c);
    Reply splitContainer(Container &k, ParsedCommand &c);
    Reply poolGeometrySave(ParsedCommand &c);
    // Inside a tree-operation bracket: the stage goes into the step, labelled as the engine does (MS§5).
    void noteTreeStage(Scene &s, const QString &label, Handle container);
    // The tree instance of a container that references a merged / imported asset (MS§7.2);
    // false when its asset holds no tree or is not loaded.
    bool instantiateGeometryReference(Container &k);
    // `#c*OBC_TL_OBJECT SET <location>` (OBC command for the Toggle plugin, TL§1.6): loads a
    // Transition Logic object into the empty container `k` (`SCENE*<path>`: the scene's tree and
    // directors as a tree instance; `GEOM*<path>` or `<uuid>`: the pool geometry). The container
    // remembers the location and is not saved with the scene (TL§1.6 "save").
    Reply loadTlObject(Container &k, const QString &location);
    Reply instanceTlScene(Handle container, const codec::AssetId &id, const QString &location);
    // After a scene load: the instances of every such reference.
    void expandGeometryReferences(Scene &s);
    // GEOM IMPORT (AD§3.3); `obcTextures`: the OBC command GEOM OBC_IMPORT … TEXTURES 1 (MTL map_Kd).
    Reply geometryImport(ParsedCommand &c, const QString &localFile, bool obcTextures = false);

    // Plugin instances (CmdPlugin.cpp): `slot` = GEOM, SHADER, FUNCTION*<Name>.
    Element *pluginInstance(Element *container, const QString &slot);
    const PluginClass *pluginClassOf(Element *container, const QString &slot);

    // Stage helpers (CmdStage.cpp, CmdChannel.cpp).
    struct ChannelSpec {
        quint32 classId = 1;
        quint16 body = 0x02A9;
        QString name, property;
        bool hasRange = false;
        double min = 0, max = 0;
    };
    Handle createChannel(Container &k, const QString &owner, const ChannelSpec &spec, const QString &directorPath);
    std::optional<ChannelSpec> specForName(Container &k, QString &owner, const QString &name);
    Handle addKey(Container &k, const QString &owner, Handle channel, double t, QList<double> value, bool replace);
    void removeChannel(Container &k, Handle channel);
    // `#ch*SUB_CHANNELS GET|CREATE|DELETE` (A§4.6): the sub-channels of a split channel,
    // splitting and unsplitting it.
    Reply subChannelsCommand(Scene &s, Container &k, Handle channel, const QString &verb);
    void removeChannels(Scene &s, const QSet<QString> &directorPaths);
    void copyChannels(Scene &s, const QString &fromPath, const QString &toPath);
    void runDirector(Scene &s, Handle d, int direction, std::optional<double> from, bool ignoreStops);
    void startAutoDirectors(Scene &s); // once per scene, when it is first shown (NR§6.2, N-Q13)
    QString directorData(Scene &s);
    Reply actionPath(Scene &s, Handle director, ParsedCommand &c, int first); // #d*ACTION_CHANNEL*$name…
    Reply actionHandleObject(Scene &s, Handle director, Handle h, ParsedCommand &c, int first);
    Reply actionObject(Scene &s, Handle director, int channel, int key, ParsedCommand &c, int first);
    Handle addActionKey(Scene &s, const stage::DirNode &d, int channel, double time, const QString &name, const QString &command);
    void placeActionKey(Scene &s, const stage::DirNode &d, int channel, int key);
    int runActionCommands(Scene &s, Handle director, Handle parent, Element *key);
    Reply setKey(Scene &s, ParsedCommand &c);

    // Undo hooks used by the groups.
    void rememberStart(const QStringList &locations, const QString &label);
    void rememberEnd();

    // An answer that may come later (hub I/O, NB§1.2): `op` gets the
    // continuation; when it answered at once that reply is returned.
    Reply later(std::function<void(std::function<void(Reply)>)> op);

    Interpreter::Outcome *m_async = nullptr; // set while a group may answer asynchronously

private:
    Interpreter &m_in;
    Runtime &m_rt;
    ClientContext &m_client;
};

} // namespace obc::native
