// Typed model of a scene's `Data` unit (specs/format/scene-data.md, cited S§n).
//
// The model is a view onto the element tree: every decoded value remembers
// the element it came from. encode() writes every decoded value back into its
// element and serializes the tree, so decode -> encode is byte-identical, and
// edits change values in place (the "template" writer of S§15). Everything the
// model does not interpret stays in the tree as it was read.
#pragma once

#include "AssetId.h"
#include "ElementStream.h"
#include "LiveChannels.h"

#include <QByteArray>
#include <QJsonObject>
#include <QHash>
#include <QList>
#include <QString>

#include <array>
#include <memory>
#include <optional>

namespace obc::codec {

using Vec2 = std::array<float, 2>;
using Vec3 = std::array<float, 3>;
using Vec4 = std::array<float, 4>;
using UVec2 = std::array<quint32, 2>;

// A decoded value and the leaf element it is written back to. `el` is null
// when the element is absent or its payload did not have the expected shape;
// such a field is neither reported nor written.
template<typename T> struct Field {
    Element *el = nullptr;
    T value{};
    bool present() const { return el != nullptr; }
};
using StringField = Field<QByteArray>; // u16 length + bytes (UTF-8 in 5.x, S§2)

QString fieldText(const StringField &f);

struct SceneHandle { // Bézier handle 0240 (S§12.4.1)
    Element *el = nullptr;
    Field<float> leftBias, leftWeight, rightBias, rightWeight;
    Field<quint32> leftMode, rightMode, lockMode;
};

struct SceneKey { // S§12.4
    Element *el = nullptr;
    quint16 tag = 0;      // 05B9, 05B3, 05C4, 05C2, 05C3, 05B7
    StringField name;
    Field<double> time;   // seconds
    Field<float> scalar;  // float keys, position keys (distance along the path)
    Field<quint32> integer; // int keys (05BD of an 02AC channel, plugins B1): i32 value
    Field<quint8> flag;   // bool keys (05B3)
    Field<Vec3> vector;   // rotation / scaling keys (boxed)
    Field<quint32> vectorLock; // scaling keys: 0681
    QList<SceneHandle> handles; // 0240, or 05BA/05BB/05BC
};

struct ScenePathPoint { // 0614 (S§12.5)
    Element *el = nullptr;
    Field<Vec3> position;
    Field<Vec3> leftTangent, rightTangent;
    StringField keyName;
};

struct SceneChannel { // 02A0 (S§12.3)
    Element *el = nullptr;
    Field<quint32> channelClass;
    quint16 classTag = 0;
    StringField name;
    StringField property;
    StringField director; // director index path, "0", "0/0"
    Field<quint8> preSwing, postSwing, preLoop, postLoop, preLoopInfinite, postLoopInfinite;
    Field<quint32> preLoopCount, postLoopCount;
    Field<quint32> loopType; // 02D5: 0 LOOP_FROM_ZERO, 1 LOOP_FROM_FIRST_KEYFRAME
    QList<SceneKey> keys;
    QList<ScenePathPoint> path;
    QList<SceneChannel> axes; // X, Y, Z of a split position, rotation or scaling channel; R, G, B (, A) of a split colour channel (S§12.3)
};

struct SceneTransform { // object 07B0 (S§7)
    Element *el = nullptr;
    Field<Vec3> position;
    Field<Vec3> rotation;
    Field<Vec3> scaling;
    Field<quint32> scalingLock;
    Field<Vec3> center; // stored negated
    Field<Vec3> unknown07B3;
    QList<SceneChannel> channels;
};

struct SceneMaterial { // object 0600 (S§9.1)
    Element *el = nullptr;
    // 0602 ambient, 0604 diffuse, 0605 emission, 0608 specular, 0603 colour
    // (S§9.1 as corrected for the renderer, QUESTIONS.md R-F1).
    Field<Vec4> ambient, diffuse, specular, emission, color;
    Field<float> shininess, alpha;
    Field<quint8> lit;
};

struct SceneTexture { // object 0770 (S§9.2)
    Element *el = nullptr;
    Field<quint32> mapping, environment, wrap; // 1 linear / 2 vertex; GL enums
    Field<quint32> quality;                    // 077B: 1 pixel, 2 linear, 3 mipmap
    Field<Vec2> scale, position;
    Field<Vec2> center;   // 0772
    Field<Vec3> rotation; // 077C, degrees
    Field<Vec4> constantColor;
    Field<quint32> imageRef; // 078B/0004, index into link list 2
    // Multitexturing (render/multitexture.md MTX§2): 0783 unit − 1 (0 … 3), 0784 inheritable,
    // 0785 INTERPOLATE blend factor / 100, 0786 source unit − 1 as i32 (0xFFFFFFFF = ALL).
    Field<quint32> unit;
    Field<quint8> inheritable;
    Field<float> blendFactor;
    Field<quint32> sourceUnit;
    // 078B/0778: a built-in media asset name instead of a reference
    // (live-inputs.md LI§3.1, "BUILT_IN*IMAGE*LIVE1"); liveChannel = its picture
    // number: Live n → n, Clip n → 32 + n (clip-channels.md CL§3.1), 0 for other kinds
    // (GFX …: kept, not drawn).
    QString builtInImage;
    int liveChannel = 0;
    // 078B/0001/0590: an inline image "Dynamic" (render/dynamic-texture.md DT§1): its source
    // kind 0B00 (1 sub-scene, 2 procedural; 0 none) and the stored picture (0592/0591: size,
    // GL format, pixels bottom-up).
    quint32 dynamicKind = 0;
    quint32 dynamicWidth = 0, dynamicHeight = 0, dynamicFormat = 0;
    QByteArray dynamicPixels;
    bool hasImage() const { return imageRef.present() || liveChannel > 0 || dynamicKind != 0; }
    QList<SceneChannel> channels; // POSITION*X … (S§12.3)
};

struct ScenePluginParam { // S§8.5
    StringField name;
    Field<quint32> type;
    Element *valueEl = nullptr; // the value element, if the kind has one
    quint16 valueTag = 0;
    QByteArray value; // raw payload of the value element

    float toFloat() const;
    qint32 toInt() const;
    bool toBool() const;
    QString toText() const; // STRING, TEXT, IMAGE, CONTAINER (plugins B1)
    QString typeName() const; // "float", "int", … as in the vectors
    void setFloat(float f);
    void setInt(qint32 i);
    void setText(const QString &s);
};

// A V4 renderer shader plugin (SKA§34.4) in the container's material slot 1, as a material definition of
// class 0x0146 (RenderSystemMaterialPlugin) whose table key 1 holds the plugin instance, class 0x0147
// (plugins/particles.md §5.3 [V]): <0007 [1] <0410 <0006 [u16 0, u32 0x0146]> <0600 <0007 [1] <0410
// <0006 [u16 0, u32 0x0147]> <2027 <0623 name> <0624 parameters> trailer>>> trailer>>>; slot 2 = 1.
inline constexpr quint32 kRendererShaderMaterialClass = 0x0146, kRendererShaderInstanceClass = 0x0147;

struct ScenePlugin { // 0524 / 04E1 (S§8.3, §8.4)
    Element *el = nullptr;
    StringField name;
    Field<quint8> active; // 0621: FUNCTION*<Name>*ACTIVE (a shader's is the container's 0336)
    QList<ScenePluginParam> params;
    QList<SceneChannel> channels;
    ScenePluginParam *param(const QString &name);
};

struct SceneGeometry { // 030D (S§8)
    enum Kind { Owned, AssetReference };
    // Values of 0572 (S§8.2); 6 also holds the built-in POLYGON, 11 / 12 the
    // built-in QUAD / RECT (seen in the render probes, QUESTIONS.md R-I15).
    enum GeometryKind : quint32 {
        Merged = 0, Imported = 1, ClassicText = 2, ImageQuad = 3, Plugin = 4, VectorShapes = 6, V4Text = 9,
        BuiltInQuad = 11, BuiltInRect = 12
    };
    Kind kind = Owned;
    Element *el = nullptr; // 0581 for owned geometry
    StringField name;
    Field<quint32> geometryKind;
    std::optional<ScenePlugin> plugin;
    StringField text; // V4 text, 20F4 key 1
    StringField classicText;         // kind 2: 0500/0550/056E, with the trailing "\n"
    Field<UVec2> classicOrientation; // kind 2: 0557 horizontal (1 left, 2 right, 3 centre), vertical (6 first line, 3 centre)
    Field<quint32> assetRef; // 030F/0004
};

struct SceneAlpha { // 0220 (S§9.3)
    Element *el = nullptr;
    Field<float> value; // 0..1
    QList<SceneChannel> channels;
};

// Expert 0308 › 0460 (S§9.5, specs/plugins/roll-expert.md PRX§2) [V]; ACTIVE is
// the container's 0309 flag (SceneContainer::expertActive).
struct SceneExpert {
    Element *el = nullptr; // 0460
    Field<quint8> backside;          // 0461 BACKSIDE ("Disable Backface Culling")
    Field<quint8> twoSidedLighting;  // 0222 TWOSIDED_LIGHTING
    Field<quint8> wireframe;         // 0465 DRAW_MODE WIREFRAME
    Field<quint8> outline;           // 0464 DRAW_MODE OUTLINE
    Field<float> wireframeWidth;     // 0466 WIREFRAME_WIDTH
    Field<quint8> zbufferDraw;       // 0467 ZBUFFER_DRAW (1)
    Field<quint8> zbufferRead;       // 046d ZBUFFER_READ (0)
    Field<quint8> lineAntialias;     // 0463 LINE_ANTIA (1)
    Field<quint8> exactPicking;      // 046c EXACT_PICKING (1)
    Field<quint8> separateSpecular;  // 0468 SEPARATE_SPECULAR (0)
    Field<quint32> lights;           // 0462 LIGHTS bit mask (bit n−1 = light n, 0xFF)
    Field<quint32> renderMode;       // 0469 RENDER_MODE (1 BLEND, 0 ADD, …)
    Field<quint32> transparencyMode; // 046a TRANSPARENCY_MODE (0 BLEND, 1 MASK, …)
    Field<quint32> shadeModel;       // 046b low byte SHADE_MODEL (1 SMOOTH, 0 FLAT), byte 1 = 0x1D
    Field<quint32> drawLayer;        // 046e DRAW_LAYER (i32, −1)
    Field<quint32> multisampleMask;  // 046f TRANSPARENT_MULTISAMPLE_MASK (0)
    Field<quint32> mirror;           // 0221 MIRROR (0 NONE, 1 X, 2 Y, 3 Z)
    Field<quint8> blendingEnabled;   // table key 1 BLENDING_ENABLED (1)
    Field<quint8> programPointSize;  // table key 3 USE_PROGRAM_POINT_SIZE (0)
    Field<quint8> gbufferWrite;      // table key 4 GBUFFER_WRITE_ENABLED (1)
};

// Key 0311 › 05A0 (S§9.4, specs/plugins/b4f.md PB4F§5) [V]: read only; ACTIVE is the
// container's 0312 flag (SceneContainer::keyActive).
struct SceneKeyFunction {
    Element *el = nullptr; // 05A0
    Field<quint8> drawRgb;           // 05A5 DRAW_RGB (1)
    Field<quint8> drawKey;           // 05A4 DRAW_KEY (1)
    Field<quint8> alphaAsKeyOnly;    // 05A1 AAKO (0)
    Field<quint8> automaticAlpha;    // 05A3 AUTOMATIC_ALPHA (1)
    Field<float> alpha;              // 05A2 ALPHA / 100 (1)
    Field<quint32> renderMode;       // 05A6 RENDER_MODE (0 ADD)
    Field<quint8> secondKey;         // 05A7
    Field<quint8> combineWithBgKey;  // 05A8
    Field<quint8> drawDepthOnly;     // 05A9
    Field<quint8> separateDepthPass; // 05AA
};

// Sampler block of a V4 texture slot (S§9.6, key 11 of Phong): read only.
struct SceneV4Sampler {
    bool present = false;
    quint32 magFilter = 2, minFilter = 2, mipFilter = 2; // 1 nearest, 2 linear
    quint32 wrapU = 0, wrapV = 0;                         // 0 repeat, 2 clamp
};

struct SceneV4Material { // container slot 1 (S§9.6)
    static constexpr quint32 ClassPbr = 0x0116, ClassPhong = 0x0153, ClassInvisible = 0x0128;
    Element *el = nullptr; // 0600
    quint32 classId = 0;
    QList<SceneChannel> channels; // S§12.3
    struct Entry {
        quint32 key = 0;
        Element *value = nullptr; // 0410
    };
    QList<Entry> table;
    QList<quint32> textureRefs; // 0770/0777/0004 found in the table
    // Phong keys (render R1): 19 diffuse colour, 2 LIT, 10 colour texture,
    // 11 its sampler, 6 ANGLE_UV (radians), 7 SCALE_UV, 42
    // POST_ROTATION_SCALE_UV, 8 OFFSET_UV, 44 POSITION_UV; 12 the base
    // colour (`COLOR`, inferred from the m4_calib vector, QUESTIONS.md R-I2).
    Field<Vec4> color, diffuseColor;
    Field<quint8> lit;
    Field<quint32> colorTextureRef;
    int colorTextureLive = 0; // the colour slot holds a Live / Clip picture (LI§3.2, CL§3.1)
    SceneV4Sampler colorSampler;
    Field<float> angleUV;
    Field<Vec2> scaleUV, postRotationScaleUV, offsetUV, positionUV;
    // PBR key 11: base colour.
    Field<Vec4> baseColor;

    // Milestone R2 (render/v4/materials.md R4M§4, scene-data.md §9.6): the
    // lit-material parameters and the texture slots of both classes. A slot
    // is a `0770/0777/0004` reference index; its sampler sits in the
    // companion key.
    struct TextureSlot {
        Field<quint32> ref;
        int live = 0; // a Live channel in the slot (class 0x0126, LI§3.2)
        SceneV4Sampler sampler;
        bool present() const { return ref.present() || live > 0; }
    };
    // PBR (0x0116): 0x08 EMISSIVE_INTENSITY, 0x09 ROUGHNESS_FACTOR (=
    // OFFSET), 0x0A METALLIC_FACTOR (= OFFSET), 0x2A / 0x2B ROUGHNESS_SCALE /
    // METALLIC_SCALE [I order], 0x0C EMISSIVE_COLOR, 0x2C
    // EMISSIVE_COLOR_FACTOR, 0x15 NORMAL_MAP_INTENSITY, 0x29 BASE_COLOR_SRGB (u32), 0x1B
    // REFLECTIVE (u8), 0x16 REFRACTIVE_INDEX, 0x17 ALPHA_FRESNEL_POWER, 0x18
    // ALPHA_FRESNEL_RANGE; UV 0x0E SCALE_UV, 0x13 OFFSET_UV, 0x40
    // POST_ROTATION_SCALE_UV, 0x42 POSITION_UV. S§13.5 [V]: 0x1A is
    // ENVIRONMENT_INTENSITY / 100 and 0x0F ENVIRONMENT_ROTATION (radians);
    // AO_INTENSITY is taken as 0x30 [I] (R4M§4: 0x15 / 0x30 [?]) and the
    // PBR ANGLE_UV has no known key.
    Field<float> roughness, metallic, roughnessScale, metallicScale, emissiveIntensity, normalMapIntensity, aoIntensity,
        environmentIntensity, refractiveIndex, alphaFresnelPower;
    Field<float> environmentRotation; // PBR 0x0F, radians (S§13.5)
    Field<Vec4> emissiveColor, emissiveColorFactor;
    Field<Vec2> alphaFresnelRange;
    Field<quint32> baseColorSrgb; // PBR key 0x29 (u32)
    Field<quint8> baseColorSrgb8; // Phong key 0x1D (u8) [I]
    Field<quint8> reflective;
    // PBR slots 0x01 AMBIENT_OCCLUSION, 0x02 COLOR, 0x03 NORMAL, 0x04
    // ROUGHNESS, 0x05 METALLIC [I], 0x06 ENVIRONMENT [I], 0x0D EMISSIVE, 0x14
    // HEIGHT, 0x1F SPECULAR_MASK [I]; samplers 0x20 … 0x28 in that key order.
    // The COLOR slot of both classes is `colorTextureRef` / `colorSampler`.
    TextureSlot aoMap, normalMap, roughnessMap, metallicMap, environmentMap, emissiveMap, heightMap, specularMaskMap;
    // Phong (0x0153): 1 SHININESS, 0x0F / 0x10 AMBIENT_COLOR / _INTENSITY,
    // 0x14 DIFFUSE_INTENSITY (colour: key 19), 0x17 / 0x18 SPECULAR_COLOR /
    // _INTENSITY, 0x1B / 0x1C EMISSIVE_COLOR / _INTENSITY (the emissive pair
    // is stored in `emissiveColor` / `emissiveIntensity`); slots 0x0D
    // AMBIENT, 0x11 DIFFUSE, 0x15 SPECULAR, 0x19 EMISSIVE (samplers key + 1).
    Field<float> shininess, ambientIntensity, diffuseIntensity, specularIntensity;
    Field<Vec4> ambientColor, specularColor;
    TextureSlot ambientMap, diffuseMap, specularMap;
    // Invisible (0x0128, plugins/im.md PIM§3.1) [V]: 1 SHADOW_COLOR (boxed
    // colour), 2 REFLECTIVE (u8, in `reflective`), 3 ROUGHNESS (f32, in
    // `roughness`), then the common trailer.
    Field<Vec4> shadowColor;
};

// A V4 container light (container slot 3, `05E0` key/value table; lights.md
// R4L§7, scene-data.md §11.2). The class id names the type.
struct SceneV4Light {
    static constexpr quint32 ClassDirectional = 0x0120, ClassPoint = 0x011F, ClassSpot = 0x0121, ClassArea = 0x0122;
    Element *el = nullptr; // 05E0
    quint32 classId = 0;
    Field<Vec4> color;                                       // key 1
    Field<float> intensity, diffuseIntensity, specularIntensity; // 2, 0x0A, 0x0B
    Field<float> radius, innerConeAngle, outerConeAngle;    // 4, 6, 7 (radians)
    Field<quint8> ltcEnabled;                                // 0x0E [I] (AreaLight)
    Field<quint8> active;                                    // the container's slot flag, key 4 (LIGHT*ACTIVE)
    // R2h (render/v4/r2h.md R4H§4.1, S§13.6) [V]: 0x0C LAYER, 0x0E
    // SHADOW_ENABLED (Directional / Point / Spot; the same key as the area
    // light's LTC flag), 0x0F SHADOW_CASCADES, 0x12 / 0x13 polygon offset
    // factor / units, 0x14 SHADOW_CASCADES_LAMBDA, 0x18 PURE_SHADOW_LIGHT,
    // 0x19 SHADOW_LIGHT_MASK (0 … 1).
    Field<quint32> layer, shadowCascades;
    Field<quint8> shadowEnabled, pureShadowLight;
    Field<float> polygonOffsetFactor, polygonOffsetUnits, cascadesLambda, shadowLightMask;
};

struct SceneScript { // 0704 shape (S§14.1)
    Element *el = nullptr;
    StringField source;
};

struct SceneContainer { // 0300 (S§6)
    Element *el = nullptr;
    StringField name;
    StringField uuid;
    Field<quint8> active, colorLabel, locked;
    Field<quint32> rotationOrder;           // 034E: 0 XYZ, 1 ZYX, 2 ZXY, 3 YXZ, 4 YZX, 5 XZY
    SceneTransform transform;               // 07B0
    std::optional<SceneTransform> transformCopy; // V4 slot 26 (S§6.2)
    std::optional<SceneMaterial> material;  // 0314
    std::optional<SceneTexture> texture;    // 0322
    Field<quint8> textureActive;            // 0323
    std::optional<SceneAlpha> alpha;        // 0302
    Field<quint8> alphaActive;              // 0303
    std::optional<SceneGeometry> geometry;  // 030D
    Field<quint8> geometryActive;           // 030E
    bool hasKey = false, hasExpert = false; // 0311, 0308
    std::optional<SceneKeyFunction> key;    // 0311 › 05A0 (S§9.4)
    Field<quint8> keyActive;                // 0312
    std::optional<SceneExpert> expert;      // 0308 › 0460 (S§9.5, PRX§2)
    Field<quint8> expertActive;             // 0309
    QList<ScenePlugin> functions;           // 030C
    std::optional<ScenePlugin> shader;      // 0335 → 0A80, classic shader slot (plugins B1)
    Field<quint8> shaderActive;             // 0336: SHADER*ACTIVE, directly before 0335 (PSH§2.6)
    std::optional<SceneV4Material> v4Material; // slot 1
    Field<quint32> v4MaterialRef;           // slot 1 as a reference <0004 [i]> → list 2: an MD asset (S§6.2)
    // A V4 renderer shader plugin (BUILT_IN*RENDERER_SHADER*<Name>, kind RENDERER_SHADER, ABI 1.22 SKA§34.4):
    // the 2027 item of a class-0x0146 material definition in slot 1 / flag 2 (kRendererShaderMaterialClass,
    // particles.md §5.3 [V]). Other slot-1 data is untouched.
    std::optional<ScenePlugin> rendererShader;
    Field<quint8> rendererShaderActive;     // slot 2 (the material slot's flag)
    Field<Vec4> v4LightColor;               // slot 3, 05E0 key 1
    bool hasV4Light = false;
    std::optional<SceneV4Light> v4Light;    // slot 3 (render R2)
    Field<quint32> subsceneRef;             // slot 23
    std::optional<SceneScript> script;
    // Mask Source 0305 / 0304 › 0261, Mask Target 0307 / 0306 › 0262
    // (S§6.1, render/masks.md RK§4); a container has at most one.
    struct Mask {
        Element *el = nullptr; // 0261 / 0262
        Field<quint32> layers, inherited, forceVisible; // 0260, 0263, 0264
    };
    Field<quint8> maskSourceActive, maskTargetActive;
    std::optional<Mask> maskSource, maskTarget;
    // Shadow Caster 031F / 031E, Shadow Receiver 0321 / 0320 (S§6.1, §13.6;
    // render/v4/r2h.md R4H§4.2) [V elements, I placement]: the elements are
    // children of the object; the caster's CLIPPING is the table 071D (keys 1
    // near, 2 far).
    struct ShadowCaster {
        Element *el = nullptr; // 031E
        Field<quint8> autoFading;  // 0711
        Field<Vec4> color;         // 0712: RGB, A = ALPHA / 100
        Field<quint32> layers;     // 0713 (bit n−1 = layer n)
        Field<quint32> lights;     // 0714 (bit n−1 = light n)
        Field<float> clipNear, clipFar; // 071D keys 1, 2
    };
    struct ShadowReceiver {
        Element *el = nullptr; // 0320
        Field<float> alpha, keyValue;                       // 0716, 071A (/ 100)
        Field<quint8> clipping, culling, drawKey, show;     // 0717, 0718, 0719, 071C
        Field<quint32> layers;                              // 071B
    };
    Field<quint8> shadowCasterActive, shadowReceiverActive; // 031F, 0321
    std::optional<ShadowCaster> shadowCaster;
    std::optional<ShadowReceiver> shadowReceiver;
    // V4 container built-ins in property slots (S§6.2, §13.6; R4H§8–10) [V],
    // each followed by its active flag: Light Layer slot 0x0D (class 0x0132,
    // table 2021 key 1 MASK), Masking slot 0x0F (0x0133, 2022 keys 1
    // TONEMAP, 2 GAMMA), Texture Slot 0x1B (0x016A, table 202C; its slots
    // class 0x016B, table 202D).
    struct LightLayer {
        Element *el = nullptr; // 2021
        Field<quint32> mask;
    };
    struct Masking {
        Element *el = nullptr; // 2022
        Field<float> tonemap, gamma;
    };
    struct TextureSlot {
        Element *el = nullptr; // 202D
        StringField name;                         // key 1
        Element *texture = nullptr;               // key 2 (0410: empty 0006, or class 0x011B + 0770)
        Field<quint32> textureRef;                // its 0770/0777/0004
        Field<quint32> target, blendColor, blendAlpha; // 4, 0x0C, 0x0D
        Field<float> blendFactor;                 // 5
        Field<quint8> srgb;                       // 0x12
        // The rest of the 202D keys (specs/plugins/ts.md PTS§7).
        Element *sampler = nullptr;               // 3 (69 raw bytes: FILTER_MIN/MAG/MIP, WRAP_U/V, ANISOTROPIC; kept as is)
        Field<float> angle;                       // 6, radians
        Field<Vec2> offset, scale, scalingPivot, rotationPivot; // 7, 8, 9, 0x0A
        Field<quint32> texGen;                    // 0x0B
        Field<quint32> swizzle[4];                // 0x0E–0x11
        Field<float> axisRotationU, axisRotationV; // 0x13, 0x14, radians
        Field<quint8> preserveAspect, autoSwizzle, premultiply; // 0x15, 0x16, 0x1A
        Field<Vec2> postRotationScale, postRotationScalingPivot, position; // 0x17, 0x18, 0x19
    };
    std::optional<LightLayer> lightLayer;
    std::optional<Masking> masking;
    bool hasTextureSlots = false;
    QList<TextureSlot> textureSlots; // bottom to top (file order) [I]
    Field<quint8> lightLayerActive, maskingActive, textureSlotActive; // slots 0x0E, 0x10, 0x1C
    // B4f global built-ins (specs/plugins/b4f.md PB4F§1–§10) [V fields], read
    // for the renderer; `active` folds the flag field (S§3.1) / slot flag in.
    struct Glow {
        bool active = true;
        float blurWidth = 17, strength = 1, objectStrength = 0;
        qint32 useColor = 0, drawTexture = 0, textured = 0;
        Vec4 color{0.8f, 0.8f, 0.8f, 1}; // COLOR's diffuse (0C07 › 0600 › 0604)
    };
    struct LookAt {
        bool active = true;
        quint32 autoRotation = 0, axis = 2; // NONE / BILLBOARD / FOLLOW_PATH; X / Y / XY_SCREEN / XY_CAMERA
        bool keepSize = false;
    };
    struct WindowMask {
        bool active = true;
        float x = 0, y = 0, width = 10, height = 10; // % of the output, (0, 0) top-left
        bool track = false;
        quint32 origin = 3;    // PREVIOUS / NEXT / FIRSTCHILD / CUSTOM
        QString trackObject;   // the tree path of CUSTOM ("2/1")
        QList<SceneChannel> channels; // S§12.3
    };
    struct Projector {
        bool active = true;
        float fovy = 45;
        quint32 layers = 0xFF;
        bool show = true;
    };
    struct ProjectionTarget {
        bool active = true;
        quint32 layers = 1;
        bool applyMaterial = true;
    };
    std::optional<Glow> glow;                         // 0346 / 0345 › 0C00
    std::optional<quint32> clipperPlanes;             // 032E / 032F › 0810 › 0811 (active only)
    std::optional<LookAt> lookAt;                     // 0329 / 0328 › 0830
    bool priority = false;                            // 031A / 0319 (active)
    std::optional<WindowMask> windowMask;             // 0332 / 0331 › 0A00
    std::optional<Projector> projector;               // 031D / 031C › 0664
    std::optional<ProjectionTarget> projectionTarget; // 031B / 0327 › 0660
    bool instancing = false, instancingProducer = false, virtualWindow = false; // slots 0x13, 0x15, 0x1F (stored only)
    QList<SceneChannel> channels;           // 0223 of the container
    QList<SceneContainer> children;

    QString nameText() const { return fieldText(name); }
    // Sets a value in both transformation copies (S§7: writers update both).
    void setPosition(const Vec3 &p);
    void setRotation(const Vec3 &r);
    void setScaling(const Vec3 &s);
    void setName(const QString &n);
    void setUuid(const QString &u);
};

// Scene settings with a file field (S§13.1, §13.4, §13.5; render/masks.md
// RK§3): one row per `#S*` property path. `where` names the holder, `id` the
// element id (Globals) or the key/value table key; `scale`: wire value =
// file value × scale. The native interpreter serves these rows from the
// file and the renderer reads them for a loaded scene (render/V4Settings.h).
struct SceneSettingKey {
    const char *prop;
    enum Where : quint8 {
        Globals,       // a child of 06B0 › 06B0
        GlobalsTable,  // 06B0 › 06B0 key/value table (0007)
        PostTable,     // globals key 13 › 202E (S§13.4)
        DocumentTable, // the 0690 key/value table (S§13.3, §13.5)
        CameraElement, // a child of a camera 0270 (S§13.6)
        CameraTable,   // camera key 2 › 202F (S§13.6, the DoF parameters)
    } where;
    quint32 id;
    enum Kind : quint8 {
        U8,     // bool / small int
        U32,
        F32,
        F32x2,  // two f32 (an x y pair)
        F32x3,
        Enum,   // u32 index into `enums`
        Bit16,  // u16 field, `bit` set = 1
        Layers, // u32 layer bit set (bit n-1 = layer n)
        Coded,  // u32 code by name: `enums` holds "NAME=code" pairs; any other code reads -1
    } kind;
    double scale = 1;
    const char *enums = nullptr; // Enum: names by stored value, space-separated ("-" = none); Coded: "NAME=code" pairs
    quint32 bit = 0;
};
// Coded rows: the code of a name, the name of a code (null when the row has none).
std::optional<quint32> sceneSettingCode(const SceneSettingKey &k, const QString &name);
QString sceneSettingCodeName(const SceneSettingKey &k, quint32 code);
const SceneSettingKey *sceneSettingKeys(int *count);
const SceneSettingKey *findSceneSetting(const QString &prop);
// The camera rows (S§13.6; render/v4/r2h.md R4H§6), by the property path
// under `#S*CAMERAn*` ("DEFOCUS*FSTOP", "FOCAL_PLANE_INTERNAL").
const SceneSettingKey *cameraSettingKeys(int *count);
const SceneSettingKey *findCameraSetting(const QString &prop);
Element *cameraSettingElement(Element *camera, const SceneSettingKey &k);
// The value element of a row in a document (0690), or null when absent.
Element *sceneSettingElement(Element *document, const SceneSettingKey &k);
const Element *sceneSettingElement(const Element *document, const SceneSettingKey &k);

struct SceneSetting {
    const SceneSettingKey *key = nullptr;
    Element *el = nullptr;
    std::array<double, 3> value{}; // wire units (scale applied); [0] unless F32x2 / F32x3
    // The value in the wire's words: 0 / 1, integers, %.17g floats, enum
    // names, the layer list ("2 5").
    QString text() const;
};
// Reads / writes one row's element (wire units).
std::optional<std::array<double, 3>> readSceneSetting(const Element *el, const SceneSettingKey &k);
void writeSceneSetting(Element *el, const SceneSettingKey &k, const std::array<double, 3> &v);
// Layer bit set ↔ "1 3 8" (RK§2.1: bits 0 … 7 only).
QString layerSetText(quint32 bits);

struct SceneCamera { // 0270 (S§10)
    Element *el = nullptr;
    Field<Vec3> position, rotation;
    Field<Vec2> fov;
    Field<quint32> view;
    StringField name;
    Field<Vec4> orthoFrustum;
    Field<Vec2> centerShift; // 0286, CENTER_SHIFT_X/Y
    QList<SceneChannel> channels;
    // Every cameraSettingKeys() row present (depth of field, R4H§6).
    QList<SceneSetting> settings;
    const SceneSetting *setting(const QString &prop) const;
};

struct SceneLight { // 05E0 (S§11.1)
    Element *el = nullptr;
    Field<Vec3> position, rotation;
    std::optional<SceneMaterial> material;
    Field<quint32> type; // 1 local, 2 spot, 3 infinite
    Field<quint8> active;
    Field<float> spotCutoff, spotExponent; // 05E2 (half-angle, degrees), 05E3
    StringField name;
};

struct SceneDirector { // 0429 (S§12.2)
    Element *el = nullptr;
    StringField name;
    Field<double> offset;
    Field<quint8> reverse, autoStart;
    Field<quint32> childCount; // 0430 after the entry
    int depth = 0;             // 0 = $root
    QList<SceneKey> events;    // 042A/02CE keys
};

struct SceneGlobals { // 06B0 (S§13.1) and document fields (S§13.2, §13.3)
    Field<quint32> defaultCamera;
    Field<float> cameraNear, cameraFar, aspect;
    std::optional<SceneMaterial> background;
    Field<quint32> renderEngine;     // document key 11: 4 = V4, 3 = V3
    Field<quint8> initializeOnLoad;  // 06CA
    StringField infoText;            // 06CF
    Field<quint8> globalIllumination; // 1950
    // Document key 0x0C: a V4 texture slot (class 0x011B, S§9.7) with the
    // scene's environment image ENVIRONMENT_MAP (render v4/ibl.md R4E§1) [I:
    // the only reference holder at document level in vs2, which references
    // its environment image; read only].
    Field<quint32> environmentMapRef;
    // Every SceneSettingKey row present in the file (render settings, masks).
    QList<SceneSetting> settings;
    // The 32 Live channels of 06E4 (live-inputs.md LI§3.4) followed by the 32 Clip
    // channels (clip-channels.md CL§3.2): index = picture − 1; defaults without a record.
    QList<LiveChannelSettings> live;
    // The scene video globals of 06E4 › 1000 and the image zones 0697 / 069A / 6606 / 06FE
    // (ui/global-media-assets.md GMA§3.1); index = ImageZone.
    SceneVideoGlobals video;
    std::array<SceneImageZone, 4> zones;
    const SceneSetting *setting(const QString &prop) const;
};

// Material object 0600 (S§9.1), shared with material assets (asset-data.md §4).
SceneMaterial decodeMaterialObject(Element *material);
void writeMaterialObject(const SceneMaterial &m);
QJsonObject materialToJson(const SceneMaterial &m);
// A V4 material object 0600 of class `cls` (S§9.6), shared with MATERIAL_DEFINITION
// assets (their Data root 0600); the result points into `m`.
SceneV4Material decodeV4MaterialObject(Element *m, quint32 cls);

// Typed views of single elements (the native runtime and the render mirror
// work on element trees they own; NR§1). A container's view does not decode
// its children (they are 07C5 siblings, S§5).
SceneContainer decodeContainerElement(Element *container); // 0300
// The containers of a tree 07C0 › 07C0 › 07C3 › 07C5 with their children
// (the scene's own tree, and the tree of a merged / imported geometry, AD§3).
QList<SceneContainer> decodeContainerTree(Element *tree07C0);
void writeContainerElement(const SceneContainer &c);       // values back into their elements
QList<SceneChannel> decodeChannelList(Element *list);       // 0223
void writeChannelList(const QList<SceneChannel> &list);
ScenePlugin decodePluginElement(Element *plugin);           // 0524 / 04E1 / 0A80

class SceneDocument
{
public:
    // Decodes an unframed, untokenized `Data` unit; `references` is the blob's
    // link list 2 (or the archive item's reference entries), used to resolve
    // 0004 indices.
    static std::optional<SceneDocument> decode(QByteArrayView dataUnit, const QList<AssetId> &references = {},
                                               QString *error = nullptr);
    SceneDocument(SceneDocument &&) = default;
    SceneDocument &operator=(SceneDocument &&) = default;

    // A document over an existing element tree (`root`: the stream root
    // with one 0690 child), as decode() builds it from bytes.
    static std::optional<SceneDocument> fromRoot(Element root, const QList<AssetId> &references = {},
                                                 QString *error = nullptr);
    // Re-decodes one container after its element was replaced in place
    // (`*c.el = …`); the decoded children are kept.
    static void redecodeContainer(SceneContainer &c);
    // The same for a camera (0270) or a scene light (05E0) replaced in place,
    // and for the globals after 06B0 or a document scalar changed.
    static void redecodeCamera(SceneCamera &c);
    static void redecodeLight(SceneLight &l);
    void redecodeGlobals();
    // Decodes the whole typed model again from the element tree (after edits
    // of elements in place); pointers into the previous model are invalid.
    bool redecode(QString *error = nullptr) { return decodeAll(error); }

    // Writes every decoded value back and serializes the element tree.
    QByteArray encode();

    Element &root() { return *m_root; }
    const Element &root() const { return *m_root; }
    Element *document() { return m_doc; } // 0690

    QList<AssetId> references;
    QList<SceneContainer> containers; // roots, in tree order
    QList<SceneCamera> cameras;
    QList<SceneLight> lights;
    // The six scene clipper planes (0690 › 06AE › 06AE › 0812, PB4F§2.2).
    struct ClipperPlane {
        bool active = false, reverse = false, show = false, track = false;
        Vec3 position{0, 0, 0}, rotation{0, 0, 0};
        QString trackObject; // the tree path ("1")
    };
    QList<ClipperPlane> clippers;
    QList<SceneDirector> directors; // pre-order, $root first
    SceneGlobals globals;
    quint64 globalsRevision = 0; // grows with every redecodeGlobals (the renderers' media-channel caches)
    // The hub image each Image channel shows (channel 1 … 32 → the image's id), given by the
    // host that resolved the record's IMAGE string and holds the image resident
    // (specs/render/image-channels.md IC§4.2, §4.3); not part of the file.
    QHash<int, AssetId> channelImages;
    // The Viz version that last wrote the scene (VersionUnit::lastVizVersion of its VERSION
    // unit), given by the host that loaded it; empty: none known (OBC-made, no VERSION). A 3.x
    // writer stored TextBG results of its own text box (RX§1.5.4); not part of the file.
    QString vizVersion;
    std::optional<SceneScript> script;
    QList<ScenePlugin> scenePlugins; // the scene's function list (DataPool, …; plugins B1)

    // Depth-first search by name ("a" or a "/"-separated path from a root).
    SceneContainer *findContainer(const QString &nameOrPath);
    QList<SceneContainer *> allContainers();

    // Model as JSON in the layout of specs/format/vectors/scene/*.json.
    QJsonObject toJson() const;

    // Structural edits (S§15 step 2): they change the element tree and
    // re-decode, so pointers into the model are invalidated.
    // Copies a container (with its children) after `after`; gives every copied
    // container a new uuid. Returns false if not found.
    bool duplicateContainer(const QString &path, const QString &newName);
    // Several copies at once (in the order of `newNames`, after the original), decoded once.
    bool duplicateContainer(const QString &path, const QStringList &newNames);
    bool removeContainer(const QString &path);

    static QString newContainerUuid();

private:
    SceneDocument() = default;
    bool decodeAll(QString *error);
    void sync();

    std::unique_ptr<Element> m_root;
    Element *m_doc = nullptr;
};

} // namespace obc::codec
