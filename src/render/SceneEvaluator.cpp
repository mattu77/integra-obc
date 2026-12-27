#include "SceneEvaluator.h"

#include "TextTexture.h"

#include "CustomGeometry.h"

#include "Animation.h"
#include "AssetLibrary.h"
#include "Environment.h"
#include "LiveDve.h"
#include "LiveInputs.h"
#include "LiveScene.h"
#include "WindowMask.h"
#include "TextGeometry.h"

#include "codec/AssetData.h"
#include "codec/ImageConvert.h"
#include "codec/SceneData.h"

#include <QColor>
#include <QMutex>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace obc::render {

using codec::SceneChannel;
using codec::SceneContainer;
using codec::SceneDocument;

namespace {

Vec3d vec(const codec::Vec3 &v) { return {v[0], v[1], v[2]}; }
Color4 color(const codec::Vec4 &v) { return {v[0], v[1], v[2], v[3]}; }

// Affine 2-D maps as 3 × 3 matrices (row-major, last row 0 0 1).
using Affine = std::array<double, 9>;
Affine affineMul(const Affine &a, const Affine &b)
{
    Affine r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                r[size_t(i * 3 + j)] += a[size_t(i * 3 + k)] * b[size_t(k * 3 + j)];
    return r;
}
Affine affineTranslate(double x, double y) { return {1, 0, x, 0, 1, y, 0, 0, 1}; }
Affine affineScale(double x, double y) { return {x, 0, 0, 0, y, 0, 0, 0, 1}; }
Affine affineRotate(double rad)
{
    const double c = std::cos(rad), s = std::sin(rad);
    return {c, -s, 0, s, c, 0, 0, 0, 1};
}
std::array<double, 6> toRows(const Affine &a) { return {a[0], a[1], a[2], a[3], a[4], a[5]}; }
// u ∘ g for two 2×3 rows: the texture-space transform after the generated coordinates.
std::array<double, 6> afterRows(const std::array<double, 6> &u, const std::array<double, 6> &g)
{
    return {u[0] * g[0] + u[1] * g[3], u[0] * g[1] + u[1] * g[4], u[0] * g[2] + u[1] * g[5] + u[2],
            u[3] * g[0] + u[4] * g[3], u[3] * g[1] + u[4] * g[4], u[3] * g[2] + u[4] * g[5] + u[5]};
}

// The alpha a material gives its item: the classic material's ALPHA; the alpha of a V4
// material's base colour (R4M§2: α_b · container alpha · texture alpha; measured on geometry
// and text — TV§7.3, RK§1.3, §1.6, §7: BASE_COLOR alpha 0.5 draws 186 0 0 127).
double materialAlpha(const MaterialInfo &m)
{
    if (m.kind == MaterialInfo::Classic)
        return m.alpha;
    if (m.kind == MaterialInfo::Phong || m.kind == MaterialInfo::Pbr)
        return std::clamp(m.base[3], 0.0, 1.0);
    return 1.0;
}

// The part of the material alpha `DrawItem::alpha` holds: none when the texture REPLACEs (or
// INTERPOLATEs with factor 0) the colour (RT§2.5) or when a unit chain takes it (MTX§5).
double itemMaterialAlpha(const DrawItem &item)
{
    if (item.chainMaterialAlpha >= 0)
        return 1.0;
    if (item.texture && !item.texture->v4 && item.material.kind == MaterialInfo::Classic
        && (item.texture->environment == TextureInfo::Replace || item.texture->environment == TextureInfo::Interpolate))
        return 1.0;
    return materialAlpha(item.material);
}

// Whether the item's texture units beyond the lowest one, or the material alpha in its unit
// chain, make it transparent (MTX§4, §5).
bool unitsTransparent(const DrawItem &item)
{
    for (const TextureInfo &t : item.textureUnits)
        if (t.hasAlpha)
            return true;
    return item.chainMaterialAlpha >= 0 && item.chainMaterialAlpha < 1.0 - 1e-6;
}

// A drawing shaded by an active classic shader stage that can lower its alpha (ABI 1.20,
// OBC_CLASS_STAGE_ALPHA: SoftMask, ImageMask, …) goes with the blended items: in the opaque pass
// its masked part would write depth and keep a transparent item behind it out (RG§2.1, SKA§32) [I].
// Classic shaders act only in V3 scenes (LiveScene::shaderStage answers none in V4).
bool stageLowersAlpha(const DrawItem &item)
{
    return item.shader && item.shader->stageClass && item.shader->stageClass->stageId > 0
        && (item.shader->stageClass->flags & OBC_CLASS_STAGE_ALPHA);
}

// What a container's own geometry is for the masks (RK§1.3): `source` — mask geometry, not
// drawn; `layers` — the usable layers it covers (0: hidden only); `shown` — a scene editor's
// view draws it as well (RK§5).
struct OwnMask {
    bool source = false;
    quint8 layers = 0;
    bool shown = false;
};

struct Inherited {
    Mat4d world = Mat4d::identity();
    double alpha = 1;
    std::optional<StageBinding> shader;
    std::optional<MaterialInfo> material;
    std::optional<TextureInfo> texture;   // classic texture: the lowest unit of the drawing's stack
    QList<TextureInfo> textureUnits;      // its further units in ascending order (MTX§3)
    // The Inheritable classic textures of the ancestors (and the container's own) by unit, the
    // nearer replacing the farther (MTX§3).
    std::array<std::optional<TextureInfo>, 4> inheritedUnits;
    std::optional<TextureInfo> v4Texture; // the V4 material's colour texture
    V4Maps v4Maps;                        // its further slots (R4M§2.1)
    QString path;
    // Masks (RK§1.4): under an INHERITED source the sub-containers are mask geometry
    // (`maskGeometry`: not drawn) on the usable layers `maskSource` of the sources above,
    // which add up; `maskShown`: such a source is shown in a scene editor's view (RK§5).
    bool maskGeometry = false;
    bool maskShown = false;
    quint8 maskSource = 0;
    quint8 maskTarget = 0; // target layers of this container and its ancestors
    // R2h (R4H§4, §8–10) [I: a built-in applies to its container's subtree].
    quint32 lightMask = 1;
    std::optional<quint32> casterLights;
    std::optional<double> receiverAlpha;
    bool receiverShow = true;
    // Masking (RK§7): the amounts of tone mapping and gamma correction applied, (1, 1)
    // without an active built-in; `masking`: one is in force.
    double maskTonemap = 1, maskGamma = 1;
    bool masking = false;
    QList<TextureLayer> textureLayers;
    // The Key function (PC§4.3) of the container or the nearest ancestor with an active one
    // [I: it applies to the container's subtree; an inactive one counts as none].
    struct KeyState {
        bool drawRgb = true, drawKey = true;
        double scale = 1; // ALPHA with AUTOMATIC_ALPHA off
        double alpha = 1; // ALPHA whatever AUTOMATIC_ALPHA (V4 applies it, RQ§2.2)
    };
    std::optional<KeyState> key;
    // B4f (specs/plugins/b4f.md PB4F) [I: each applies to the container's subtree].
    quint32 clipMask = 0;                            // scene clipper planes (bit n−1 = plane n, §2)
    // Window Mask (PWM§5): the rectangle of the nearest active one — the container's own or an
    // ancestor's, never an intersection — as left, right, top, bottom in pixels of the output
    // frame (top-down, right / bottom exclusive); an empty one: nothing is drawn.
    std::optional<std::array<int, 4>> window;
    struct GlowState {
        Color4 color;
        bool useColor = false;
        double strength = 1, blur = 17, objectStrength = 0;
    };
    std::optional<GlowState> glow;                   // Glow (§1, V3)
    std::optional<std::pair<quint32, bool>> projTarget; // Projection Target layers, APPLY_MATERIAL (§9, V3)
    // Expert (PRX§1.2–1.3): the nearest Expert's state, all fields (a child's Expert overrides).
    struct ExpertState {
        bool backside = false, twoSided = false, wireframe = false;
        bool depthWrite = true, depthTest = true, gbufferWrite = true; // ZBUFFER_DRAW, !ZBUFFER_READ, GBUFFER_WRITE_ENABLED
        int renderMode = rendermode::Blend; // RENDER_MODE (XB§2), BLENDING_ENABLED (XB§3)
        bool blendingEnabled = true;
    };
    ExpertState expert;
};

// Expert MIRROR (PRX§1.4, S§9.5): 1 X, 2 Y, 3 Z mirror the container's own space (and so
// its subtree) like a scaling of −1 on that axis [I: measured as equal to the scaling].
Mat4d expertMirrored(const codec::SceneContainer &c, const Mat4d &world)
{
    if (!c.expert || !c.expert->mirror.present())
        return world;
    const quint32 m = c.expert->mirror.value;
    if (m < 1 || m > 3)
        return world;
    Mat4d s = Mat4d::identity();
    s.at(int(m - 1), int(m - 1)) = -1;
    return world * s;
}

// The camera a frame is evaluated with is the scene's current camera for the plugin host during
// that evaluation (SCEN.camera, frame_position: SoftMask tracking, PSH§2.4), unless the host set one.
class FrameCamera
{
public:
    FrameCamera(LiveScene &live, const CameraParams &camera) : m_live(live), m_set(!live.cameraOverride())
    {
        if (m_set)
            m_live.setCamera(camera);
    }
    ~FrameCamera()
    {
        if (m_set)
            m_live.setCamera(std::nullopt);
    }
    FrameCamera(const FrameCamera &) = delete;
    FrameCamera &operator=(const FrameCamera &) = delete;

private:
    LiveScene &m_live;
    bool m_set;
};

class Evaluator
{
public:
    Evaluator(LiveScene &live, const EvalOptions &o) : m_live(live), m_doc(live.document()), m_assets(live.assets()), m_opt(o), m_refs(&m_doc.references) {}
    std::shared_ptr<const PrefilteredEnvironment> environment();
    std::shared_ptr<const PrefilteredEnvironment> materialEnvironment(quint32 index);
    // None of the material environments waited for is ready yet (the frame stays pending).
    bool materialEnvironmentsPending()
    {
        for (const codec::AssetId &id : std::as_const(m_out.pendingMaterialEnvironments)) {
            QString e;
            if (!m_assets || environmentForImage(*m_assets, id, false, &e) || !e.isEmpty())
                return false;
        }
        m_out.environmentPending = true;
        return true;
    }
    // The output stage's inputs (LI§4.2, ui/global-media-assets.md GMA§2.5, §2.6).
    void mediaComposite();

    EvaluatedScene run();

private:
    double channelTime(const SceneChannel &ch) const
    {
        if (m_opt.directorTimes) {
            const auto it = m_opt.directorTimes->constFind(codec::fieldText(ch.director));
            if (it != m_opt.directorTimes->cend())
                return *it;
        }
        return SceneEvaluator::directorTime(m_doc, codec::fieldText(ch.director), m_opt.time);
    }
    std::optional<ChannelValue> evaluate(const SceneChannel &ch) const
    {
        if (!m_opt.animate)
            return std::nullopt;
        return evaluateChannel(ch, channelTime(ch));
    }
    void approximate(const QString &reason)
    {
        if (!m_out.approximations.contains(reason))
            m_out.approximations << reason;
    }
    void warn(const QString &w)
    {
        if (!m_out.warnings.contains(w))
            m_out.warnings << w;
    }

    void visit(const LiveNode &n, const Inherited &parent);

public:
    bool update(const LiveNode &n, const Mat4d &parentWorld, double parentAlpha, const std::optional<StageBinding> &parentShader,
                int *v4Light);
    CameraParams camera() const;
    EvaluatedScene &out() { return m_out; }

private:
    std::optional<MaterialInfo> classicMaterial(const codec::SceneMaterial &m) const;
    std::optional<TextureInfo> classicTexture(const codec::SceneTexture &t);
    void applyTextureOverride(const LiveNode &n, Inherited &here); // SCEN v5 (ABI 1.7, PB4H)
    void emitBackground();                                         // a scene plugin's background (PB4H§10)
    void v4Material(const codec::SceneV4Material &m, MaterialInfo *mat, std::optional<TextureInfo> *tex, V4Maps *maps);
    V4LightInfo v4Light(const codec::SceneContainer &c, const Mat4d &world) const;
    QImage imageForRef(quint32 index);
    // What an Image channel shows (image-channels.md IC§4.2, §4.3): the hub image the host
    // resolved for it, or the picture of the Live / Clip / GFX channel its IMAGE names.
    EvaluatedScene::ScreenPicture imageChannelPicture(const codec::LiveChannelSettings &c)
    {
        EvaluatedScene::ScreenPicture p;
        if (!m_opt.imageChannels)
            return p;
        if (const auto it = m_doc.channelImages.constFind(c.channel); it != m_doc.channelImages.cend()) {
            p.image = m_live.registeredImage(*it);
            if (p.image.isNull() && m_assets)
                p.image = m_assets->image(*it);
            if (p.image.isNull())
                warn(QStringLiteral("image %1 of Image channel %2 not found").arg(it->toEngineString()).arg(c.channel));
        } else if (c.image.startsWith(QLatin1String("BUILT_IN*IMAGE*"))) {
            const int picture = codec::mediaPictureOfImageName(c.image);
            if (picture >= 1 && picture <= live::Channels)
                p.picture = picture;
        }
        return p;
    }
    // A channel picture as a texture's image (LI§4.1, §4.4): the no-signal picture in
    // `x.image`, and in `x.live` the picture whose frames replace it (TARGET TEXTURE or
    // HYBRID and ACTIVE; 0: none). Marks the channel as shown. `channel`: the picture number
    // (Live n, 32 + Clip n, 64 + GFX n; CL§1.4). An Image channel (96 + n, IC§4.7): its
    // image, the picture of the channel its IMAGE names, or its own no-signal picture.
    void liveTexture(int channel, TextureInfo &x)
    {
        const QList<codec::LiveChannelSettings> &media = m_live.mediaChannels();
        const codec::LiveChannelSettings *c = channel >= 1 && channel <= media.size() ? &media[channel - 1] : nullptr;
        bool drawn = c && c->isTexture() && c->active;
        const bool transparent = live::inactiveMode() == live::InactiveMode::Transparent;
        x.live = 0;
        if (channel > live::ImageBase) {
            const EvaluatedScene::ScreenPicture p = drawn ? imageChannelPicture(*c) : EvaluatedScene::ScreenPicture();
            if (!p.image.isNull()) {
                x.image = p.image;
                x.hasAlpha = m_live.imageHasAlpha(x.image);
                return;
            }
            if (p.picture <= 0) {
                x.image = live::placeholderImage(channel);
                x.hasAlpha = transparent;
                return;
            }
            channel = p.picture; // shown through the Image channel
        }
        if (drawn) {
            if (channel > live::GfxBase)
                m_out.gfxTextures |= 1ull << (channel - live::GfxBase - 1);
            else
                m_out.liveTextures |= 1ull << (channel - 1);
            x.live = channel;
        }
        // Without a picture: the channel's test card (OBC, user decision 2026-11-20).
        x.image = live::placeholderImage(channel);
        x.hasAlpha = transparent || (drawn && live::hasAlpha(channel));
    }
    std::shared_ptr<const Mesh> geometry(const LiveNode &n, const QString &path, std::optional<TextureInfo> *ownTexture);
    // The container's material and texture into `state` (inherited by its subtree).
    void applyMaterial(const LiveNode &n, const SceneContainer &c, Inherited &state);
    // The drawing's texture stack (MTX§3) from the container's own texture in `state.texture`
    // and the ancestors' Inheritable ones; the own one joins those when it is Inheritable.
    static void textureStack(Inherited &state);
    // One part of a classic text drawn in parts (TE§2.3, §3.3; LiveScene::textDraw).
    struct TextPartDraw {
        int part = 0;                         // DrawItem::textPart
        bool fallback = false;                // DrawItem::textFallback
        bool merged = false;                  // DrawItem::textMerged
        bool planar = false;                  // DrawItem::depthWithColour
        std::optional<MaterialInfo> material; // the shadow's colour in place of the container's material
        bool plain = false;                   // no texture of the container (a shadow of glyph triangles)
        bool afterShadow = false;             // drawn blended so that it stays after its blended shadow
        bool noDepthWrite = false;            // a Texture shadow in front of the text: it never covers it (TE§2.3)
        bool shadowBehind = false;            // DrawItem::textShadowBehind
        bool transparent = false;             // out: the pass the item went into
    };
    void emitItem(const LiveNode &n, const QString &path, const std::shared_ptr<const Mesh> &mesh, const Mat4d &world,
                  const Inherited &here, const std::optional<TextureInfo> &ownTexture, const OwnMask &ownMask,
                  TextPartDraw *text = nullptr, const std::shared_ptr<const ParticleSet> *particles = nullptr);
    // The particle set n draws (SKA§34.1), or null.
    std::shared_ptr<const ParticleSet> drawnParticles(const LiveNode &n) const;
    // A particle item's world matrix and bounds (a WORLD-space set: identity, its world box).
    void placeParticles(DrawItem &item, const ParticleSet &set, const Mat4d &world) const;
    bool emitTextParts(const LiveNode &n, const QString &path, const Inherited &here, const OwnMask &ownMask);
    void imageQuadSurface(DrawItem &item) const;
    void linearImageAspect(const LiveGeometry &g, DrawItem &item);
    void unitImageAspect(const LiveGeometry &g, const DrawItem &item, TextureInfo &t);

    quint8 maskLayers() const; // the available layers (RK§1: 6 with shadows on)
    // B4f (PB4F): node worlds before look-at (tracking, projectors), the scene
    // clipper planes, the projectors; the billboard of a Look-At container.
    void prepareGlobalBuiltIns();
    void collectWorlds(const LiveNode &n, const Mat4d &parent);
    void applyWindowMask(const LiveNode &n, const SceneContainer::WindowMask &w, Inherited &here);
    const LiveNode *trackedNode(const LiveNode &n, quint32 origin, const QString &custom) const;
    std::optional<TrackedBox> screenBox(const BoundingBox &b, const LiveNode &t) const;
    Mat4d billboard(const SceneContainer::LookAt &la, const Mat4d &world);
    QHash<const LiveNode *, Mat4d> m_worlds;
    QHash<QString, const LiveNode *> m_byTree; // "1/2" → node
    std::array<std::optional<std::array<double, 4>>, 6> m_planes;
    struct ProjectorInfo {
        Mat4d viewProjection;
        quint32 layers = 0xFF;
        TextureInfo texture;
    };
    QList<ProjectorInfo> m_projectors;
    QList<DrawItem> m_glow; // the Glow halo splats, drawn after the transparent pass
    bool m_anyCaster = false, m_anyReceiver = false; // a Shadow Caster / Receiver built-in is active

    LiveScene &m_live;
    SceneDocument &m_doc;
    AssetLibrary *m_assets;
    EvalOptions m_opt;
    const QList<codec::AssetId> *m_refs; // the link list 2 of the node being visited (R2i)
    quint8 m_maskLayers = 0xFF;
    EvaluatedScene m_out;
    QList<DrawItem> m_transparent;
    int m_group = 0; // the draw group being filled (RG§2.1)
    void place(const DrawItem &item, bool transparentPass);
};

// The draw order (RG§2.1): in every container the sub-containers go from the
// farthest to the nearest, by the view depth of the centre of what they draw,
// unless the container has an active Z-Sort Priority: then they stay in tree
// order. Equal depths keep tree order. The depth is on a 1/1024 unit grid, so
// that rounding cannot reorder coplanar graphics. V4: opaque and transparent
// items stay in their own passes; V3: one sequence of both (RG§2 [U]). Returns
// whether the order changed.
bool sortDrawItems(EvaluatedScene &s)
{
    if (s.drawGroups.isEmpty())
        return false;
    struct Box {
        std::array<double, 3> min{0, 0, 0}, max{0, 0, 0};
        bool valid = false;
        void add(const Box &b)
        {
            if (!b.valid)
                return;
            for (int i = 0; i < 3; ++i) {
                min[i] = valid ? std::min(min[i], b.min[i]) : b.min[i];
                max[i] = valid ? std::max(max[i], b.max[i]) : b.max[i];
            }
            valid = true;
        }
    };
    const Mat4d view = s.camera.viewMatrix();
    const auto depth = [&](const Box &b) {
        const Vec3d c{(b.min[0] + b.max[0]) / 2, (b.min[1] + b.max[1]) / 2, (b.min[2] + b.max[2]) / 2};
        return std::llround(view.mapPoint(c).z * 1024.0); // towards the camera: larger
    };
    const int groups = int(s.drawGroups.size());
    QList<Box> own(groups), whole(groups);
    for (int g = groups - 1; g >= 0; --g) { // children first: they follow their parent
        const DrawGroup &group = s.drawGroups[g];
        for (const int i : group.items) {
            const DrawItem &item = s.items[i];
            if (!item.bounds.valid)
                continue;
            Box b;
            b.valid = true;
            for (int corner = 0; corner < 8; ++corner) {
                const Vec3d p = item.world.mapPoint({item.bounds.min[0] + (corner & 1 ? item.bounds.max[0] - item.bounds.min[0] : 0),
                                                     item.bounds.min[1] + (corner & 2 ? item.bounds.max[1] - item.bounds.min[1] : 0),
                                                     item.bounds.min[2] + (corner & 4 ? item.bounds.max[2] - item.bounds.min[2] : 0)});
                Box point;
                point.min = point.max = {p.x, p.y, p.z};
                point.valid = true;
                b.add(point);
            }
            own[g].add(b);
        }
        whole[g] = own[g];
        for (const int k : group.children)
            whole[g].add(whole[k]);
    }

    QList<int> flat;
    flat.reserve(s.items.size());
    const auto walk = [&](const auto &self, int g) -> void {
        const DrawGroup &group = s.drawGroups[g];
        struct Part {
            long long depth;
            int group; // -1: the container's own items
        };
        QVarLengthArray<Part, 16> parts;
        parts.append({own[g].valid ? depth(own[g]) : 0, -1});
        for (const int k : group.children)
            parts.append({whole[k].valid ? depth(whole[k]) : 0, k});
        if (!group.keepOrder)
            std::stable_sort(parts.begin(), parts.end(), [](const Part &a, const Part &b) { return a.depth < b.depth; });
        for (const Part &p : parts) {
            if (p.group < 0)
                flat += group.items;
            else
                self(self, p.group);
        }
    };
    walk(walk, 0);
    // V4 draws the unlit Phong items of the opaque pass before its PBR items (RG§2.2 [V]: coplanar
    // unlit Phong and PBR items — the Phong one is drawn first whatever the tree order). Only
    // these two kinds trade places, among the places they hold; every other item keeps its own.
    if (s.engine == RenderEngine::V4) {
        auto unlitPhong = [&](int i) { return s.items[i].material.kind == MaterialInfo::Phong && !s.items[i].material.lit; };
        QList<qsizetype> pairSlots;
        QList<int> order;
        for (qsizetype k = 0; k < flat.size(); ++k) {
            const int i = flat[k];
            if (i < s.opaqueCount && (unlitPhong(i) || s.items[i].material.kind == MaterialInfo::Pbr)) {
                pairSlots.append(k);
                order.append(i);
            }
        }
        std::stable_partition(order.begin(), order.end(), unlitPhong);
        for (qsizetype k = 0; k < pairSlots.size(); ++k)
            flat[pairSlots[k]] = order[k];
    }

    // The sorted items take the places the tree's items have, pass by pass:
    // the background before them and the Glow splats after them stay there.
    QList<int> places = flat;
    std::sort(places.begin(), places.end());
    if (s.engine == RenderEngine::V3) {
        for (const int i : std::as_const(flat))
            s.items[i].sharpPlace = -1; // one sequence: every item has its own place
    } else {
        // An opaque Sharp text's place among the opaque items (DrawItem::sharpPlace): after the
        // opaque items that come before it in draw order.
        const auto firstTransparent = std::lower_bound(places.cbegin(), places.cend(), s.opaqueCount);
        qsizetype before = 0; // opaque items so far
        for (const int i : std::as_const(flat)) {
            if (i < s.opaqueCount) {
                ++before;
            } else if (s.items[i].sharp && s.items[i].sharpOpaque) {
                const bool any = firstTransparent != places.cbegin();
                s.items[i].sharpPlace = !any ? -0.5 : before == 0 ? places[0] - 0.5 : places[before - 1] + 0.5;
            } else {
                s.items[i].sharpPlace = -1;
            }
        }
    }
    QList<int> from(s.items.size());
    std::iota(from.begin(), from.end(), 0);
    if (s.engine == RenderEngine::V3) {
        // V3: one draw sequence (RG§2 [U]): opaque and blended items interleave in the sorted
        // order, each with its own states — at equal depth the later item in the tree is drawn
        // later, whether it is opaque or not.
        for (qsizetype k = 0; k < flat.size(); ++k)
            from[places[k]] = flat[k];
    } else {
        const auto split = std::lower_bound(places.begin(), places.end(), s.opaqueCount);
        auto opaquePlace = places.begin();
        auto transparentPlace = split;
        for (const int i : flat)
            from[*(i < s.opaqueCount ? opaquePlace++ : transparentPlace++)] = i;
    }
    bool changed = false;
    for (int i = 0; i < from.size() && !changed; ++i)
        changed = from[i] != i;
    if (!changed)
        return false;
    QList<DrawItem> sorted;
    sorted.reserve(s.items.size());
    QList<int> to(from.size());
    for (int i = 0; i < from.size(); ++i) {
        sorted.append(std::move(s.items[from[i]]));
        to[from[i]] = i;
    }
    s.items = std::move(sorted);
    for (DrawGroup &group : s.drawGroups)
        for (int &i : group.items)
            i = to[i];
    return true;
}

void indexItems(EvaluatedScene &s)
{
    s.itemOf.clear();
    s.textPartsOf.clear();
    for (int i = 0; i < int(s.items.size()); ++i) {
        if (s.items[i].textPart > 0 && s.items[i].owner)
            s.textPartsOf[s.items[i].owner].append(i); // a text drawn in parts (TE§2.3, §3.3)
        else
            s.itemOf.insert(s.items[i].owner, i);
    }
}

std::optional<MaterialInfo> Evaluator::classicMaterial(const codec::SceneMaterial &m) const
{
    MaterialInfo i;
    i.kind = MaterialInfo::Classic;
    if (m.ambient.present())
        i.ambient = color(m.ambient.value);
    if (m.diffuse.present())
        i.diffuse = color(m.diffuse.value);
    if (m.specular.present())
        i.specular = color(m.specular.value);
    if (m.emission.present())
        i.emission = color(m.emission.value);
    if (m.shininess.present())
        i.shininess = m.shininess.value; // the stored value is the exponent (RM§1)
    if (m.alpha.present())
        i.alpha = m.alpha.value;
    if (m.lit.present())
        i.lit = m.lit.value != 0;
    if (m.color.present())
        i.unlit = color(m.color.value);
    return i;
}

QImage Evaluator::imageForRef(quint32 index)
{
    if (index >= quint32(m_refs->size())) {
        warn(QStringLiteral("image reference %1 outside link list 2").arg(index));
        return {};
    }
    const codec::AssetId id = (*m_refs)[index];
    QImage img = m_live.registeredImage(id); // a host's / test's image by reference (LiveScene::registerImage)
    if (img.isNull() && m_assets)
        img = m_assets->image(id);
    if (img.isNull())
        warn(QStringLiteral("image %1 not found").arg(id.toEngineString()));
    return img;
}

namespace {

// The stored picture of a procedural dynamic texture as an image (DT§5 item 3), kept per thread
// by content (the same bytes are drawn every frame).
QImage dynamicPicture(const codec::SceneTexture &t)
{
    codec::ImagePicture p;
    p.width = t.dynamicWidth;
    p.height = t.dynamicHeight;
    p.glFormat = t.dynamicFormat;
    p.pixels = t.dynamicPixels;
    if (!p.isValid() || p.isFloat())
        return {};
    thread_local QHash<quint64, QImage> cache;
    const quint64 key = (quint64(qHash(p.pixels)) << 32) ^ (quint64(p.width) << 20) ^ (quint64(p.height) << 4) ^ p.glFormat;
    if (auto it = cache.constFind(key); it != cache.cend())
        return *it;
    QImage img = codec::pictureToImage(p);
    const quint32 f = codec::textureFormat(img);
    img = img.convertToFormat(QImage::Format_RGBA8888);
    if (f)
        img.setText(QStringLiteral("obc.gl"), QString::number(f, 16));
    if (cache.size() > 32)
        cache.clear();
    cache.insert(key, img);
    return img;
}

} // namespace

std::optional<TextureInfo> Evaluator::classicTexture(const codec::SceneTexture &t)
{
    if (!t.hasImage())
        return std::nullopt;
    TextureInfo x;
    if (t.dynamicKind != 0 && !t.imageRef.present() && t.liveChannel <= 0) {
        // A dynamic texture (dynamic-texture.md DT§3, §5): a sub-scene source is not applied in
        // an off-air render (the material alone); a procedural one draws its stored pixel bytes.
        if (t.dynamicKind != 2)
            return std::nullopt;
        x.image = dynamicPicture(t);
        if (x.image.isNull())
            return std::nullopt;
        x.hasAlpha = m_live.imageHasAlpha(x.image);
        const QString gl = x.image.text(QStringLiteral("obc.gl"));
        x.format = gl == QLatin1String("1906") ? 1 : (gl == QLatin1String("1909") || gl == QLatin1String("190a")) ? 2 : 0;
    } else if (!t.imageRef.present()) {
        // A Live channel as the image (LI§4.1, §4.4).
        liveTexture(t.liveChannel, x);
        x.media = true;
    } else {
        x.image = imageForRef(t.imageRef.value);
        if (x.image.isNull())
            return std::nullopt;
        x.hasAlpha = m_live.imageHasAlpha(x.image);
        // RT§2.5.1: the stored format (codec::textureFormat, the image's text "obc.gl").
        const QString gl = x.image.text(QStringLiteral("obc.gl"));
        x.format = gl == QLatin1String("1906") ? 1 : (gl == QLatin1String("1909") || gl == QLatin1String("190a")) ? 2 : 0;
    }
    // RT§2.6: 1 LINEAR, 2 VERTEX, 3 SPHERE, 4 SPHERIC, 5 CYLINDRIC, 6 CUBE; another value as LINEAR [I].
    const quint32 mapping = t.mapping.present() ? t.mapping.value : 1;
    x.linearMapping = mapping != TextureInfo::MapVertex && (mapping < TextureInfo::MapSphere || mapping > TextureInfo::MapCube);
    x.generated = mapping >= TextureInfo::MapSphere && mapping <= TextureInfo::MapCube ? int(mapping) : 0;
    if (x.generated)
        x.linearMapping = false;
    if (x.generated == TextureInfo::MapCube)
        approximate(QStringLiteral("classic CUBE mapping: the OpenGL cube-face rule with t flipped, the law is not settled (RD-D1)"));
    else if (mapping < 1 || mapping > 6)
        approximate(QStringLiteral("classic texture mapping %1 drawn as LINEAR").arg(mapping));
    // RT§2.5: all seven environments; INTERPOLATE with its factor and source unit (MTX§5), with
    // the default factor 0 equal to REPLACE.
    x.environment = t.environment.present() ? t.environment.value : TextureInfo::Modulate;
    x.unit = t.unit.present() ? int(std::min<quint32>(t.unit.value, 3)) : 0;
    x.inheritable = t.inheritable.present() && t.inheritable.value != 0;
    x.blendFactor = t.blendFactor.present() ? std::clamp(double(t.blendFactor.value), 0.0, 1.0) : 0;
    x.sourceUnit = t.sourceUnit.present() && qint32(t.sourceUnit.value) >= 0 && qint32(t.sourceUnit.value) <= 3 ? int(t.sourceUnit.value) : -1;
    if (x.environment != TextureInfo::Modulate && x.environment != TextureInfo::Decal && x.environment != TextureInfo::Blend
        && x.environment != TextureInfo::Add && x.environment != TextureInfo::AddSigned && x.environment != TextureInfo::Replace
        && x.environment != TextureInfo::Interpolate) {
        approximate(QStringLiteral("texture environment 0x%1 drawn as MODULATE").arg(x.environment, 0, 16));
        x.environment = TextureInfo::Modulate;
    }
    x.clampU = x.clampV = t.wrap.present() && t.wrap.value == 0x2900;
    const quint32 quality = t.quality.present() ? t.quality.value : 3;
    x.filter = quality == 1 ? TextureInfo::Nearest : (quality == 2 ? TextureInfo::Linear : TextureInfo::Mipmap);
    x.mipmaps = x.filter == TextureInfo::Mipmap;
    // BLEND is Cf·(1 − Ct) whatever TEXTURE*CONSTANT_COLOR holds (RT§2.5 [V]).
    x.constant = Color4{0, 0, 0, 0};
    if (x.linearMapping) {
        // RT§2.2: p' = Rz(rot_z)·(p − 10·position); st = p'/(100·scaling) + 0.5.
        const double sx = t.scale.present() ? t.scale.value[0] : 1, sy = t.scale.present() ? t.scale.value[1] : 1;
        const double px = t.position.present() ? t.position.value[0] : 0, py = t.position.present() ? t.position.value[1] : 0;
        const double rz = t.rotation.present() ? t.rotation.value[2] : 0;
        Affine a = affineMul(affineTranslate(0.5, 0.5),
                             affineMul(affineScale(1.0 / (100.0 * sx), 1.0 / (100.0 * sy)),
                                       affineMul(affineRotate(radians(rz)), affineTranslate(-10 * px, -10 * py))));
        x.affine = toRows(a);
    }
    if (!x.linearMapping) {
        // VERTEX and the generated mappings (user request 2026-12-25): the same position /
        // scaling / rotation in texture space, about the tile's centre, with LINEAR's units
        // (position 10 = one tile, as 10·position over a 100-unit tile there):
        // st' = Rz(rot_z)·(st − 0.5 − position/10)/scaling + 0.5 [I: not measured].
        const double sx = t.scale.present() && t.scale.value[0] != 0 ? t.scale.value[0] : 1, sy = t.scale.present() && t.scale.value[1] != 0 ? t.scale.value[1] : 1;
        const double px = t.position.present() ? t.position.value[0] : 0, py = t.position.present() ? t.position.value[1] : 0;
        const double rz = t.rotation.present() ? t.rotation.value[2] : 0;
        x.uvTransform = toRows(affineMul(affineTranslate(0.5, 0.5),
                                         affineMul(affineScale(1.0 / sx, 1.0 / sy),
                                                   affineMul(affineRotate(radians(rz)), affineTranslate(-0.5 - px / 10.0, -0.5 - py / 10.0)))));
        x.affine = x.uvTransform; // VERTEX; the generated ones are composed in linearImageAspect / unitImageAspect
        if (x.generated == TextureInfo::MapCube
            && ((t.scale.present() && (t.scale.value[0] != 1 || t.scale.value[1] != 1))
                || (t.position.present() && (t.position.value[0] != 0 || t.position.value[1] != 0))
                || (t.rotation.present() && t.rotation.value[2] != 0)))
            approximate(QStringLiteral("classic texture position / scaling / rotation with CUBE mapping ignored (looked up by the reflection)"));
    }
    if (t.rotation.present() && (t.rotation.value[0] != 0 || t.rotation.value[1] != 0))
        approximate(QStringLiteral("classic texture rotation about x/y ignored"));
    if (t.center.present() && (t.center.value[0] != 0 || t.center.value[1] != 0))
        approximate(QStringLiteral("classic texture centre ignored (R-T1)"));
    return x;
}

void Evaluator::v4Material(const codec::SceneV4Material &m, MaterialInfo *mat, std::optional<TextureInfo> *tex, V4Maps *maps)
{
    V4MaterialSources src;
    src.image = [this](quint32 ref) { return imageForRef(ref); };
    src.live = [this](int channel, TextureInfo &x) { liveTexture(channel, x); };
    src.hasAlpha = [this](const QImage &image) { return m_live.imageHasAlpha(image); };
    src.approximate = [this](const QString &reason) { approximate(reason); };
    if (m_out.engine == RenderEngine::V4)
        src.environment = [this](quint32 ref) { return materialEnvironment(ref); };
    evaluateV4Material(m, src, mat, tex, maps);
}

namespace {

// A PBR material with REFRACTIVE_INDEX > 0 in the tree (R4H§3: its
// transmission sees the environment whatever ENVIRONMENT_MAP*INTENSITY).
bool anyRefractive(const QList<codec::SceneContainer> &list)
{
    for (const codec::SceneContainer &c : list) {
        if (c.v4Material && c.v4Material->refractiveIndex.present() && c.v4Material->refractiveIndex.value > 0)
            return true;
        if (anyRefractive(c.children))
            return true;
    }
    return false;
}

} // namespace

// The scene's environment (R4E§1): its image when one is set (USE_DEFAULT is
// then ignored), else the built-in default when USE_DEFAULT, else none. An
// intensity of 0 needs none, unless a refractive material sees it (R4H§3,
// glass_noenv) or it is drawn as the background (ENVIRONMENT_MAP*RENDER: the
// background is then black, but opaque). Without EvalOptions::waitForEnvironment an environment still
// being prepared is null for now; update() picks it up.
std::shared_ptr<const PrefilteredEnvironment> Evaluator::environment()
{
    if (m_out.v4.environmentIntensity <= 0 && !m_out.v4.environmentRender && !anyRefractive(m_doc.containers))
        return nullptr;
    const codec::Field<quint32> &ref = m_doc.globals.environmentMapRef;
    if (ref.present()) {
        if (ref.value < quint32(m_doc.references.size()) && m_assets) {
            QString e;
            if (auto env = environmentForImage(*m_assets, m_doc.references[ref.value], m_opt.waitForEnvironment, &e))
                return env;
            if (!e.isEmpty())
                warn(e);
            else
                m_out.environmentPending = true;
        } else {
            warn(QStringLiteral("environment image reference %1 not resolvable").arg(ref.value));
        }
        return nullptr;
    }
    if (!m_out.v4.environmentUseDefault)
        return nullptr;
    auto env = defaultEnvironment(m_opt.waitForEnvironment);
    m_out.environmentPending = !env;
    return env;
}

// The environment of a PBR material's ENVIRONMENT slot (R4M§2.1): the image
// prepared as the scene's is (R4E§4). Null when it cannot be read, and while
// it is being prepared without EvalOptions::waitForEnvironment: the scene's
// environment lights the material until update() sees it ready.
std::shared_ptr<const PrefilteredEnvironment> Evaluator::materialEnvironment(quint32 index)
{
    if (index >= quint32(m_refs->size()) || !m_assets) {
        warn(QStringLiteral("environment image reference %1 of a material not resolvable").arg(index));
        return nullptr;
    }
    const codec::AssetId &id = (*m_refs)[index];
    QString e;
    auto env = environmentForImage(*m_assets, id, m_opt.waitForEnvironment, &e);
    if (env)
        return env;
    if (!e.isEmpty()) {
        warn(e);
    } else {
        m_out.environmentPending = true;
        if (!m_out.pendingMaterialEnvironments.contains(id))
            m_out.pendingMaterialEnvironments.append(id);
    }
    return nullptr;
}

// The light record of a container with a V4 light (R4L§1: world origin, −z).
V4LightInfo Evaluator::v4Light(const codec::SceneContainer &c, const Mat4d &world) const
{
    V4LightInfo l;
    l.position = world.mapPoint({0, 0, 0});
    l.direction = world.mapVector({0, 0, -1}).normalized();
    l.axisX = world.mapVector({1, 0, 0}).normalized();
    if (c.v4LightColor.present())
        l.color = color(c.v4LightColor.value);
    if (!c.v4Light)
        return l;
    const codec::SceneV4Light &v = *c.v4Light;
    switch (v.classId) {
    case codec::SceneV4Light::ClassPoint: l.type = V4LightInfo::Point; break;
    case codec::SceneV4Light::ClassSpot: l.type = V4LightInfo::Spot; break;
    case codec::SceneV4Light::ClassArea: l.type = V4LightInfo::Area; break;
    default: l.type = V4LightInfo::Directional; break;
    }
    const double intensity = v.intensity.present() ? v.intensity.value : 1;
    for (int i = 0; i < 3; ++i)
        l.color[size_t(i)] *= intensity;
    if (v.diffuseIntensity.present())
        l.diffuseIntensity = v.diffuseIntensity.value;
    if (v.specularIntensity.present())
        l.specularIntensity = v.specularIntensity.value;
    if (v.radius.present())
        l.radius = v.radius.value;
    // The container's scaling scales the cut-off radius: `lights_plane_pt_scale2`
    // (RADIUS 400, scale 2) equals `pt_d200_r1000`, not `pt_d200_r400`
    // (QUESTIONS.md, implementation notes R2a) [I: uniform scale measured].
    l.radius *= Vec3d{world.at(0, 0), world.at(1, 0), world.at(2, 0)}.length();
    if (v.innerConeAngle.present())
        l.innerCone = degrees(v.innerConeAngle.value);
    if (v.outerConeAngle.present())
        l.outerCone = degrees(v.outerConeAngle.value);
    l.ltc = v.ltcEnabled.present() && v.ltcEnabled.value != 0;
    // R4H§4.1: key 0x0E is SHADOW_ENABLED for the classes other than AreaLight.
    l.layer = v.layer.present() ? int(std::min<quint32>(v.layer.value, 31)) : 0;
    l.shadow = l.type != V4LightInfo::Area && v.shadowEnabled.present() && v.shadowEnabled.value != 0;
    if (l.type != V4LightInfo::Area && l.ltc)
        l.ltc = false;
    l.pureShadow = v.pureShadowLight.present() && v.pureShadowLight.value != 0;
    l.cascades = v.shadowCascades.present() ? std::clamp(int(v.shadowCascades.value), 1, 4) : 2;
    l.offsetFactor = v.polygonOffsetFactor.present() ? std::max(0.0, double(v.polygonOffsetFactor.value)) : 5;
    l.offsetUnits = v.polygonOffsetUnits.present() ? std::max(0.0, double(v.polygonOffsetUnits.value)) : 1;
    l.lambda = v.cascadesLambda.present() ? std::clamp(double(v.cascadesLambda.value), 0.0, 1.0) : 0.5;
    l.shadowMask = v.shadowLightMask.present() ? std::clamp(double(v.shadowLightMask.value), 0.0, 1.0) : 1;
    // The container's scaling sizes an area light (R4L§5): the world axes' lengths.
    l.scale = {Vec3d{world.at(0, 0), world.at(1, 0), world.at(2, 0)}.length(), Vec3d{world.at(0, 1), world.at(1, 1), world.at(2, 1)}.length(),
               Vec3d{world.at(0, 2), world.at(1, 2), world.at(2, 2)}.length()};
    return l;
}

void Evaluator::imageQuadSurface(DrawItem &item) const
{
    if (m_out.engine == RenderEngine::V4) {
        // RP§13: V4 scenes draw the quad but not the classic texture; without
        // a material the quad comes out opaque black (imgq_v4_quads). With a
        // classic material only the texture is dropped [I].
        item.texture.reset();
        if (item.material.kind == MaterialInfo::White) {
            item.material.kind = MaterialInfo::Classic;
            item.material.lit = false;
            item.material.ambient = item.material.diffuse = Color4{0, 0, 0, 1};
        }
        return;
    }
}

// RT§2.2, R-T4 [V 2026-12-16, classic scenes]: the LINEAR tile of a w × h image is 100 × 100·h/w
// object units (64 × 48 → 100 × 75, 32 × 16 → 100 × 50, PB4G§2.1.1) and TEXTURE*POSITION moves
// it by 10 units per unit on both axes: v = p'.y / (100·scaling_y·h/w) + 0.5. The texture's own
// transform is built with a 100-unit period (classicTexture, applyTextureOverride); the image's
// height enters here, where the picture the item really draws is known. On the image quad
// (RP§13) this is the image exactly once.
// Not measured, left as they were: a media channel as the image on a geometry (its tile stays
// 100 × 100; on the image quad the picture once, LI§4.4 [I]).
namespace {

// The mesh as a triangle list whose texture coordinates are the SPHERIC (or CYLINDRIC, t over
// the box height h) mapping of each vertex, the seam taken per triangle (RT§2.6).
std::shared_ptr<const Mesh> sphericMesh(const Mesh &in, bool cylindric, double h)
{
    auto out = std::make_shared<Mesh>();
    out->vertexColors = in.vertexColors;
    out->vertexAlpha = in.vertexAlpha;
    out->vertexTint = in.vertexTint;
    out->vertexFlat = in.vertexFlat;
    out->vertexMaterial = in.vertexMaterial;
    out->layoutKnown = in.layoutKnown;
    out->note = in.note;
    const bool tangents = in.tangents.size() == in.vertices.size();
    auto st = [&](const MeshVertex &v) {
        const double s = std::atan2(double(v.px), double(v.pz)) / (2 * M_PI) + 0.5;
        const double len = std::sqrt(double(v.px) * v.px + double(v.py) * v.py + double(v.pz) * v.pz);
        const double t = cylindric ? (h > 0 ? v.py / h + 0.5 : 0.5) : (len > 0 ? std::asin(std::clamp(v.py / len, -1.0, 1.0)) / M_PI + 0.5 : 0.5);
        return std::array<double, 2>{s, t};
    };
    auto triangle = [&](int a, int b, int c) {
        const int idx[3] = {a, b, c};
        std::array<double, 2> uv[3];
        double lo = 2, hi = -1;
        for (int k = 0; k < 3; ++k) {
            uv[k] = st(in.vertices[idx[k]]);
            lo = std::min(lo, uv[k][0]);
            hi = std::max(hi, uv[k][0]);
        }
        const bool wrap = hi - lo >= 0.5;
        for (int k = 0; k < 3; ++k) {
            MeshVertex v = in.vertices[idx[k]];
            v.u = float(wrap && uv[k][0] < 0.5 ? uv[k][0] + 1 : uv[k][0]);
            v.v = float(uv[k][1]);
            out->vertices.append(v);
            if (tangents)
                out->tangents.append(in.tangents[idx[k]]);
        }
    };
    const int n = int(in.vertices.size());
    for (const MeshPrimitive &p : in.primitives) {
        if (p.first < 0 || p.first + p.count > n)
            return {};
        if (p.type == MeshPrimitive::Triangles) {
            for (int i = 0; i + 2 < p.count; i += 3)
                triangle(p.first + i, p.first + i + 1, p.first + i + 2);
        } else if (p.type == MeshPrimitive::TriangleStrip) {
            for (int i = 0; i + 2 < p.count; ++i)
                i % 2 ? triangle(p.first + i + 1, p.first + i, p.first + i + 2) : triangle(p.first + i, p.first + i + 1, p.first + i + 2);
        } else {
            for (int i = 1; i + 1 < p.count; ++i)
                triangle(p.first, p.first + i, p.first + i + 1);
        }
    }
    out->primitives.append(MeshPrimitive{MeshPrimitive::Triangles, 0, int(out->vertices.size())});
    return out;
}

} // namespace

void Evaluator::linearImageAspect(const LiveGeometry &g, DrawItem &item)
{
    if (item.texture && item.texture->generated && !item.texture->v4 && !item.texture->stream) {
        // RT§2.6: SPHERE scales t by the image's w/h (about 0); CYLINDRIC's t is p.y over the
        // height of the geometry's box. The others take (s, t) as generated.
        TextureInfo &t = *item.texture;
        t.affine = {1, 0, 0, 0, 1, 0};
        if (t.generated == TextureInfo::MapSphere) {
            const QSize size = g.source == LiveGeometry::ImageQuad && !g.imageSize.isEmpty() ? g.imageSize : (t.media ? QSize() : t.image.size());
            if (!size.isEmpty())
                t.affine[4] = double(size.width()) / size.height();
        } else if (t.generated == TextureInfo::MapSpheric || t.generated == TextureInfo::MapCylindric) {
            double lo = 0, hi = 0;
            bool any = false;
            if (item.mesh)
                for (const MeshVertex &v : item.mesh->vertices) {
                    lo = any ? std::min(lo, double(v.py)) : v.py;
                    hi = any ? std::max(hi, double(v.py)) : v.py;
                    any = true;
                }
            const double h = hi - lo;
            if (t.generated == TextureInfo::MapCylindric) {
                t.affine[4] = h > 0 ? 1.0 / h : 0;
                t.affine[5] = 0.5;
            }
            // Object-type mappings with a seam: generated here per triangle, so that a triangle
            // whose s values span half a turn or more takes the short way across the seam (the
            // flat Rectangle on z = 0: s = −x/600 mod 1, RT§2.6 [V]; the Sphere's front has no
            // seam). A skinned mesh keeps the shader's per-vertex values [I].
            if (item.mesh && item.mesh->skinBones.isEmpty())
                if (auto m = sphericMesh(*item.mesh, t.generated == TextureInfo::MapCylindric, h)) {
                    item.mesh = m;
                    t.generated = 0;
                    t.affine = {1, 0, 0, 0, 1, 0};
                }
        }
        t.affine = afterRows(t.uvTransform, t.affine);
        return;
    }
    if (m_out.engine != RenderEngine::V3 || !item.texture || !item.texture->linearMapping || item.texture->v4 || item.texture->stream)
        return;
    TextureInfo &t = *item.texture;
    const QSize size = g.source == LiveGeometry::ImageQuad && !g.imageSize.isEmpty() ? g.imageSize : (t.media ? QSize() : t.image.size());
    if (size.isEmpty() || size.width() == size.height())
        return;
    const double k = double(size.width()) / size.height();
    if (t.affine[3] != 0)
        approximate(QStringLiteral("classic texture rotation with a non-square image: the tile is rotated as a whole (R-T4)"));
    t.affine[3] *= k;
    t.affine[4] *= k;
    t.affine[5] = 0.5 + (t.affine[5] - 0.5) * k;
}

// A further texture unit (MTX§4): its own mapping on the drawing's geometry, the image's
// aspect as for the lowest unit (linearImageAspect); the generated mappings per vertex in the
// shader (SPHERIC / CYLINDRIC without the seam of linearImageAspect) [I, MTX-Q1].
void Evaluator::unitImageAspect(const LiveGeometry &g, const DrawItem &item, TextureInfo &t)
{
    if (t.generated) {
        approximate(QStringLiteral("generated classic mapping on texture unit %1: not measured").arg(t.unit + 1));
        t.affine = {1, 0, 0, 0, 1, 0};
        if (t.generated == TextureInfo::MapSphere && !t.media && !t.image.isNull() && t.image.height() > 0)
            t.affine[4] = double(t.image.width()) / t.image.height();
        else if (t.generated == TextureInfo::MapCylindric && item.mesh && !item.mesh->vertices.isEmpty()) {
            double lo = item.mesh->vertices.first().py, hi = lo;
            for (const MeshVertex &v : item.mesh->vertices) {
                lo = std::min(lo, double(v.py));
                hi = std::max(hi, double(v.py));
            }
            t.affine[4] = hi > lo ? 1.0 / (hi - lo) : 0;
            t.affine[5] = 0.5;
        }
        t.affine = afterRows(t.uvTransform, t.affine);
        return; // CUBE: the lookup by the reflection is the lowest unit's only (the corner texel here)
    }
    if (!t.linearMapping || t.media)
        return;
    const QSize size = g.source == LiveGeometry::ImageQuad && !g.imageSize.isEmpty() ? g.imageSize : t.image.size();
    if (size.isEmpty() || size.width() == size.height())
        return;
    const double k = double(size.width()) / size.height();
    t.affine[3] *= k;
    t.affine[4] *= k;
    t.affine[5] = 0.5 + (t.affine[5] - 0.5) * k;
}

std::shared_ptr<const Mesh> Evaluator::geometry(const LiveNode &n, const QString &path, std::optional<TextureInfo> *ownTexture)
{
    const LiveGeometry &g = n.geometry;
    switch (g.source) {
    case LiveGeometry::Asset: {
        const quint32 i = g.assetRef;
        const QList<codec::AssetId> &refs = m_live.referencesOf(n);
        if (i >= quint32(refs.size()) || !m_assets) {
            warn(QStringLiteral("%1: geometry asset not available").arg(path));
            return {};
        }
        auto mesh = m_live.drawMesh(n, nullptr);
        if (!mesh)
            warn(QStringLiteral("%1: geometry asset %2 not found").arg(path, refs[i].toEngineString()));
        return mesh;
    }
    case LiveGeometry::Custom: {
        auto mesh = m_live.drawMesh(n, nullptr);
        if (!mesh)
            warn(QStringLiteral("%1: geometry kind %2 without a mesh").arg(path).arg(g.storedKind));
        return mesh;
    }
    case LiveGeometry::PluginGeometry: {
        auto mesh = m_live.drawMesh(n, nullptr);
        if (!mesh) {
            warn(QStringLiteral("%1: plugin %2 not implemented").arg(path, g.plugin));
            approximate(QStringLiteral("plugin %1 not drawn").arg(g.plugin));
            return {};
        }
        if (!mesh->note.isEmpty())
            approximate(mesh->note);
        return mesh;
    }
    case LiveGeometry::ImageQuad:
        return m_live.drawMesh(n, nullptr);
    case LiveGeometry::BuiltInRect: // the built-in RECT ("Rect"): a 100 × 100 quad from the origin (geo_rectb_default_t) [I]
        approximate(QStringLiteral("built-in RECT drawn as a 100 × 100 quad"));
        return m_live.drawMesh(n, nullptr);
    case LiveGeometry::BuiltInQuad: // the built-in QUAD ("Quad", bounding box 0 … 1): nothing visible in the frames
    case LiveGeometry::None:
        return {};
    case LiveGeometry::ClassicText:
    case LiveGeometry::V4Text: {
        // Laid out and tessellated once per text (LiveScene caches it).
        const auto t = m_live.textGeometry(n);
        if (!t)
            return {};
        // A V4 text is shaped and drawn by TV§5 and §7; it is approximate only with a stand-in
        // font or a character its face lacks (TV§4.4), without the shaper (TV§5.1), and with
        // variable-font coordinates, which OBC does not draw (TV§8).
        if (t->approximate || (g.source == LiveGeometry::V4Text && !t->mesh.note.isEmpty()))
            approximate(t->mesh.note);
        if (g.source == LiveGeometry::V4Text && g.v4UndrawnEffects)
            approximate(QStringLiteral("V4 text with variable-font coordinates: drawn without them"));
        if (g.source == LiveGeometry::V4Text && !g.charFx.isEmpty())
            approximate(QStringLiteral("TFx per-character effects in V4 text: the V3 model"));
        // TV§7.1 "Draw as Texture": the picture of the text on one rectangle, for every pass.
        if (const LiveScene::OffscreenText *off = ownTexture ? m_live.offscreenText(n) : nullptr) {
            TextureInfo tex;
            tex.image = off->image;
            tex.hasAlpha = true;
            tex.v4 = true;
            tex.linearMapping = false;
            tex.clampU = tex.clampV = true;
            tex.filter = TextureInfo::Mipmap;
            tex.mipmaps = true;
            *ownTexture = tex;
            approximate(QStringLiteral("V4 text drawn as a texture: the level of detail and the blur follow OBC's own rule"));
            return off->mesh;
        }
        if (g.source == LiveGeometry::V4Text && g.v4Method == 0 && g.v4TexGen == 1)
            approximate(QStringLiteral("V4 text with Cubic texture coordinates: mapped by OBC's own rule"));
        return m_live.textMesh(n);
    }
    case LiveGeometry::Other:
        approximate(QStringLiteral("geometry kind %1 not drawn").arg(g.storedKind));
        warn(QStringLiteral("%1: geometry kind %2 not drawn").arg(path).arg(g.storedKind));
        return {};
    }
    return {};
}

quint64 nodeState(const LiveNode &n)
{
    const LiveGeometry &g = n.geometry;
    // Texts are laid out per revision; plugin meshes may change per frame.
    const quint64 text = g.isText() ? g.revision : 0;
    const quint64 state = (n.active ? 1ull : 0) | (n.alphaOn ? 2ull : 0) | (g.on ? 4ull : 0) | (quint64(g.source) << 3) | (quint64(g.generation) << 8)
                        | (text << 24) | (n.source->priority ? 1ull << 63 : 0);
    return state ^ (n.animRevision * 0xC2B2AE3D27D4EB4Full);
}

void Evaluator::applyMaterial(const LiveNode &n, const SceneContainer &c, Inherited &here)
{
    // Each pipeline draws only its own materials (ML§5a, user decision 2026-12-17): a V3 scene
    // ignores V4 material definitions, a V4 scene ignores classic materials and classic textures,
    // as if the container had none (the parent's material is inherited instead) — inside merged
    // and referenced geometry too (ML§5a.1 [V]).
    const bool v4 = m_out.engine == RenderEngine::V4;
    const bool classicOk = !v4, v4Ok = v4;
    if (c.material && classicOk) {
        here.material = classicMaterial(*c.material);
        here.v4Texture.reset();
        here.v4Maps = V4Maps{};
    } else if (c.v4Material && v4Ok) {
        MaterialInfo m;
        std::optional<TextureInfo> t;
        V4Maps maps;
        v4Material(n.animV4Material ? *n.animV4Material : *c.v4Material, &m, &t, &maps);
        here.material = m;
        here.v4Texture = t;
        here.v4Maps = maps;
    } else if (c.v4MaterialRef.present() && v4Ok) {
        // A MATERIAL_DEFINITION asset by reference (S§6.2): its texture slots
        // index the asset's own link list.
        const quint32 i = c.v4MaterialRef.value;
        std::shared_ptr<const MaterialDefinitionAsset> md;
        if (i < quint32(m_refs->size()) && m_assets)
            md = m_assets->materialDefinition((*m_refs)[i]);
        if (!md) {
            warn(i < quint32(m_refs->size()) ? QStringLiteral("material definition %1 not found").arg((*m_refs)[i].toEngineString())
                                             : QStringLiteral("material definition reference %1 outside link list 2").arg(i));
        } else {
            MaterialInfo m;
            std::optional<TextureInfo> t;
            V4Maps maps;
            const QList<codec::AssetId> *outer = m_refs;
            m_refs = &md->references;
            v4Material(md->material, &m, &t, &maps);
            m_refs = outer;
            here.material = m;
            here.v4Texture = t;
            here.v4Maps = maps;
        }
    }
    if (c.texture && classicOk && (!c.textureActive.present() || c.textureActive.value != 0))
        if (auto t = classicTexture(n.animTexture ? *n.animTexture : *c.texture))
            here.texture = t;
}

void Evaluator::textureStack(Inherited &here)
{
    std::array<std::optional<TextureInfo>, 4> stack = here.inheritedUnits;
    if (here.texture) {
        const int u = std::clamp(here.texture->unit, 0, 3);
        stack[size_t(u)] = here.texture;
        if (here.texture->inheritable)
            here.inheritedUnits[size_t(u)] = here.texture;
    }
    here.texture.reset();
    here.textureUnits.clear();
    for (std::optional<TextureInfo> &t : stack) {
        if (!t)
            continue;
        if (!here.texture)
            here.texture = std::move(t);
        else
            here.textureUnits.append(std::move(*t));
    }
}

void Evaluator::applyTextureOverride(const LiveNode &n, Inherited &here)
{
    const TextureOverride &o = *n.texture;
    if (o.removed) {
        here.texture.reset();
        return;
    }
    const bool own = n.source && n.source->texture && n.source->texture->imageRef.present();
    if (o.hasImage) {
        if (!here.texture || !own) {
            // A texture the plugin creates: the classic defaults (LINEAR, scaling 1, MIPMAP, REPEAT).
            TextureInfo x;
            Affine a = affineMul(affineTranslate(0.5, 0.5), affineScale(1.0 / 100.0, 1.0 / 100.0));
            x.affine = toRows(a);
            x.constant = Color4{0, 0, 0, 0};
            here.texture = x;
        }
        here.texture->image = o.image;
        here.texture->hasAlpha = m_live.imageHasAlpha(o.image);
        here.texture->media = true; // a plugin's own picture (MoViz, Noise, LightBlur): the tile not measured
    } else if (o.imageOf && here.texture && own) {
        if (const LiveNode *src = m_live.nodeOf(o.imageOf)) {
            const QImage img = m_live.textureImage(*src);
            if (!img.isNull()) {
                here.texture->image = img;
                here.texture->hasAlpha = m_live.imageHasAlpha(img);
                here.texture->media = false;
            }
        }
    }
    if (!here.texture)
        return;
    TextureInfo &x = *here.texture;
    if (o.quality) {
        x.filter = *o.quality == 1 ? TextureInfo::Nearest : (*o.quality == 2 ? TextureInfo::Linear : TextureInfo::Mipmap);
        x.mipmaps = x.filter == TextureInfo::Mipmap;
    }
    if (o.mapping && *o.mapping == 2) {
        // VERTEX: st = (uv − 0.5 − position) / scaling + 0.5 (PB4H§5) [I for the position].
        const double sx = o.scaling[0] != 0 ? o.scaling[0] : 1, sy = o.scaling[1] != 0 ? o.scaling[1] : 1;
        x.linearMapping = false;
        x.affine = toRows(affineMul(affineTranslate(0.5, 0.5), affineMul(affineScale(1 / sx, 1 / sy), affineTranslate(-0.5 - o.position[0], -0.5 - o.position[1]))));
    } else if (o.mapping) {
        const double sx = o.scaling[0] != 0 ? o.scaling[0] : 1, sy = o.scaling[1] != 0 ? o.scaling[1] : 1;
        x.linearMapping = true;
        x.affine = toRows(affineMul(affineTranslate(0.5, 0.5), affineMul(affineScale(1.0 / (100.0 * sx), 1.0 / (100.0 * sy)),
                                                                         affineTranslate(-10 * o.position[0], -10 * o.position[1]))));
    }
    if (o.component && *o.component != 2 && !x.image.isNull()) {
        // TexComponent (PB4H§4): Alpha → rgb = the constant grey, Color → alpha = the constant alpha.
        const QImage src = x.image;
        const int mode = *o.component;
        const int grey = int(std::lround(o.grey * 255)), alpha = int(std::lround(o.alpha * 255));
        const quint64 key = src.cacheKey() * 31 + quint64(mode) * 1000003 + quint64(grey) * 257 + quint64(alpha);
        x.image = m_live.derivedImage(key, [&] {
            QImage d = src.convertToFormat(QImage::Format_RGBA8888);
            for (int y = 0; y < d.height(); ++y) {
                uchar *l = d.scanLine(y);
                for (int i = 0; i < d.width(); ++i) {
                    if (mode == 0)
                        l[4 * i] = l[4 * i + 1] = l[4 * i + 2] = uchar(grey);
                    else
                        l[4 * i + 3] = uchar(alpha);
                }
            }
            return d;
        });
        x.hasAlpha = m_live.imageHasAlpha(x.image);
    }
    if (o.border && !x.image.isNull()) {
        // Clamp to border (PB4H§5): a one-texel frame of the border colour around the image,
        // sampled clamp-to-edge; the texture coordinates map [0, 1] onto the inner texels [I].
        const QImage src = x.image;
        const std::array<float, 4> b = *o.border;
        const quint32 packed = quint32(std::lround(b[0] * 255)) | quint32(std::lround(b[1] * 255)) << 8 | quint32(std::lround(b[2] * 255)) << 16
                             | quint32(std::lround(b[3] * 255)) << 24;
        const quint64 key = src.cacheKey() * 131 + packed + 0x9E3779B97F4A7C15ull;
        x.image = m_live.derivedImage(key, [&] {
            const QImage s4 = src.convertToFormat(QImage::Format_RGBA8888);
            QImage d(s4.width() + 2, s4.height() + 2, QImage::Format_RGBA8888);
            d.fill(QColor::fromRgbF(b[0], b[1], b[2], b[3]));
            for (int y = 0; y < s4.height(); ++y)
                std::memcpy(d.scanLine(y + 1) + 4, s4.constScanLine(y), size_t(s4.width()) * 4);
            return d;
        });
        const double w = x.image.width(), h = x.image.height();
        const Affine inner = affineMul(affineTranslate(1.0 / w, 1.0 / h), affineScale((w - 2) / w, (h - 2) / h));
        const std::array<double, 6> &r = x.affine;
        const Affine cur{r[0], r[1], r[2], r[3], r[4], r[5], 0, 0, 1};
        x.affine = toRows(affineMul(inner, cur));
        x.clampU = x.clampV = true;
        x.hasAlpha = x.hasAlpha || b[3] < 1;
        x.mipmaps = false;
        if (x.filter == TextureInfo::Mipmap)
            x.filter = TextureInfo::Linear;
    }
}

void Evaluator::emitBackground()
{
    const auto &bg = m_live.sceneBackground();
    if (!bg || bg->image.isNull())
        return;
    // A quad filling the view just before the far plane, drawn first (PB4H§10) [I: depth-tested,
    // not a separate pass; the camera shift is ignored].
    const CameraParams &cam = m_out.camera;
    const double d = cam.farPlane * 0.999;
    double hw, hh, ox = 0, oy = 0;
    if (cam.view == CameraParams::Orthogonal) {
        // Centred on the frustum, which need not be centred on the camera (RC§5).
        hw = (cam.frustum[1] - cam.frustum[0]) / 2;
        hh = (cam.frustum[3] - cam.frustum[2]) / 2;
        ox = (cam.frustum[1] + cam.frustum[0]) / 2;
        oy = (cam.frustum[3] + cam.frustum[2]) / 2;
    } else {
        hh = d * std::tan(radians(cam.fovy) / 2);
        hw = hh * cam.aspect;
    }
    auto mesh = std::make_shared<Mesh>();
    auto vtx = [&](double x, double y, float u, float v) {
        MeshVertex m;
        m.px = float(x);
        m.py = float(y);
        m.pz = float(-d);
        m.u = u;
        m.v = v;
        mesh->vertices.append(m);
    };
    vtx(ox - hw, oy - hh, 0, 0);
    vtx(ox + hw, oy - hh, 1, 0);
    vtx(ox - hw, oy + hh, 0, 1);
    vtx(ox + hw, oy + hh, 1, 1);
    mesh->primitives.append(MeshPrimitive{MeshPrimitive::TriangleStrip, 0, 4});
    DrawItem item;
    item.path = QStringLiteral("$background");
    item.owner = &bg->reference;
    item.world = cam.cameraToWorld();
    item.mesh = mesh;
    item.material.kind = MaterialInfo::Classic;
    item.material.lit = false;
    item.material.ambient = item.material.diffuse = Color4{1, 1, 1, 1};
    item.material.emission = Color4{0, 0, 0, 1};
    TextureInfo t;
    t.image = bg->image;
    t.linearMapping = false;
    t.clampU = t.clampV = true;
    t.filter = TextureInfo::Linear;
    t.mipmaps = false;
    t.constant = Color4{0, 0, 0, 0};
    item.texture = t;
    item.castsShadow = false;
    m_out.items.append(item);
}

// Item indices of the transparent pass are ~index until run() joins the passes.
void Evaluator::place(const DrawItem &item, bool transparentPass)
{
    QList<DrawItem> &list = transparentPass ? m_transparent : m_out.items;
    const int i = int(list.size());
    list.append(item);
    m_out.drawGroups[m_group].items.append(transparentPass ? ~i : i);
}

// A classic text drawn from its glyph texture and / or with a drop shadow (TE§2, §3): one item
// per part, the shadow's first. False: the text is one item like any geometry.
bool Evaluator::emitTextParts(const LiveNode &n, const QString &path, const Inherited &here, const OwnMask &ownMask)
{
    // Classic text effects belong to the classic pipeline (TE scope): in a V4 scene a classic
    // text stays the one item of glyph triangles it was.
    if (n.geometry.source != LiveGeometry::ClassicText || m_out.engine != RenderEngine::V3)
        return false;
    const ClassicTextStyle &style = n.geometry.style;
    // The texture stage belongs to a texture of the container: texture text would lose it, so
    // such a text keeps its glyph triangles (TE-Q9: a container texture on texture text is open).
    const bool v4Material = here.material && (here.material->kind == MaterialInfo::Phong || here.material->kind == MaterialInfo::Pbr);
    const bool taken = v4Material ? here.v4Texture.has_value() : here.texture.has_value();
    const auto draw = m_live.textDraw(n, taken);
    if (!draw)
        return false;
    if (const QString note = m_live.textNote(n); !note.isEmpty())
        approximate(note);
    if (taken && style.type == ClassicTextStyle::Texture)
        approximate(QStringLiteral("texture text on a container with a texture drawn as geometry"));
    if (style.type == ClassicTextStyle::Path || style.type == ClassicTextStyle::Razor)
        approximate(QStringLiteral("Path / Razor text drawn as geometry"));
    // The shadow and the text as one item (TextDraw::merged) when the item's own state is the
    // text's alone and leaves the shadow's vertices as they are: no shader stage, Glow or
    // projection on the container, and no alpha or colour hook of the text's material that
    // would reach the shadow.
    bool merge = !draw->merged.isEmpty() && !here.shader && !here.glow && !here.projTarget && !ownMask.source;
    if (merge) {
        const TextPart &both = draw->merged.first();
        if (!both.colored && !(style.lit && !here.material)) {
            std::array<float, 4> hook{1, 1, 1, 1};
            if (here.material ? here.material->kind == MaterialInfo::Classic && here.material->alpha != 1.0 : m_live.adjustColor(n, hook))
                merge = false;
        }
    }
    const QList<TextPart> &parts = merge ? draw->merged : draw->parts;
    bool blendedShadow = false, frontTextureShadow = false;
    for (int i = 0; i < int(parts.size()); ++i) {
        const TextPart &part = parts[i];
        if (!part.mesh || part.mesh->vertexCount() == 0)
            continue;
        TextPartDraw tp;
        tp.part = i + 1;
        tp.fallback = taken;
        tp.merged = merge;
        tp.planar = part.planar;
        std::optional<TextureInfo> atlas;
        if (part.atlas) {
            // The page as it is now.
            TextureInfo t;
            t.stream = part.atlas->page(part.page);
            if (!t.stream)
                continue;
            t.hasAlpha = true; // the quads overlap and carry a margin: always blended (TE§3.3)
            t.linearMapping = false;
            t.environment = TextureInfo::Modulate;
            t.clampU = t.clampV = true;
            t.filter = TextureInfo::Mipmap;
            t.mipmaps = true;
            t.anisotropy = part.anisotropy;
            t.lodBias = part.lodBias;
            atlas = t;
        }
        const auto c4 = [](const std::array<double, 4> &c) { return Color4{c[0], c[1], c[2], 1}; };
        if (part.shadow) {
            // TE§2.3 [V 2026-12-14]: the shadow's own colour and alpha, flat (0.8 grey while its
            // colour is not enabled). Lit: the classic light model with ambient = diffuse = the
            // colour, specular 0.2, shininess 25.6 (the text's own material's); lit without an
            // enabled colour: the text's own material (139 at the default light).
            MaterialInfo m;
            m.kind = MaterialInfo::Classic;
            const Color4 c = draw->shadowColor;
            m.diffuse = Color4{c[0], c[1], c[2], 1};
            m.ambient = m.diffuse;
            m.specular = draw->shadowLit ? c4(style.ownSpecular) : Color4{0, 0, 0, 1};
            m.emission = Color4{0, 0, 0, 1};
            m.shininess = style.ownShininess;
            if (draw->shadowLit && !draw->shadowOwnColor) {
                m.ambient = c4(style.ownAmbient);
                m.diffuse = c4(style.ownDiffuse);
                m.emission = c4(style.ownEmission);
            }
            m.alpha = std::clamp(c[3], 0.0, 1.0);
            m.lit = draw->shadowLit;
            tp.material = m;
            tp.plain = !part.atlas;
            // TE§2.3: a Texture shadow never covers the text, whatever its z offset: in front of
            // the text's plane it writes no depth, and the text is drawn after it.
            tp.noDepthWrite = part.atlas && style.shadowZ > 0;
            tp.shadowBehind = style.shadowZ < 0;
        } else {
            // TE§4.2: the text's colour and lighting.
            if (part.colored) {
                // A colour of its own (the text's enabled colour, a character's) replaces the
                // container's material; it is in the vertex colours, so the material is white.
                // Unlit: flat. Lit [V 2026-12-14]: the classic light model with ambient = diffuse
                // = the colour (Mesh::vertexMaterial), the text's own specular and shininess.
                MaterialInfo m;
                m.kind = MaterialInfo::Classic;
                m.diffuse = Color4{1, 1, 1, 1};
                m.ambient = m.diffuse;
                m.specular = style.lit ? c4(style.ownSpecular) : Color4{0, 0, 0, 1};
                m.emission = Color4{0, 0, 0, 1};
                m.shininess = style.ownShininess;
                m.alpha = 1;
                m.lit = style.lit;
                tp.material = m;
            } else if (style.lit && !here.material) {
                // Lit without a colour and without a container material: the text's own material
                // 0761 under the scene lights (0.8 grey: 139 at the default light, TE§4.2).
                MaterialInfo m;
                m.kind = MaterialInfo::Classic;
                m.ambient = c4(style.ownAmbient);
                m.diffuse = c4(style.ownDiffuse);
                m.specular = c4(style.ownSpecular);
                m.emission = c4(style.ownEmission);
                m.shininess = style.ownShininess;
                m.alpha = 1;
                m.lit = true;
                tp.material = m;
            }
            // TE§2.3: the shadow first, the text over it. A blended shadow is drawn after an opaque
            // text; behind the text's depth that changes nothing, at the same depth (z offset 0) it
            // would win, so there the text is drawn blended too, after its shadow. In front of the
            // text's depth a Texture shadow (which writes no depth) is treated alike; a Geometry
            // shadow there covers the text [V 2026-12-14].
            tp.afterShadow = (blendedShadow && style.shadowZ == 0) || frontTextureShadow;
        }
        emitItem(n, path, part.mesh, here.world, here, atlas, ownMask, &tp);
        if (part.shadow || part.withShadow)
            blendedShadow = blendedShadow || tp.transparent;
        if (part.shadow && tp.noDepthWrite)
            frontTextureShadow = true;
    }
    return true;
}

namespace {

// The V4 texture of a particle set as the unlit V4 path samples it (SKA§34.1): straight alpha, sRGB-encoded
// (the shader decodes it). A premultiplied texture is unpremultiplied, a linear one (no OBC_PARTICLES_SRGB)
// encoded; cached by image and flags (a set's texture is the same image frame after frame).
QImage particleTexture(const ParticleSet &set)
{
    const bool premultiplied = set.settings.flags & OBC_PARTICLES_PREMULTIPLIED;
    const bool srgb = set.settings.flags & OBC_PARTICLES_SRGB;
    if (!premultiplied && srgb)
        return set.image;
    static QMutex lock;
    static QHash<quint64, QImage> cache;
    const quint64 key = quint64(set.image.cacheKey()) * 4 + (premultiplied ? 1 : 0) + (srgb ? 2 : 0);
    QMutexLocker guard(&lock);
    if (auto it = cache.constFind(key); it != cache.cend())
        return *it;
    QImage img = set.image.convertToFormat(QImage::Format_RGBA8888);
    std::array<quint8, 256> encode{};
    for (int i = 0; i < 256; ++i)
        encode[size_t(i)] = quint8(std::lround(std::pow(i / 255.0, 1.0 / 2.2) * 255.0));
    for (int y = 0; y < img.height(); ++y) {
        quint8 *px = img.scanLine(y);
        for (int x = 0; x < img.width(); ++x, px += 4) {
            const int a = px[3];
            for (int k = 0; k < 3; ++k) {
                int v = px[k];
                if (premultiplied)
                    v = a ? std::min(255, (v * 255 + a / 2) / a) : 0;
                px[k] = srgb ? quint8(v) : encode[size_t(v)];
            }
        }
    }
    if (cache.size() > 64)
        cache.clear();
    cache.insert(key, img);
    return img;
}

} // namespace

std::shared_ptr<const ParticleSet> Evaluator::drawnParticles(const LiveNode &n) const
{
    auto set = m_live.particleSet(n);
    if (!set || set->count == 0)
        return {};
    if (n.geometry.instance && set->publisher == n.geometry.instance.get()) {
        // A class that acts in the other pipeline only is kept and draws nothing (RFxSmoke in a Modern scene,
        // particles.md §0; its V4 icon shows no sprite [V]).
        const uint32_t effective = n.geometry.instance->pluginClass().enginesEffective;
        const uint32_t engineBit = m_out.engine == RenderEngine::V4 ? OBC_ENGINE_V4 : OBC_ENGINE_V3;
        return n.geometry.on && (!effective || (effective & engineBit)) ? set : nullptr;
    }
    if (n.rendererShader && set->publisher == n.rendererShader.get())
        return n.rendererShaderOn && m_out.engine == RenderEngine::V4 ? set : nullptr; // a V4 material (SKA§34.4)
    return {};
}

void Evaluator::placeParticles(DrawItem &item, const ParticleSet &set, const Mat4d &world) const
{
    item.particles = std::shared_ptr<const ParticleSet>(); // set by the caller
    item.world = set.settings.space == OBC_PARTICLES_WORLD ? Mat4d::identity() : world;
    item.bounds = set.drawBox;
}

void Evaluator::emitItem(const LiveNode &n, const QString &path, const std::shared_ptr<const Mesh> &mesh, const Mat4d &world,
                         const Inherited &here, const std::optional<TextureInfo> &ownTexture, const OwnMask &ownMask,
                         TextPartDraw *text, const std::shared_ptr<const ParticleSet> *particles)
{
    DrawItem item;
    item.path = path;
    item.owner = &n;
    item.world = world;
    item.mesh = mesh;
    if (!mesh->skinBones.isEmpty() && m_live.drawMesh(n, &item.skin) != mesh)
        item.skin.reset(); // not the node's own geometry
    item.bounds = item.skin ? skinnedBounds(*mesh, item.skin->matrices) : mesh->bounds();
    item.material = here.material.value_or(MaterialInfo{});
    if (text) {
        item.textPart = text->part;
        item.textShadowBehind = text->shadowBehind;
        item.textFallback = text->fallback;
        item.textMerged = text->merged;
        item.depthWithColour = text->planar;
        if (text->material)
            item.material = *text->material;
    }
    item.vertexColorReplaces = mesh->vertexColors;
    if (ownTexture)
        item.texture = ownTexture;
    else if (text && text->plain)
        item.texture.reset();
    else if (item.material.kind == MaterialInfo::Phong || item.material.kind == MaterialInfo::Pbr) {
        item.texture = here.v4Texture;
        item.v4Maps = here.v4Maps;
    } else {
        item.texture = here.texture;
        item.textureUnits = here.textureUnits;
    }
    if (n.geometry.source == LiveGeometry::ImageQuad && (item.material.kind == MaterialInfo::White || item.material.kind == MaterialInfo::Classic))
        imageQuadSurface(item);
    if (!ownTexture && item.texture && item.material.kind != MaterialInfo::Phong && item.material.kind != MaterialInfo::Pbr)
        linearImageAspect(n.geometry, item);
    if (!item.texture)
        item.textureUnits.clear();
    for (TextureInfo &t : item.textureUnits)
        unitImageAspect(n.geometry, item, t);
    if (item.texture) {
        // Texture hooks of function plugins (Temo, SK-Q17): applied after the stored transform.
        std::array<double, 6> affine = item.texture->affine;
        if (m_live.adjustTexture(n, affine))
            item.texture->affine = affine;
    }
    double colorAlpha = 1;
    if (item.material.kind == MaterialInfo::White && m_out.engine == RenderEngine::V3) {
        // Colour hooks of function plugins (CFxColor, PB4C§4): only a material-less drawing of the
        // classic pipeline takes the colour; a = the opacity factor.
        std::array<float, 4> c{1, 1, 1, 1};
        if (m_live.adjustColor(n, c)) {
            item.material.kind = MaterialInfo::Classic;
            item.material.lit = false;
            item.material.ambient = item.material.diffuse = Color4{c[0], c[1], c[2], 1};
            item.material.emission = Color4{0, 0, 0, 1};
            colorAlpha = std::clamp(double(c[3]), 0.0, 1.0);
        }
    }
    // REPLACE / INTERPOLATE (factor 0) take the texel's alpha alone: the material's alpha is not
    // applied (RT§2.5 [V]; the container's own alpha still is [I]). Several texture units, or
    // INTERPOLATE with a factor, combine in the shader from the material's colour and alpha
    // (MTX§4, §5): the material alpha goes into that chain instead.
    const bool classicTex = item.texture && !item.texture->v4 && !item.texture->stream
                            && (item.material.kind == MaterialInfo::Classic || item.material.kind == MaterialInfo::White);
    const bool interpolate = classicTex && item.texture->environment == TextureInfo::Interpolate;
    const bool chain = classicTex && (!item.textureUnits.isEmpty() || (interpolate && item.texture->blendFactor > 0));
    const bool replaced = item.texture && !item.texture->v4 && !chain
                          && (item.texture->environment == TextureInfo::Replace || item.texture->environment == TextureInfo::Interpolate)
                          && item.material.kind == MaterialInfo::Classic;
    if (chain)
        item.chainMaterialAlpha = materialAlpha(item.material);
    item.alpha = here.alpha * colorAlpha * (replaced || chain ? 1.0 : materialAlpha(item.material));
    // The key (RQ§2): a Key built-in (RENDER_MODE ADD) adds a·k in every render sequence (V3: k
    // only with AUTOMATIC_ALPHA off — KEY*ALPHA changed nothing in V3 frames; V4: KEY*ALPHA); an
    // item without one writes key only in AUTO_KEY — additively in V3, by its alpha over the key
    // in V4 (the default key render mode).
    if (here.key) {
        item.drawColour = here.key->drawRgb;
        item.drawKey = here.key->drawKey;
        item.keyScale = m_out.engine == RenderEngine::V4 ? here.key->alpha : here.key->scale;
        item.keyAdditive = true;
    } else if (m_out.renderSequence != RenderSequence::AutoKey) {
        item.drawKey = false; // no Key function: the fill only
    } else {
        item.keyAdditive = m_out.engine == RenderEngine::V3;
    }
    item.wireframe = m_opt.forceWireframe || here.expert.wireframe;
    item.backside = here.expert.backside;
    item.twoSidedLighting = here.expert.twoSided;
    item.vertexColourDisplay = n.geometry.source == LiveGeometry::V4Text;
    item.depthWrite = here.expert.depthWrite && !(text && text->noDepthWrite);
    item.depthTest = here.expert.depthTest;
    item.gbufferWrite = here.expert.gbufferWrite;
    // XB§3: BLENDING_ENABLED 0 means no render mode in V4 and nothing in V3.
    item.renderMode = m_out.engine == RenderEngine::V4 && !here.expert.blendingEnabled ? rendermode::Blend : here.expert.renderMode;
    item.shader = here.shader;
    if (m_out.engine == RenderEngine::V4 && !here.textureLayers.isEmpty() && item.material.kind == MaterialInfo::White && !item.texture) {
        // Texture Slot on an item without a material definition (PTS§5.1): the slots mix onto
        // the white surface such an item draws, as on an unlit Phong with a white base colour.
        item.material.kind = MaterialInfo::Phong;
        item.material.lit = false;
        item.material.base = Color4{1, 1, 1, 1};
    }
    const bool v4Material = item.material.kind == MaterialInfo::Phong || item.material.kind == MaterialInfo::Pbr;
    // An Invisible catcher blends its premultiplied shadow over what is behind
    // it (PIM§6.2): the transparent pass, which writes its depth first.
    const bool catcher = item.material.kind == MaterialInfo::Invisible && m_out.engine == RenderEngine::V4;
    item.transparent = item.alpha < 1.0 - 1e-6 || (item.texture && item.texture->hasAlpha) || unitsTransparent(item) || stageLowersAlpha(item)
                    || (mesh->vertexAlpha && (!v4Material || mesh->vertexTint)) || item.material.alphaFresnelPower > 0 || catcher;
    if (text) {
        if (text->afterShadow && !item.transparent) {
            item.transparent = true;
            item.orderedAfterShadow = true;
        }
        text->transparent = item.transparent;
    } else if (ownTexture && m_live.offscreenText(n) && m_live.offscreenText(n)->mesh == mesh) {
        item.textPicture = true; // TV§7.1 "Draw as Texture": the rectangle with the picture, no quads
    } else if (n.geometry.source == LiveGeometry::V4Text && n.geometry.v4Method == 1 && !item.wireframe) {
        // The Sharp method (TV§7.1): the text's quads for the colour pass. Its edges are blended,
        // so it goes with the blended items, writing its depth with its colour.
        bool full = false;
        const bool stage = item.shader && item.shader->stageClass && item.shader->stageClass->stageId > 0;
        if (auto sharp = stage ? nullptr : m_live.sharpText(n, &full)) {
            item.sharp = sharp;
            item.sharpOpaque = !item.transparent;
            item.transparent = true;
            item.depthWithColour = true;
        } else if (stage) {
            approximate(QStringLiteral("Sharp text under a shader plugin drawn as Geometry"));
        } else if (full) {
            approximate(QStringLiteral("Sharp text drawn as Geometry: the glyph curve store is full"));
        }
    }
    item.maskTarget = ownMask.source ? 0 : here.maskTarget;
    item.lightMask = here.lightMask;
    item.casterLights = here.casterLights.value_or(~0u);
    // Only what lies under a Shadow Caster casts, only what lies under a Shadow
    // Receiver receives; a scene without the built-ins has no shadows (R4H§4.3).
    item.castsShadow = here.casterLights.has_value();
    item.receiverAlpha = here.receiverAlpha.value_or(0);
    item.maskTonemap = here.maskTonemap;
    item.maskGamma = here.maskGamma;
    if (v4Material)
        item.textureLayers = here.textureLayers;
    if (!item.textureLayers.isEmpty() && item.shader && item.shader->stageClass)
        approximate(QStringLiteral("Texture Slot not drawn on items with a shader-plugin stage (R2h)"));
    m_out.masking = m_out.masking || (here.masking && m_out.engine == RenderEngine::V4 && !ownMask.source);
    m_out.maskTargets = m_out.maskTargets || item.maskTarget != 0;
    // B4f (PB4F§2, §7, §9, §1).
    for (int i = 0; i < 6; ++i)
        if ((here.clipMask >> i) & 1 && m_planes[size_t(i)])
            item.clipPlanes.append(*m_planes[size_t(i)]);
    // PWM§5: a Mask Source under a Window Mask masks inside the window only in V3.
    item.windowRect = here.window;
    if (here.projTarget && m_out.engine == RenderEngine::V3 && !ownMask.source) {
        for (const ProjectorInfo &p : std::as_const(m_projectors)) {
            if (!(p.layers & here.projTarget->first) || p.texture.image.isNull())
                continue;
            DrawItem::Projection pr;
            pr.viewProjection = p.viewProjection;
            pr.applyMaterial = here.projTarget->second;
            pr.texture = p.texture;
            item.projection = pr;
            if (item.texture)
                approximate(QStringLiteral("Projection Target with its own texture: the projector's texture is not drawn"));
            break;
        }
    }
    if (here.glow && m_out.engine == RenderEngine::V3 && !ownMask.source) {
        const Inherited::GlowState &g = *here.glow;
        const bool classicMat = item.material.kind == MaterialInfo::Classic;
        const Color4 base = g.useColor || !classicMat ? g.color : item.material.diffuse;
        if (classicMat && g.objectStrength != 0)
            for (int i = 0; i < 3; ++i)
                item.material.emission[size_t(i)] += g.objectStrength * g.color[size_t(i)];
        // The halo [I]: a Gaussian of radius BLUR_WIDTH pixels (at 1080 lines)
        // as 25 additive splats of the item, the weights summing to STRENGTH.
        const double r = std::max(0.0, g.blur), sigma = std::max(r / 2.0, 1e-3);
        struct Splat {
            double dx, dy, w;
        };
        QVarLengthArray<Splat, 25> splats;
        double sum = 0;
        splats.append({0, 0, 1});
        sum += 1;
        for (int ring = 1; ring <= 3 && r > 0; ++ring) {
            const double rad = r * ring / 3.0;
            for (int k = 0; k < 8; ++k) {
                const double a = (k + (ring % 2) * 0.5) * M_PI / 4;
                const double w = std::exp(-rad * rad / (2 * sigma * sigma));
                splats.append({rad * std::cos(a), rad * std::sin(a), w});
                sum += w;
            }
        }
        for (const Splat &sp : splats) {
            DrawItem h = item;
            h.glowSplat = true;
            h.sharp.reset();
            h.sharpOpaque = false;
            h.transparent = true;
            h.material = MaterialInfo{};
            h.texture.reset();
            h.textureUnits.clear();
            h.chainMaterialAlpha = -1;
            h.projection.reset();
            h.shader.reset();
            h.owner = nullptr;
            h.textPart = 0;
            const double f = g.strength * sp.w / sum;
            h.glowColor = Color4{base[0] * f, base[1] * f, base[2] * f, 1};
            h.glowOffset = {sp.dx, sp.dy};
            m_glow.append(h);
        }
        approximate(QStringLiteral("Glow: inferred halo (Gaussian splats)"));
    }
    if (particles && *particles) {
        // A particle set (SKA§34.1): instanced quads, blended, never a mask, a caster or a glow.
        if (ownMask.source)
            return;
        const ParticleSet &set = **particles;
        placeParticles(item, set, world);
        item.particles = *particles;
        item.transparent = true;
        item.depthWithColour = true; // one draw: no depth pass of its own before the colour
        item.depthWrite = item.depthWrite && (set.settings.flags & OBC_PARTICLES_DEPTH_WRITE);
        item.wireframe = false;
        item.castsShadow = false;
        item.backside = false; // both sides of a sprite show (the renderer does not cull them)
        item.sharp.reset();
        item.sharpOpaque = false;
        item.vertexColorReplaces = false;
        item.projection.reset();
        if (m_out.engine == RenderEngine::V4) {
            // Unlit colour × the set's own texture (SKA§34.1); the container's V4 material, texture
            // slots and shader stage do not apply (the renderer shader is the material).
            item.material = MaterialInfo{};
            item.texture.reset();
            item.textureUnits.clear();
            item.textureLayers.clear();
            item.v4Maps = {};
            item.shader.reset();
            item.chainMaterialAlpha = -1;
            item.alpha = here.alpha;
            item.vertexColourDisplay = false; // linear colours (the V4 working space)
            if (!set.image.isNull()) {
                TextureInfo t;
                t.image = particleTexture(set);
                t.v4 = true;
                t.linearMapping = false;
                t.hasAlpha = true;
                t.clampU = t.clampV = true;
                t.filter = TextureInfo::Mipmap;
                t.mipmaps = true;
                item.texture = t;
            }
        }
        place(item, true);
        return;
    }
    if (ownMask.source) {
        // The mask item (coverage only, any order: drawn before the
        // colour pass). The editor also shows the source as it is.
        if (ownMask.shown) {
            place(item, item.transparent);
            m_out.noFastUpdate = true;
        }
        // A source without a usable layer (only bits that are no layer, or the
        // layers stencil shadows hold in V3) is hidden and masks nothing (RK§1.3).
        if (!ownMask.layers)
            return;
        item.maskSource = ownMask.layers;
        if (m_out.engine == RenderEngine::V4)
            item.windowRect.reset();
        item.sharp.reset(); // the mask is the glyph triangles' coverage
        item.sharpOpaque = false;
        item.depthWithColour = false;
        item.transparent = false;
        place(item, false);
    } else {
        // V4 draws an item that writes no depth (Expert ZBUFFER_DRAW 0) after the depth-writing
        // ones, with the transparent items (RG§2.2 r4 [V], its place among them [I]).
        place(item, item.transparent || (m_out.engine == RenderEngine::V4 && !item.depthWrite));
    }
}

void Evaluator::visit(const LiveNode &n, const Inherited &parent)
{
    // The nodes of a geometry asset's tree index the asset's link list (R2i).
    const QList<codec::AssetId> *outerRefs = m_refs;
    m_refs = &m_live.referencesOf(n);
    struct Restore {
        const QList<codec::AssetId> *&ref, *value;
        ~Restore() { ref = value; }
    } restore{m_refs, outerRefs};
    // The node's draw group; one that drew nothing is taken out again.
    struct GroupScope {
        Evaluator &e;
        int outer, group;
        ~GroupScope()
        {
            QList<DrawGroup> &groups = e.m_out.drawGroups;
            if (groups[group].items.isEmpty() && groups[group].children.isEmpty()) {
                groups[outer].children.removeLast();
                groups.removeLast();
            }
            e.m_group = outer;
        }
    } groupScope{*this, m_group, int(m_out.drawGroups.size())};
    m_out.drawGroups[m_group].children.append(groupScope.group);
    m_out.drawGroups.append(DrawGroup{});
    m_group = groupScope.group;
    const SceneContainer &c = *n.source;
    m_out.drawGroups[m_group].keepOrder = c.priority;
    const QString &path = n.drawPath;
    m_out.nodeState.insert(&n, nodeState(n) ^ m_live.textureHookState(n) ^ (n.texture ? n.texture->revision * 0x9E3779B97F4A7C15ull : 0));
    // Visibility: inactive hides the whole subtree (RG§2, §4); the host has
    // applied an animated ACTIVE and the function plugins.
    if (!n.active)
        return;

    // Transformation of the host state (slot 26 and animation applied, RA§4),
    // then the container hooks of its function plugins.
    Mat4d local = n.localMatrix();
    m_live.adjustMatrix(n, local);
    Inherited here;
    here.path = path;
    here.world = expertMirrored(c, parent.world * local);
    if (c.lookAt && c.lookAt->active && c.lookAt->autoRotation == 1)
        here.world = billboard(*c.lookAt, here.world);
    else if (c.lookAt && c.lookAt->active && c.lookAt->autoRotation == 2)
        approximate(QStringLiteral("Look-At FOLLOW_PATH not drawn"));

    // Alpha multiplies down the tree (RG§2).
    double alpha = n.alphaOn ? n.alpha : 1.0;
    m_live.adjustAlpha(n, alpha);
    here.alpha = parent.alpha * std::clamp(alpha, 0.0, 1.0);

    // A classic shader applies to the container's drawing and all its descendants'; a descendant's
    // own active shader replaces the inherited one, an inactive one inherits (PSH§2.3 [V for SoftMask]).
    here.shader = parent.shader;
    if (n.shader) {
        if (auto stage = m_live.shaderStage(n)) {
            here.shader = stage;
            if (m_live.shaderGuessed(n)) // not the measured ones: SoftMask, FilterColorBalance, FilterBlur
                approximate(QStringLiteral("classic shader %1: inferred maths").arg(n.shader->name()));
        }
    }

    // The material is inherited by children without their own (guide, "Containers"); a classic
    // texture reaches the descendants only when Inheritable, per texture unit (MTX§3): `texture`
    // is first the container's own, then the drawing's stack (textureStack).
    here.material = parent.material;
    here.texture.reset();
    here.inheritedUnits = parent.inheritedUnits;
    here.v4Texture = parent.v4Texture;
    here.v4Maps = parent.v4Maps;
    applyMaterial(n, c, here);
    if (n.texture)
        applyTextureOverride(n, here);
    textureStack(here);
    if (n.material && here.material && here.material->kind == MaterialInfo::Classic) {
        // A plugin's classic material (SCEN.set_material, ABI 1.5; Colorize, PB4E§6).
        const MaterialOverride &o = *n.material;
        auto c4 = [](const std::array<float, 4> &v) { return Color4{v[0], v[1], v[2], v[3]}; };
        MaterialInfo m = *here.material;
        m.ambient = c4(o.ambient);
        m.diffuse = c4(o.diffuse);
        m.specular = c4(o.specular);
        m.emission = c4(o.emission);
        m.shininess = o.shininess;
        m.alpha = o.alpha;
        m.unlit.reset(); // the plugin's colours, not the stored 0603
        here.material = m;
    }

    // Key function (PC§4.3): ACTIVE, DRAW_RGB, DRAW_KEY, and ALPHA while AUTOMATIC_ALPHA is off
    // (with it on the key follows the object's alpha; a V4 scene applies ALPHA in any case, RQ§2.2).
    here.key = parent.key;
    if (c.hasKey && (!c.keyActive.present() || c.keyActive.value != 0)) {
        Inherited::KeyState k;
        if (const auto &f = c.key) {
            auto flag = [](const codec::Field<quint8> &v, bool def) { return v.present() ? v.value != 0 : def; };
            k.drawRgb = flag(f->drawRgb, true);
            k.drawKey = flag(f->drawKey, true);
            k.alpha = std::clamp(f->alpha.present() ? double(f->alpha.value) : 1.0, 0.0, 1.0);
            if (!flag(f->automaticAlpha, true))
                k.scale = k.alpha;
            if ((f->renderMode.present() && f->renderMode.value != 0) || flag(f->alphaAsKeyOnly, false) || flag(f->secondKey, false)
                || flag(f->combineWithBgKey, false) || flag(f->drawDepthOnly, false) || flag(f->separateDepthPass, false))
                approximate(QStringLiteral("Key: RENDER_MODE, AAKO, SECOND_KEY, COMBINE_WITH_BG_KEY, DRAW_DEPTH_ONLY and "
                                           "SEPARATE_DEPTH_PASS are not drawn"));
        }
        here.key = k;
    }
    // Expert (PRX§1.2): the nearest Expert wins, whatever its ACTIVE (PRX§1.2, RX-Q2).
    here.expert = parent.expert;
    if (const auto &e = c.expert) {
        auto on = [](const codec::Field<quint8> &f) { return f.present() && f.value != 0; };
        here.expert.backside = on(e->backside);
        here.expert.twoSided = on(e->twoSidedLighting);
        here.expert.wireframe = on(e->wireframe);
        auto flagOr = [](const codec::Field<quint8> &f, bool fallback) { return f.present() ? f.value != 0 : fallback; };
        here.expert.depthWrite = flagOr(e->zbufferDraw, true);
        here.expert.depthTest = !flagOr(e->zbufferRead, false);
        here.expert.gbufferWrite = flagOr(e->gbufferWrite, true);
        here.expert.renderMode = e->renderMode.present() ? rendermode::fromStored(e->renderMode.value) : rendermode::Blend;
        here.expert.blendingEnabled = flagOr(e->blendingEnabled, true);
        if (on(e->outline))
            approximate(QStringLiteral("Expert DRAW_MODE OUTLINE drawn as NORMAL"));
    }
    if (c.hasV4Light && (!c.v4Light || !c.v4Light->active.present() || c.v4Light->active.value != 0)) {
        m_out.v4Lights.append(v4Light(c, here.world));
    }

    // Masks (RK§1.3–1.5, measured). An active source masks with its own geometry
    // and, when INHERITED, with its sub-containers'; nested sources add their
    // layers. Whether the container is a source is decided by the stored 32-bit
    // word: 0 — the built-in does nothing (an ordinary object); otherwise it is
    // not drawn, and masks on the usable layers of the word (none: hidden only).
    // INHERITED 0 — V3: only the own geometry masks; V4: the source is no source
    // at all, the container and its children are ordinary objects, also below an
    // inherited source. A target's layers apply to its subtree and add up.
    here.maskGeometry = parent.maskGeometry;
    here.maskShown = parent.maskShown;
    here.maskSource = parent.maskSource;
    here.maskTarget = parent.maskTarget;
    const bool selected = m_opt.editor && m_opt.selectedNodes.contains(&n);
    OwnMask ownMask{parent.maskGeometry, parent.maskSource, m_opt.editor && parent.maskGeometry && (parent.maskShown || selected)};
    auto activeFlag = [](const codec::Field<quint8> &f) { return !f.present() || f.value != 0; };
    if (c.maskSource && activeFlag(c.maskSourceActive)) {
        const quint32 word = c.maskSource->layers.present() ? c.maskSource->layers.value : 1;
        const bool inherited = !c.maskSource->inherited.present() || c.maskSource->inherited.value != 0;
        if (m_out.engine == RenderEngine::V4 && !inherited) {
            ownMask = {};
            here.maskGeometry = here.maskShown = false;
            here.maskSource = 0;
        } else if (word != 0) {
            const quint8 l = quint8(word & 0xFF) & m_maskLayers;
            const bool shown = m_opt.editor && (parent.maskShown || selected || (c.maskSource->forceVisible.present() && c.maskSource->forceVisible.value != 0));
            ownMask = {true, quint8(parent.maskSource | l), shown};
            if (inherited) {
                here.maskGeometry = true;
                here.maskSource |= l;
                here.maskShown = shown;
            }
        }
    } else if (c.maskTarget && activeFlag(c.maskTargetActive)) {
        here.maskTarget |= quint8((c.maskTarget->layers.present() ? c.maskTarget->layers.value : 1) & 0xFF) & m_maskLayers;
    }

    // R2h built-ins (R4H§4.2, §8–10), each for the container's subtree [I].
    here.lightMask = parent.lightMask;
    here.casterLights = parent.casterLights;
    here.receiverAlpha = parent.receiverAlpha;
    here.receiverShow = parent.receiverShow;
    here.maskTonemap = parent.maskTonemap;
    here.maskGamma = parent.maskGamma;
    here.masking = parent.masking;
    here.textureLayers = parent.textureLayers;
    if (c.lightLayer && activeFlag(c.lightLayerActive))
        here.lightMask = c.lightLayer->mask.present() ? c.lightLayer->mask.value : 1;
    if (c.shadowCaster && activeFlag(c.shadowCasterActive)) {
        m_anyCaster = true;
        here.casterLights = c.shadowCaster->lights.present() ? c.shadowCaster->lights.value : 1;
        approximate(QStringLiteral("Shadow Caster: only LIGHTS applies in V4 shadow maps (COLOR, ALPHA, AUTO_FADING, LAYER, CLIPPING ignored; R2-7)"));
    }
    if (c.shadowReceiver && activeFlag(c.shadowReceiverActive)) {
        m_anyReceiver = true;
        here.receiverAlpha = c.shadowReceiver->alpha.present() ? std::clamp(double(c.shadowReceiver->alpha.value), 0.0, 1.0) : 1.0;
        here.receiverShow = !c.shadowReceiver->show.present() || c.shadowReceiver->show.value != 0;
        approximate(QStringLiteral("Shadow Receiver: only ALPHA and SHOW apply in V4 shadow maps (CLIPPING, CULLING, DRAW_KEY, KEY_VALUE, LAYER ignored; R2-7)"));
    }
    if (c.masking && activeFlag(c.maskingActive)) {
        // The nearest active built-in (RK§7); the stored values are not clamped, the picture's are.
        here.masking = true;
        here.maskTonemap = std::clamp(c.masking->tonemap.present() ? double(c.masking->tonemap.value) : 0.0, 0.0, 1.0);
        here.maskGamma = std::clamp(c.masking->gamma.present() ? double(c.masking->gamma.value) : 0.0, 0.0, 1.0);
    }
    // B4f (PB4F§1, §2, §9).
    here.clipMask = parent.clipMask;
    here.window = parent.window;
    if (c.windowMask && c.windowMask->active)
        applyWindowMask(n, n.animWindowMask ? *n.animWindowMask : *c.windowMask, here);
    here.glow = parent.glow;
    here.projTarget = parent.projTarget;
    if (c.clipperPlanes)
        here.clipMask |= *c.clipperPlanes & 0x3F;
    if (c.glow && c.glow->active) {
        Inherited::GlowState g;
        g.color = color(c.glow->color);
        g.useColor = c.glow->useColor != 0;
        g.strength = c.glow->strength;
        g.blur = c.glow->blurWidth;
        g.objectStrength = c.glow->objectStrength;
        here.glow = g;
        if (m_out.engine == RenderEngine::V4)
            approximate(QStringLiteral("Glow is not drawn in V4 (deprecated)"));
    }
    if (c.projectionTarget && c.projectionTarget->active)
        here.projTarget = std::make_pair(c.projectionTarget->layers, c.projectionTarget->applyMaterial);
    const bool hiddenProjector = c.projector && c.projector->active && !c.projector->show;
    if (c.instancing || c.instancingProducer)
        approximate(QStringLiteral("Instancing: stored only, drawn as plain containers"));
    if (c.virtualWindow)
        approximate(QStringLiteral("Virtual Window: stored only, not drawn"));
    if (c.hasTextureSlots && activeFlag(c.textureSlotActive)) {
        // Texture Slot (specs/plugins/ts.md PTS§5): every slot with an image, in
        // stored order (Slot1 first), on this container only (no inheritance).
        here.textureLayers.clear();
        for (const SceneContainer::TextureSlot &s : c.textureSlots) {
            if (!s.textureRef.present())
                continue;
            TextureLayer l;
            l.image = imageForRef(s.textureRef.value);
            if (l.image.isNull())
                continue;
            auto u32 = [](const codec::Field<quint32> &f, int d) { return f.present() ? int(f.value) : d; };
            auto flag = [](const codec::Field<quint8> &f, bool d) { return f.present() ? f.value != 0 : d; };
            auto v2 = [](const codec::Field<codec::Vec2> &f, double d) {
                return f.present() ? std::array<double, 2>{f.value[0], f.value[1]} : std::array<double, 2>{d, d};
            };
            l.target = u32(s.target, 0) == 1 ? 1 : 0;
            l.blendColor = u32(s.blendColor, 18);
            l.blendAlpha = u32(s.blendAlpha, 2);
            l.factor = s.blendFactor.present() ? std::clamp(double(s.blendFactor.value), 0.0, 1.0) : 1.0;
            if (std::isnan(l.factor))
                l.factor = 0;
            l.srgb = flag(s.srgb, true);
            l.premultiply = flag(s.premultiply, true);
            l.texGen = std::clamp(u32(s.texGen, 0), 0, 3);
            if (flag(s.autoSwizzle, true)) {
                // One-channel images: the channel everywhere (PTS§5 [I]).
                const QImage::Format f = l.image.format();
                if (f == QImage::Format_Grayscale8 || f == QImage::Format_Grayscale16)
                    l.swizzle = {0, 0, 0, 0};
                else if (f == QImage::Format_Alpha8)
                    l.swizzle = {3, 3, 3, 3};
            } else {
                for (int i = 0; i < 4; ++i)
                    l.swizzle[size_t(i)] = std::clamp(u32(s.swizzle[i], i), 0, 5);
            }
            // The sampler block (PTS§7): FILTER_MIN at byte 8, MAG 16, WRAP_U 32, WRAP_V 40.
            const QByteArray sm = s.sampler ? s.sampler->payload() : QByteArray();
            auto at = [&](int off, quint32 d) { return sm.size() >= off + 4 ? qFromLittleEndian<quint32>(sm.constData() + off) : d; };
            l.minLinear = at(8, 2) == 2;
            l.magLinear = at(16, 2) == 2;
            l.wrapU = int(at(32, 0));
            l.wrapV = int(at(40, 0));
            // The UV transform, as the V4 material's (R4M) about the slot's
            // pivots: [preserve aspect,] scale, rotate, post-scale, then position + offset.
            const auto sc = v2(s.scale, 1), post = v2(s.postRotationScale, 1);
            const auto pos = v2(s.position, 0), off = v2(s.offset, 0);
            const auto sp = v2(s.scalingPivot, 0.5), rp = v2(s.rotationPivot, 0.5), pp = v2(s.postRotationScalingPivot, 0.5);
            auto about = [](const std::array<double, 2> &p, const Affine &m) {
                return affineMul(affineTranslate(p[0], p[1]), affineMul(m, affineTranslate(-p[0], -p[1])));
            };
            Affine a = affineScale(1, 1);
            if (flag(s.preserveAspect, false) && l.image.height() > 0)
                a = about({0.5, 0.5}, affineScale(1, double(l.image.width()) / l.image.height()));
            a = affineMul(about(sp, affineScale(sc[0], sc[1])), a);
            a = affineMul(about(rp, affineRotate(-(s.angle.present() ? double(s.angle.value) : 0))), a);
            a = affineMul(about(pp, affineScale(post[0], post[1])), a);
            a = affineMul(affineTranslate(pos[0] + off[0], pos[1] + off[1]), a);
            l.affine = toRows(a);
            if ((s.axisRotationU.present() && s.axisRotationU.value != 0) || (s.axisRotationV.present() && s.axisRotationV.value != 0))
                approximate(QStringLiteral("Texture Slot AXIS_ROTATION_UV not drawn"));
            if (l.blendColor < 0 || l.blendColor > 27 || l.blendAlpha < 0 || l.blendAlpha > 6)
                approximate(QStringLiteral("Texture Slot: unknown blend mode number drawn as KEEP"));
            here.textureLayers.append(l);
        }
        if (here.textureLayers.size() > MaxTextureLayers)
            approximate(QStringLiteral("Texture Slot: only the first %1 slots are drawn").arg(MaxTextureLayers));
    }

    // A renderer shader (SKA§34.4) is the container's V4 material and draws its particles instead of the
    // container's geometry.
    const bool rendererShaderDraws = n.rendererShader && n.rendererShaderOn && m_out.engine == RenderEngine::V4;
    if (n.geometry.source != LiveGeometry::None && n.geometry.on && here.receiverShow && !hiddenProjector && !rendererShaderDraws) {
        if (!n.assetChildren.isEmpty()) {
            // A merged / imported tree (AD§3.3): its containers are drawn in
            // place of the geometry, inheriting this container's state.
            for (const LiveNode *k : n.assetChildren)
                visit(*k, here);
        } else if (!emitTextParts(n, path, here, ownMask)) {
            std::optional<TextureInfo> ownTexture;
            if (auto mesh = geometry(n, path, &ownTexture); mesh && mesh->vertexCount() > 0)
                emitItem(n, path, mesh, here.world, here, ownTexture, ownMask);
        }
    }
    if (const auto set = drawnParticles(n); set && here.receiverShow && !hiddenProjector) {
        // The particle set of a GEOMETRY or RENDERER_SHADER plugin (SKA§34.1), an item of its own.
        static const auto none = std::make_shared<const Mesh>();
        emitItem(n, path, none, here.world, here, std::nullopt, ownMask, nullptr, &set);
    }
    Inherited kids = here;
    kids.textureLayers.clear(); // a container built-in: not inherited (PTS§5)
    for (const LiveNode *k : n.children)
        visit(*k, kids);
}

void Evaluator::collectWorlds(const LiveNode &n, const Mat4d &parent)
{
    Mat4d local = n.localMatrix();
    m_live.adjustMatrix(n, local);
    const Mat4d w = parent * local;
    m_worlds.insert(&n, w);
    m_byTree.insert(n.treePath().mid(3), &n);
    for (const LiveNode *k : n.children)
        collectWorlds(*k, w);
}

void Evaluator::prepareGlobalBuiltIns()
{
    // Only scenes with one of the built-ins pay for the walk.
    bool any = false;
    for (const LiveNode *n : m_live.nodes()) {
        const SceneContainer &c = *n->source;
        any = any || c.projector || c.windowMask || c.lookAt || c.glow;
        if (c.lookAt || c.glow || c.projector || (c.windowMask && c.windowMask->track))
            m_out.noFastUpdate = true; // draw-time transforms and splats: evaluated every frame
    }
    for (const auto &p : m_doc.clippers)
        any = any || (p.active && p.track);
    if (any)
        for (const LiveNode *n : m_live.roots())
            collectWorlds(*n, Mat4d::identity());

    // The scene clipper planes (PB4F§2.2) [I]: through POSITION, normal = the
    // rotated +z (rotation as a container's, XYZ), in the tracking object's
    // space when tracking; the kept side is the one the normal points to.
    for (int i = 0; i < 6 && i < m_doc.clippers.size(); ++i) {
        const auto &p = m_doc.clippers[i];
        if (!p.active)
            continue;
        Vec3d n = rotationMatrix(vec(p.rotation), RotationOrder(0)).mapVector({0, 0, 1});
        Vec3d o = vec(p.position);
        if (p.track) {
            if (const LiveNode *t = m_byTree.value(p.trackObject)) {
                const Mat4d w = m_worlds.value(t);
                o = w.mapPoint(o);
                n = w.mapVector(n);
                m_out.noFastUpdate = true;
            }
        }
        n = n.normalized();
        if (p.reverse)
            n = -n;
        m_planes[size_t(i)] = std::array<double, 4>{n.x, n.y, n.z, -dot(n, o)};
    }

    // Projectors (PB4F§9) [I]: a perspective of FOVY (aspect 1) from the
    // container's origin along its −z, the container's classic texture.
    if (m_out.engine != RenderEngine::V3)
        return;
    for (const LiveNode *n : m_live.nodes()) {
        const SceneContainer &c = *n->source;
        if (!c.projector || !c.projector->active || !n->active)
            continue;
        ProjectorInfo pi;
        pi.layers = c.projector->layers;
        if (c.texture && (!c.textureActive.present() || c.textureActive.value != 0))
            if (auto t = classicTexture(n->animTexture ? *n->animTexture : *c.texture))
                pi.texture = *t;
        if (pi.texture.image.isNull()) {
            approximate(QStringLiteral("Projector without a classic texture: nothing projected"));
            continue;
        }
        const Mat4d w = m_worlds.value(n, Mat4d::identity());
        const Vec3d pos = w.mapPoint({0, 0, 0});
        const Vec3d x = w.mapVector({1, 0, 0}).normalized(), y = w.mapVector({0, 1, 0}).normalized();
        const Vec3d z = cross(x, y).normalized();
        Mat4d view = Mat4d::identity();
        const Vec3d axes[3] = {x, y, z};
        for (int r = 0; r < 3; ++r) {
            view.at(r, 0) = axes[r].x;
            view.at(r, 1) = axes[r].y;
            view.at(r, 2) = axes[r].z;
            view.at(r, 3) = -dot(axes[r], pos);
        }
        const double fovy = std::clamp(double(c.projector->fovy), 0.01, 179.0);
        const double f = 1.0 / std::tan(fovy * M_PI / 360.0), nearZ = 1, farZ = 1e6;
        Mat4d proj = Mat4d::identity();
        proj.at(0, 0) = f;
        proj.at(1, 1) = f;
        proj.at(2, 2) = (farZ + nearZ) / (nearZ - farZ);
        proj.at(2, 3) = 2 * farZ * nearZ / (nearZ - farZ);
        proj.at(3, 2) = -1;
        proj.at(3, 3) = 0;
        pi.viewProjection = proj * view;
        m_projectors.append(pi);
    }
}

const LiveNode *Evaluator::trackedNode(const LiveNode &n, quint32 origin, const QString &custom) const
{
    // PWM§4: the previous / next sibling, the first child, or TRACK*OBJECT (which may be the
    // mask's own container).
    const QList<LiveNode *> &sib = n.siblings(m_live);
    switch (origin) {
    case 0: return n.index > 0 ? sib.value(n.index - 1) : nullptr;
    case 1: return sib.value(n.index + 1);
    case 2: return n.children.value(0);
    case 3: return custom.isEmpty() ? nullptr : m_byTree.value(custom);
    default: return nullptr;
    }
}

// PWM§4: the screen box of the eight corners of a box in the tracked container's space, in
// top-down pixels of the output frame, not rounded. None when a corner is not in front of the
// camera (PWM§4.3: outside the definition).
std::optional<TrackedBox> Evaluator::screenBox(const BoundingBox &b, const LiveNode &t) const
{
    const Mat4d vp = m_out.camera.viewProjection() * m_worlds.value(&t, Mat4d::identity());
    const double n = m_out.outputSize.width(), m = m_out.outputSize.height();
    TrackedBox r{HUGE_VAL, -HUGE_VAL, HUGE_VAL, -HUGE_VAL};
    for (int i = 0; i < 8; ++i) {
        const auto p = vp.mapPoint4({i & 1 ? b.max[0] : b.min[0], i & 2 ? b.max[1] : b.min[1], i & 4 ? b.max[2] : b.min[2]});
        if (!(p[3] > 1e-9))
            return std::nullopt;
        const double x = (p[0] / p[3] + 1) / 2 * n, y = (1 - p[1] / p[3]) / 2 * m;
        r.xmin = std::min(r.xmin, x);
        r.xmax = std::max(r.xmax, x);
        r.ymin = std::min(r.ymin, y);
        r.ymax = std::max(r.ymax, y);
    }
    return r;
}

void Evaluator::applyWindowMask(const LiveNode &n, const SceneContainer::WindowMask &w, Inherited &here)
{
    const QSize out = m_out.outputSize;
    const bool v4 = m_out.engine == RenderEngine::V4;
    std::optional<WindowScissor> s;
    if (const LiveNode *t = w.track ? trackedNode(n, w.origin, w.trackObject) : nullptr) {
        bool hidden = false;
        for (const LiveNode *a = t; a; a = a->parent)
            hidden = hidden || !a->active;
        if (v4) {
            // PWM§4.2: the box of the visible subtree in the tracked container's space, as
            // pixels; a hidden or empty one draws nothing.
            const BoundingBox b = hidden ? BoundingBox{} : m_live.box(*t);
            const auto box = b.valid ? screenBox(b, *t) : std::nullopt;
            s = box ? trackedScissorV4(*box, out) : WindowScissor{WindowScissor::Nothing};
        } else if (!hidden) {
            // PWM§4.1: the tracked container's own geometry (a container without one: a box
            // of no size at its origin, nothing is drawn), through the percent values a save
            // stores; a hidden one leaves the manual rectangle.
            BoundingBox b = m_live.geometryBox(*t);
            if (!b.valid)
                b.min = b.max = {0, 0, 0};
            if (const auto box = screenBox(b, *t)) {
                const std::array<float, 4> e = trackedPercentV3(*box, out);
                m_out.windowMaskStored.insert(&n, e);
                s = windowScissor(e[0], e[1], e[2], e[3], out, false);
            } else {
                s = WindowScissor{WindowScissor::Nothing};
            }
        }
    }
    // PWM§3: the manual rectangle, also when there is nothing to track.
    if (!s)
        s = windowScissor(w.x, w.y, w.width, w.height, out, v4);
    switch (s->kind) {
    case WindowScissor::Unclipped: here.window.reset(); break; // also below an outer Window Mask
    case WindowScissor::Nothing: here.window = std::array<int, 4>{0, 0, 0, 0}; break;
    case WindowScissor::Rect: here.window = s->lrtb(out); break;
    }
}

Mat4d Evaluator::billboard(const SceneContainer::LookAt &la, const Mat4d &world)
{
    // PB4F§3 [I]: the rotation is replaced at draw time; position and scaling stay.
    const Vec3d pos = world.mapPoint({0, 0, 0});
    const Vec3d s{world.mapVector({1, 0, 0}).length(), world.mapVector({0, 1, 0}).length(), world.mapVector({0, 0, 1}).length()};
    const CameraParams &cam = m_out.camera;
    const Mat4d c2w = cam.cameraToWorld();
    Vec3d x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    const Vec3d d = cam.position - pos;
    switch (la.axis) {
    case 0: { // X: about the x axis only
        const Vec3d q{0, d.y, d.z};
        if (q.length() > 1e-9) {
            z = q.normalized();
            y = cross(z, x).normalized();
        }
        break;
    }
    case 1: { // Y: about the y axis only
        const Vec3d q{d.x, 0, d.z};
        if (q.length() > 1e-9) {
            z = q.normalized();
            x = cross(y, z).normalized();
        }
        break;
    }
    case 3: // XY_CAMERA: +z toward the camera position
        if (d.length() > 1e-9) {
            z = d.normalized();
            x = cross({0, 1, 0}, z);
            x = x.length() > 1e-9 ? x.normalized() : Vec3d{1, 0, 0};
            y = cross(z, x).normalized();
        }
        break;
    default: // XY_SCREEN: the camera's orientation
        x = c2w.mapVector({1, 0, 0}).normalized();
        y = c2w.mapVector({0, 1, 0}).normalized();
        z = c2w.mapVector({0, 0, 1}).normalized();
        break;
    }
    double k = 1;
    if (la.keepSize) {
        // KEEP_SIZE: the size at the reference distance (the camera's to the
        // plane z = 0 along its view) is kept [I].
        const Vec3d view = c2w.mapVector({0, 0, -1}).normalized();
        const double ref = std::abs(dot(Vec3d{0, 0, 0} - cam.position, view));
        const double dist = std::abs(dot(pos - cam.position, view));
        if (ref > 1e-6 && dist > 1e-6)
            k = dist / ref;
    }
    Mat4d m = Mat4d::identity();
    const Vec3d axes[3] = {x * (s.x * k), y * (s.y * k), z * (s.z * k)};
    for (int col = 0; col < 3; ++col) {
        m.at(0, col) = axes[col].x;
        m.at(1, col) = axes[col].y;
        m.at(2, col) = axes[col].z;
    }
    m.at(0, 3) = pos.x;
    m.at(1, 3) = pos.y;
    m.at(2, 3) = pos.z;
    return m;
}

quint8 Evaluator::maskLayers() const
{
    // The usable layers (RK§1.5, measured): V3 with ENABLE_SHADOWS on has six —
    // layers 7 and 8 are dead for sources, targets and MASK_INVERT (whatever
    // SHADOW_TYPE says); V4 always has all eight, although NUMBER_OF_MASK_BITS
    // reads 6 there too.
    if (m_out.engine == RenderEngine::V4)
        return 0xFF;
    const codec::SceneSetting *sh = m_doc.globals.setting(QStringLiteral("ENABLE_SHADOWS"));
    return !sh || sh->value[0] != 0 ? 0x3F : 0xFF;
}

CameraParams Evaluator::camera() const
{
    const codec::SceneGlobals &g = m_doc.globals;
    CameraParams out;
    // Camera: the default camera + 1 unless given (RC§3).
    int index = m_opt.camera > 0 ? m_opt.camera - 1 : int(g.defaultCamera.present() ? g.defaultCamera.value : 0);
    if (index < 0 || index >= m_doc.cameras.size())
        index = 0;
    if (!m_doc.cameras.isEmpty()) {
        const codec::SceneCamera &cam = m_doc.cameras[index];
        out = CameraParams::fromScene(cam, g);
        for (const SceneChannel &ch : cam.channels) {
            const auto v = evaluate(ch);
            if (!v)
                continue;
            const QString prop = codec::fieldText(ch.property).toUpper();
            if (v->kind == ChannelValue::Position)
                out.position = v->vector;
            else if (prop == QLatin1String("ZOOM"))
                out.fovy = CameraParams::sceneAspect(g).verticalCut ? CameraParams::cutFovy(std::clamp(v->scalar, 0.0001, 179.999))
                                                                    : std::clamp(v->scalar, 0.0001, 179.999);
            else if (prop == QLatin1String("PAN"))
                out.pan = v->scalar;
            else if (prop == QLatin1String("TILT"))
                out.tilt = v->scalar;
            else if (prop == QLatin1String("TWIST"))
                out.twist = v->scalar;
        }
    }

    return out;
}

bool Evaluator::update(const LiveNode &n, const Mat4d &parentWorld, double parentAlpha, const std::optional<StageBinding> &parentShader,
                       int *v4Light)
{
    // The same computations as visit(), on the existing items.
    if (m_out.nodeState.value(&n, ~0ull) != (nodeState(n) ^ m_live.textureHookState(n) ^ (n.texture ? n.texture->revision * 0x9E3779B97F4A7C15ull : 0)))
        return false;
    if (!n.active)
        return true;
    if (!n.assetChildren.isEmpty())
        return false; // a geometry tree (R2i): its nodes are evaluated again
    const SceneContainer &c = *n.source;
    Mat4d local = n.localMatrix();
    m_live.adjustMatrix(n, local);
    const Mat4d world = expertMirrored(c, parentWorld * local);
    double alpha = n.alphaOn ? n.alpha : 1.0;
    m_live.adjustAlpha(n, alpha);
    const double here = parentAlpha * std::clamp(alpha, 0.0, 1.0);
    std::optional<StageBinding> shader = parentShader;
    if (n.shader)
        if (auto stage = m_live.shaderStage(n))
            shader = stage;
    if (c.hasV4Light && (!c.v4Light || !c.v4Light->active.present() || c.v4Light->active.value != 0)) {
        if (*v4Light >= m_out.v4Lights.size())
            return false;
        V4LightInfo &l = m_out.v4Lights[(*v4Light)++];
        l.position = world.mapPoint({0, 0, 0});
        l.direction = world.mapVector({0, 0, -1}).normalized();
        l.radius = (c.v4Light && c.v4Light->radius.present() ? c.v4Light->radius.value : 100.0) * Vec3d{world.at(0, 0), world.at(1, 0), world.at(2, 0)}.length();
        l.scale = {Vec3d{world.at(0, 0), world.at(1, 0), world.at(2, 0)}.length(), Vec3d{world.at(0, 1), world.at(1, 1), world.at(2, 1)}.length(),
                   Vec3d{world.at(0, 2), world.at(1, 2), world.at(2, 2)}.length()};
    }
    if (const auto parts = m_out.textPartsOf.constFind(&n); parts != m_out.textPartsOf.cend()) {
        // A text drawn in parts (TE§2.3, §3.3): the same parts, moved; their meshes follow the
        // per-character effects.
        const auto draw = m_live.textDraw(n, m_out.items[parts->first()].textFallback);
        if (!draw)
            return false;
        const bool merged = m_out.items[parts->first()].textMerged;
        if (merged && draw->merged.isEmpty())
            return false;
        const QList<TextPart> &list = merged ? draw->merged : draw->parts;
        int drawn = 0;
        for (const TextPart &part : list)
            drawn += part.mesh && part.mesh->vertexCount() > 0 ? 1 : 0;
        if (drawn != parts->size())
            return false;
        for (const int index : *parts) {
            DrawItem &item = m_out.items[index];
            if (item.textPart > list.size())
                return false;
            const TextPart &part = list[item.textPart - 1];
            if (!part.mesh || part.mesh->vertexCount() == 0 || bool(part.atlas) != (item.texture && item.texture->stream))
                return false;
            item.world = world;
            item.alpha = here * itemMaterialAlpha(item);
            item.shader = shader;
            if (part.mesh != item.mesh) {
                if (part.mesh->vertexAlpha != item.mesh->vertexAlpha || part.mesh->vertexTint != item.mesh->vertexTint)
                    return false;
                item.mesh = part.mesh;
                item.bounds = part.mesh->bounds();
            }
            const bool transparent = item.alpha < 1.0 - 1e-6 || (item.texture && item.texture->hasAlpha) || unitsTransparent(item) || item.mesh->vertexAlpha
                                  || stageLowersAlpha(item) || item.orderedAfterShadow;
            if (transparent != item.transparent && !item.maskSource)
                return false;
        }
    } else if (const auto it = m_out.itemOf.constFind(&n); it != m_out.itemOf.cend() && m_out.items[*it].particles) {
        // A particle item (SKA§34.1): the newest set, moved. A geometry of the same container drawn as
        // an item of its own takes the full evaluation (one item per node here).
        DrawItem &item = m_out.items[*it];
        const auto set = drawnParticles(n);
        if (!set || set->settings.space != item.particles->settings.space || set->image.cacheKey() != item.particles->image.cacheKey()
            || set->settings.flags != item.particles->settings.flags)
            return false;
        if (n.geometry.source != LiveGeometry::None && n.geometry.on && !(n.geometry.instance && set->publisher == n.geometry.instance.get())
            && !(n.rendererShader && n.rendererShaderOn && m_out.engine == RenderEngine::V4))
            if (auto mesh = m_live.drawMesh(n, nullptr); mesh && mesh->vertexCount() > 0)
                return false;
        placeParticles(item, *set, world);
        item.particles = set;
        if (m_out.engine == RenderEngine::V4)
            item.alpha = here;
        else
            item.alpha = here * itemMaterialAlpha(item), item.shader = shader;
    } else if (const auto it = m_out.itemOf.constFind(&n); it != m_out.itemOf.cend()) {
        DrawItem &item = m_out.items[*it];
        item.world = world;
        item.alpha = here * itemMaterialAlpha(item);
        item.shader = shader;
        const LiveGeometry &g = n.geometry;
        if (g.source == LiveGeometry::PluginGeometry || g.source == LiveGeometry::Asset || g.source == LiveGeometry::ImageQuad
            || g.source == LiveGeometry::BuiltInRect || g.source == LiveGeometry::Custom || g.isText()) {
            std::shared_ptr<const SkinPose> pose;
            auto mesh = g.isText() ? m_live.textMesh(n) : m_live.drawMesh(n, &pose);
            if (g.source == LiveGeometry::V4Text) {
                // A text drawn as a texture (TV§7.1) stays one while its picture is the same.
                const LiveScene::OffscreenText *off = m_live.offscreenText(n);
                if (bool(off) != item.textPicture)
                    return false;
                if (off) {
                    if (!item.texture || item.texture->image.cacheKey() != off->image.cacheKey())
                        return false;
                    mesh = off->mesh;
                }
            }
            if (!mesh || mesh->vertexCount() == 0)
                return false;
            if (mesh != item.mesh) {
                if (mesh->vertexColors != item.vertexColorReplaces || mesh->vertexAlpha != item.mesh->vertexAlpha
                    || mesh->vertexTint != item.mesh->vertexTint || mesh->note != item.mesh->note)
                    return false;
                item.mesh = mesh;
                item.skin = pose;
                item.bounds = pose ? skinnedBounds(*mesh, pose->matrices) : mesh->bounds();
            } else if (pose != item.skin) {
                item.skin = pose; // the bones moved: the same mesh in a new pose
                item.bounds = pose ? skinnedBounds(*mesh, pose->matrices) : mesh->bounds();
            }
        }
        const bool v4Material = item.material.kind == MaterialInfo::Phong || item.material.kind == MaterialInfo::Pbr;
        bool transparent = item.alpha < 1.0 - 1e-6 || (item.texture && item.texture->hasAlpha) || unitsTransparent(item) || stageLowersAlpha(item)
                        || (item.mesh->vertexAlpha && (!v4Material || item.mesh->vertexTint))
                        || item.material.alphaFresnelPower > 0
                        || (item.material.kind == MaterialInfo::Invisible && m_out.engine == RenderEngine::V4);
        if (item.sharp) {
            // A Sharp text (TV§7.1): its quads follow the per-character effects; it stays with
            // the blended items whatever its alpha.
            const auto sharp = m_live.sharpText(n);
            if (!sharp)
                return false;
            item.sharp = sharp;
            item.sharpOpaque = !transparent;
            transparent = true;
        }
        if (transparent != item.transparent && !item.maskSource)
            return false;
    } else if (n.geometry.source != LiveGeometry::None && n.geometry.on && !n.geometry.isText()) {
        // A geometry that was not drawn (no mesh then) may have one now.
        if (auto mesh = m_live.drawMesh(n, nullptr); mesh && mesh->vertexCount() > 0)
            return false;
    }
    if (!m_out.itemOf.contains(&n) && drawnParticles(n))
        return false; // a particle set that was not drawn (SKA§34.1)
    for (const LiveNode *k : n.children)
        if (!update(*k, world, here, shader, v4Light))
            return false;
    return true;
}

EvaluatedScene Evaluator::run()
{
    m_out.engine = m_live.engine();
    m_out.structure = m_live.structureRevision();
    m_out.outputSize = m_opt.outputSize.isEmpty() ? QSize(1920, 1080) : m_opt.outputSize;
    if (m_opt.v4)
        m_out.v4 = *m_opt.v4;
    else
        m_out.v4 = v4SettingsFrom(m_doc.globals); // the scene file's own (S§13)
    if (m_out.engine == RenderEngine::V4)
        m_out.environment = environment();

    m_out.camera = camera();
    const FrameCamera frameCamera(m_live, m_out.camera);

    // Render sequence (RQ§2): VIRTUAL 0 and OVERLAY 2 draw alike, FULLSCREEN 1, BACKGROUND_IMAGE 3;
    // AUTO_KEY 4 and the values not measured (LIBERO …) as AUTO_KEY. Outside AUTO_KEY the frame
    // starts as the background colour with the key BACKGROUND*COLOR*ALPHA (V3) or 0 (V4; 1 in
    // FULLSCREEN, whatever the alpha).
    if (const codec::SceneSetting *rs = m_doc.globals.setting(QStringLiteral("BACKGROUND*ALPHA"))) {
        const int v = int(rs->value[0]);
        m_out.renderSequence = v == 0 || v == 2 ? RenderSequence::Overlay
                             : v == 1           ? RenderSequence::Fullscreen
                             : v == 3           ? RenderSequence::BackgroundImage
                                                : RenderSequence::AutoKey;
    }
    if (m_out.renderSequence != RenderSequence::AutoKey) {
        const auto &bg = m_doc.globals.background;
        Color4 b = bg && bg->color.present() ? color(bg->color.value) : Color4{0, 0, 0, 1};
        if (m_out.engine == RenderEngine::V4)
            b[3] = m_out.renderSequence == RenderSequence::Fullscreen ? 1 : 0;
        else
            b[3] = bg && bg->alpha.present() ? std::clamp(double(bg->alpha.value), 0.0, 1.0) : 0.0;
        m_out.background = b;
    }

    // Classic scene lights (RM§2.1).
    for (const codec::SceneLight &l : m_doc.lights) {
        if (!l.active.present() || l.active.value == 0)
            continue;
        SceneLightInfo i;
        i.type = l.type.present() ? int(l.type.value) : SceneLightInfo::Infinite;
        i.position = vec(l.position.value);
        i.direction = vec(l.rotation.value);
        // The light's colour (0603): equal to the diffuse 0604 / 0.8, and what the
        // frames show (m3_l_color, m3_l_two; QUESTIONS.md R-I4). Default light: 0.8.
        if (l.material && l.material->color.present())
            i.diffuse = color(l.material->color.value);
        else if (l.material && l.material->diffuse.present())
            i.diffuse = color(l.material->diffuse.value);
        if (l.spotCutoff.present())
            i.cutoff = l.spotCutoff.value;
        if (l.spotExponent.present())
            i.exponent = l.spotExponent.value;
        m_out.lights.append(i);
    }

    m_maskLayers = maskLayers();
    if (const codec::SceneSetting *inv = m_doc.globals.setting(QStringLiteral("MASK_INVERT")))
        m_out.maskInvert = quint8(quint32(inv->value[0])) & m_maskLayers;
    m_out.items.reserve(m_live.nodes().size());
    m_out.drawGroups.reserve(m_live.nodes().size() + 1);
    m_out.drawGroups.append(DrawGroup{});
    prepareGlobalBuiltIns();
    emitBackground();
    Inherited root;
    for (const LiveNode *n : m_live.roots())
        visit(*n, root);
    m_out.opaqueCount = int(m_out.items.size());
    m_out.items += m_transparent;
    m_out.items += m_glow;
    for (DrawGroup &group : m_out.drawGroups)
        for (int &i : group.items)
            if (i < 0)
                i = m_out.opaqueCount + ~i;
    sortDrawItems(m_out);
    for (DrawItem &item : m_out.items) {
        // An Invisible catcher draws nothing of its own, so it shadows nothing either:
        // as a caster it would darken itself through its own shadow map (PIM§6.1) [I].
        if (item.material.kind == MaterialInfo::Invisible && m_out.engine == RenderEngine::V4)
            item.castsShadow = false;
    }
    if (m_out.engine == RenderEngine::V4) {
        bool shadowLight = false;
        for (const V4LightInfo &l : m_out.v4Lights)
            shadowLight = shadowLight || l.shadow;
        if (shadowLight && m_out.v4.shadows && m_out.v4.shadowType == 0)
            approximate(QStringLiteral("SHADOW_TYPE STENCIL drawn as shadow maps (V4)"));
    } else if (m_anyCaster || m_anyReceiver) {
        approximate(QStringLiteral("classic stencil shadows (Shadow Caster / Receiver) not drawn in V3 (R2-7)"));
    }
    indexItems(m_out);
    if (m_opt.forceWireframe)
        approximate(QStringLiteral("wireframe draw mode forced by the caller (R-I1)"));
    for (const QString &a : m_live.approximations())
        approximate(a);
    for (const QString &w : m_live.warnings())
        warn(w);
    // Live channels as DVEs (LI§4.2) and the image zones: composited in the output stage by the renderer.
    mediaComposite();
    return m_out;
}

void Evaluator::mediaComposite()
{
    const codec::SceneVideoGlobals &g = m_doc.globals.video;
    m_out.dves.clear();
    m_out.dvesOver.clear();
    // The Foreground graphics sit at their priority in the DVE order (GMA§2.5): channels after
    // them are drawn over the frame.
    m_out.channelPictures.clear();
    for (const codec::LiveChannelSettings &c : dveOrder(m_live.mediaChannels())) {
        if (c.kind == codec::MediaKind::Image) {
            // An Image channel (IC§4): its picture is the scene's own; none in a GFX channel's
            // scene and in front / back layer scenes (IC§4.8).
            if (!m_opt.imageChannels)
                continue;
            if (const EvaluatedScene::ScreenPicture p = imageChannelPicture(c); p.isSet())
                m_out.channelPictures.insert(c.channel, p);
        }
        (c.priority > g.foregroundPriority ? m_out.dvesOver : m_out.dves).append(c);
    }
    m_out.graphics = g.foregroundGraphics();
    m_out.showDveChannels = g.showDveChannels;
    auto picture = [&](const codec::SceneImageZone &z, const char *name) {
        EvaluatedScene::ScreenPicture p;
        if (!z.active || !z.hasImage)
            return p; // inactive: nothing drawn, as before (GMA§5: no user scene has one active)
        if (z.hasRef)
            p.image = imageForRef(z.imageRef);
        else if (z.picture > 0 && z.picture <= live::Channels)
            p.picture = z.picture; // Live, Clip or GFX (GFX§6: like any media asset)
        Q_UNUSED(name);
        return p;
    };
    m_out.backgroundPicture = picture(m_doc.globals.zones[size_t(codec::ImageZone::Background)], "Background");
    m_out.foregroundPicture = picture(m_doc.globals.zones[size_t(codec::ImageZone::Foreground)], "Foreground");
}

} // namespace

double SceneEvaluator::directorTime(const SceneDocument &doc, const QString &path, double stageTime)
{
    // Directors are stored pre-order with their child counts (S§12.1); the
    // path indexes children from $root.
    const auto &dirs = doc.directors;
    if (dirs.isEmpty() || path.isEmpty())
        return stageTime;
    double t = stageTime;
    int current = 0; // $root
    for (const QString &part : path.split(u'/', Qt::SkipEmptyParts)) {
        bool ok = false;
        const int want = part.toInt(&ok);
        if (!ok)
            break;
        // Walk the direct children of `current`.
        const int depth = dirs[current].depth + 1;
        int found = -1, n = 0;
        for (int i = current + 1; i < dirs.size() && dirs[i].depth >= depth; ++i) {
            if (dirs[i].depth != depth)
                continue;
            if (n++ == want) {
                found = i;
                break;
            }
        }
        if (found < 0)
            break;
        current = found;
        t -= dirs[current].offset.value;
    }
    return t;
}

EvaluatedScene SceneEvaluator::evaluate(SceneDocument &doc, AssetLibrary *assets, const EvalOptions &options)
{
    LiveOptions lo;
    lo.mode = options.plugins;
    lo.engine = options.engine;
    lo.classicShaderGuess = options.classicShaderGuess;
    lo.offlineSimulation = true; // a still frame: the particle simulation at exactly options.time (SKA§34.2)
    LiveScene live(doc, assets, lo);
    live.prepareFrame(options.animate, options.time);
    return Evaluator(live, options).run();
}

EvaluatedScene SceneEvaluator::evaluate(LiveScene &scene, const EvalOptions &options)
{
    return Evaluator(scene, options).run();
}

bool SceneEvaluator::update(LiveScene &live, const EvalOptions &options, EvaluatedScene &scene)
{
    Evaluator e(live, options);
    std::swap(e.out(), scene);
    bool ok = e.out().engine == live.engine() && e.out().structure == live.structureRevision() && !e.out().noFastUpdate;
    ok = ok && e.out().outputSize == (options.outputSize.isEmpty() ? QSize(1920, 1080) : options.outputSize); // Window Mask pixels (PWM§3)
    int v4Light = 0;
    const FrameCamera frameCamera(live, e.camera());
    if (ok)
        for (const LiveNode *n : live.roots())
            if (!(ok = e.update(*n, Mat4d::identity(), 1.0, std::nullopt, &v4Light)))
                break;
    if (ok && v4Light != e.out().v4Lights.size())
        ok = false;
    if (ok && options.v4)
        e.out().v4 = *options.v4;
    if (ok) {
        // The DVE settings and the image zones are scene values (LI§4.2, GMA§2.6): read again.
        e.mediaComposite();
        e.out().camera = e.camera();
        if (sortDrawItems(e.out()))
            indexItems(e.out());
    }
    if (ok && e.out().engine == RenderEngine::V4 && !e.out().environment) {
        e.out().environmentPending = false;
        e.out().environment = e.environment(); // prepared meanwhile on its worker
    }
    if (ok && !e.out().pendingMaterialEnvironments.isEmpty())
        ok = e.materialEnvironmentsPending(); // one is ready: the materials are evaluated again
    std::swap(e.out(), scene);
    return ok;
}

// A texture slot of a V4 material: the image, its sampler and the material's
// UV transform (R4M§5: every slot has its own sampler, all share the UV map).
static std::optional<TextureInfo> v4TextureOf(const codec::SceneV4Material::TextureSlot &slot, const std::array<double, 6> &affine, const V4MaterialSources &src)
{
    if (!slot.present())
        return std::nullopt;
    TextureInfo x;
    x.v4 = true;
    if (!slot.ref.present()) {
        // A Live channel in the slot (LI§3.2, §4.1).
        if (src.live) {
            src.live(slot.live, x);
        } else {
            x.image = live::placeholderImage(slot.live);
            x.hasAlpha = live::inactiveMode() == live::InactiveMode::Transparent;
        }
    } else {
        x.image = src.image ? src.image(slot.ref.value) : QImage();
    }
    if (x.image.isNull())
        return std::nullopt;
    if (!slot.ref.present()) {
        // hasAlpha set above (the no-signal picture of the configuration).
    } else if (src.hasAlpha) {
        x.hasAlpha = src.hasAlpha(x.image);
    } else if (x.image.hasAlphaChannel()) {
        const QImage a = x.image.convertToFormat(QImage::Format_RGBA8888);
        for (int y = 0; y < a.height() && !x.hasAlpha; ++y) {
            const uchar *p = a.constScanLine(y);
            for (int i = 0; i < a.width(); ++i)
                if (p[4 * i + 3] != 255) {
                    x.hasAlpha = true;
                    break;
                }
        }
    }
    x.linearMapping = false;
    const codec::SceneV4Sampler &sm = slot.sampler;
    x.clampU = sm.wrapU == 2;
    x.clampV = sm.wrapV == 2;
    x.filter = sm.magFilter == 1 ? TextureInfo::Nearest : TextureInfo::Linear;
    x.mipmaps = sm.mipFilter != 0 && x.filter != TextureInfo::Nearest;
    x.affine = affine;
    return x;
}

void evaluateV4Material(const codec::SceneV4Material &m, const V4MaterialSources &src, MaterialInfo *mat, std::optional<TextureInfo> *tex, V4Maps *maps)
{
    auto approximate = [&](const QString &reason) {
        if (src.approximate)
            src.approximate(reason);
    };
    auto v4Texture = [&](const codec::SceneV4Material::TextureSlot &slot, const std::array<double, 6> &a) { return v4TextureOf(slot, a, src); };
    const bool pbr = m.classId == codec::SceneV4Material::ClassPbr;
    auto f = [](const codec::Field<float> &x, double d) { return x.present() ? double(x.value) : d; };
    auto scaled = [&](const codec::Field<codec::Vec4> &c, const Color4 &d, const codec::Field<float> &intensity) {
        Color4 out = c.present() ? color(c.value) : d;
        const double k = f(intensity, 1);
        for (int i = 0; i < 3; ++i)
            out[size_t(i)] *= k;
        return out;
    };
    if (m.classId == codec::SceneV4Material::ClassInvisible) {
        // PIM§6.1: only the caught shadow is drawn; Texture Slots and the
        // material's own colour slots do not apply (PIM§4).
        mat->kind = MaterialInfo::Invisible;
        mat->base = m.shadowColor.present() ? color(m.shadowColor.value) : Color4{0, 0, 0, 1};
        mat->lit = true;
        mat->reflective = m.reflective.present() && m.reflective.value != 0;
        mat->roughness = std::clamp(f(m.roughness, 0), 0.0, 1.0);
        if (mat->reflective)
            approximate(QStringLiteral("Invisible material REFLECTIVE: screen-space reflection as a PBR surface, coverage = STRENGTH × SSR weight"));
        return;
    }
    if (pbr) {
        // R4M§2: PBR direct lighting and image-based lighting (R4E§3).
        mat->kind = MaterialInfo::Pbr;
        if (m.baseColor.present())
            mat->base = color(m.baseColor.value);
        mat->lit = true;
        mat->roughness = f(m.roughness, 1.0 / 3);
        mat->metallic = f(m.metallic, 0);
        mat->roughnessScale = f(m.roughnessScale, 1);
        mat->metallicScale = f(m.metallicScale, 1);
        mat->normalMapIntensity = f(m.normalMapIntensity, 1);
        mat->aoIntensity = f(m.aoIntensity, 1);
        mat->baseColorSrgb = !m.baseColorSrgb.present() || m.baseColorSrgb.value != 0;
        mat->emissive = scaled(m.emissiveColor, Color4{0, 0, 0, 1}, m.emissiveIntensity);
        if (m.emissiveColorFactor.present())
            for (int i = 0; i < 3; ++i)
                mat->emissive[size_t(i)] *= m.emissiveColorFactor.value[size_t(i)];
        mat->environmentIntensity = f(m.environmentIntensity, 1);
        mat->environmentRotation = f(m.environmentRotation, 0) * (180 / M_PI); // radians in the file (S§13.5)
        mat->alphaFresnelPower = std::max(0.0, f(m.alphaFresnelPower, 0));
        mat->refractiveIndex = std::max(0.0, f(m.refractiveIndex, 0));
        mat->reflective = m.reflective.present() && m.reflective.value != 0;
        if (m.alphaFresnelRange.present())
            mat->alphaFresnelRange = {double(m.alphaFresnelRange.value[0]), double(m.alphaFresnelRange.value[1])};
        // The ENVIRONMENT slot's image replaces the scene's environment for this
        // material (R4M§2.1, R4E§1).
        if (m.environmentMap.ref.present()) {
            if (src.environment)
                mat->environment = src.environment(m.environmentMap.ref.value);
        } else if (m.environmentMap.present()) {
            approximate(QStringLiteral("PBR ENVIRONMENT texture slot with a Live channel: the scene environment is used"));
        }
    } else {
        // R4M§3: Phong.
        mat->kind = MaterialInfo::Phong;
        if (m.color.present())
            mat->base = color(m.color.value);
        mat->lit = m.lit.present() ? m.lit.value != 0 : true;
        mat->shininess = f(m.shininess, 20);
        mat->v4Diffuse = scaled(m.diffuseColor, Color4{0.8, 0.8, 0.8, 1}, m.diffuseIntensity);
        mat->v4Ambient = scaled(m.ambientColor, Color4{0.2, 0.2, 0.2, 1}, m.ambientIntensity);
        mat->v4Specular = scaled(m.specularColor, Color4{0.2, 0.2, 0.2, 1}, m.specularIntensity);
        mat->emissive = scaled(m.emissiveColor, Color4{0, 0, 0, 1}, m.emissiveIntensity);
        mat->baseColorSrgb = !m.baseColorSrgb8.present() || m.baseColorSrgb8.value != 0;
    }
    // RT§3.2, about the pivots (0.5, 0.5): scale, rotate, post-scale, then
    // position and offset. ANGLE_UV rotates the image
    // counter-clockwise on screen, i.e. the coordinates clockwise.
    auto v2 = [](const codec::Field<codec::Vec2> &fld, double d0, double d1) {
        return fld.present() ? std::array<double, 2>{fld.value[0], fld.value[1]} : std::array<double, 2>{d0, d1};
    };
    const auto sc = v2(m.scaleUV, 1, 1), post = v2(m.postRotationScaleUV, 1, 1);
    const auto pos = v2(m.positionUV, 0, 0), off = v2(m.offsetUV, 0, 0);
    const double angle = m.angleUV.present() ? m.angleUV.value : 0;
    auto about = [](const Affine &a) { return affineMul(affineTranslate(0.5, 0.5), affineMul(a, affineTranslate(-0.5, -0.5))); };
    Affine a = about(affineScale(sc[0], sc[1]));
    a = affineMul(about(affineRotate(-angle)), a);
    a = affineMul(about(affineScale(post[0], post[1])), a);
    // POSITION_UV / OFFSET_UV 0.25 0.1 move the image left and down in the
    // frames (x4_pos, x4_offset), i.e. they are added (QUESTIONS.md R-I5).
    a = affineMul(affineTranslate(pos[0] + off[0], pos[1] + off[1]), a);
    const std::array<double, 6> affine = toRows(a);
    codec::SceneV4Material::TextureSlot colour;
    colour.ref = m.colorTextureRef;
    colour.live = m.colorTextureLive;
    colour.sampler = m.colorSampler;
    *tex = v4Texture(colour, affine);
    if (pbr) {
        maps->slot[V4Maps::Normal] = v4Texture(m.normalMap, affine);
        maps->slot[V4Maps::Roughness] = v4Texture(m.roughnessMap, affine);
        maps->slot[V4Maps::Metallic] = v4Texture(m.metallicMap, affine);
        maps->slot[V4Maps::Ao] = v4Texture(m.aoMap, affine);
        maps->slot[V4Maps::Emissive] = v4Texture(m.emissiveMap, affine);
        if (m.heightMap.present())
            approximate(QStringLiteral("PBR height map (parallax) not drawn (R2h)"));
    } else {
        maps->slot[V4Maps::Ambient] = v4Texture(m.ambientMap, affine);
        maps->slot[V4Maps::Diffuse] = v4Texture(m.diffuseMap, affine);
        maps->slot[V4Maps::Specular] = v4Texture(m.specularMap, affine);
        maps->slot[V4Maps::Emissive] = v4Texture(m.emissiveMap, affine);
    }
}

} // namespace obc::render
