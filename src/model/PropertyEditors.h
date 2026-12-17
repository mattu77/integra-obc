// Field tables of the M4 editors (specs/protocol/property-commands.md §3–§10,
// specs/ui/property-editors.md §3–§10) and the editor logic that is not a
// plain GET/SET: scaling lock, light cone ordering, editor classification
// from DATA_EX, undo-reply matching, refresh triggers. Pure, no I/O.
#pragma once

#include "PropertyModel.h"
#include "SceneTree.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace obc::props {

// --- enum tables ------------------------------------------------------------
namespace enums {
pv::EnumItems rotationOrder();      // XYZ ZYX ZXY YXZ YZX XZY (P§3.2)
pv::EnumItems keyRenderMode();      // P§4.3 / ui §4.2
pv::EnumItems expertRenderMode();   // P§4.4
pv::EnumItems expertDrawMode();     // NORMAL WIREFRAME OUTLINE
pv::EnumItems mirror();             // MIRROR_NONE MIRROR_X MIRROR_Y MIRROR_Z
pv::EnumItems drawLayer();          // -1 = Any (only value mapped, M4-G9)
pv::EnumItems shadeModel();
pv::EnumItems transparencyMode();
pv::EnumItems wrap();               // REPEAT CLAMP CLAMP_TO_BORDER
pv::EnumItems filter();             // NONE NEAREST LINEAR
pv::EnumItems anisotropic();        // 1 2 4 8 16
pv::EnumItems texGenMode();         // VERTEX LINEAR SPHERICAL REFLECTION
pv::EnumItems renderingMethod();    // AUTO OPAQUE TRANSPARENT
pv::EnumItems lightType();          // classic: LOCAL SPOT INFINITE
pv::EnumItems lightRotationMode();  // ROTATION DIRECTION
pv::EnumItems v4LightClass();       // DirectionalLight PointLight SpotLight AreaLight
pv::EnumItems cameraView();         // PERSPECTIVE ORTHOGONAL WINDOW
} // namespace enums

// --- field tables -----------------------------------------------------------
// Transformation (3D), P§3. Keys = paths: POSITION*X …, CENTER*Z (per-axis
// only, P§3.3), SCALING*LOCK, ROTATION_ORDER (on the container), INFO_STATE,
// OBJECT_TYPE.
QList<FieldDef> transformationFields();
QList<FieldDef> boxTransformationFields(); // P§3.6
QList<FieldDef> alphaFields();             // P§4.2 (the on/off dot is not a field)
QList<FieldDef> keyFields();               // P§4.3
QList<FieldDef> expertFields(bool classic); // P§4.4
QList<FieldDef> maskSourceFields();        // render/masks.md RK§2, §5
QList<FieldDef> maskTargetFields();
QList<FieldDef> shadowCasterFields();      // render/v4/r2h.md R4H§4.2
QList<FieldDef> shadowReceiverFields();
QList<FieldDef> lightLayerFields();        // R4H§8
QList<FieldDef> maskingFields();           // R4H§9
// B4f global built-ins (specs/plugins/b4f.md PB4F§1–§10).
QList<FieldDef> glowFields();
QList<FieldDef> clipperTargetFields();
QList<FieldDef> lookAtFields();
QList<FieldDef> windowMaskFields();
QList<FieldDef> instancingFields();
QList<FieldDef> projectorFields();
QList<FieldDef> projectionTargetFields();
QList<FieldDef> virtualWindowFields();
QList<FieldDef> extrusionFields();         // specs/plugins/b4a.md PB4A§1.2, object #c*EXTRUSION
// Texture Slot (specs/plugins/ts.md PTS§8.4): the slot list (SLOTS GET, the OBC
// extension) and the fields of one slot (SLOTS*$<name>*…).
QList<FieldDef> textureSlotFields();
QList<FieldDef> textureSlotFields(const QString &slot);
pv::EnumItems textureSlotColorModes(); // in the guide's groups, see textureSlotColorGroups
QList<int> textureSlotColorGroups();   // the first item index of each group after the first
QStringList parseSlotNames(const QString &slotsGet); // "a \"q r\" b" → a, q r, b
QList<FieldDef> classicMaterialFields();   // P§5.1
QList<FieldDef> phongFields();             // P§5.2, §5.3
QList<FieldDef> pbrFields();               // P§5.2, §5.4
QList<FieldDef> invisibleFields();         // specs/plugins/im.md PIM§2, §7.5
QList<FieldDef> classicTextureFields();    // P§6.1
QList<FieldDef> cameraRowFields();         // name, lock, control, vis, view (camera list)
QList<FieldDef> cameraFields();            // P§7, object #S*CAMERA<n>
QList<FieldDef> sceneLightFields();        // P§8.1, object #S*LIGHT<n>
QList<FieldDef> v4LightFields();           // P§8.2, object #c*LIGHT
QList<FieldDef> sceneSettingsFields();     // P§9, object #S
QList<FieldDef> textV4Fields();            // P§10.1, object #c*GEOM
// The faces of a V4 text whose font effects have rows (TV§10 "Font Effects"): the first four.
inline constexpr int kTextV4EffectFaces = 4;
// P§10.2 and, with `effects`, the tabs of the Classic Text Editor (render/text-effects.md
// TE§9), object #c*GEOM. Without: the fields a classic text has in a V4 scene, where the
// effects are not drawn.
QList<FieldDef> classicTextFields(bool effects = true);
// The `<line>.<column>` position (TE§7.1: line from 1, column from 0, in characters) of the
// cursor at UTF-16 index `cursor` of `text`.
QString classicTextPosition(const QString &text, int cursor);
QList<FieldDef> containerFields();         // NAME, GUI_COLOR_INDEX (object #c)

// Image maps of the V4 materials, in UI order (ui §6.2).
QStringList phongMaps(); // COLOR AMBIENT DIFFUSE SPECULAR EMISSIVE
QStringList pbrMaps();   // COLOR EMISSIVE NORMAL ROUGHNESS METALLIC AMBIENT_OCCLUSION HEIGHT ENVIRONMENT
QString mapLabel(const QString &map);
// The 7 sampler fields of one map (P§5.2): <MAP>*WRAP_U … <MAP>*BORDER_COLOR.
QList<FieldDef> samplerFields(const QString &map, bool pbr);

// --- transformation logic ---------------------------------------------------
enum class ScaleLock { Locked, Single, Proportional };
// SCALING*LOCK value <-> mode: 0 = L, 1 = S, 2 = P; anything else shows as S
// (P§3.4, M4-G3).
ScaleLock scaleLockFromEngine(int v);
int scaleLockToEngine(ScaleLock m);
// Axis writes for a new value of one scaling axis under the lock (the lock
// is GUI-side behaviour, P§3.4): L sets all three, P scales the other two by
// new/old (like L when old is 0), S only this axis.
QList<QPair<int, double>> scalingWrites(ScaleLock mode, int axis, double newValue, const double current[3]);
// Coordinate space of the Transformation editor (P§3.5).
enum class CoordSpace { Parent, Local, World };
// POSITION*X -> W_POSITION*X / L_POSITION*X; other paths unchanged.
QString spacePath(CoordSpace space, const QString &path);

// Light cone ordering for V4 spot lights (the engine does not enforce it,
// P§8.2): writes for a new outer or inner angle so that inner <= outer, both
// in 0..180.
QList<QPair<QString, double>> coneWrites(const QString &key, double value, double inner, double outer);

// --- container panel --------------------------------------------------------
enum class EditorKind {
    Transformation,
    BoxTransformation,
    Alpha,
    Key,
    Expert,
    MaskSource,
    MaskTarget,
    ShadowCaster,
    ShadowReceiver,
    LightLayer,
    Masking,
    TextureSlot,
    Glow,
    ClipperTarget,
    LookAt,
    ZSortPriority,
    WindowMask,
    Instancing,
    InstancingProducer,
    Projector,
    ProjectionTarget,
    VirtualWindow,
    Extrusion,
    MaterialClassic,
    MaterialPhong,
    MaterialPbr,
    MaterialInvisible, // specs/plugins/im.md PIM§7.5
    Texture,
    LightV4,
    TextV4,
    TextClassic,
    GeometryPlugin,
    FunctionPlugin,
    ShaderPlugin, // a classic shader plugin (`#c*SHADER`, specs/plugins/shaders.md): the generated page
    Script, // a container's script parameters (script/sg.md VSG§5)
    None, // generic "no editor yet" page with the on/off switch
};
// Classifies one `{type-id kind location}` group of `#c*DATA_EX GET 0`.
EditorKind classify(const ContainerData::Property &p);
QString editorKindName(EditorKind k);
// The plugin id of a plugin property ("BUILT_IN*GEOM*Rectangle"), from the
// DATA_EX type id.
QString pluginIdOf(const ContainerData::Property &p);
// The TreeItem used for the icon of a DATA_EX property, preferring the row's
// own item of the same kind (same icons as the tree, ui §1.2).
TreeItem iconItemFor(const ContainerData::Property &p, const QList<TreeItem> &rowItems);
// Undo labels for the on/off dots (ui §1.2 [I]).
QString activationLabel(const ContainerData::Property &p, bool on);

// --- refresh policy (P§2.3, §12.2) -----------------------------------------
// Locations named by an UNDO / REDO reply: the restored objects and the
// remembered locations.
QStringList undoReplyLocations(const QString &payload);
// True when one of `locations` is the same as, under or above one of the
// editor objects (prefix on a '*' boundary).
bool touchesAny(const QStringList &locations, const QStringList &objects);

struct RefreshTrigger {
    enum class Kind { None, UndoRedoUpdate, IconChanged, ContainerTransformation, ContainerRebuilt, AnimatorTick };
    Kind kind = Kind::None;
    QString object;   // ICON_CHANGED: "#11366"
    QString location; // ICON_CHANGED: "#c*MATERIAL_DEFINITION"; container messages: "#c"
};
// Parses the text after "0 COMMAND ".
RefreshTrigger parseRefreshTrigger(const QString &text);

} // namespace obc::props
