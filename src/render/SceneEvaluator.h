// Scene evaluation for the OBC Renderer (GPU-free): animation at time t, the
// container tree with world matrices, inherited properties and alpha, the
// camera and lights, and the draw list in the classic order
// (specs/render/README.md §2; scene-graph.md, cited RG§n).
#pragma once

#include "Camera.h"
#include "Geometry.h"
#include "Plugin.h"
#include "RenderMath.h"
#include "V4Settings.h"

#include "codec/AssetId.h"
#include "codec/LiveChannels.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

#include <array>
#include <functional>
#include <memory>
#include <optional>

namespace obc::codec {
class SceneDocument;
struct SceneV4Material;
struct SceneContainer;
} // namespace obc::codec

namespace obc::render {

class AssetLibrary;
class LiveScene;
struct PrefilteredEnvironment;

enum class RenderEngine { V3, V4 };

using Color4 = std::array<double, 4>;

// A classic scene light in world space (materials-lighting.md §2.1, cited RM§n).
struct SceneLightInfo {
    enum Type { Local = 1, Spot = 2, Infinite = 3 };
    int type = Infinite;
    Vec3d position;
    Vec3d direction{0, 0, -1}; // the direction the light travels
    Color4 diffuse{0.8, 0.8, 0.8, 1};
    double cutoff = 90, exponent = 70;
};

// A V4 container light (v4/lights.md, cited R4L§n): the container's world
// origin and its −z axis; `color` is COLOR × INTENSITY (E_l of a directional
// light). Point and spot lights fall off with 100/d² inside RADIUS (R4L§3),
// the cone angles are full angles in degrees (R4L§4).
struct V4LightInfo {
    enum Type { Directional, Point, Spot, Area };
    Type type = Directional;
    Vec3d position;
    Vec3d direction{0, 0, -1}; // the direction the light travels
    Color4 color{1, 1, 1, 1};
    double diffuseIntensity = 1, specularIntensity = 1;
    double radius = 100;
    double innerCone = 45, outerCone = 90;
    Vec3d scale{1, 1, 1}; // area lights: half size 100 × scale (R4L§5)
    Vec3d axisX{1, 0, 0}; // area lights: the container's local x axis in world space (unit)
    bool ltc = false;
    // R2h (render/v4/r2h.md R4H§4, §8): LAYER (0 … 31: lights containers whose
    // light mask has this bit), the shadow switches and parameters.
    int layer = 0;
    bool shadow = false, pureShadow = false;
    int cascades = 2;
    double offsetFactor = 5, offsetUnits = 1, lambda = 0.5, shadowMask = 1;
};


struct MaterialInfo {
    // Invisible (plugins/im.md PIM§6.1): a shadow catcher; `base` holds
    // SHADOW_COLOR, `reflective` / `roughness` its two other values.
    enum Kind { White, Classic, Phong, Pbr, Invisible };
    Kind kind = White;
    // Classic (RM§1).
    Color4 ambient{0.2, 0.2, 0.2, 1}, diffuse{0.8, 0.8, 0.8, 1}, specular{0.2, 0.2, 0.2, 1}, emission{0, 0, 0, 1};
    double shininess = 25.6;
    double alpha = 1;
    bool lit = true;
    // V4 (v4/materials.md, cited R4M§n): base colour (Phong key 12 / PBR key 11).
    Color4 base{1, 1, 1, 1};
    // Phong (R4M§3): DIFFUSE / AMBIENT / SPECULAR colour × intensity; emissive
    // colour × intensity (× EMISSIVE_COLOR_FACTOR for PBR), not × base.
    Color4 v4Diffuse{0.8, 0.8, 0.8, 1}, v4Ambient{0.2, 0.2, 0.2, 1}, v4Specular{0.2, 0.2, 0.2, 1}, emissive{0, 0, 0, 1};
    // PBR (R4M§2.1): roughness / metallic = offset + scale × map red channel.
    double roughness = 1.0 / 3, metallic = 0, roughnessScale = 1, metallicScale = 1;
    double normalMapIntensity = 1, aoIntensity = 1;
    bool baseColorSrgb = true; // colour / emissive texels decoded with t^2.2
    // PBR image-based lighting (R4E§1): ENVIRONMENT_INTENSITY / 100 and
    // ENVIRONMENT_ROTATION (degrees, added to the scene's).
    double environmentIntensity = 1, environmentRotation = 0;
    // The PBR ENVIRONMENT slot's image, prepared (R4M§2.1): it replaces the
    // scene's environment for this material's image-based lighting and
    // refraction. Null: the scene's.
    std::shared_ptr<const PrefilteredEnvironment> environment;
    // PBR alpha Fresnel (R4M§6): with ALPHA_FRESNEL_POWER p > 0 the alpha is
    // α · mix(range.x, range.y, (1 − N·V)^p); the item is drawn transparent.
    double alphaFresnelPower = 0;
    double refractiveIndex = 0; // PBR REFRACTIVE_INDEX (R4H§3; 0: no refraction)
    std::array<double, 2> alphaFresnelRange{0, 1};
    // REFLECTIVE (R4M§2.1, R4P§2): the material receives screen-space reflections.
    bool reflective = false;
};

struct TextureInfo {
    // Classic environments (GL enums, RT§2.5).
    static constexpr quint32 Modulate = 0x2100, Decal = 0x2101, Blend = 0x0BE2, Add = 0x0104;
    enum Filter { Nearest = 1, Linear = 2, Mipmap = 3 };

    QImage image;              // RGBA8888, top-down
    // A Live channel (live-inputs.md LI§4.1): `image` is the no-signal picture;
    // the renderer draws the channel's newest frame instead (LiveInputs.h).
    int live = 0;
    bool hasAlpha = false;     // some texel alpha < 255
    bool v4 = false;
    bool linearMapping = true; // classic LINEAR: object-space XY projection (RT§2.2)
    quint32 environment = Modulate;
    bool clampU = false, clampV = false;
    int filter = Mipmap;       // classic quality / V4 sampler
    bool mipmaps = true;
    // Texture coordinate transform: st = A·src + b, src = object xy (linear
    // mapping) or the vertex uv (vertex mapping, V4).
    std::array<double, 6> affine{1, 0, 0, 0, 1, 0}; // a00 a01 b0 a10 a11 b1
    Color4 constant{1, 1, 1, 1};
};

// The further texture slots of a lit V4 material (R4M§2.1, §3), sharing the
// colour slot's UV transform (`DrawItem::texture`). PBR: normal, roughness,
// metallic, ambient occlusion, emissive; Phong: ambient, diffuse, specular,
// (unused), emissive.
struct V4Maps {
    enum Slot { Normal = 0, Ambient = 0, Roughness = 1, Diffuse = 1, Metallic = 2, Specular = 2, Ao = 3, Emissive = 4, Count = 5 };
    std::array<std::optional<TextureInfo>, Count> slot;
    bool any() const
    {
        for (const auto &s : slot)
            if (s)
                return true;
        return false;
    }
};

// A Texture Slot layer (specs/plugins/ts.md PTS§5) in the order it is
// applied (stored order: Slot1 first); the renderer draws the first
// MaxTextureLayers of an item.
constexpr int MaxTextureLayers = 32;
struct TextureLayer {
    QImage image;
    int target = 0;          // 0 BASE_COLOR, 1 EMISSIVE
    int blendColor = 18;     // BLEND_MODE_COLOR (PTS§4, render/TextureSlotBlend.h)
    int blendAlpha = 2;      // BLEND_MODE_ALPHA
    double factor = 1;       // BLEND_FACTOR, clamped to [0, 1] for drawing
    bool srgb = true;
    bool premultiply = true;
    std::array<int, 4> swizzle{0, 1, 2, 3}; // R G B A ZERO ONE = 0 … 5 (AUTO_SWIZZLE resolved)
    int texGen = 0;          // VERTEX, SPHERICAL, REFLECTION, LINEAR
    std::array<double, 6> affine{1, 0, 0, 0, 1, 0}; // the slot UV transform: a00 a01 b0 a10 a11 b1
    int wrapU = 0, wrapV = 0; // REPEAT 0, CLAMP 2, CLAMP_TO_BORDER 3
    bool magLinear = true, minLinear = true;
};

struct DrawItem {
    QString path;   // container path ("a/b")
    const void *owner = nullptr; // the plugin-host node (stable across frames; GPU buffer reuse)
    Mat4d world;
    std::shared_ptr<const Mesh> mesh;
    // A skinned mesh: `mesh` is the mesh as stored and this its pose (the bone matrices);
    // the renderer deforms it, on the graphics card when it can. Null: `mesh` is drawn as it is.
    std::shared_ptr<const SkinPose> skin;
    BoundingBox bounds; // of the (deformed) mesh, object space (the draw order, RG§2.1)
    MaterialInfo material;
    std::optional<TextureInfo> texture;
    V4Maps v4Maps;
    double alpha = 1;  // container alpha × ancestors × material alpha (RM§5.1)
    bool transparent = false;
    bool wireframe = false;
    // Expert (specs/plugins/roll-expert.md PRX§1): the nearest Expert of the container or an
    // ancestor (ACTIVE ignored). Back faces are culled unless `backside`; `twoSidedLighting`
    // lights V3 back faces with the flipped normal and makes V4 culling compensate a
    // mirroring world matrix like V3 (PRX§1.5).
    bool backside = false;
    bool twoSidedLighting = false;
    // Expert depth options (PRX§2): `depthWrite` ZBUFFER_DRAW ("Write to Depth"), `depthTest`
    // off with ZBUFFER_READ ("Disable Depth Test"), `gbufferWrite` GBUFFER_WRITE_ENABLED: an
    // item without it (or without depth or colour) gives SSR and SSAO no surface.
    bool depthWrite = true;
    bool depthTest = true;
    bool gbufferWrite = true;
    bool vertexColorReplaces = false; // Rectangle use_vertexcolors
    std::optional<StageBinding> shader; // a classic shader plugin of the container or an ancestor (PL§3.4)
    // Classic masks (render/masks.md RK§1): a Mask Source item draws its
    // coverage into these layers (bit n-1 = layer n) and is not drawn on the
    // output; a Mask Target item is cut by the sources of these layers (its
    // own and its ancestors' target layers, RK-I).
    quint8 maskSource = 0;
    quint8 maskTarget = 0;
    // R2h: the lights that light it (bit L = a light with LAYER L; Light
    // Layer MASK, 1 without, R4H§8), shadows (R4H§4: it casts into the maps
    // of the shadow lights whose 1-based bit is in casterLights; it receives
    // with receiverAlpha, 0 = not), the Masking weights (R4H§9) and the
    // Texture Slot layers (R4H§10).
    quint32 lightMask = 1;
    bool castsShadow = true;
    quint32 casterLights = ~0u;
    double receiverAlpha = 1;
    double maskTonemap = 0, maskGamma = 0;
    QList<TextureLayer> textureLayers;
    // The key signal (the frame's alpha; render sequence S§13.1, Key function PC§4.3): the item
    // writes its colour (`drawColour`, Key DRAW_RGB) and its key (`drawKey`: Key DRAW_KEY; off
    // in an OVERLAY scene for an item without a Key function). The key it writes is its alpha
    // × `keyScale` (Key ALPHA with AUTOMATIC_ALPHA off). The defaults are the AUTO_KEY frame.
    bool drawColour = true;
    bool drawKey = true;
    double keyScale = 1;
    bool plainKey() const { return drawColour && drawKey && keyScale == 1; }
    // B4f global built-ins (specs/plugins/b4f.md PB4F) [I models]:
    // world clip planes (keep n·x + d ≥ 0) of the scene clippers in the
    // container's Clipper PLANES (§2); the Window Mask rectangle of an
    // ancestor in output fractions x0 y0 x1 y1, (0, 0) top-left (§7); a Glow
    // halo splat (V3, §1): drawn additively with `glowColor`, shifted by
    // `glowOffset` pixels at 1080 lines, no depth write; a Projector's
    // texture projected onto a Projection Target (V3, §9).
    QList<std::array<double, 4>> clipPlanes;
    std::optional<std::array<double, 4>> screenRect;
    bool glowSplat = false;
    Color4 glowColor{0, 0, 0, 0};
    std::array<double, 2> glowOffset{0, 0};
    struct Projection {
        Mat4d viewProjection;   // world → the projector's clip space
        bool applyMaterial = true; // multiply with the lit colour, else replace it
        TextureInfo texture;
    };
    std::optional<Projection> projection;
};

// One drawn container of the draw-order tree (RG§2.1): its own items and its
// drawn sub-containers. Parents come before their children in the list.
struct DrawGroup {
    QList<int> items;    // indices into EvaluatedScene::items
    QList<int> children; // indices into EvaluatedScene::drawGroups
    bool keepOrder = false; // Z-Sort Priority: the children stay in tree order
};

// The render sequence (`#S*BACKGROUND*ALPHA`, S§13.1): how the frame's key (its alpha) is made.
// AutoKey: the geometry's alpha over a keyless background. Fullscreen: the key is 1 everywhere,
// over the background colour. Overlay: only items with a Key function write key. The other
// values of the command are drawn as AutoKey.
enum class RenderSequence { AutoKey, Fullscreen, Overlay };

struct EvaluatedScene {
    RenderEngine engine = RenderEngine::V3;
    RenderSequence renderSequence = RenderSequence::AutoKey;
    Color4 background{0, 0, 0, 0}; // Fullscreen: the scene's background colour (BACKGROUND*COLOR), as stored
    quint64 structure = 0;      // LiveScene::structureRevision() of the evaluation (sibling moves)
    CameraParams camera;
    QList<SceneLightInfo> lights;
    QList<V4LightInfo> v4Lights;
    V4Settings v4;
    // The scene's prepared environment (R4E§1–4): the image's, the built-in
    // default, or null (no image-based lighting).
    std::shared_ptr<const PrefilteredEnvironment> environment;
    // The environment is still being prepared (EvalOptions::waitForEnvironment
    // off): a static frame is drawn again once it is ready.
    bool environmentPending = false;
    // The images of PBR ENVIRONMENT slots still being prepared (their items are
    // lit by the scene's environment meanwhile): update() asks for a full
    // evaluation once one is ready.
    QList<codec::AssetId> pendingMaterialEnvironments;
    QList<DrawItem> items;      // opaque pass, then the transparent pass, each in draw order (RG§2.1)
    int opaqueCount = 0;
    QList<DrawGroup> drawGroups; // [0]: the scene; re-sorted when objects or the camera move
    // Classic masks (RK§3): the scene's inverted layers (MASK_INVERT), within
    // the available ones; whether any item is a mask target (no mask work
    // otherwise).
    quint8 maskInvert = 0;
    bool maskTargets = false;
    bool noFastUpdate = false; // the editor shows a mask source too (two items of one node)
    bool masking = false;      // an item has Masking weights (R4H§9): the output pass reads a mask
    QStringList approximations; // reasons the frame cannot match exactly (postfx.md §3)
    QStringList warnings;       // missing assets, unknown plugins
    // Live channels (live-inputs.md LI§4.2): the DVE channels in draw order
    // (ascending PRIORITY, bottom first; ACTIVE and drawn), and every channel
    // the frame shows (bit n-1: textures and DVEs), so a view keeps drawing.
    QList<codec::LiveChannelSettings> dves;
    // The DVEs above the Foreground graphics (PRIORITY above FOREGROUND_GRAPHICS_PRIORITY,
    // ui/global-media-assets.md GMA§2.5), bottom first, drawn over the frame.
    QList<codec::LiveChannelSettings> dvesOver;
    // FOREGROUND_GRAPHICS_TARGET DVE: the scene's graphics are in the composite (GMA§2.5;
    // INACTIVE leaves them out [I]).
    bool graphics = true;
    // Show DVE Channels (GMA§2.2): the editor's placeholder outlines of DVEs without a signal.
    bool showDveChannels = true;
    // The Background / Foreground image zones while Active (GMA§2.6): a hub image or a Live /
    // Clip picture, full screen behind / in front of everything else.
    struct ScreenPicture {
        QImage image;
        int picture = 0; // Live n, 32 + Clip n
        bool isSet() const { return !image.isNull() || picture > 0; }
    };
    ScreenPicture backgroundPicture, foregroundPicture;
    // Image channels (image-channels.md IC§4): what each Image channel among the DVEs draws
    // (key: the channel 1 … 32) — the scene's hub image for it, or the picture of the channel
    // its IMAGE names (BUILT_IN*IMAGE*LIVE<n> | CLIP<n> | GFX<n>); no entry: no image.
    QHash<int, ScreenPicture> channelPictures;
    quint64 liveTextures = 0; // bit picture − 1 (Live 1 … 32, Clip 33 … 64)
    quint64 gfxTextures = 0;  // bit picture − 65 (GFX 1 … 32)
    // Non-zero when the frame shows a channel picture (a view keeps drawing); the bits
    // are picture − 1 modulo 64 (a GFX picture shares the bit of Live / Clip n).
    quint64 liveChannels() const
    {
        quint64 m = liveTextures | gfxTextures;
        for (const auto *l : {&dves, &dvesOver})
            for (const codec::LiveChannelSettings &d : *l)
                if (d.picture() > 0 && d.kind != codec::MediaKind::Image) // an Image channel's own image is a still
                    m |= 1ull << ((d.picture() - 1) % 64);
        for (const ScreenPicture *p : {&backgroundPicture, &foregroundPicture})
            if (p->picture > 0)
                m |= 1ull << ((p->picture - 1) % 64);
        for (const ScreenPicture &p : channelPictures)
            if (p.picture > 0)
                m |= 1ull << ((p.picture - 1) % 64);
        return m;
    }

    // For SceneEvaluator::update(): the draw item of each node, and the node
    // states the item list depends on (visibility, geometry identity, alpha).
    QHash<const void *, int> itemOf;
    QHash<const void *, quint64> nodeState;

    bool approximate() const { return !approximations.isEmpty(); }
};

struct EvalOptions {
    // Evaluate the animation channels at `time`. Off: the stored property
    // values, i.e. the scene as loaded (the private reference frames).
    bool animate = true;
    double time = 0;          // stage time in seconds
    int camera = 0;           // 1-based camera number; 0: the default camera + 1 (RC§3, R-C4)
    bool forceWireframe = false; // every item as wireframe (obcrender --wireframe); the Expert draw mode is read from the file (PRX§2)
    std::optional<RenderEngine> engine; // override of the scene's render engine
    // Function plugins (specs/plugins/README.md §1): off = the stored values
    // ("as saved"), animated = run where their inputs differ from the scene as
    // loaded, live = run every frame (the default since PL§2.1, with the text-measurement
    // gate of LiveScene::runPlugin).
    PluginMode plugins = PluginMode::Live;
    // Classic shader plugins in V3 scenes with the inferred maths (PL-Q10).
    bool classicShaderGuess = true;
    // Independent director clocks (native view, NR§7.4): director index path →
    // director time; when set, camera channels use it instead of `time`.
    const QHash<QString, double> *directorTimes = nullptr;
    // The V4 scene settings (R4T§5–6). Unset: the scene file's own (S§13,
    // v4SettingsFrom(SceneGlobals)); the native backend and the probe replay
    // pass the interpreter's (side table and file).
    std::optional<V4Settings> v4;
    // Wait for the scene's environment to be prepared (offscreen renders, the
    // lab replay, tests). Off for real-time frames (program output, live
    // views): it is prepared on a worker and the frames are drawn without
    // image-based lighting until it is ready (R4F).
    bool waitForEnvironment = true;
    // A scene editor view (RK§1, §5): a mask source is also drawn there when
    // FORCE_VISIBLE is on or its container is selected; never on the output.
    bool editor = false;
    QList<const void *> selectedNodes; // LiveNode pointers of the selection
    // Image channels are drawn (image-channels.md IC§4.8): off for the scene of a GFX channel
    // and for front / back layer scenes, which show none.
    bool imageChannels = true;
};

// The inputs of a V4 material evaluation besides the material: the image of
// a texture reference index, whether an image has alpha, a sink for
// approximation notes (all optional).
struct V4MaterialSources {
    std::function<QImage(quint32 ref)> image;
    // A slot holding channel picture n (LI§3.2; Live n, 32 + Clip n, 64 + GFX n, 96 + Image n):
    // fills the texture's image (the no-signal picture, or an Image channel's image), `live`
    // (the picture whose frames are drawn, 0: none) and `hasAlpha`. Unset: the no-signal picture.
    std::function<void(int channel, TextureInfo &texture)> live;
    std::function<bool(const QImage &)> hasAlpha;
    // The image of a PBR ENVIRONMENT slot as a prepared environment (R4E§4); null while it is
    // being prepared or when it cannot be read. Unset: the scene's environment lights the material.
    std::function<std::shared_ptr<const PrefilteredEnvironment>(quint32 ref)> environment;
    std::function<void(const QString &)> approximate;
};
// A V4 material definition (S§9.6) as the renderer draws it (R4M): the
// material terms, the colour texture with the UV transform (RT§3.2) and the
// further slots. The scene evaluator and the material previews (PMT) use it.
void evaluateV4Material(const codec::SceneV4Material &m, const V4MaterialSources &sources, MaterialInfo *mat,
                        std::optional<TextureInfo> *tex, V4Maps *maps);

class SceneEvaluator
{
public:
    // The scene is not modified (animation values are applied to copies): a
    // plugin host is built for the frame, animated at `time` and settled.
    static EvaluatedScene evaluate(codec::SceneDocument &doc, AssetLibrary *assets, const EvalOptions &options);
    // Draws the current state of a plugin host as it is (the caller applies
    // animation and runs the function pass, e.g. for a live sequence); the
    // camera is animated at options.time when options.animate.
    static EvaluatedScene evaluate(LiveScene &scene, const EvalOptions &options);
    // Playback fast path (the native view, NF§1): after animation and the
    // function pass changed only transformations, alpha values, shader
    // stages or plugin meshes, updates `scene` (from evaluate() of the same
    // host) in place: world matrices, alpha, meshes, shader stages, V4 light
    // directions and the camera. Returns false, leaving `scene` unusable, when
    // anything else changed (visibility, texts, geometry replaced, a
    // transparency class); the caller then evaluates again. The result equals
    // evaluate()'s.
    static bool update(LiveScene &live, const EvalOptions &options, EvaluatedScene &scene);

    // Stage time → time of a director given by its index path ("0", "0/1"),
    // subtracting the offsets of the director and its ancestors (RA§1).
    static double directorTime(const codec::SceneDocument &doc, const QString &path, double stageTime);
};

} // namespace obc::render
