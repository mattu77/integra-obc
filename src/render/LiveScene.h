// The plugin host of the OBC Renderer (specs/plugins/README.md §3, cited
// PL§n): a mutable state of the scene tree built from the decoded scene
// (transformation, active flag, alpha, geometry parameters, text, plugin
// instances), the animation applied to it, the function-plugin pass that
// writes container properties in tree order, bounding-box queries and a
// small property-command interpreter (BoundingActions, PBA§3; the probe
// replay of specs/plugins/vectors). The scene evaluator draws from it.
#pragma once

#include <limits>

#include "Camera.h"
#include "DataFieldTable.h"
#include "Extrusion.h"
#include "Geometry.h"
#include "PathAnimation.h"
#include "Plugin.h"
#include "RenderMath.h"
#include "TextGeometry.h"

#include "codec/AssetId.h"
#include "codec/SceneData.h"
#include "pluginhost/HostTypes.h"

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace obc::codec {
class SceneDocument;
struct SceneContainer;
struct ScenePlugin;
struct SceneChannel;
} // namespace obc::codec

namespace obc::render {

class AssetLibrary;
class LiveScene;
struct TextGeometry;
struct GeometryModel;
enum class RenderEngine;

// The effect state of one character of a text (the classic text's per-character
// record 0558, specs/plugins/b4a.md PB4A§2.2; TEXT v2 of the SDK, SK-Q22).
struct CharFx {
    std::array<double, 3> scale{1, 1, 1};     // 0563, about the anchor
    std::array<double, 3> position{0, 0, 0};  // 0561: offset, or the origin with UseAbsolute
    std::array<double, 3> rotation{0, 0, 0};  // 0562, degrees
    double size = 1;                          // 055E
    std::array<double, 3> anchorOffset{0, 0, 0}; // 055A: minus the anchor point relative to the origin
    quint32 anchor = 0;                       // 0567: h + 3·v, 0 none
    quint32 used = 0;                         // 0565 channel bits (OBCCharUse)
    std::array<double, 2> alpha{0, 0};        // 0559 per layer, percent
    std::array<quint32, 2> color{0, 0};       // 055B per layer, 0xRRGGBBAA
    std::array<double, 3> shadow{0, 0, 0};    // 0564: direction (degrees), distance, z offset (ABI 1.4, TextParam PB4D§5)
    enum Use : quint32 { UseMarkFg = 0x4, UseMarkBg = 0x8, UseGlyph = 0x10, UseShadow = 0x60, UseBgLayerColor = 0x400, UseTransform = 0x8000,
                         UseAbsolute = 0x10000, UseAlphaFg = 0x20000, UseAlphaBg = 0x40000, UseColorFg = 0x80000, UseColorBg = 0x100000,
                         UseEffect = 0x200000 };
    bool operator==(const CharFx &o) const = default;
    bool neutral() const { return *this == CharFx{}; }
};

// The geometry of a container as the host sees it.
struct LiveGeometry {
    // Custom: a geometry object of kind 0 / 1 in the container (an inline
    // mesh or a merged / imported tree, AD§3); Asset: a reference to a
    // geometry asset (AD§3.5).
    enum Source { None, PluginGeometry, ClassicText, V4Text, ImageQuad, BuiltInRect, BuiltInQuad, Asset, Custom, Other };
    Source source = None;
    quint32 storedKind = 0;          // 0572
    QString plugin;                  // PluginGeometry: the plugin name
    PluginParams params;             // an opaque plugin's parameters (no class loaded: stored, animated, written by plugins)
    InstancePtr instance;            // the instance of a loaded geometry class
    QString text;                    // ClassicText / V4Text without the trailing newline
    std::optional<QString> displayText; // a plugin's display-only text (SCEN.set_text_override, SK-Q15)
    mutable QByteArray textUtf8;     // the text as plugins read it (SCEN.text), by revision
    mutable quint64 textUtf8Revision = ~0ull;
    int horizontal = 1, vertical = 6; // classic text orientation (0557)
    // Classic text spacing (GEOM*KERNING = tracking per character, GEOM*LINE_SPACING, GEOM*WORD_SPACING;
    // written live by TextParam, PB4D§5; also SCEN.set_geometry_param / geometry_param by these names).
    double tracking = 0, lineSpacing = 0, wordSpacing = 0;
    // Classic text box (TBOX*, RTS§1, interim rule §4.2).
    bool tboxActive = false, tboxAny = false, tboxScaling = true;
    double tboxWidth = 500, tboxHeight = 500;
    // V4 spacing (RTS§5): LINE_HEIGHT*SCALE / EXTEND_REL / EXTEND_ABS (20F4 0x4001–3), letter spacing
    // of the editor style or the first character (key 0x2001 scale [unused], 0x2002 rel, 0x2003 abs).
    double v4LineScale = 1, v4LineRel = 0, v4LineAbs = 0, v4LetterRel = 0, v4LetterAbs = 0;
    int fontRef = -1;                // the text's font: an index into the link list (V4: the first face of 20F4 key 2; classic: 0760, R2k-1), −1 none
    double v4FontSize = 600;         // V4: the font size (text-fix.md §2: record key 2 if ≠ 600, else key 4 → 20F5 key 2), 10 × units
    codec::AssetId fontId;           // the asset fontRef pointed at when read (a font change keeps the index, text-fix.md §4)
    // V4 layout keys of 20F4 (text-fix.md §1): 0x2003 H align 1 LEFT 2 CENTER 3 RIGHT, 0x2004 V align
    // 1 TOP 2 MIDDLE 3 BOTTOM, 0x1001 / 0x1002 box, 0x1003 adjustment, 0x1101 wrapping.
    int v4HAlign = 1, v4VAlign = 1, v4Wrap = 1, v4Adjustment = 3;
    double v4BoxWidth = 0, v4BoxHeight = 0;
    QList<float> skin;               // bone matrices of a skinned mesh, from VertexSkin (SCEN.set_skin); empty: as stored
    bool on = true;                  // geometry active flag (030E)
    int generation = 0;              // bumped when the geometry is replaced (GEOM SET)
    quint64 revision = 0;            // bumped on every change of parameters or text
    quint32 assetRef = 0;
    const void *customElement = nullptr; // Custom: the 0581 element
    QSize imageSize;                 // ImageQuad: the pixel size of the container's classic texture image (RP§13)
    // The container's EXTRUSION (PB4A§1; in V4 an OBC extension, LiveOptions::v4Extrusion).
    std::optional<ExtrusionParams> extrusion;
    // Texts: the per-character effect state (as stored in the classic records, then as
    // the TFx plugins write it); empty = neutral. Changes do not touch the layout caches.
    QList<CharFx> charFx;
    quint64 charFxRevision = 0;
    bool storedCharFx = false;       // the state came from stored records (the engine's last run)

    bool isText() const { return source == ClassicText || source == V4Text; }
};

// A classic material a plugin draws a container with (SCEN.set_material, ABI 1.5; Colorize, PB4E§6).
struct MaterialOverride {
    std::array<float, 4> ambient{0.2f, 0.2f, 0.2f, 1}, diffuse{0.8f, 0.8f, 0.8f, 1}, specular{0, 0, 0, 1}, emission{0, 0, 0, 1};
    double shininess = 25.6, alpha = 1;
    bool operator==(const MaterialOverride &o) const = default;
};

// An override of a container's classic texture (SCEN v5, ABI 1.7, PB4H; never stored): a
// plugin-owned image (Noise, LightBlur, MoViz), the texture removed (imageClip), the quality,
// the mapping with scaling / position and a border colour (ImageProportions), a texel filter
// (TexComponent) or the image another container draws (ImageLink).
struct TextureOverride {
    bool hasImage = false;
    QImage image;                    // RGBA8888, plugin-owned
    bool removed = false;
    std::optional<int> quality;      // 1 nearest, 2 linear, 3 mipmap
    std::optional<int> mapping;      // 1 LINEAR, 2 VERTEX (with scaling / position)
    std::array<double, 2> scaling{1, 1}, position{0, 0};
    std::optional<std::array<float, 4>> border;
    std::optional<int> component;    // 0 Alpha, 1 Color, 2 Alpha+Color
    float grey = 1, alpha = 1;
    quint64 imageOf = 0;             // the node whose image is drawn (0: none)
    quint64 revision = 0;            // bumped on every change
};

class LiveNode
{
public:
    const codec::SceneContainer *source = nullptr;
    quint64 handle = 0;         // OBCNode.h within the scene (stable for the scene's life)
    LiveNode *parent = nullptr;
    QList<LiveNode *> children; // tree order
    int index = 0;              // among the siblings, 0-based
    QString name;
    QString drawPath;           // path() kept up to date by the scene (no per-frame string building)

    Vec3d position, rotation, scaling{1, 1, 1};
    Vec3d center; // the CENTER property (the file stores it negated, S§7)
    int rotationOrder = 0;
    bool active = true;
    bool alphaOn = false;
    double alpha = 1; // 0..1
    // Animated copies of the stored objects (S§12.3), made by the first value
    // that differs; a re-decoded container drops them. `animRevision` changes
    // with every value, for the evaluator's per-node state.
    std::optional<codec::SceneTexture> animTexture;
    std::optional<codec::SceneContainer::WindowMask> animWindowMask;
    std::optional<codec::SceneV4Material> animV4Material;
    quint64 animRevision = 0;
    LiveGeometry geometry;
    // A geometry asset with a container tree (merged / imported, AD§3.3):
    // its containers as nodes of their own, drawn in place of the geometry
    // (not in `children`: the scene tree does not show them). The model
    // keeps their decoded containers alive.
    QList<LiveNode *> assetChildren;
    std::shared_ptr<const GeometryModel> assetModel;
    const LiveNode *assetOwner = nullptr; // set on the nodes of such a tree: the scene node that references it
    bool assetRoot = false;     // a root of its parent's geometry tree (in parent->assetChildren)
    // A node of a live merged tree (merge-split-geometry.md MS§10): its channels name the
    // scene's directors (the native runtime marks the geometry with 7F07) and are animated.
    bool assetAnimated = false;
    std::vector<InstancePtr> functions; // stored order (S§8.4)
    // Plugin overrides of the evaluated scene (SCEN v4, ABI 1.5, PB4E; never stored):
    std::optional<BoundingBox> boxOverride;        // the geometry box every consumer sees (BoundingBox)
    std::optional<MaterialOverride> material;      // the drawn classic material (Colorize)
    double timeOffset = 0;                         // seconds the node's animation runs later (TimeDisplace)
    std::shared_ptr<const PathAnimation> pathAnimation; // the Position channel as a path (PathFinder)
    std::optional<TextureOverride> texture;        // the drawn classic texture (SCEN v5, ABI 1.7, PB4H)
    InstancePtr shader;                  // the classic shader slot (S§8.5 "plugins B1")
    bool shaderOn = true;

    Mat4d localMatrix() const; // T(position)·R·S·T(−centre) (RG§1)
    QString path() const;      // "a/b"
    QString treePath() const;  // "T0/1/2", 1-based (S§8.5 CONTAINER)
    const QList<LiveNode *> &siblings(const LiveScene &scene) const;
};

struct LiveOptions {
    PluginMode mode = PluginMode::Live; // PL§2.1: live with the text-measurement gate
    std::optional<RenderEngine> engine; // override of the scene's render engine
    // Classic shader plugins in V3 scenes: the maths of shaders.md is inferred
    // (PSH§1–§3, PL-Q10); off draws them as no-ops (the host does not call
    // shade for the classes of guessedShaders). In V4 they never act [V].
    bool classicShaderGuess = true;
    QStringList guessedShaders{QStringLiteral("FilterColorBalance"), QStringLiteral("SoftMask"), QStringLiteral("ImageMask"),
                               QStringLiteral("FilterSepia"), QStringLiteral("FilterBlendImage"),
                               // B4g (PB4G): approximate models except FrameMask / Cartoon levels / ChromaKeyer without video
                               QStringLiteral("FilterBlur"), QStringLiteral("FilterRadialBlur"), QStringLiteral("FilterSharpen"), QStringLiteral("DropShadow"), QStringLiteral("Emboss"), QStringLiteral("FrameMask"), QStringLiteral("BumpMap"), QStringLiteral("SimpleBumpMap"), QStringLiteral("Cartoon"), QStringLiteral("Gooch"), QStringLiteral("LightingShader"), QStringLiteral("AnisotropicLight"), QStringLiteral("MultiTextureBlend"), QStringLiteral("ChromaKeyer"), QStringLiteral("LEDPanel")};
    // Non-finite transformation writes of plugins are rejected instead of applied (SK§7.4.6).
    bool strict = false;
    // Pure plugin geometry rebuilt on workers without waiting for them (prebuildMeshes):
    // a changing geometry may be drawn with its previous mesh for a frame, as real-time
    // playback allows (SK§5.2.3, SKT A12); off: the frame has the new mesh (built on demand).
    bool asyncGeometry = false;
    // EXTRUSION in V4 scenes (PB4A§1.4): the original draws the container flat; OBC
    // extrudes as in V3 (an OBC extension, the default). Off: the original behaviour.
    bool v4Extrusion = true;
    // The DataPool field table (PC4C§10): the engine's, shared by the interpreter mirrors of every
    // open scene (group = the scene handle, DataFieldTable); null: a private table of this host.
    std::shared_ptr<DataFieldTable> dataTable;
    quint64 dataGroup = 0;
};

// A write of a plugin, applied after its execute returns (no allocation:
// strings live in the scene's reused byte arena).
struct PendingWrite {
    enum Kind { Position, Rotation, Scaling, Center, Active, Text, GeometryParam, Param, ParamText, ParamColor, Command, Alpha, TextOverride,
                CharEffect, CharEffectReset, RotationOrder, Skin };
    Kind kind = Position;
    LiveNode *node = nullptr;
    InstanceRecord *plugin = nullptr;
    Vec3d v;
    double d = 0;
    int index = -1;                   // Param / ParamText / ParamColor: the declared parameter
    std::array<float, 4> color{};
    quint32 nameOff = 0, nameLen = 0; // GeometryParam
    quint32 textOff = 0, textLen = 0; // Text / ParamText / Command; CharEffect: textOff = the slot in the scene's char-effect buffer
};

// The context a plugin callback receives (SKA§4; the earlier PluginContext):
// the scene, the owner, the write queue. Reads are recorded into the
// signature of OBCCtx: in the gated modes a plugin's writes are applied only
// when its inputs differ from those of the scene as loaded (PL§3.3.3).
struct HostContext : OBCCtx {
    LiveScene *scene = nullptr;
    LiveNode *self = nullptr;
    QList<PendingWrite> *writes = nullptr; // the scene's reused buffer (deferred writes)
    int changeSet = 0;                     // InstanceRecord::ChangeSet of the running callback
    std::thread::id thread = std::this_thread::get_id(); // the callback's thread (SK§5.2.2)
    // World matrices asked for during this callback while its writes are deferred
    // (the tree and the transforms cannot change until it returns): a skin asking
    // for every bone does not walk the shared ancestors again for each one.
    QHash<const LiveNode *, Mat4d> worldMatrices;
};

class LiveScene : public pluginhost::ContextSink, public pluginhost::ReloadListener
{
public:
    // Builds the state from the stored values (the scene is not modified),
    // creates the plugin instances (onLoad) and records the inputs of every
    // function plugin on the scene as loaded.
    LiveScene(codec::SceneDocument &doc, AssetLibrary *assets, const LiveOptions &options);
    ~LiveScene() override;
    LiveScene(const LiveScene &) = delete;
    LiveScene &operator=(const LiveScene &) = delete;

    codec::SceneDocument &document() const { return m_doc; }
    AssetLibrary *assets() const { return m_assets; }
    const LiveOptions &options() const { return m_options; }
    void setMode(PluginMode mode) { m_options.mode = mode; }
    RenderEngine engine() const;
    const QList<LiveNode *> &roots() const { return m_roots; }
    const QList<LiveNode *> &nodes() const { return m_order; } // pre-order

    // PL§3.3 step 1: the animation channels of containers, geometry, function
    // and shader plugins at stage time t, written into the state.
    void applyAnimation(double stageTime);
    // The same with independent director clocks (native playback, NR§7.4):
    // a channel is evaluated at the time of its director (by its 02C0 index
    // path); directors missing from the map use stage time 0.
    void applyAnimation(const QHash<QString, double> &directorTimes);
    // Steps 2–4: one function pass in tree order; returns the number of values
    // it changed. Nothing runs in PluginMode::Off.
    int runFunctionPass();
    // Repeats the pass until nothing changes (at most `maxPasses`, PL-Q2).
    int settle(int maxPasses = 3);
    // A still frame: animation at t (when `animate`), then settle().
    void prepareFrame(bool animate, double stageTime);
    // Treats the current state as "as loaded": onLoad again and new input
    // records for the gated modes (after a caller changed the state directly).
    void reload();
    // Re-reads one container after its SceneContainer was re-decoded in place
    // (SceneDocument::redecodeContainer; the native view's container deltas,
    // NF§2.3): its stored values, plugins and animation; the mesh and text
    // caches are dropped only when the geometry inputs changed. Then reload().
    void refresh(LiveNode &node);
    // Only the node's transformation and alpha values from its container
    // (value-only edits: no plugin, slot or animation rebuild).
    void refreshValues(LiveNode &node);
    // A numeric parameter of the node's geometry plugin (as a plugin write).
    void setGeometryParam(LiveNode &node, const QString &name, double value);
    // Moves a container among its siblings (SCEN.move_sibling, SK-Q13): the evaluated tree
    // and the pass order change; the document is not edited. False for an index out of range.
    bool moveSibling(LiveNode &node, int newIndex);
    // Tree edits of the evaluated scene (SCEN v3, SK-Q14; Cloner, CFxPlusPlus): a deep copy of
    // `src` (its live values, geometry, plugins and subtree) as child `index` of `parent` (past the
    // end: appended), the removal of a node with its subtree, a rename, a function plugin added at
    // the end of a container's list. The document is not edited; the pass order follows.
    LiveNode *copyNode(const LiveNode &src, LiveNode *parent, int index); // parent null: a root
    LiveNode *createNode(LiveNode *parent, int index, const QString &name); // SCEN v9: an empty container
    bool setClassicText(LiveNode &node, const QString &text, const QString &font); // SCEN v9
    bool removeNode(LiveNode &node);
    void setName(LiveNode &node, const QString &name);
    InstanceRecord *addFunction(LiveNode &node, const QString &className);
    bool removeFunction(InstanceRecord &p); // SCEN v4: a function plugin off its container's list
    quint64 structureRevision() const { return m_structure; }
    // Many refreshes in one frame: the slot order and the plugins' reload run
    // once, at endRefresh() (same result as refreshing one by one).
    void beginRefresh() { ++m_refreshBatch; }
    void endRefresh();

    // Queries.
    BoundingBox geometryBox(const LiveNode &n, bool *textMeasured = nullptr) const;
    BoundingBox box(const LiveNode &n, const LiveNode *exclude = nullptr, bool *textMeasured = nullptr) const;
    // Caches valid until the container's geometry changes (never rebuilt per frame):
    std::shared_ptr<const Mesh> geometryMesh(const LiveNode &n) const; // plugin / asset / quad geometry (not text)
    // The same for drawing: of a skinned geometry the mesh as stored and, in *pose, its bone
    // matrices (the renderer deforms it); *pose is null for every other geometry.
    std::shared_ptr<const Mesh> drawMesh(const LiveNode &n, std::shared_ptr<const SkinPose> *pose) const;
    // Custom geometry and geometry assets (R2i, AD§3): the meshes of the inline
    // mesh or of the merged / imported tree with their transforms and materials.
    std::shared_ptr<const GeometryModel> geometryModel(const LiveNode &n) const;
    // The link list 2 a node's reference indices point into: the scene's, or
    // for the nodes of a geometry asset's tree the asset's own (R2i).
    const QList<codec::AssetId> &referencesOf(const LiveNode &n) const;
    std::shared_ptr<const TextGeometry> textGeometry(const LiveNode &n) const; // a text's tessellated mesh
    // The drawn mesh of a text: the layout's mesh, extruded (EXTRUSION) and with the
    // per-character effects applied (PB4A§2.2, §2.6). Cached per layout / effect revision.
    std::shared_ptr<const Mesh> textMesh(const LiveNode &n) const;
    // Per-character effects (TEXT v2): `fields` OBCCharFxField bits of `fx` written into
    // character `index`; true when anything changed. resetCharFx: all neutral.
    bool setCharFx(LiveNode &n, int index, quint32 fields, const CharFx &fx, quint32 usedClear = 0);
    bool resetCharFx(LiveNode &n);
    // The text characters (layout of textGeometry), empty without text.
    QList<TextChar> textChars(const LiveNode &n) const;
    // Whether a text is laid out with a stand-in system font (no font file of its font asset).
    bool textStandIn(const LiveNode &n) const;
    bool imageHasAlpha(const QImage &image) const; // some texel alpha < 255 (cached per image)
    // Builds the meshes of changed pure plugin geometry on worker threads and
    // waits for them (fork-join: the frame draws the same meshes as a build on
    // demand, SK§5.2.3).
    void prebuildMeshes() const;
    LiveNode *findByName(const QString &name) const;     // first in tree order
    LiveNode *findByPath(const QString &path) const;     // "a/b" from a root
    // "CONTAINER|T0/1/2" or "T0/1/2". With `context` inside a merged / imported tree, T0 is first
    // that tree's root (the paths stored inside a merged geometry are relative to it), then the
    // scene's; a scene path steps into a merged geometry's tree (a container with no child rows).
    LiveNode *findByTreePath(const QString &ref, const LiveNode *context = nullptr) const;
    LiveNode *ownerOf(const InstanceRecord &p) const;
    InstanceRecord *function(const LiveNode &n, const QString &plugin) const;
    // The classic shader stage of a container (V3 scenes with the guess on).
    std::optional<StageBinding> shaderStage(const LiveNode &n);
    // The container hooks of the owner's function plugins (draw time).
    void adjustMatrix(const LiveNode &n, Mat4d &local);
    void adjustAlpha(const LiveNode &n, double &alpha);
    // ABI 1.3 (PB4C§4): the drawn colour of a material-less container (rgb, a = opacity factor);
    // true when a hook changed it.
    bool adjustColor(const LiveNode &n, std::array<float, 4> &color);
    // ABI 1.1 (SK-Q17): the texture coordinate transform of the node's drawing; true if a hook ran.
    bool adjustTexture(const LiveNode &n, std::array<double, 6> &affine);
    // Changes when a texture or colour hook's parameters change (the evaluator re-visits the node).
    quint64 textureHookState(const LiveNode &n) const;

    // Property commands relative to a container (the subset that BoundingActions
    // and the plugin probe cases use):
    //   TRANSFORMATION*POSITION|ROTATION|SCALING|CENTER SET x y z (CENTER keeps
    //   the drawn place, S§7), ACTIVE SET b, GEOM SET BUILT_IN*GEOM*<name>,
    //   GEOM*<param> SET v, GEOM*TEXT|UTF8_TEXT SET s, FUNCTION*<plugin>*<param>
    //   SET v, FUNCTION*<plugin>*<button> INVOKE, SHADER*<param> SET v,
    //   SHADER*ACTIVE SET b.
    bool applyProperty(LiveNode &n, const QString &property, const QString &verb, const QString &value,
                       QString *error = nullptr);
    // FUNCTION*<plugin>*<param> SET v / INVOKE on a scene plugin (DataPool, PDP§2).
    bool applySceneProperty(const QString &property, const QString &verb, const QString &value, QString *error = nullptr);
    // A parameter SET / INVOKE on any instance (the plugin part of applyProperty).
    bool applyPluginProperty(InstanceRecord &target, const QString &param, const QString &verb, const QString &value,
                             QString *error = nullptr);
    InstanceRecord *scenePlugin(const QString &name) const;

    // The data fields (the host-owned DataPool store, PDP§1, §5, SK-Q20; DATA, SKA§13), kept in the
    // DataFieldTable of LiveOptions (the engine's, PC4C§10). An assignment text "a=1; b[0-1]=x, y;
    // S={F=v;};" stores every registered field and then calls on_data of the subscribed instances
    // of every host on the table, field by field in the text's order. Returns the number of fields
    // stored.
    int dataAssign(const QString &assignments);
    void dataSet(const QString &field, const QString &value);
    // DATA v2 (ABI 1.8): field writes made inside execute, applied after the function pass in call
    // order (a change counts as a pass change). Returns the number of fields.
    int dataDefer(const QList<std::pair<QString, QString>> &fields);
    std::optional<QString> dataField(const QString &field) const;
    void dataSubscribe(InstanceRecord &p, const QString &field);
    void dataUnsubscribeAll(InstanceRecord &p);
    // DATA v3 (ABI 1.12): a writer's / structure's registration of a field (not notified).
    void dataRegister(InstanceRecord &p, const QString &field, bool structure);
    void dataUnregister(InstanceRecord &p, const QString &field);
    // PB4K§9: the scope of p's fields ("MS/SS/": the FieldNames of the DataStructures on its container
    // and above), and the table name of a field p subscribed / registered by its own name (else `field`).
    QString dataScope(const InstanceRecord &p) const;
    QString dataScoped(const InstanceRecord *p, const QString &field) const;
    void dataClear();
    // A plugin's field writes need a DataPool scene plugin in the scene (PC4C§2, §10 [V]).
    bool dataWritable() const;
    DataFieldTable &dataTable() const { return *m_table; }
    // The table's delivery of stored fields: on_data of this host's subscribed readers.
    void dataDeliver(const QList<std::pair<QString, QString>> &pairs, const QList<bool> &changed);
    // DATA v4 (ABI 1.15, SKA§27): the shared-memory maps of the DataFieldTable; a subscription by
    // (scope, key), heard through on_data with OBC_DATA_SHARED_MEMORY.
    void shmSubscribe(InstanceRecord &p, uint32_t scope, const QString &key);
    void shmUnsubscribeAll(InstanceRecord &p);
    void shmSet(uint32_t scope, const QString &key, const QString &value);
    std::optional<QString> shmValue(uint32_t scope, const QString &key) const;
    // The table's delivery of a set: on_data of this host's subscribers of `map` / key.
    void shmDeliver(const QString &map, const QString &key, const QString &value, bool changed);
    // Splits an assignment text into (field, value) pairs (PDP§2).
    static QList<std::pair<QString, QString>> parseAssignments(const QString &text);
    // THIS_SCENE*TREE*$a[$b…]*<property> SET <value> (PBA§3; name lookup:
    // the first container with that name in tree order, each step below the last).
    bool applyCommand(const QString &command, QString *error = nullptr);
    // Where plugin commands go that applyCommand does not handle (CMND.post_command of
    // texture / material / keyframe / object writes, SK-Q21): the owner of the scene (the
    // native renderer's interpreter, a test). Returns true when the command was taken.
    void setCommandSink(std::function<bool(const QString &)> sink) { m_commandSink = std::move(sink); }
    // The services of an interpreter that owns the scene (the native interpreter's mirror; SKA§22,
    // specs/plugins/control.md PCT§4): CMND.execute_command outside execute (the reply as a client
    // receives it), SCEN.location (the interpreter's container handle, 0: none), SCEN.instance_location
    // (the handle of a container's function instance by class name, 0: none; SKA§23) and CMND.report_error.
    // Unset: execute_command answers OBC_ERR_WRONG_DOMAIN, location the plugin host's own handle.
    struct InterpreterLink {
        std::function<QString(const QString &)> execute;
        std::function<qint64(const LiveNode &)> handle;
        std::function<qint64(const LiveNode &, const QString &)> instance;
        std::function<void(const QString &)> error;
        // The image of an IMAGE reference the asset library does not hold (`IMAGE*/<folder>/<name>`,
        // an unloaded uuid): the interpreter resolves and loads it (ASST resolve_image; PB4J§11).
        std::function<QImage(const QString &)> image;
    };
    void setInterpreterLink(InterpreterLink link) { m_link = std::move(link); }
    const InterpreterLink &interpreterLink() const { return m_link; }
    // A parameter of n's function plugin `plugin` was changed by its owner (the native
    // interpreter stored it): on_param_changed with the stored value. False: no such instance.
    bool notifyParamChanged(const LiveNode &n, const QString &plugin, const QString &param);
    // The show / enabled / update flags of an instance's parameters (OBCCallbacks.gui_status,
    // SKA§3.2: one entry per declared parameter, prefilled 1 1 1); empty when the class has no
    // gui_status.
    std::vector<OBCGuiFlags> guiStatus(InstanceRecord &p);
    // Points a CONTAINER parameter at a container (writes its tree path).
    void setContainerParam(InstanceRecord &p, const QString &name, const LiveNode *target);

    // SCEN v4 (ABI 1.5, PB4E): the camera plugins read (the scene's default camera unless a
    // host / test sets one), the animation test of has_animation, the path animation of a node
    // (applied by applyAnimation; null removes it), an image a plugin resolves by reference
    // without an asset library (tests).
    CameraParams camera() const;
    void setCamera(std::optional<CameraParams> camera) { m_camera = std::move(camera); }
    bool hasAnimation(const LiveNode &n) const;
    void setPathAnimation(LiveNode &n, std::shared_ptr<const PathAnimation> path);
    void registerImage(const QString &reference, const QImage &image);
    // SCEN v5 (ABI 1.7, PB4H): the image a node's classic texture draws (the override's, the linked
    // node's, the stored one resolved through registerImage by the asset's engine string or the asset
    // library), null when there is none or it cannot be resolved; whether the node draws a texture.
    QImage textureImage(const LiveNode &n, int depth = 0);
    QImage registeredImage(const codec::AssetId &id) const; // registerImage under the engine string, else null
    bool hasTexture(const LiveNode &n) const;
    // The scene background of a scene plugin (BackgroundImage, PB4H§10): the image reference
    // (empty: none) and its key flag; the image (null when unresolved).
    struct SceneBackground {
        QString reference;
        bool key = false;
        QImage image;
    };
    void setSceneBackground(const QString &reference, bool key);
    const std::optional<SceneBackground> &sceneBackground() const { return m_background; }
    // A derived texture image (texel filter, border), cached by `key` across frames.
    QImage derivedImage(quint64 key, const std::function<QImage()> &make) const;

    QStringList approximations() const { return m_approximations; }
    QStringList warnings() const { return m_warnings; }
    void approximate(const QString &reason) override;
    void warn(const QString &warning) override;
    void approximateUtf8(const char *text, size_t len) override;
    void warnUtf8(const char *text, size_t len) override;

    // The stage time of the last applyAnimation (ANIM.stage_time).
    double stageTime() const { return m_stageTime; }
    // The Live and Clip channels' settings (index picture − 1) with their stage channels
    // applied (the DVE floats and Priority, live-inputs.md LI§4.2 / clip-channels.md CL§4.1);
    // the document's own when nothing is animated.
    const QList<codec::LiveChannelSettings> &mediaChannels() const;
    // The wall clock the plugins read (ANIM v2, SKA§16): Unix nanoseconds, one value per function pass;
    // a test pins it with setWallClock.
    qint64 wallClockNs();
    void setWallClock(std::optional<qint64> unixNs) { m_wallClock = unixNs; m_frameClock = 0; }
    // Handles of the ABI (SKA§0): stale handles give null.
    LiveNode *nodeOf(quint64 handle) const;
    InstanceRecord *instanceOf(quint64 handle) const;
    // Every hosted instance in pass order (diagnostics, tests).
    const QList<InstanceRecord *> &instances() const { return m_slots; }

private:
    friend class HostServices;
    friend class PluginHostAccess;

    LiveNode *build(const codec::SceneContainer &c, LiveNode *parent, int index, const LiveNode *assetOwner = nullptr);
    void buildAssetNodes(LiveNode &n); // the tree of n's geometry asset (R2i)
    void dropAssetNodes(LiveNode &n);
    void rebuildOrder();               // m_order in pre-order (asset trees after their owner)
    void addAssetAnimations(LiveNode &owner); // the channels of a live merged tree built after the first collect
    void structureChanged();           // after a tree edit: order, pass order, structure revision
    void orphanSubtree(LiveNode &n);   // removes the instances / caches of n's subtree (nodes stay in storage)
    std::vector<std::unique_ptr<codec::SceneContainer>> m_copies; // the containers of copied nodes (SCEN v3)
    void readNode(LiveNode &n); // stored values and plugins of n.source
    InstancePtr instantiate(const ClassRecord *cls, const codec::ScenePlugin *stored, LiveNode *owner, bool function);
    InstancePtr instantiate(const codec::ScenePlugin &stored, uint32_t kind, LiveNode *owner, bool function);
    void removeInstance(InstanceRecord *p);
    void setGeometryFromStored(LiveNode &n, const codec::SceneContainer &c);
    QSize textureImageSize(const LiveNode &n, const codec::SceneContainer &c) const; // the image quad's size source (RP§13)
    void replaceGeometry(LiveNode &n, const QString &plugin);
    bool runPlugin(InstanceRecord &s, bool baselineOnly, int *changes);
    void geometryChanged(const LiveNode &n); // drops the cached mesh / text of a container
    void skinChanged(const LiveNode &n);     // new bone matrices: only the skinned mesh
    bool applyWrite(const PendingWrite &w);
    HostContext context(InstanceRecord &s, bool buffer, int changeSet = 0);
    bool setParamValue(InstanceRecord &p, int index, double value);
    bool setParamValue(InstanceRecord &p, const QString &name, double value);
    bool setParamText(InstanceRecord &p, int index, const QString &value);
    bool setParamText(InstanceRecord &p, const QString &name, const QString &value);
    bool setRawGeometryValue(LiveNode &n, const QString &name, double value);
    void parameterChanged(InstanceRecord &p, int index);
    bool callLoad(InstanceRecord &p);
    void callButton(InstanceRecord &p, int index);
    template<typename F> void forHooks(const LiveNode &n, F &&call);
    void callData(InstanceRecord &p, const QString &field, const QString &value, bool changed, uint32_t extraFlags = 0);
    // Stores the fields, then notifies their readers in order (PDP§4).
    int dataStore(const QList<std::pair<QString, QString>> &pairs);
    struct DataStore {
        QHash<QString, QList<InstanceRecord *>> readers; // subscribed name → instances
        QHash<const InstanceRecord *, QStringList> subscriptions;
        QHash<const InstanceRecord *, QStringList> registrations; // DATA v3: writer / structure fields
        QHash<const InstanceRecord *, QHash<QString, QString>> scoped; // own name → scoped name (PB4K§9)
        QList<std::pair<QString, QString>> deferred; // DATA v2: field writes made inside execute
        // DATA v4: shared-memory subscriptions, per instance (scope, key) and per key the instances.
        QHash<const InstanceRecord *, QList<std::pair<uint32_t, QString>>> shmSubscriptions;
        QHash<QString, QList<InstanceRecord *>> shmReaders; // key → instances (the scope checked per map)
    };
    DataStore m_data;
    std::shared_ptr<DataFieldTable> m_table;
    std::function<bool(const QString &)> m_commandSink;
    InterpreterLink m_link;
    quint64 m_structure = 0;
    bool guard(InstanceRecord &p, const char *callback, OBCResult result, int signal);
    std::shared_ptr<const Mesh> buildInstanceMesh(InstanceRecord &p, const LiveNode &n) const;
    quint64 resolveImage(QStringView reference); // ASST.resolve_image (an image handle, 0: none)
    QImage stageImage(quint64 handle) const;
    quint32 arena(QStringView s);
    quint32 arena(const char *ptr, size_t len);
    QString arenaText(quint32 off, quint32 len) const;
    double channelTime(const codec::SceneChannel &ch, double stageTime) const;
    void collectAnimation();
    struct Anim {
        enum Target { Transform, Active, Alpha, GeometryParam, PluginParam, Texture, WindowMask, V4Uv };
        const codec::SceneChannel *channel = nullptr;
        std::shared_ptr<const class PreparedChannel> prepared; // decoded once (no per-frame allocation)
        QString director; // the channel's director index path
        int directorSlot = 0; // its index in m_directorPaths
        Target target = Transform;
        LiveNode *node = nullptr;
        InstanceRecord *plugin = nullptr;
        QString name;
        int index = -1; // PluginParam: the declared parameter, -1: by name; Texture, V4Uv: the field, 3·field + axis
        double offset = 0; // director time − stage time
        // The channel time last applied (NaN: not yet) and the channel's stored bytes: a value
        // is applied again only when its time or its channel changes, so an unkeyed edit of an
        // animated property stays until the next time change (A§5.10).
        double lastTime = std::numeric_limits<double>::quiet_NaN();
        size_t signature = 0;
    };
    QList<Anim> m_anims;
    // readNode: the applied times of the node's animations before it re-reads them.
    QHash<QString, double> m_carriedTimes;
    QString carryKey(const Anim &a) const;
    void carryTimes(const LiveNode &n);
    QStringList m_directorPaths;   // the directors the animations use
    // The stage channels of the media channels' records (CL§4): floats / Priority of a
    // channel, or the clip keys of a Clip channel (which drive its player, CL§4.3).
    struct MediaAnim {
        int index = 0;  // into m_media (picture − 1)
        int field = -1; // 0 POS_X … 11 ALPHA, 12 PRIORITY; −1: clip keys
        std::shared_ptr<const class PreparedChannel> prepared;
        QList<codec::ClipKey> keys;
        QString director;
    };
    QList<MediaAnim> m_mediaAnims;
    QList<codec::LiveChannelSettings> m_media;
    quint64 m_mediaRevision = ~0ull;
    void prepareMediaAnimation();
    void applyMediaAnimation(const std::function<double(const QString &director)> &timeOf);
    QList<double> m_directorTimes; // per frame, by slot
    void applyAnim(const Anim &a, double channelTime);
    void addAnimation(const codec::SceneChannel &ch, int target, LiveNode *n, InstanceRecord *p);
    void addAnimations(LiveNode &n);
    void addAnimations(InstanceRecord &s);

    // pluginhost::ReloadListener (the developer reload, SK§3.4)
    void beforeUnload(const pluginhost::ModuleRecord &module) override;
    void afterLoad(const pluginhost::ModuleRecord &module) override;

    codec::SceneDocument &m_doc;
    AssetLibrary *m_assets;
    LiveOptions m_options;
    std::vector<std::unique_ptr<LiveNode>> m_storage;
    std::vector<InstancePtr> m_scenePlugins;
    QList<LiveNode *> m_roots, m_order;
    QList<InstanceRecord *> m_slots;           // the instances in pass order (tree order)
    QList<InstanceRecord *> m_pass;            // the function instances of m_slots (rebuilt when m_slots changes)
    bool m_passDirty = true;
    const QList<InstanceRecord *> &passList();
    std::vector<InstanceRecord *> m_byHandle;  // handle index → instance (null when removed)
    std::vector<quint32> m_handleGeneration;
    QStringList m_approximations, m_warnings;
    QSet<quint64> m_reported; // hashes of the plugin texts already in the lists
    QList<PendingWrite> m_writes; // reused by every plugin run
    QByteArray m_writeBytes;      // the strings of pending writes (reused)
    double m_stageTime = 0;
    qint64 m_field = 0;
    std::optional<qint64> m_wallClock; // pinned wall clock (tests)
    std::optional<CameraParams> m_camera; // set by the host / a test (SCEN.camera)
    qint64 m_frameClock = 0;           // the clock of the running function pass (0: read it)
    mutable QHash<const LiveNode *, std::shared_ptr<const Mesh>> m_meshes; // before skinning
    mutable QHash<const LiveNode *, std::shared_ptr<const SkinPose>> m_skinPoses;
    std::shared_ptr<const Mesh> unskinnedMesh(const LiveNode &n) const;
    mutable QHash<const LiveNode *, std::shared_ptr<const GeometryModel>> m_models;
    mutable QHash<QByteArray, std::shared_ptr<const Mesh>> m_pureMeshes; // pure geometry by class and values
    struct AsyncBuild;
    mutable QHash<QByteArray, std::shared_ptr<AsyncBuild>> m_pendingBuilds;  // asyncGeometry: running worker builds
    mutable QHash<const LiveNode *, std::shared_ptr<const Mesh>> m_lastMeshes; // asyncGeometry: the mesh before a change
    mutable QList<const LiveNode *> m_changedGeometry;                    // geometryChanged since the last prebuildMeshes()
    mutable QHash<const LiveNode *, quint64> m_submitted;                 // asyncGeometry: node → geometry revision built
    std::shared_ptr<const Mesh> collectBuild(const QByteArray &key) const;
    mutable QHash<const LiveNode *, BoundingBox> m_textBoxes;
    mutable QHash<const Mesh *, std::pair<std::shared_ptr<const Mesh>, BoundingBox>> m_meshBoxes;
    int m_refreshBatch = 0;
    bool m_refreshPending = false;
    mutable QHash<const LiveNode *, std::shared_ptr<const struct TextGeometry>> m_texts;
    struct DerivedMesh {
        const void *base = nullptr; // the input it was made from
        quint64 revision = 0;       // charFxRevision (text) / extrusion inputs
        std::shared_ptr<const Mesh> mesh;
        QList<int> groups;          // extruded text: the character of every vertex
    };
    mutable QHash<const LiveNode *, DerivedMesh> m_extruded;  // EXTRUSION of plugin / custom / text meshes
    mutable QHash<const LiveNode *, DerivedMesh> m_textMeshes; // texts with per-character effects
    std::shared_ptr<const Mesh> extruded(const LiveNode &n, const std::shared_ptr<const Mesh> &base, const QList<int> *groups,
                                         const QList<int> **outGroups = nullptr) const;
    struct CharWrite {
        quint32 fields = 0, usedClear = 0;
        CharFx fx;
    };
    QList<CharWrite> m_charWrites; // deferred set_char_fx values (by PendingWrite::textOff)
    QSet<const InstanceRecord *> m_charWriters;     // instances that wrote per-character effects
    mutable QHash<qint64, bool> m_imageAlpha;
    std::vector<QImage> m_images;          // images resolved for plugins (RGBA8888)
    std::optional<SceneBackground> m_background;
    mutable QHash<quint64, QImage> m_derivedImages;
    QHash<QString, quint64> m_imageRefs;
    struct ReloadState;
    std::unique_ptr<ReloadState> m_reload;
};

} // namespace obc::render
