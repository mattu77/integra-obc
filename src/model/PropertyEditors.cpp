#include "PropertyEditors.h"

#include "engine/ReplyParser.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace obc::props {

namespace {

QVariant rgba(double r, double g, double b, double a = 1.0)
{
    return QVariant::fromValue(QList<double>{r, g, b, a});
}

QVariant pair(double u, double v)
{
    return QVariant::fromValue(QList<double>{u, v});
}

QVariant triple(double x, double y, double z)
{
    return QVariant::fromValue(QList<double>{x, y, z});
}

pv::EnumItems items(std::initializer_list<std::pair<const char *, const char *>> list)
{
    pv::EnumItems out;
    for (const auto &[n, l] : list)
        out.append({QString::fromLatin1(n), QString::fromUtf8(l)});
    return out;
}

// GMA§1: the engine's LIST items with the GUI's labels ("Live 1", "Clip 1", "GFX 1", "Inactive";
// GMA-Q5 for the clip and GFX labels).
pv::EnumItems vbiSourceItems()
{
    pv::EnumItems out;
    for (const char *kind : {"LIVE", "CLIP"})
        for (int n = 1; n <= 32; ++n)
            out.append({QStringLiteral("%1%2").arg(QLatin1String(kind)).arg(n),
                        QStringLiteral("%1 %2").arg(QLatin1String(kind[0] == 'L' ? "Live" : "Clip")).arg(n)});
    return out;
}

pv::EnumItems gfxOutputItems()
{
    pv::EnumItems out{{QStringLiteral("INACTIVE"), QStringLiteral("Inactive")}};
    for (int n = 1; n <= 32; ++n)
        out.append({QStringLiteral("GFX%1").arg(n), QStringLiteral("GFX %1").arg(n)});
    return out;
}

pv::EnumItems stereoModeItems()
{
    return items({{"NONE", "None"},
                  {"CONFIG", "Config"},
                  {"OVER_UNDER_LEFT_TOP", "Over Under Left Top"},
                  {"OVER_UNDER_RIGHT_TOP", "Over Under Right Top"},
                  {"SIDE_BY_SIDE_LEFT_FIRST", "Side By Side Left"},
                  {"SIDE_BY_SIDE_RIGHT_FIRST", "Side By Side Right"}});
}

const char *axisName(int i)
{
    static const char *n[] = {"X", "Y", "Z"};
    return n[i];
}

} // namespace

// ---------------------------------------------------------------------------
// enums

namespace enums {

pv::EnumItems rotationOrder()
{
    return items({{"XYZ", "XYZ"}, {"ZYX", "ZYX"}, {"ZXY", "ZXY"}, {"YXZ", "YXZ"}, {"YZX", "YZX"}, {"XZY", "XZY"}});
}

pv::EnumItems keyRenderMode()
{
    return items({{"ADD", "Add"},
                  {"BLEND", "Blend"},
                  {"ONE_MINUS_SRC_ALPHA", "Blend (Premultiplied Alpha)"},
                  {"SUBTRACT", "Subtract"},
                  {"REV_SUBTRACT", "Rev-Subtract"},
                  {"MAX", "Max"},
                  {"MIN", "Min"}});
}

pv::EnumItems expertRenderMode()
{
    pv::EnumItems out = items({{"ADD", "Add"},
                               {"BLEND", "Blend"},
                               {"BLEND_PMA", "Blend (Premultiplied Alpha)"},
                               {"REV_SUBTRACT", "Rev-Subtract"},
                               {"SUBTRACT", "Subtract"},
                               {"MULTIPLY", "Multiply"},
                               {"REV_MULTIPLY", "Rev-Multiply"},
                               {"MIN", "Min"},
                               {"MAX", "Max"}});
    static const char *adv[][2] = {{"ADV_MULTIPLY", "Multiply"},       {"ADV_SCREEN", "Screen"},
                                   {"ADV_OVERLAY", "Overlay"},         {"ADV_DARKEN", "Darken"},
                                   {"ADV_LIGHTEN", "Lighten"},         {"ADV_COLORDODGE", "Color Dodge"},
                                   {"ADV_COLORBURN", "Color Burn"},    {"ADV_HARDLIGHT", "Hard Light"},
                                   {"ADV_SOFTLIGHT", "Soft Light"},    {"ADV_DIFFERENCE", "Difference"},
                                   {"ADV_EXCLUSION", "Exclusion"},     {"ADV_LINEARDODGE", "Linear Dodge"},
                                   {"ADV_LINEARBURN", "Linear Burn"},  {"ADV_VIVIDLIGHT", "Vivid Light"},
                                   {"ADV_LINEARLIGHT", "Linear Light"}, {"ADV_PINLIGHT", "Pin Light"},
                                   {"ADV_HARDMIX", "Hard Mix"},        {"ADV_SUBTRACT", "Subtract"},
                                   {"ADV_HSLHUE", "HSL Hue"},          {"ADV_HSLSATURATION", "HSL Saturation"},
                                   {"ADV_HSLCOLOR", "HSL Color"},      {"ADV_HSLLUMINOSITY", "HSL Luminosity"}};
    for (const auto &a : adv)
        out.append({QString::fromLatin1(a[0]), QStringLiteral("Advanced: ") + QString::fromLatin1(a[1])});
    return out;
}

pv::EnumItems expertDrawMode()
{
    return items({{"NORMAL", "Normal"}, {"WIREFRAME", "Wireframe"}, {"OUTLINE", "Outline"}});
}

pv::EnumItems mirror()
{
    return items({{"MIRROR_NONE", "None"}, {"MIRROR_X", "X"}, {"MIRROR_Y", "Y"}, {"MIRROR_Z", "Z"}});
}

pv::EnumItems drawLayer()
{
    return items({{"-1", "Any"}});
}

pv::EnumItems shadeModel()
{
    return items({{"FLAT", "Flat"}, {"SMOOTH", "Smooth"}});
}

pv::EnumItems transparencyMode()
{
    return items({{"BLEND", "Blend"}, {"MASK", "Mask"}, {"FASTEST", "Fastest"}, {"HIGH_QUALITY", "High Quality"}});
}

pv::EnumItems wrap()
{
    return items({{"REPEAT", "Repeat"}, {"CLAMP", "Clamp"}, {"CLAMP_TO_BORDER", "Clamp to Border"}});
}

pv::EnumItems filter()
{
    return items({{"NONE", "None"}, {"NEAREST", "Nearest"}, {"LINEAR", "Linear"}});
}

pv::EnumItems anisotropic()
{
    return items({{"1", "1x"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}});
}

pv::EnumItems texGenMode()
{
    return items({{"VERTEX", "Vertex"}, {"LINEAR", "Linear"}, {"SPHERICAL", "Spherical"}, {"REFLECTION", "Reflection"}});
}

pv::EnumItems renderingMethod()
{
    return items({{"AUTO", "Auto"}, {"OPAQUE", "Opaque"}, {"TRANSPARENT", "Transparent"}});
}

pv::EnumItems lightType()
{
    return items({{"LOCAL", "Local"}, {"SPOT", "Spot"}, {"INFINITE", "Infinite"}});
}

pv::EnumItems lightRotationMode()
{
    return items({{"ROTATION", "Rotation"}, {"DIRECTION", "Direction"}});
}

pv::EnumItems v4LightClass()
{
    return items({{"DirectionalLight", "Directional"}, {"PointLight", "Point"}, {"SpotLight", "Spot"}, {"AreaLight", "Area"}});
}

pv::EnumItems cameraView()
{
    return items({{"PERSPECTIVE", "Perspective"}, {"ORTHOGONAL", "Orthogonal"}, {"WINDOW", "Window"}});
}

} // namespace enums

// ---------------------------------------------------------------------------
// field tables

QList<FieldDef> transformationFields()
{
    QList<FieldDef> f;
    struct G {
        const char *path;
        const char *label;
        double def;
    };
    for (const G &g : {G{"POSITION", "Position", 0.0}, G{"ROTATION", "Rotation", 0.0}, G{"SCALING", "Scale", 1.0},
                       G{"CENTER", "Pivot", 0.0}}) {
        const QString base = QLatin1String(g.path);
        const QStringList comps{base + QStringLiteral("*X"), base + QStringLiteral("*Y"), base + QStringLiteral("*Z")};
        for (int a = 0; a < 3; ++a) {
            const QString path = QStringLiteral("%1*%2").arg(QLatin1String(g.path), QLatin1String(axisName(a)));
            FieldDef fd = FieldDef::number(path, QStringLiteral("%1 %2").arg(QLatin1String(g.label), QLatin1String(axisName(a))),
                                           g.def);
            // Position / rotation / scaling are keyed as a whole vector (A§4.3, §11.2); the pivot is not animatable.
            if (base != QLatin1String("CENTER"))
                fd.animated(QStringLiteral("TRANSFORMATION"), base, comps);
            f << fd;
        }
    }
    f << FieldDef::integer(QStringLiteral("SCALING*LOCK"), QStringLiteral("Scale Lock"), 0, 0, 8);
    f << FieldDef::enumeration(QStringLiteral("ROTATION_ORDER"), QStringLiteral("Rotation Order"),
                               enums::rotationOrder(), QStringLiteral("XYZ"))
             .on(Base::Container)
             .undoAt(UndoScope::Container);
    f << FieldDef::text(QStringLiteral("INFO_STATE"), QStringLiteral("Container Info")).on(Base::Container);
    f << FieldDef::text(QStringLiteral("OBJECT_TYPE"), QStringLiteral("Transformation Type"));
    return f;
}

QList<FieldDef> boxTransformationFields()
{
    QList<FieldDef> f;
    f << FieldDef::number(QStringLiteral("X"), QStringLiteral("X"), 0.0)
      << FieldDef::number(QStringLiteral("Y"), QStringLiteral("Y"), 0.0)
      << FieldDef::number(QStringLiteral("Z"), QStringLiteral("Z"), 0.0)
      << FieldDef::number(QStringLiteral("WIDTH"), QStringLiteral("Width"), 1920.0)
      << FieldDef::number(QStringLiteral("HEIGHT"), QStringLiteral("Height"), 1080.0)
      << FieldDef::number(QStringLiteral("DEPTH"), QStringLiteral("Depth"), 2.0)
      << FieldDef::integer(QStringLiteral("Z_INDEX"), QStringLiteral("Z-Index"), 0)
      // "Specify Viewport" = NOT INHERIT, "Specify Source Box" = NOT AUTO ([I] M4-G9)
      << FieldDef::boolean(QStringLiteral("VIEWPORT*INHERIT"), QStringLiteral("Specify Viewport"), false).inverted()
      << FieldDef::number(QStringLiteral("VIEWPORT*WIDTH"), QStringLiteral("Viewport Width"))
      << FieldDef::number(QStringLiteral("VIEWPORT*HEIGHT"), QStringLiteral("Viewport Height"))
      << FieldDef::number(QStringLiteral("VIEWPORT*DEPTH"), QStringLiteral("Viewport Depth"))
      << FieldDef::boolean(QStringLiteral("SOURCE_BOX*AUTO"), QStringLiteral("Specify Source Box"), false).inverted();
    for (const char *n : {"MIN_X", "MAX_X", "MIN_Y", "MAX_Y", "MIN_Z", "MAX_Z"}) {
        const QString s = QString::fromLatin1(n);
        f << FieldDef::number(QStringLiteral("SOURCE_BOX*") + s,
                              (s.startsWith(QLatin1String("MIN")) ? QStringLiteral("Min ") : QStringLiteral("Max "))
                                  + s.right(1));
    }
    f << FieldDef::boolean(QStringLiteral("GEOMETRY_AWARE_SCALING"), QStringLiteral("Geometry-aware Scaling"), true);
    f << FieldDef::text(QStringLiteral("OBJECT_TYPE"), QStringLiteral("Transformation Type"));
    return f;
}

QList<FieldDef> alphaFields()
{
    return {FieldDef::number(QStringLiteral("ALPHA"), QStringLiteral("Alpha"), 100.0, 0, 100)
                .animated(QStringLiteral("ALPHA"), QStringLiteral("ALPHA"))};
}

QList<FieldDef> keyFields()
{
    return {FieldDef::boolean(QStringLiteral("DRAW_RGB"), QStringLiteral("Draw RGB"), true),
            FieldDef::boolean(QStringLiteral("DRAW_KEY"), QStringLiteral("Draw Key"), true),
            FieldDef::boolean(QStringLiteral("AUTOMATIC_ALPHA"), QStringLiteral("Automatic Alpha"), true),
            FieldDef::number(QStringLiteral("ALPHA"), QStringLiteral("Alpha"), 100.0, 0, 100),
            FieldDef::boolean(QStringLiteral("AAKO"), QStringLiteral("Alpha as Key Only"), false),
            FieldDef::enumeration(QStringLiteral("RENDER_MODE"), QStringLiteral("Render Mode"), enums::keyRenderMode(),
                                  QStringLiteral("ADD")),
            FieldDef::boolean(QStringLiteral("COMBINE_WITH_BG_KEY"), QStringLiteral("Combine with BG Chroma Key"), false),
            FieldDef::boolean(QStringLiteral("DRAW_DEPTH_ONLY"), QStringLiteral("Depth Information Only"), false),
            FieldDef::boolean(QStringLiteral("SEPARATE_DEPTH_PASS"), QStringLiteral("Separate Depth Render Pass"), false)};
}

// A mask layer set ("1 3 8", RK§2.1): sent and read as the plain list.
static FieldDef layerSet(const QString &path, const QString &label, const QString &def)
{
    FieldDef f = FieldDef::rawString(path, label);
    f.def = def;
    return f;
}

QList<FieldDef> maskSourceFields()
{
    return {layerSet(QStringLiteral("LAYER"), QStringLiteral("Layer"), QStringLiteral("1")),
            FieldDef::boolean(QStringLiteral("INHERITED"), QStringLiteral("Inherited"), true),
            FieldDef::boolean(QStringLiteral("FORCE_VISIBLE"), QStringLiteral("Force Visible"), false)};
}

QList<FieldDef> maskTargetFields()
{
    return {layerSet(QStringLiteral("LAYER"), QStringLiteral("Layer"), QStringLiteral("1"))};
}

// R2h built-ins (render/v4/r2h.md R4H§4.2, §8–10) [V commands, D labels].
QList<FieldDef> shadowCasterFields()
{
    return {FieldDef::color(QStringLiteral("COLOR"), QStringLiteral("Color"), rgba(0, 0, 0), false),
            FieldDef::number(QStringLiteral("ALPHA"), QStringLiteral("Alpha"), 30.0, 0, 100),
            FieldDef::boolean(QStringLiteral("AUTO_FADING"), QStringLiteral("Auto Fading"), true),
            layerSet(QStringLiteral("LAYER"), QStringLiteral("Layer"), QStringLiteral("1 2 3 4 5 6 7 8")),
            layerSet(QStringLiteral("LIGHTS"), QStringLiteral("Lights"), QStringLiteral("1"))};
}

QList<FieldDef> shadowReceiverFields()
{
    return {FieldDef::number(QStringLiteral("ALPHA"), QStringLiteral("Alpha"), 100.0, 0, 100),
            FieldDef::number(QStringLiteral("KEY_VALUE"), QStringLiteral("Key Value"), 100.0, 0, 100),
            FieldDef::boolean(QStringLiteral("CLIPPING"), QStringLiteral("Clipping"), true),
            FieldDef::boolean(QStringLiteral("CULLING"), QStringLiteral("Culling"), true),
            FieldDef::boolean(QStringLiteral("SHOW"), QStringLiteral("Show"), true),
            FieldDef::boolean(QStringLiteral("DRAW_KEY"), QStringLiteral("Draw Key"), false),
            layerSet(QStringLiteral("LAYER"), QStringLiteral("Layer"), QStringLiteral("1"))};
}

QList<FieldDef> lightLayerFields()
{
    return {FieldDef::integer(QStringLiteral("MASK"), QStringLiteral("Mask"), 1, 0, 4294967295.0)};
}

// Texture Slot (PTS§8.4): the slot names in stored order (OBC extension SLOTS GET, PTS§8.2).
QList<FieldDef> textureSlotFields()
{
    return {FieldDef::text(QStringLiteral("SLOTS"), QStringLiteral("Slots"))};
}

pv::EnumItems textureSlotColorModes()
{
    // The guide's groups: Basic, Lightening, Darkening, Contrast, Inversion; then DECAL (PTS§4).
    return items({{"KEEP", "Keep"}, {"REPLACE", "Replace"}, {"AVERAGE", "Average"}, {"NORMAL", "Normal"},
                  {"ADD", "Add"}, {"LIGHTEN", "Lighten"}, {"SCREEN", "Screen"}, {"COLORDODGE", "Color Dodge"},
                  {"LINEARDODGE", "Linear Dodge"}, {"REFLECT", "Reflect"}, {"GLOW", "Glow"},
                  {"SUBTRACT", "Subtract"}, {"DARKEN", "Darken"}, {"MULTIPLY", "Multiply"}, {"COLORBURN", "Color Burn"},
                  {"LINEARBURN", "Linear Burn"},
                  {"OVERLAY", "Overlay"}, {"SOFTLIGHT", "Soft Light"}, {"HARDLIGHT", "Hard Light"}, {"VIVIDLIGHT", "Vivid Light"},
                  {"LINEARLIGHT", "Linear Light"}, {"HARDMIX", "Hard Mix"}, {"PINLIGHT", "Pin Light"},
                  {"DIFFERENCE", "Difference"}, {"EXCLUSION", "Exclusion"}, {"PHOENIX", "Phoenix"}, {"NEGATION", "Negation"},
                  {"DECAL", "Decal"}});
}

QList<int> textureSlotColorGroups() { return {4, 11, 16, 23, 27}; }

QList<FieldDef> textureSlotFields(const QString &slot)
{
    const QString p = QStringLiteral("SLOTS*$") + slot + u'*';
    const pv::EnumItems swizzle = items({{"R", "R"}, {"G", "G"}, {"B", "B"}, {"A", "A"}, {"ZERO", "Zero"}, {"ONE", "One"}});
    const pv::EnumItems filter = items({{"NONE", "None"}, {"NEAREST", "Nearest"}, {"LINEAR", "Linear"}});
    const pv::EnumItems wrap = items({{"REPEAT", "Repeat"}, {"CLAMP", "Clamp"}, {"CLAMP_TO_BORDER", "Clamp to Border"}});
    QList<FieldDef> f = {
        FieldDef::boolean(p + QStringLiteral("SRGB"), QStringLiteral("sRGB"), true),
        FieldDef::enumeration(p + QStringLiteral("TARGET"), QStringLiteral("Target"),
                              items({{"BASE_COLOR", "Base Color"}, {"EMISSIVE", "Emissive"}}), QStringLiteral("BASE_COLOR")),
        FieldDef::enumeration(p + QStringLiteral("BLEND_MODE_COLOR"), QStringLiteral("Color Blend"), textureSlotColorModes(),
                              QStringLiteral("NORMAL")),
        FieldDef::enumeration(p + QStringLiteral("BLEND_MODE_ALPHA"), QStringLiteral("Alpha Blend"),
                              items({{"KEEP", "Keep"}, {"REPLACE", "Replace"}, {"MULTIPLY", "Multiply"}, {"ADD", "Add"},
                                     {"SUBTRACT", "Subtract"}, {"REVERSE_SUBTRACT", "Reverse Subtract"}, {"NEGATE", "Negate"}}),
                              QStringLiteral("MULTIPLY")),
        FieldDef::number(p + QStringLiteral("BLEND_FACTOR"), QStringLiteral("Blend Factor"), 1.0, 0, 1),
        FieldDef::boolean(p + QStringLiteral("PREMULTIPLY_ALPHA"), QStringLiteral("Premultiply Alpha"), true),
        FieldDef::boolean(p + QStringLiteral("AUTO_SWIZZLE"), QStringLiteral("Auto"), true),
        FieldDef::enumeration(p + QStringLiteral("TEXTURE_GEN"), QStringLiteral("TexGen"),
                              items({{"VERTEX", "Vertex"}, {"SPHERICAL", "Spherical"}, {"REFLECTION", "Reflection"}, {"LINEAR", "Linear"}}),
                              QStringLiteral("VERTEX")),
        FieldDef::floats(p + QStringLiteral("OFFSET_UV"), QStringLiteral("Offset"), 2, QStringLiteral("0 0")),
        FieldDef::floats(p + QStringLiteral("POSITION_UV"), QStringLiteral("Position"), 2, QStringLiteral("0 0")),
        FieldDef::floats(p + QStringLiteral("SCALE_UV"), QStringLiteral("Scale"), 2, QStringLiteral("1 1")),
        FieldDef::number(p + QStringLiteral("ANGLE_UV"), QStringLiteral("Angle"), 0.0),
        FieldDef::floats(p + QStringLiteral("POST_ROTATION_SCALE_UV"), QStringLiteral("Post-rotation Scale"), 2, QStringLiteral("1 1")),
        FieldDef::boolean(p + QStringLiteral("UV_PRESERVE_TEXTURE_ASPECT"), QStringLiteral("Preserve Aspect"), false),
        FieldDef::imageSlot(p + QStringLiteral("TEXTURE"), QStringLiteral("Image")),
        FieldDef::enumeration(p + QStringLiteral("TEXTURE*WRAP_U"), QStringLiteral("Wrap U"), wrap, QStringLiteral("REPEAT")),
        FieldDef::enumeration(p + QStringLiteral("TEXTURE*WRAP_V"), QStringLiteral("Wrap V"), wrap, QStringLiteral("REPEAT")),
        FieldDef::enumeration(p + QStringLiteral("TEXTURE*FILTER_MIN"), QStringLiteral("Filter Min"), filter, QStringLiteral("LINEAR")),
        FieldDef::enumeration(p + QStringLiteral("TEXTURE*FILTER_MAG"), QStringLiteral("Filter Mag"), filter, QStringLiteral("LINEAR")),
        FieldDef::enumeration(p + QStringLiteral("TEXTURE*FILTER_MIP"), QStringLiteral("Filter Mip"), filter, QStringLiteral("LINEAR")),
        FieldDef::integer(p + QStringLiteral("TEXTURE*ANISOTROPIC"), QStringLiteral("Anisotropic"), 8, 1, 16),
    };
    for (const char *c : {"R", "G", "B", "A"})
        f << FieldDef::enumeration(p + QStringLiteral("SWIZZLE_") + QLatin1String(c), QLatin1String(c), swizzle, QLatin1String(c));
    return f;
}

QStringList parseSlotNames(const QString &slotsGet)
{
    QStringList out;
    QString cur;
    bool quoted = false, any = false;
    for (const QChar ch : slotsGet) {
        if (ch == u'"') {
            quoted = !quoted;
            any = true;
        } else if (ch == u' ' && !quoted) {
            if (any || !cur.isEmpty())
                out << cur;
            cur.clear();
            any = false;
        } else {
            cur += ch;
        }
    }
    if (any || !cur.isEmpty())
        out << cur;
    return out;
}

QList<FieldDef> extrusionFields()
{
    return {FieldDef::number(QStringLiteral("PATH*DEPTH"), QStringLiteral("Extrusion Depth"), 10.0),
            FieldDef::number(QStringLiteral("BSIZE"), QStringLiteral("Bevel Size"), 0.0),
            FieldDef::enumeration(QStringLiteral("BTYPE"), QStringLiteral("Bevel Type"),
                                  items({{"TYPE1", "Type 1"}, {"TYPE2", "Type 2"}, {"TYPE3", "Type 3"}, {"TYPE4", "Type 4"}, {"TYPE5", "Type 5"},
                                         {"TYPE6", "Type 6"}, {"TYPE7", "Type 7"}, {"TYPE8", "Type 8"}, {"TYPE9", "Type 9"}}),
                                  QStringLiteral("TYPE1")),
            FieldDef::number(QStringLiteral("BCLOSENESS"), QStringLiteral("Bevel Detail"), 2.0),
            FieldDef::number(QStringLiteral("SHADING_ANGLE"), QStringLiteral("Shading Angle"), 30.0),
            FieldDef::boolean(QStringLiteral("BACKFACE"), QStringLiteral("Backface"), true),
            FieldDef::boolean(QStringLiteral("BBACK"), QStringLiteral("Back Bevel"), true),
            FieldDef::boolean(QStringLiteral("MODE"), QStringLiteral("Follow Stored Path"), false),
            FieldDef::boolean(QStringLiteral("USE_COLOR_PER_VERTEX"), QStringLiteral("Colors Active"), false),
            FieldDef::color(QStringLiteral("FRONT*COLOR"), QStringLiteral("Front Color"), rgba(1, 1, 1)),
            FieldDef::color(QStringLiteral("SIDE*COLOR"), QStringLiteral("Side Color"), rgba(1, 1, 1)),
            FieldDef::color(QStringLiteral("BACK*COLOR"), QStringLiteral("Back Color"), rgba(1, 1, 1))};
}

QList<FieldDef> maskingFields()
{
    return {FieldDef::number(QStringLiteral("TONEMAP"), QStringLiteral("Tonemap"), 0.0, 0, 1),
            FieldDef::number(QStringLiteral("GAMMA"), QStringLiteral("Gamma"), 0.0, 0, 1)};
}

// B4f (PB4F§1–§10): defaults and ranges as measured.
QList<FieldDef> glowFields()
{
    return {FieldDef::number(QStringLiteral("BLUR_WIDTH"), QStringLiteral("Blur Width"), 17.0),
            FieldDef::number(QStringLiteral("STRENGTH"), QStringLiteral("Strength"), 1.0),
            FieldDef::number(QStringLiteral("OBJECT_STRENGTH"), QStringLiteral("Object Strength"), 0.0),
            FieldDef::integer(QStringLiteral("USE_COLOR"), QStringLiteral("Use Color"), 0, 0, 1),
            FieldDef::color(QStringLiteral("COLOR*DIFFUSE"), QStringLiteral("Color"), QStringLiteral("0.8 0.8 0.8 1"), false),
            FieldDef::integer(QStringLiteral("DRAW_TEXTURE"), QStringLiteral("Draw Texture"), 0, 0, 1),
            FieldDef::integer(QStringLiteral("TEXTURE_UNIT"), QStringLiteral("Texture Unit"), 1, 0, 16),
            FieldDef::integer(QStringLiteral("TEXTURED"), QStringLiteral("Textured"), 0, 0, 1)};
}

QList<FieldDef> clipperTargetFields()
{
    FieldDef f = FieldDef::rawString(QStringLiteral("PLANES"), QStringLiteral("Planes"));
    f.def = QStringLiteral("1");
    return {f};
}

QList<FieldDef> lookAtFields()
{
    return {FieldDef::enumeration(QStringLiteral("AUTO_ROTATION"), QStringLiteral("Auto Rotation"),
                                  items({{"NONE", "None"}, {"BILLBOARD", "Billboard"}, {"FOLLOW_PATH", "Follow Path"}}), QStringLiteral("NONE")),
            FieldDef::enumeration(QStringLiteral("BILLBOARD_AXIS"), QStringLiteral("Billboard Axis"),
                                  items({{"X", "X"}, {"Y", "Y"}, {"XY_SCREEN", "XY Screen"}, {"XY_CAMERA", "XY Camera"}}), QStringLiteral("XY_SCREEN")),
            FieldDef::boolean(QStringLiteral("BILLBOARD_KEEP_SIZE"), QStringLiteral("Keep Size"), false)};
}

QList<FieldDef> windowMaskFields()
{
    return {FieldDef::floats(QStringLiteral("POSITION"), QStringLiteral("Position"), 2, QStringLiteral("0 0")),
            FieldDef::floats(QStringLiteral("SIZE"), QStringLiteral("Size"), 2, QStringLiteral("10 10")),
            FieldDef::boolean(QStringLiteral("TRACK*ACTIVE"), QStringLiteral("Tracking"), false),
            FieldDef::track(QStringLiteral("TRACK*OBJECT"), QStringLiteral("Tracking Object")),
            FieldDef::enumeration(QStringLiteral("TRACK*OBJECT_ORIGIN"), QStringLiteral("Object Origin"),
                                  items({{"PREVIOUS", "Previous"}, {"NEXT", "Next"}, {"FIRSTCHILD", "First Child"}, {"CUSTOM", "Custom"}}),
                                  QStringLiteral("CUSTOM"))};
}

QList<FieldDef> instancingFields()
{
    return {FieldDef::track(QStringLiteral("PRODUCER*TRACK*OBJECT"), QStringLiteral("Producer")),
            FieldDef::boolean(QStringLiteral("PRODUCER*TRACK*OBJECT*ACTIVE"), QStringLiteral("Producer Active"), false)};
}

QList<FieldDef> projectorFields()
{
    FieldDef layer = FieldDef::rawString(QStringLiteral("LAYER"), QStringLiteral("Layer"));
    layer.def = QStringLiteral("1 2 3 4 5 6 7 8");
    return {FieldDef::number(QStringLiteral("FOVY"), QStringLiteral("Field of View"), 45.0), layer,
            FieldDef::boolean(QStringLiteral("SHOW"), QStringLiteral("Show"), true),
            FieldDef::floats(QStringLiteral("TEX_BIAS"), QStringLiteral("Texture Bias"), 4, QStringLiteral("0 0 0 0")),
            FieldDef::floats(QStringLiteral("TEX_SCALE"), QStringLiteral("Texture Scale"), 4, QStringLiteral("1 1 1 1"))};
}

QList<FieldDef> projectionTargetFields()
{
    FieldDef layer = FieldDef::rawString(QStringLiteral("LAYER"), QStringLiteral("Layer"));
    layer.def = QStringLiteral("1");
    return {FieldDef::boolean(QStringLiteral("APPLY_MATERIAL"), QStringLiteral("Apply Material"), true), layer};
}

QList<FieldDef> virtualWindowFields()
{
    const pv::EnumItems filter = items({{"NEAREST", "Nearest"}, {"LINEAR", "Linear"}});
    const pv::EnumItems wrap = items({{"REPEAT", "Repeat"}, {"CLAMP", "Clamp"}, {"CLAMP_TO_BORDER", "Clamp to Border"}});
    return {FieldDef::enumeration(QStringLiteral("PROJECTION_SOURCE"), QStringLiteral("Projection Source"),
                                  items({{"GFX", "GFX Channel"}, {"CAMERA", "Camera"}, {"UNREAL", "Unreal"}}), QStringLiteral("GFX")),
            FieldDef::integer(QStringLiteral("CAMERA"), QStringLiteral("Camera"), 1, -1e9, 1e9),
            FieldDef::number(QStringLiteral("SOFT_BORDER"), QStringLiteral("Soft Border"), 50.0, 0, 100),
            FieldDef::floats(QStringLiteral("SCREEN*POSITION"), QStringLiteral("Screen Position"), 2, QStringLiteral("0 0")),
            FieldDef::floats(QStringLiteral("SCREEN*DIMENSION"), QStringLiteral("Screen Dimension"), 2, QStringLiteral("100 100")),
            FieldDef::enumeration(QStringLiteral("FALLBACK_TEXTURE*FILTER_MIN"), QStringLiteral("Min Filter"), filter, QStringLiteral("LINEAR")),
            FieldDef::enumeration(QStringLiteral("FALLBACK_TEXTURE*FILTER_MAG"), QStringLiteral("Mag Filter"), filter, QStringLiteral("LINEAR")),
            FieldDef::enumeration(QStringLiteral("FALLBACK_TEXTURE*FILTER_MIP"), QStringLiteral("Mip Filter"),
                                  items({{"NONE", "None"}, {"NEAREST", "Nearest"}, {"LINEAR", "Linear"}}), QStringLiteral("NONE")),
            FieldDef::enumeration(QStringLiteral("FALLBACK_TEXTURE*WRAP_U"), QStringLiteral("Wrap U"), wrap, QStringLiteral("CLAMP")),
            FieldDef::enumeration(QStringLiteral("FALLBACK_TEXTURE*WRAP_V"), QStringLiteral("Wrap V"), wrap, QStringLiteral("CLAMP")),
            FieldDef::number(QStringLiteral("FALLBACK_TEXTURE*ANISOTROPIC"), QStringLiteral("Anisotropy"), 1.0, 1, 16)};
}

QList<FieldDef> expertFields(bool classic)
{
    QList<FieldDef> f = {
        FieldDef::enumeration(QStringLiteral("DRAW_MODE"), QStringLiteral("Draw Mode"), enums::expertDrawMode(),
                              QStringLiteral("NORMAL")),
        FieldDef::number(QStringLiteral("WIREFRAME_WIDTH"), QStringLiteral("Line Width"), 1.0, 0.1, 20)
            .animated(QStringLiteral("EXPERT"), QStringLiteral("WIREFRAME_WIDTH")),
        FieldDef::boolean(QStringLiteral("BACKSIDE"), QStringLiteral("Disable Backface Culling"), false),
        FieldDef::boolean(QStringLiteral("TWOSIDED_LIGHTING"), QStringLiteral("Two-sided Lighting"), false),
        FieldDef::boolean(QStringLiteral("TRANSPARENT_MULTISAMPLE_MASK"), QStringLiteral("Multi-sampled Alpha Mask"),
                          false),
        // ZBUFFER_DRAW / ZBUFFER_READ <-> labels are [I] (M4-G9).
        FieldDef::boolean(QStringLiteral("ZBUFFER_DRAW"), classic ? QStringLiteral("Z-Buffer Draw")
                                                                  : QStringLiteral("Write to Depth"),
                          true),
        FieldDef::boolean(QStringLiteral("ZBUFFER_READ"), classic ? QStringLiteral("Z-Buffer Ignore")
                                                                  : QStringLiteral("Disable Depth Test"),
                          false),
        FieldDef::boolean(QStringLiteral("GBUFFER_WRITE_ENABLED"), QStringLiteral("Write to GBuffer"), true),
        FieldDef::boolean(QStringLiteral("BLENDING_ENABLED"), QStringLiteral("Enable Render Mode"), true),
        FieldDef::enumeration(QStringLiteral("RENDER_MODE"), QStringLiteral("Render Mode"), enums::expertRenderMode(),
                              QStringLiteral("BLEND")),
        FieldDef::enumeration(QStringLiteral("MIRROR"), QStringLiteral("Mirroring"), enums::mirror(),
                              QStringLiteral("MIRROR_NONE")),
        FieldDef::enumeration(QStringLiteral("DRAW_LAYER"), QStringLiteral("Draw Layer"), enums::drawLayer(),
                              QStringLiteral("-1")),
    };
    if (classic) {
        f << FieldDef::boolean(QStringLiteral("LINE_ANTIA"), QStringLiteral("Line Anti-aliasing"), true)
          << FieldDef::boolean(QStringLiteral("EXACT_PICKING"), QStringLiteral("Exact Picking"), true)
          << FieldDef::boolean(QStringLiteral("SEPARATE_SPECULAR"), QStringLiteral("Separate Specular"), false)
          << FieldDef::enumeration(QStringLiteral("SHADE_MODEL"), QStringLiteral("Shade Model"), enums::shadeModel(),
                                   QStringLiteral("SMOOTH"))
          << FieldDef::enumeration(QStringLiteral("TRANSPARENCY_MODE"), QStringLiteral("Transparency Mode"),
                                   enums::transparencyMode(), QStringLiteral("BLEND"));
    }
    return f;
}

QList<FieldDef> classicMaterialFields()
{
    // The classic material is animated as a whole (channel "Material" on the
    // container, A§4.3); its sub-fields cannot be animated one by one.
    const QStringList comps{QStringLiteral("AMBIENT"), QStringLiteral("DIFFUSE"), QStringLiteral("SPECULAR"),
                            QStringLiteral("EMISSION"), QStringLiteral("SHININESS"), QStringLiteral("ALPHA")};
    QList<FieldDef> f = {FieldDef::color(QStringLiteral("AMBIENT"), QStringLiteral("Ambient Color"), rgba(0.2, 0.2, 0.2), false),
            FieldDef::color(QStringLiteral("DIFFUSE"), QStringLiteral("Diffuse Color"), rgba(0.8, 0.8, 0.8), false),
            FieldDef::color(QStringLiteral("SPECULAR"), QStringLiteral("Specular Color"), rgba(0.2, 0.2, 0.2), false),
            FieldDef::color(QStringLiteral("EMISSION"), QStringLiteral("Emissive Color"), rgba(0, 0, 0), false),
            FieldDef::number(QStringLiteral("SHININESS"), QStringLiteral("Shininess"), 20.0, 0, 100),
            FieldDef::number(QStringLiteral("ALPHA"), QStringLiteral("Alpha"), 100.0, 0, 100),
            FieldDef::boolean(QStringLiteral("ENLIGHTED"), QStringLiteral("Lit"), true)};
    for (FieldDef &d : f)
        if (comps.contains(d.key))
            d.animated(QString(), QStringLiteral("MATERIAL"), comps);
    return f;
}

QStringList phongMaps()
{
    return {QStringLiteral("COLOR"), QStringLiteral("AMBIENT"), QStringLiteral("DIFFUSE"), QStringLiteral("SPECULAR"),
            QStringLiteral("EMISSIVE")};
}

QStringList pbrMaps()
{
    return {QStringLiteral("COLOR"),     QStringLiteral("EMISSIVE"),          QStringLiteral("NORMAL"),
            QStringLiteral("ROUGHNESS"), QStringLiteral("METALLIC"),          QStringLiteral("AMBIENT_OCCLUSION"),
            QStringLiteral("HEIGHT"),    QStringLiteral("ENVIRONMENT")};
}

QString mapLabel(const QString &map)
{
    static const QHash<QString, QString> labels = {
        {QStringLiteral("COLOR"), QStringLiteral("Color")},
        {QStringLiteral("AMBIENT"), QStringLiteral("Ambient")},
        {QStringLiteral("DIFFUSE"), QStringLiteral("Diffuse")},
        {QStringLiteral("SPECULAR"), QStringLiteral("Specular")},
        {QStringLiteral("EMISSIVE"), QStringLiteral("Emissive")},
        {QStringLiteral("NORMAL"), QStringLiteral("Normal")},
        {QStringLiteral("ROUGHNESS"), QStringLiteral("Roughness")},
        {QStringLiteral("METALLIC"), QStringLiteral("Metallic")},
        {QStringLiteral("AMBIENT_OCCLUSION"), QStringLiteral("Ambient Occlusion")},
        {QStringLiteral("HEIGHT"), QStringLiteral("Height")},
        {QStringLiteral("ENVIRONMENT"), QStringLiteral("Environment")},
    };
    return labels.value(map, map);
}

QList<FieldDef> samplerFields(const QString &map, bool pbr)
{
    const QString l = mapLabel(map);
    const QString p = map + u'*';
    const bool envClamp = pbr && map == QLatin1String("ENVIRONMENT");
    QList<FieldDef> f = {
        FieldDef::enumeration(p + QStringLiteral("WRAP_U"), l + QStringLiteral(" Wrap U"), enums::wrap(),
                              QStringLiteral("REPEAT")),
        FieldDef::enumeration(p + QStringLiteral("WRAP_V"), l + QStringLiteral(" Wrap V"), enums::wrap(),
                              envClamp ? QStringLiteral("CLAMP") : QStringLiteral("REPEAT")),
        FieldDef::enumeration(p + QStringLiteral("ANISOTROPIC"), l + QStringLiteral(" Anisotropic"), enums::anisotropic(),
                              QStringLiteral("8")),
        FieldDef::enumeration(p + QStringLiteral("FILTER_MIN"), l + QStringLiteral(" Filter Min"), enums::filter(),
                              QStringLiteral("LINEAR")),
        FieldDef::enumeration(p + QStringLiteral("FILTER_MAG"), l + QStringLiteral(" Filter Mag"), enums::filter(),
                              QStringLiteral("LINEAR")),
        FieldDef::enumeration(p + QStringLiteral("FILTER_MIP"), l + QStringLiteral(" Filter Mip"), enums::filter(),
                              QStringLiteral("LINEAR")),
        FieldDef::byteColor(p + QStringLiteral("BORDER_COLOR"), l + QStringLiteral(" Border Color"), rgba(0, 0, 0, 0)),
    };
    return f;
}

namespace {

QList<FieldDef> texCoordFields(bool pbr)
{
    QList<FieldDef> f = {
        FieldDef::enumeration(QStringLiteral("TEX_GEN_MODE"), QStringLiteral("TexGen Mode"), enums::texGenMode(),
                              QStringLiteral("VERTEX")),
        FieldDef::number(QStringLiteral("ANGLE_UV"), QStringLiteral("Rotation Angle"), 0.0),
        FieldDef::number(QStringLiteral("AXIS_ROTATION_UV*U"), QStringLiteral("Rotation X"), 0.0),
        FieldDef::number(QStringLiteral("AXIS_ROTATION_UV*V"), QStringLiteral("Rotation Y"), 0.0),
        FieldDef::floats(QStringLiteral("POSITION_UV"), QStringLiteral("Position"), 2, pair(0, 0)),
        FieldDef::floats(QStringLiteral("OFFSET_UV"), QStringLiteral("Offset"), 2, pair(0, 0)),
        FieldDef::floats(QStringLiteral("UV_ROTATION_PIVOT"), QStringLiteral("Rotation Pivot"), 2, pair(0.5, 0.5)),
        // Scaling / Pre-rotation Scaling <-> POST_ROTATION_SCALE_UV / SCALE_UV is [I] (P§5.2).
        FieldDef::floats(QStringLiteral("POST_ROTATION_SCALE_UV"), QStringLiteral("Scaling"), 2, pair(1, 1)),
        FieldDef::floats(QStringLiteral("UV_POST_ROTATION_SCALING_PIVOT"), QStringLiteral("Scaling Pivot"), 2,
                         pair(0.5, 0.5)),
        FieldDef::floats(QStringLiteral("SCALE_UV"), QStringLiteral("Pre-rotation Scaling"), 2, pair(1, 1)),
        FieldDef::floats(QStringLiteral("UV_SCALING_PIVOT"), QStringLiteral("Pre-rotation Scaling Pivot"), 2,
                         pair(0.5, 0.5)),
        FieldDef::boolean(QStringLiteral("UV_PRESERVE_TEXTURE_ASPECT"), QStringLiteral("Preserve Aspect"), false),
    };
    if (pbr)
        f << FieldDef::floats(QStringLiteral("TILING"), QStringLiteral("Tiling"), 2, pair(1, 1));
    return f;
}

QList<FieldDef> materialGeneralFields()
{
    return {FieldDef::text(QStringLiteral("POOL_LOCATION"), QStringLiteral("Reference")),
            FieldDef::text(QStringLiteral("OBJECT_TYPE"), QStringLiteral("Material Type")),
            FieldDef::enumeration(QStringLiteral("RENDERING_METHOD"), QStringLiteral("Rendering Method"),
                                  enums::renderingMethod(), QStringLiteral("AUTO")),
            FieldDef::boolean(QStringLiteral("PREMULTIPLY_ALPHA"), QStringLiteral("Pre-Multiply Alpha"), false),
            FieldDef::boolean(QStringLiteral("ALPHA_MASK*ENABLED"), QStringLiteral("Alpha Mask"), false),
            FieldDef::number(QStringLiteral("ALPHA_MASK*THRESHOLD"), QStringLiteral("Alpha Mask Threshold"), 50.0, 0,
                             100),
            FieldDef::boolean(QStringLiteral("REFLECTIVE"), QStringLiteral("Reflective"), false)};
}

} // namespace

namespace {
// Animatable material-definition fields (A§4.3): channels directly on the actor.
void animateMaterialDefinition(QList<FieldDef> &f)
{
    static const QStringList props = {
        QStringLiteral("BASE_COLOR"),        QStringLiteral("AMBIENT_COLOR"),     QStringLiteral("DIFFUSE_COLOR"),
        QStringLiteral("SPECULAR_COLOR"),    QStringLiteral("EMISSIVE_COLOR"),    QStringLiteral("AMBIENT_INTENSITY"),
        QStringLiteral("DIFFUSE_INTENSITY"), QStringLiteral("SPECULAR_INTENSITY"), QStringLiteral("EMISSIVE_INTENSITY"),
        QStringLiteral("SHININESS"),         QStringLiteral("REFLECTIVITY"),      QStringLiteral("ANGLE_UV")};
    for (FieldDef &d : f)
        if (props.contains(d.key))
            d.animated(QStringLiteral("MATERIAL_DEFINITION"), d.key);
}
} // namespace

QList<FieldDef> phongFields()
{
    QList<FieldDef> f = materialGeneralFields();
    for (const QString &m : phongMaps())
        f << FieldDef::imageSlot(m, mapLabel(m) + QStringLiteral(" Image"));
    f << FieldDef::color(QStringLiteral("BASE_COLOR"), QStringLiteral("Base Color"), rgba(1, 1, 1))
      << FieldDef::boolean(QStringLiteral("BASE_COLOR_SRGB"), QStringLiteral("sRGB Enabled"), true)
      << FieldDef::color(QStringLiteral("AMBIENT_COLOR"), QStringLiteral("Ambient Color"), rgba(0.2, 0.2, 0.2))
      << FieldDef::number(QStringLiteral("AMBIENT_INTENSITY"), QStringLiteral("Ambient Intensity"), 1.0, 0, 10)
      << FieldDef::color(QStringLiteral("DIFFUSE_COLOR"), QStringLiteral("Diffuse Color"), rgba(0.8, 0.8, 0.8))
      << FieldDef::number(QStringLiteral("DIFFUSE_INTENSITY"), QStringLiteral("Diffuse Intensity"), 1.0, 0, 10)
      << FieldDef::color(QStringLiteral("SPECULAR_COLOR"), QStringLiteral("Specular Color"), rgba(0.2, 0.2, 0.2))
      << FieldDef::number(QStringLiteral("SPECULAR_INTENSITY"), QStringLiteral("Specular Intensity"), 1.0, 0, 10)
      << FieldDef::color(QStringLiteral("EMISSIVE_COLOR"), QStringLiteral("Emissive Color"), rgba(0, 0, 0))
      << FieldDef::number(QStringLiteral("EMISSIVE_INTENSITY"), QStringLiteral("Emissive Intensity"), 1.0, 0, 10)
      << FieldDef::boolean(QStringLiteral("LIT"), QStringLiteral("Lit"), true)
      << FieldDef::boolean(QStringLiteral("UNLIT_SHADOWS"), QStringLiteral("Shadows"), false)
      << FieldDef::number(QStringLiteral("SHININESS"), QStringLiteral("Shininess"), 20.0, 0, 1000)
      << FieldDef::number(QStringLiteral("REFLECTIVITY"), QStringLiteral("Reflectivity"), 0.33, 0, 1);
    f << texCoordFields(false);
    animateMaterialDefinition(f);
    return f;
}

QList<FieldDef> pbrFields()
{
    QList<FieldDef> f = materialGeneralFields();
    for (const QString &m : pbrMaps())
        f << FieldDef::imageSlot(m, mapLabel(m) + QStringLiteral(" Image"));
    f << FieldDef::color(QStringLiteral("BASE_COLOR"), QStringLiteral("Base Color"), rgba(1, 1, 1))
      << FieldDef::boolean(QStringLiteral("BASE_COLOR_SRGB"), QStringLiteral("sRGB Enabled"), true)
      << FieldDef::color(QStringLiteral("EMISSIVE_COLOR"), QStringLiteral("Emissive Color"), rgba(0, 0, 0))
      << FieldDef::number(QStringLiteral("EMISSIVE_INTENSITY"), QStringLiteral("Emissive Intensity"), 1.0, 0, 100)
      << FieldDef::number(QStringLiteral("NORMAL_MAP_INTENSITY"), QStringLiteral("Normal Intensity"), 1.0, 0, 10)
      << FieldDef::number(QStringLiteral("ROUGHNESS_FACTOR"), QStringLiteral("Roughness"), 0.33333334, 0, 1)
      << FieldDef::number(QStringLiteral("METALLIC_FACTOR"), QStringLiteral("Metallic"), 0.0, 0, 1)
      << FieldDef::number(QStringLiteral("DEPTH"), QStringLiteral("Depth"), 0.0)
      << FieldDef::number(QStringLiteral("ENVIRONMENT_ROTATION"), QStringLiteral("Environment Rotation"), 0.0)
      << FieldDef::number(QStringLiteral("ENVIRONMENT_INTENSITY"), QStringLiteral("Environment Intensity"), 100.0, 0,
                          1000)
      << FieldDef::number(QStringLiteral("REFRACTIVE_INDEX"), QStringLiteral("Refractive Index"), 0.0)
      << FieldDef::number(QStringLiteral("ALPHA_FRESNEL_POWER"), QStringLiteral("Alpha Fresnel Power"), 0.0)
      << FieldDef::floats(QStringLiteral("ALPHA_FRESNEL_RANGE"), QStringLiteral("Alpha Fresnel Range"), 2, pair(0, 1))
      << FieldDef::number(QStringLiteral("SAA_SCALE"), QStringLiteral("Specular AA Scale"), 1.0)
      << FieldDef::number(QStringLiteral("SAA_EXPONENT"), QStringLiteral("Specular AA Exponent"), 0.5)
      << FieldDef::number(QStringLiteral("SAA_BIAS"), QStringLiteral("Specular AA Bias"), 0.0)
      << FieldDef::integer(QStringLiteral("SHADING_RATE"), QStringLiteral("Shading Rate"), 0, 0, 16);
    f << texCoordFields(true);
    animateMaterialDefinition(f);
    return f;
}

QList<FieldDef> invisibleFields()
{
    // PIM§2 [V]: exactly three properties; ROUGHNESS and SHADOW_COLOR clamp to 0 … 1.
    return {FieldDef::text(QStringLiteral("OBJECT_TYPE"), QStringLiteral("Material Type")),
            FieldDef::boolean(QStringLiteral("REFLECTIVE"), QStringLiteral("Reflective"), false),
            FieldDef::number(QStringLiteral("ROUGHNESS"), QStringLiteral("Roughness"), 0.0, 0, 1),
            FieldDef::color(QStringLiteral("SHADOW_COLOR"), QStringLiteral("Shadow Color"), rgba(0, 0, 0))};
}

QList<FieldDef> classicTextureFields()
{
    return {
        FieldDef::textureImage(QStringLiteral("IMAGE"), QStringLiteral("Image")),
        FieldDef::textureImage(QStringLiteral("IMAGE2"), QStringLiteral("Alpha Image")),
        FieldDef::enumeration(QStringLiteral("COMBINE"), QStringLiteral("Combine Mode"),
                              items({{"ALPHA", "Alpha"}, {"BLEND", "Blend"}}), QStringLiteral("ALPHA")),
        FieldDef::number(QStringLiteral("BLEND_VALUE"), QStringLiteral("Alpha"), 100.0, 0, 100),
        FieldDef::enumeration(QStringLiteral("WRAP"), QStringLiteral("Wrap Mode"),
                              items({{"REPEAT", "Repeat"}, {"CLAMP", "Clamp"}}), QStringLiteral("REPEAT")),
        FieldDef::enumeration(QStringLiteral("DISPLAY_COMPONENT"), QStringLiteral("Component"),
                              items({{"COLOR_ALPHA", "Color Alpha"}, {"COLOR", "Color"}, {"ALPHA", "Alpha"}}),
                              QStringLiteral("COLOR_ALPHA")),
        FieldDef::color(QStringLiteral("CONSTANT_COLOR"), QStringLiteral("Constant Color"), rgba(1, 1, 1)),
        FieldDef::number(QStringLiteral("POSITION*X"), QStringLiteral("Position X"), 0.0),
        FieldDef::number(QStringLiteral("POSITION*Y"), QStringLiteral("Position Y"), 0.0),
        FieldDef::number(QStringLiteral("CENTER*X"), QStringLiteral("Center X"), 0.0),
        FieldDef::number(QStringLiteral("CENTER*Y"), QStringLiteral("Center Y"), 0.0),
        FieldDef::number(QStringLiteral("ROTATION*X"), QStringLiteral("Rotation X"), 0.0),
        FieldDef::number(QStringLiteral("ROTATION*Y"), QStringLiteral("Rotation Y"), 0.0),
        FieldDef::number(QStringLiteral("ROTATION*Z"), QStringLiteral("Rotation Z"), 0.0),
        FieldDef::number(QStringLiteral("SCALING*X"), QStringLiteral("Scaling X"), 1.0),
        FieldDef::number(QStringLiteral("SCALING*Y"), QStringLiteral("Scaling Y"), 1.0),
        FieldDef::enumeration(QStringLiteral("MAPPING"), QStringLiteral("Mapping"),
                              items({{"VERTEX", "Vertex"},
                                     {"LINEAR", "Linear"},
                                     {"SPHERE", "Reflection"},
                                     {"SPHERIC", "Spherical"},
                                     {"CYLINDRIC", "Cylindrical"},
                                     {"CUBE", "Cube"}}),
                              QStringLiteral("LINEAR")),
        FieldDef::floats(QStringLiteral("GENMAP_POSITION"), QStringLiteral("Mapping Position"), 3, triple(0, 0, 0)),
        FieldDef::floats(QStringLiteral("GENMAP_ROTATION"), QStringLiteral("Mapping Rotation"), 3, triple(0, 0, 0)),
        FieldDef::integer(QStringLiteral("TEXTURE_UNIT"), QStringLiteral("Texture Unit"), 1, 1, 4),
        FieldDef::boolean(QStringLiteral("INHERITABLE"), QStringLiteral("Inheritable"), false),
        FieldDef::enumeration(QStringLiteral("QUALITY"), QStringLiteral("Quality"),
                              items({{"PIXEL", "Pixel"}, {"LINEAR", "Linear"}, {"MIPMAP", "Mipmap"}, {"SHARPEN", "Sharpen"}}),
                              QStringLiteral("MIPMAP")),
        FieldDef::enumeration(QStringLiteral("EFFECT_TYPE"), QStringLiteral("Effect"),
                              items({{"BLUR", "Smooth"}, {"MOSAIC", "Mosaic"}}), QStringLiteral("BLUR")),
        FieldDef::number(QStringLiteral("EFFECT_VALUE"), QStringLiteral("Blur"), 0.0, 0, 100),
        FieldDef::number(QStringLiteral("SHARPEN_VALUE"), QStringLiteral("Sharpen"), 0.0, 0, 100),
        FieldDef::enumeration(QStringLiteral("ANISOTROPY"), QStringLiteral("Anisotropic"),
                              items({{"0", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}}),
                              QStringLiteral("0")),
        FieldDef::enumeration(QStringLiteral("COMPRESSION"), QStringLiteral("Compression"),
                              items({{"NONE", "None"}, {"DXT1", "DXT1"}, {"DXT3", "DXT3"}, {"DXT5", "DXT5"},
                                     {"DXTSMART", "DXT Smart"}}),
                              QStringLiteral("NONE")),
        FieldDef::enumeration(QStringLiteral("ENVIRONMENT"), QStringLiteral("Environment"),
                              items({{"BLEND", "Blend"},
                                     {"DECAL", "Decal"},
                                     {"MODULATE", "Modulate"},
                                     {"ADD", "Add"},
                                     {"ADD_SIGNED", "Add Signed"},
                                     {"INTERPOLATE", "Interpol"},
                                     {"REPLACE", "Replace"}}),
                              QStringLiteral("MODULATE")),
        FieldDef::number(QStringLiteral("BLEND_FACTOR"), QStringLiteral("Blend Factor"), 0.0, 0, 100),
        FieldDef::enumeration(QStringLiteral("SOURCE_UNIT"), QStringLiteral("Source Unit"),
                              items({{"ALL", "All"}, {"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"}}), QStringLiteral("ALL")),
        FieldDef::enumeration(QStringLiteral("STEREO_MODE"), QStringLiteral("Stereo Mode"),
                              items({{"NONE", "None"},
                                     {"CONFIG", "Config"},
                                     {"OVER_UNDER_LEFT_TOP", "Over/Under, Left Top"},
                                     {"OVER_UNDER_RIGHT_TOP", "Over/Under, Right Top"},
                                     {"SIDE_BY_SIDE_LEFT_FIRST", "Side by Side, Left First"},
                                     {"SIDE_BY_SIDE_RIGHT_FIRST", "Side by Side, Right First"}}),
                              QStringLiteral("NONE")),
        FieldDef::text(QStringLiteral("INFO"), QStringLiteral("Image Info")),
    };
}

QList<FieldDef> cameraRowFields()
{
    return {FieldDef::engineString(QStringLiteral("CAMERA_NAME"), QStringLiteral("Camera Name")),
            FieldDef::boolean(QStringLiteral("LOCK"), QStringLiteral("Camera Lock"), false),
            FieldDef::boolean(QStringLiteral("EXTERNAL"), QStringLiteral("Camera Control"), false),
            FieldDef::boolean(QStringLiteral("VISIBLE"), QStringLiteral("Camera Visibility"), true),
            FieldDef::enumeration(QStringLiteral("VIEW"), QStringLiteral("Camera View"), enums::cameraView(),
                                  QStringLiteral("PERSPECTIVE"))};
}

QList<FieldDef> cameraFields()
{
    QList<FieldDef> f = cameraRowFields();
    // Positions differ per camera (CAMERA2 is -100 0 500): no default.
    const QStringList pos{QStringLiteral("POSITION*X"), QStringLiteral("POSITION*Y"), QStringLiteral("POSITION*Z")};
    const QString self = QStringLiteral("*"); // the camera object itself owns its channels (A§4.3)
    f << FieldDef::number(QStringLiteral("POSITION*X"), QStringLiteral("Position X")).animated(self, QStringLiteral("POSITION"), pos)
      << FieldDef::number(QStringLiteral("POSITION*Y"), QStringLiteral("Position Y")).animated(self, QStringLiteral("POSITION"), pos)
      << FieldDef::number(QStringLiteral("POSITION*Z"), QStringLiteral("Position Z")).animated(self, QStringLiteral("POSITION"), pos)
      << FieldDef::number(QStringLiteral("PAN"), QStringLiteral("Pan")).animated(self, QStringLiteral("PAN"))
      << FieldDef::number(QStringLiteral("TILT"), QStringLiteral("Tilt")).animated(self, QStringLiteral("TILT"))
      << FieldDef::number(QStringLiteral("TWIST"), QStringLiteral("Twist"), 0.0).animated(self, QStringLiteral("TWIST"))
      << FieldDef::number(QStringLiteral("ZOOM"), QStringLiteral("Angle"), 45.0, 0.0001, 179.999)
             .animated(self, QStringLiteral("ZOOM"))
      << FieldDef::number(QStringLiteral("CENTER_SHIFT_X"), QStringLiteral("Center Shift X"), 0.0)
      << FieldDef::number(QStringLiteral("CENTER_SHIFT_Y"), QStringLiteral("Center Shift Y"), 0.0)
      << FieldDef::boolean(QStringLiteral("LOCAL_CLIPPING"), QStringLiteral("Local Clipping"), false)
      // Depth of field (render/v4/r2h.md R4H§6) [V].
      << FieldDef::number(QStringLiteral("FOCAL_PLANE_INTERNAL"), QStringLiteral("Focus Distance"), 500.0)
      << FieldDef::number(QStringLiteral("FOCAL_F_STOP"), QStringLiteral("F-Stop"), 5.6)
      << FieldDef::enumeration(QStringLiteral("DEFOCUS*BLUR_KERNEL"), QStringLiteral("Blur Kernel"),
                               items({{"K6", "6"}, {"K8", "8"}, {"K12", "12"}, {"K16", "16"}, {"K24", "24"}, {"K32", "32"}}),
                               QStringLiteral("K6"))
      << FieldDef::number(QStringLiteral("DEFOCUS*COC_SCALE_NEAR"), QStringLiteral("CoC Scale Near"), 1.0, 0)
      << FieldDef::number(QStringLiteral("DEFOCUS*COC_SCALE_FAR"), QStringLiteral("CoC Scale Far"), 1.0, 0)
      << FieldDef::number(QStringLiteral("DEFOCUS*FOCUS_OFFSET"), QStringLiteral("Focus Offset"), 0.0)
      << FieldDef::number(QStringLiteral("DEFOCUS*FOCUS_RANGE"), QStringLiteral("Focus Range"), 0.0, 0)
      << FieldDef::boolean(QStringLiteral("DEFOCUS*FSTOP_OVERRIDE"), QStringLiteral("Override F-Stop"), false)
      << FieldDef::number(QStringLiteral("DEFOCUS*FSTOP"), QStringLiteral("Defocus F-Stop"), 40.0, 0, 100)
      << FieldDef::boolean(QStringLiteral("DEFOCUS*FOCAL_LENGTH_OVERRIDE"), QStringLiteral("Override Focal Length"), false)
      << FieldDef::number(QStringLiteral("DEFOCUS*FOCAL_LENGTH"), QStringLiteral("Focal Length"), 30.0, 0, 150)
      << FieldDef::number(QStringLiteral("CLIPPING_NEAR"), QStringLiteral("Near"), 50.0, 0)
      << FieldDef::number(QStringLiteral("CLIPPING_FAR"), QStringLiteral("Far"), 20000.0, 0)
      << FieldDef::track(QStringLiteral("POSITION*TRACK*OBJECT"), QStringLiteral("Position Tracking"))
      << FieldDef::boolean(QStringLiteral("POSITION*TRACK*ACTIVE"), QStringLiteral("Position Tracking Active"), false)
      << FieldDef::track(QStringLiteral("ROTATION*TRACK*OBJECT"), QStringLiteral("Direction Tracking"))
      << FieldDef::boolean(QStringLiteral("ROTATION*TRACK*ACTIVE"), QStringLiteral("Direction Tracking Active"), false)
      << FieldDef::track(QStringLiteral("ORIENTATION*TRACK*OBJECT"), QStringLiteral("Orientation Tracking"))
      << FieldDef::boolean(QStringLiteral("ORIENTATION*TRACK*ACTIVE"), QStringLiteral("Orientation Tracking Active"),
                           false);
    return f;
}

QList<FieldDef> sceneLightFields()
{
    return {
        FieldDef::engineString(QStringLiteral("NAME"), QStringLiteral("Light Name")),
        FieldDef::boolean(QStringLiteral("ACTIVE"), QStringLiteral("Light State")),
        FieldDef::boolean(QStringLiteral("VISIBLE"), QStringLiteral("Light Visibility"), false),
        FieldDef::enumeration(QStringLiteral("TYPE"), QStringLiteral("Light Type"), enums::lightType()),
        // COLOR is a Material: COLOR*COLOR sets diffuse = 0.8·c (P§8.1, [I]).
        // Classic light colour: its channel is called "Material" (A§4.3), resolved by the index.
        FieldDef::color(QStringLiteral("COLOR*COLOR"), QStringLiteral("Light Color"), {}, false)
            .animated(QStringLiteral("*"), QStringLiteral("COLOR")),
        FieldDef::floats(QStringLiteral("POSITION"), QStringLiteral("Position"), 3)
            .animated(QStringLiteral("*"), QStringLiteral("POSITION")),
        FieldDef::enumeration(QStringLiteral("ROTATION_MODE"), QStringLiteral("Rotation Mode"),
                              enums::lightRotationMode(), QStringLiteral("DIRECTION")),
        FieldDef::floats(QStringLiteral("ROTATION"), QStringLiteral("Direction"), 3),
        FieldDef::number(QStringLiteral("INTENSITY"), QStringLiteral("GI Intensity"), 1.0, 0, 100),
        FieldDef::number(QStringLiteral("RADIOSITY_SCALE"), QStringLiteral("GI Radiosity"), 1.0, 0, 100),
        FieldDef::boolean(QStringLiteral("SHADOW*ACTIVE"), QStringLiteral("Shadow"), false),
        FieldDef::number(QStringLiteral("SHADOW*INTENSITY"), QStringLiteral("Shadow Intensity"), 60.0, 0, 100),
        FieldDef::number(QStringLiteral("SHADOW*SMOOTHNESS"), QStringLiteral("Smoothness"), 4.0, 1, 10),
        FieldDef::boolean(QStringLiteral("SHADOW*SHOWDISTANCES"), QStringLiteral("Show Distances"), false),
        FieldDef::floats(QStringLiteral("SHADOW*DISTANCES"), QStringLiteral("Shadow Distances"), 3,
                         triple(700, 1200, 20000)),
        FieldDef::number(QStringLiteral("EXPONENT"), QStringLiteral("Penumbra"), 70.0, 0, 128), // [I]
        FieldDef::number(QStringLiteral("CUTOFF"), QStringLiteral("Cone Angle"), 90.0, 0, 90),
        FieldDef::track(QStringLiteral("POSITION*TRACK*OBJECT"), QStringLiteral("Position Tracking")),
        FieldDef::boolean(QStringLiteral("POSITION*TRACK*ACTIVE"), QStringLiteral("Position Tracking Active"), false),
    };
}

QList<FieldDef> v4LightFields()
{
    return {
        FieldDef::text(QStringLiteral("OBJECT_TYPE"), QStringLiteral("Light Type")),
        FieldDef::color(QStringLiteral("COLOR"), QStringLiteral("Color"), rgba(1, 1, 1), false)
            .animated(QStringLiteral("LIGHT"), QStringLiteral("COLOR")),
        FieldDef::number(QStringLiteral("INTENSITY"), QStringLiteral("Intensity"), 1.0, 0, 100)
            .animated(QStringLiteral("LIGHT"), QStringLiteral("INTENSITY")),
        FieldDef::number(QStringLiteral("DIFFUSE_INTENSITY"), QStringLiteral("Diffuse Intensity"), 1.0, 0, 10),
        FieldDef::number(QStringLiteral("SPECULAR_INTENSITY"), QStringLiteral("Specular Intensity"), 1.0, 0, 10),
        FieldDef::number(QStringLiteral("RADIUS"), QStringLiteral("Radius"), 100.0, 0)
            .animated(QStringLiteral("LIGHT"), QStringLiteral("RADIUS")),
        FieldDef::number(QStringLiteral("OUTER_CONE_ANGLE"), QStringLiteral("Outer Cone Angle"), 90.0, 0, 180)
            .animated(QStringLiteral("LIGHT"), QStringLiteral("OUTER_CONE_ANGLE")),
        FieldDef::number(QStringLiteral("INNER_CONE_ANGLE"), QStringLiteral("Inner Cone Angle"), 45.0, 0, 180)
            .animated(QStringLiteral("LIGHT"), QStringLiteral("INNER_CONE_ANGLE")),
        FieldDef::integer(QStringLiteral("LAYER"), QStringLiteral("Layer"), 0, 0, 31), // R4H§4.1
        FieldDef::text(QStringLiteral("IES_TEXTURE"), QStringLiteral("Light Profile")),
        FieldDef::boolean(QStringLiteral("SHADOW_ENABLED"), QStringLiteral("Enable Shadows"), false),
        FieldDef::number(QStringLiteral("SHADOW_POLYGON_OFFSET_FACTOR"), QStringLiteral("Offset Factor"), 5.0),
        FieldDef::number(QStringLiteral("SHADOW_POLYGON_OFFSET_UNITS"), QStringLiteral("Offset Units"), 1.0),
        FieldDef::integer(QStringLiteral("SHADOW_CASCADES"), QStringLiteral("Cascades"), 2, 1, 4),
        FieldDef::number(QStringLiteral("SHADOW_CASCADES_LAMBDA"), QStringLiteral("Split Lambda"), 0.5, 0, 1),
        FieldDef::boolean(QStringLiteral("PURE_SHADOW_LIGHT"), QStringLiteral("Pure Shadow Light"), false),
        FieldDef::number(QStringLiteral("SHADOW_LIGHT_MASK"), QStringLiteral("Shadow Light Mask"), 1.0, 0, 1), // a fraction (R4H§4.1)
        FieldDef::number(QStringLiteral("GI*RADIOSITY_MULTIPLIER"), QStringLiteral("Radiosity Multiplier"), 1.0),
        FieldDef::boolean(QStringLiteral("GI*BAKE_ENABLED"), QStringLiteral("Bake"), false),
        FieldDef::number(QStringLiteral("GI*REALTIME_RADIOSITY_MULTIPLIER"), QStringLiteral("Baked Radiosity Multiplier")),
        FieldDef::number(QStringLiteral("GI*DIRECTIONAL_SPREAD"), QStringLiteral("Baked Directional Spread")),
        FieldDef::boolean(QStringLiteral("LTC_ENABLED"), QStringLiteral("LTC"), false),
    };
}

QList<FieldDef> sceneSettingsFields()
{
    auto s = [](FieldDef f) {
        f.base = Base::Scene;
        if (f.undo != UndoScope::Object)
            return f; // explicit scope (BACKGROUND*COLOR) kept
        if (f.path.startsWith(QLatin1String("GLOBALS*")))
            f.undoAt(UndoScope::Custom, QStringLiteral("GLOBALS")); // verified: #S*GLOBALS (P§2.1)
        else
            f.undoAt(UndoScope::Exact); // scene-level properties outside GLOBALS ([I] P§2.1)
        return f;
    };
    QList<FieldDef> f;
    f << s(FieldDef::enumeration(QStringLiteral("RENDERENGINE_VERSION"), QStringLiteral("Render Engine"),
                                 {{QStringLiteral("V3"), QStringLiteral("Legacy")}, // OBC's name for the V3 renderer (user decision 2026-11-20)
                                  {QStringLiteral("V4"), QStringLiteral("Modern")}}))
      << s(FieldDef::color(QStringLiteral("BACKGROUND*COLOR*COLOR"), QStringLiteral("Background Color"), rgba(0, 0, 0), false)
               .undoAt(UndoScope::Custom, QStringLiteral("BACKGROUND*COLOR")))
      << s(FieldDef::enumeration(QStringLiteral("BACKGROUND*ALPHA"), QStringLiteral("Render Sequence"),
                                 // The render sequences OBC draws (S§13.1); a scene from the engine may hold
                                 // another one, which the form shows by its name until one of these is picked.
                                 pv::readableEnum({QStringLiteral("AUTO_KEY"), QStringLiteral("FULLSCREEN"), QStringLiteral("OVERLAY")}),
                                 QStringLiteral("AUTO_KEY")))
      << s(FieldDef::enumeration(QStringLiteral("KEY_RENDERMODE"), QStringLiteral("Key Render Mode"),
                                 items({{"CONFIG", "Config"}, {"DOUBLE", "Double"}, {"SINGLE", "Single"}}),
                                 QStringLiteral("SINGLE")))
      << s(FieldDef::boolean(QStringLiteral("ENABLE_SHADOWS"), QStringLiteral("Shadows"), true))
      << s(layerSet(QStringLiteral("MASK_INVERT"), QStringLiteral("Invert Layers"), QString()))
      << s(FieldDef::imageSlot(QStringLiteral("ENVIRONMENT_MAP"), QStringLiteral("Environment Map")))
      << s(FieldDef::boolean(QStringLiteral("ENVIRONMENT_MAP*RENDER"), QStringLiteral("Render Environment"), false))
      << s(FieldDef::boolean(QStringLiteral("ENVIRONMENT_MAP*USE_DEFAULT"), QStringLiteral("Use Default"), true))
      << s(FieldDef::number(QStringLiteral("ENVIRONMENT_MAP*INTENSITY"), QStringLiteral("Environment Intensity"), 100.0,
                            0, 1000))
      << s(FieldDef::number(QStringLiteral("ENVIRONMENT_MAP*ROTATION"), QStringLiteral("Environment Rotation"), 0.0))
      << s(FieldDef::number(QStringLiteral("CAMERA_NEAR"), QStringLiteral("Near"), 50.0, 0))
      << s(FieldDef::number(QStringLiteral("CAMERA_FAR"), QStringLiteral("Far"), 20000.0, 0))
      << s(FieldDef::enumeration(QStringLiteral("CAMERA_ASPECT"), QStringLiteral("Camera Aspect"),
                                 items({{"ASPECT_CONFIG", "Config"},
                                        {"ASPECT_4X3", "4:3"},
                                        {"ASPECT_16X9_HORIZONTAL", "16:9 horiz."},
                                        {"ASPECT_16X9_VERTICAL", "16:9 vert."},
                                        {"ASPECT_FORMAT", "Format"},
                                        {"ASPECT_USER", "User"}}),
                                 QStringLiteral("ASPECT_CONFIG")))
      << s(FieldDef::number(QStringLiteral("USER_ASPECT"), QStringLiteral("User Aspect"), 1.3333334, 0.01, 100))
      // Global Media Assets panel (ui/global-media-assets.md GMA§1, §6): the four rows in their
      // order, labels and undo labels as GMA§6.7; RESERVED_CLIPCHANNELS has no row (GMA§2.3).
      << s(FieldDef::enumeration(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL"), QStringLiteral("VBI Source"), vbiSourceItems(),
                                 QStringLiteral("LIVE1")))
      << s(FieldDef::boolean(QStringLiteral("VIDEO*GLOBAL*SHOW_INPUT_CHANNELS"), QStringLiteral("Show DVE Channels"), true))
      << s(FieldDef::enumeration(QStringLiteral("RESET_CLIP_CHANNELS_ON_SET_SCENE"), QStringLiteral("Clip channel on set"),
                                 items({{"1", "Reset"}, {"0", "Play on"}}), QStringLiteral("0")))
      << s(FieldDef::enumeration(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL"), QStringLiteral("GFX Video Output"), gfxOutputItems(),
                                 QStringLiteral("INACTIVE")))
      // The replies as sent (an unlisted VBI value, the GFX warning, GMA§2.1, §2.4): read only.
      << s(FieldDef::text(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL"), QStringLiteral("VBI Source")).withKey(QStringLiteral("GMA*VBI_RAW")))
      << s(FieldDef::text(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL"), QStringLiteral("GFX Video Output")).withKey(QStringLiteral("GMA*GFX_RAW")))
      << s(FieldDef::boolean(QStringLiteral("CULLING"), QStringLiteral("Culling"), true))
      << s(FieldDef::boolean(QStringLiteral("BACKFACE_CULLING"), QStringLiteral("Backface Culling"), true))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*ANTIALIASING_MODE"), QStringLiteral("Software AA"),
                                 items({{"INACTIVE", "Off"}, {"FXAA", "FXAA"}, {"TAA", "Temporal AA"}}),
                                 QStringLiteral("INACTIVE")))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*MSAA"), QStringLiteral("Override MSAA"), false))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*MSAA_SAMPLES"), QStringLiteral("MSAA Samples"),
                                 items({{"1", "1x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}}), // R4H§1: 1, 4, 8, 16 only
                                 QStringLiteral("1")))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*RESOLVE*FILTER"), QStringLiteral("Resolve Filter"),
                                 items({{"AVERAGE", "Average"}, {"TRIANGLE", "Triangle"}}), QStringLiteral("AVERAGE")))
      << s(FieldDef::number(QStringLiteral("GLOBALS*SHADING_RATE"), QStringLiteral("Shading Rate"), 0.0, 0, 100))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*JITTER"), QStringLiteral("Jitter"), true))
      << s(FieldDef::number(QStringLiteral("GLOBALS*TAA*CONTRIBUTION"), QStringLiteral("Frame Contribution"), 10.0, 1, 75))
      << s(FieldDef::number(QStringLiteral("GLOBALS*TAA*CLIP_BOX_SCALE"), QStringLiteral("ClipBox Scaling"), 100.0, 50, 150))
      << s(FieldDef::enumeration(QStringLiteral("DEFOCUS_MODE"), QStringLiteral("Depth of Field"),
                                 items({{"INACTIVE", "Off"}, {"ACTIVE", "On"}}), QStringLiteral("INACTIVE")))
      // Shadows (render/v4/r2h.md R4H§1, §2) [V]: RESOLUTION 7 … 12 (128 … 4096), PCF 0 … 2.
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*SHADOWMAPS*RESOLUTION"), QStringLiteral("Shadow Map Resolution"),
                                 items({{"7", "128"}, {"8", "256"}, {"9", "512"}, {"10", "1024"}, {"11", "2048"}, {"12", "4096"}}),
                                 QStringLiteral("11")))
      << s(FieldDef::integer(QStringLiteral("GLOBALS*SHADOWMAPS*PCF_SAMPLES"), QStringLiteral("PCF Samples"), 0, 0, 2))
      << s(FieldDef::number(QStringLiteral("GLOBALS*SHADOWMAPS*ALPHA_DISCARD_THRESHOLD"), QStringLiteral("Alpha Discard Threshold"), 0.5, 0, 1))
      << s(FieldDef::enumeration(QStringLiteral("SHADOW_TYPE"), QStringLiteral("Shadow Type"),
                                 items({{"STENCIL", "Stencil"}, {"SHADOWMAP", "Shadow Map"}}), QStringLiteral("STENCIL")))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*SHADOW_COLOR"), QStringLiteral("Shadow Color"), true))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*BLOOM"), QStringLiteral("Bloom"), false))
      << s(FieldDef::number(QStringLiteral("GLOBALS*BLOOM*INTENSITY"), QStringLiteral("Bloom Intensity")))
      << s(FieldDef::number(QStringLiteral("GLOBALS*BLOOM*THRESHOLD"), QStringLiteral("Bloom Threshold")))
      << s(FieldDef::number(QStringLiteral("GLOBALS*BLOOM*SOFT_THRESHOLD"), QStringLiteral("Bloom Soft Threshold")))
      << s(FieldDef::integer(QStringLiteral("GLOBALS*BLOOM*ITERATIONS"), QStringLiteral("Bloom Iterations"), {}, 1, 16))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*FOG"), QStringLiteral("Fog"), false))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*FOG*MODE"), QStringLiteral("Fog Mode"),
                                 items({{"LINEAR", "Linear"}, {"EXP", "Exp"}, {"EXP2", "Exp2"}}), QStringLiteral("LINEAR")))
      // FOG*COLOR reads 3 floats: sent as "r g b" (alpha hidden).
      << s(FieldDef::color(QStringLiteral("GLOBALS*FOG*COLOR"), QStringLiteral("Fog Color"), rgba(0.8, 0.8, 0.8), false))
      << s(FieldDef::number(QStringLiteral("GLOBALS*FOG*START"), QStringLiteral("Fog Start"), 1000.0, 0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*FOG*INTENSITY"), QStringLiteral("Fog Intensity"), 0.5, 0, 1))
      << s(FieldDef::number(QStringLiteral("GLOBALS*FOG*LENGTH"), QStringLiteral("Fog Length"), 10000.0, 0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*FOG*DENSITY"), QStringLiteral("Fog Density"), 1.0, 0))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*SSR"), QStringLiteral("Reflections"), true))
      << s(FieldDef::number(QStringLiteral("GLOBALS*SSR*STRENGTH"), QStringLiteral("SSR Intensity"), 0.4))
      << s(FieldDef::enumeration(QStringLiteral("AO*MODE"), QStringLiteral("Ambient Occlusion"),
                                 items({{"INACTIVE", "Off"}, {"SSAO", "SSAO"}, {"HBAO", "HBAO"}}), QStringLiteral("INACTIVE")))
      << s(FieldDef::number(QStringLiteral("GLOBALS*SSAO*FACTOR"), QStringLiteral("AO Factor"), 1.0))
      << s(FieldDef::integer(QStringLiteral("GLOBALS*SSAO*SAMPLES"), QStringLiteral("AO Samples"), 16, 1, 256))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*TONEMAPPING"), QStringLiteral("Tonemapping"), false))
      << s(FieldDef::number(QStringLiteral("GLOBALS*TONEMAPPING*EXPOSURE"), QStringLiteral("Exposure"), 0.0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*TONEMAPPING*WHITE_POINT"), QStringLiteral("White Point"), 11.2))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*LIGHT_GLARES"), QStringLiteral("Light Glares"), false))
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*INTENSITY"), QStringLiteral("Glare Intensity"), 5.0))
      // R4H§2 [V]: the further glare parameters.
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*THRESHOLD"), QStringLiteral("Glare Threshold"), 1.0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*SOFT_THRESHOLD"), QStringLiteral("Glare Soft Threshold"), 0.15))
      << s(FieldDef::integer(QStringLiteral("GLOBALS*LIGHT_GLARES*SAMPLES"), QStringLiteral("Glare Samples"), 50, 1, 80))
      << s(FieldDef::integer(QStringLiteral("GLOBALS*LIGHT_GLARES*STREAK_COUNT"), QStringLiteral("Streak Count"), 4, 2, 8))
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*ANGLE_OFFSET"), QStringLiteral("Angle Offset"), 15.0, -360, 360))
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*ANGLE_STEP"), QStringLiteral("Angle Step"), 45.0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*LENGTH"), QStringLiteral("Glare Length"), 5.0, 0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*LIGHT_GLARES*SPREAD"), QStringLiteral("Glare Spread"), 1.2))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*LIGHT_GLARES*SWIRL"), QStringLiteral("Swirl"), false))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*CHROMATIC_ABERRATION"), QStringLiteral("Chromatic Aberration"),
                             false))
      // R4P§4: per-channel offsets in output pixels, "x y" (+y up); the new-scene defaults.
      << s(FieldDef::floats(QStringLiteral("GLOBALS*CHROMATIC_ABERRATION*OFFSET_R"), QStringLiteral("Red Offset"), 2, QStringLiteral("0 0")))
      << s(FieldDef::floats(QStringLiteral("GLOBALS*CHROMATIC_ABERRATION*OFFSET_G"), QStringLiteral("Green Offset"), 2, QStringLiteral("2 0")))
      << s(FieldDef::floats(QStringLiteral("GLOBALS*CHROMATIC_ABERRATION*OFFSET_B"), QStringLiteral("Blue Offset"), 2, QStringLiteral("0 2")))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*DLSS"), QStringLiteral("DLSS"), false))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*DLSS*QUALITY"), QStringLiteral("DLSS Quality"),
                                 items({{"MAX_PERFORMANCE", "Max Performance"},
                                        {"BALANCE", "Balance"},
                                        {"MAX_QUALITY", "Max Quality"},
                                        {"ULTRA_PERFORMANCE", "Ultra Performance"}}),
                                 QStringLiteral("MAX_QUALITY")))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*GAMMA_CORRECTION"), QStringLiteral("Gamma Correction"), true))
      << s(FieldDef::number(QStringLiteral("GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MIN"), QStringLiteral("Lower output limit"), 0.0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MAX"), QStringLiteral("Upper output limit"), 1.0))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*COLOR_CORRECTION"), QStringLiteral("Color Correction"), false))
      << s(FieldDef::number(QStringLiteral("GLOBALS*TONEMAPPING*SATURATION"), QStringLiteral("Saturation"), 1.0))
      << s(FieldDef::number(QStringLiteral("GLOBALS*TONEMAPPING*CONTRAST"), QStringLiteral("Contrast"), 1.0))
      << s(FieldDef::floats(QStringLiteral("GLOBALS*TONEMAPPING*LIFT"), QStringLiteral("Lift"), 3, QStringLiteral("0 0 0")))
      << s(FieldDef::floats(QStringLiteral("GLOBALS*TONEMAPPING*GAMMA"), QStringLiteral("Gamma"), 3, QStringLiteral("1 1 1")))
      << s(FieldDef::floats(QStringLiteral("GLOBALS*TONEMAPPING*GAIN"), QStringLiteral("Gain"), 3, QStringLiteral("1 1 1")))
      << s(FieldDef::boolean(QStringLiteral("GLOBALS*COLOR_LIMITS*LIMIT_OUTPUT"), QStringLiteral("Limit Output"), true))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*DEPTH_FUNCTION"), QStringLiteral("Depth Function"),
                                 items({{"LESS", "Less"}, {"LEQUAL", "Less or Equal"}}), QStringLiteral("LEQUAL")))
      << s(FieldDef::enumeration(QStringLiteral("GLOBALS*TEXT_BB_STYLE"), QStringLiteral("Text Bounding-Box Style"),
                                 items({{"TIGHT", "Tight"},
                                        {"FULL_HEIGHT", "Full Height"},
                                        {"MAX_SIZE", "Max Size"},
                                        {"2X_TIGHT", "2x Tight"}}),
                                 QStringLiteral("FULL_HEIGHT")))
      << s(FieldDef::boolean(QStringLiteral("GLOBAL_ILLUMINATION_FX*ENABLED"), QStringLiteral("Global Illumination"),
                             false))
      << s(FieldDef::text(QStringLiteral("FRAME_RATE"), QStringLiteral("Frame Rate")));
    // Global Settings → Asset Placement: the image zones (GMA§2.6), one undo step per edit
    // on the property location, labelled with the row (GMA§6.7).
    for (const auto &[zone, label] : {std::pair{"BACKGROUND", "Background"}, std::pair{"FOREGROUND", "Foreground"}, std::pair{"AUX", "Aux"}}) {
        const QString z = QLatin1String(zone), l = QLatin1String(label);
        f << s(FieldDef::textureImage(z + QStringLiteral("*IMAGE*IMAGE"), l))
          << s(FieldDef::text(z + QStringLiteral("*IMAGE*NAME"), l + QStringLiteral(" Name")))
          << s(FieldDef::boolean(z + QStringLiteral("*IMAGE*ACTIVE"), l + QStringLiteral(" Active"), false));
        if (z != QLatin1String("AUX"))
            f << s(FieldDef::enumeration(z + QStringLiteral("*IMAGE*STEREO_MODE"), l + QStringLiteral(" Stereo Mode"), stereoModeItems(),
                                         QStringLiteral("NONE")));
    }
    return f;
}

static QList<FieldDef> textV4BaseFields(const QString &selectAll);

QList<FieldDef> textV4Fields()
{
    const QString selectAll = QStringLiteral("*EDITOR*SELECT ALL");
    QList<FieldDef> fields = textV4BaseFields(selectAll);
    const auto list = [](std::initializer_list<double> values) { return QVariant::fromValue(QList<double>(values)); };
    // TV§10 (M8), "Font Effects": per face of the text Bold, Shear, Offset and Scale, two
    // numbers each in em (TV§8). `FONT_EFFECT*/<face>*BOLD GET <face>`, `… SET <x> <y> <face>`;
    // a face the text does not have answers an error, and its rows are not shown.
    for (int face = 0; face < kTextV4EffectFaces; ++face) {
        const QString base = QStringLiteral("FONT_EFFECT*/%1*").arg(face), index = QString::number(face);
        const QString of = kTextV4EffectFaces > 1 ? QStringLiteral(" (Face %1)").arg(face + 1) : QString();
        fields << FieldDef::floats(base + QStringLiteral("BOLD"), QStringLiteral("Font Effect Bold") + of, 2, list({0, 0})).withArgumentLast(index)
               << FieldDef::floats(base + QStringLiteral("SHEAR"), QStringLiteral("Font Effect Shear") + of, 2, list({0, 0})).withArgumentLast(index)
               << FieldDef::floats(base + QStringLiteral("OFFSET"), QStringLiteral("Font Effect Offset") + of, 2, list({0, 0})).withArgumentLast(index)
               << FieldDef::floats(base + QStringLiteral("SCALE"), QStringLiteral("Font Effect Scale") + of, 2, list({1, 1})).withArgumentLast(index);
    }
    // TV§10 (M8), "Sharp": Draw as Texture with its level of detail and blur (TV§7.1).
    fields << FieldDef::boolean(QStringLiteral("RENDERING*RAZOR*OFFSCREEN*ENABLE"), QStringLiteral("Draw as Texture"), false)
           << FieldDef::number(QStringLiteral("RENDERING*RAZOR*OFFSCREEN*LOD"), QStringLiteral("Level of Details"), 4.0)
           << FieldDef::number(QStringLiteral("RENDERING*RAZOR*OFFSCREEN*BLUR"), QStringLiteral("Blur"), 0.0);
    // TV§10 (M4), "Geometry": the text's own extrusion (its other properties answer only
    // while it is on, TV§14.1 A) and the texture coordinates (TV§7.2).
    const QString ex = QStringLiteral("RENDERING*GEOMETRY*EXTRUSION*");
    fields << FieldDef::boolean(ex + QStringLiteral("ACTIVE"), QStringLiteral("Extrusion"), false)
           << FieldDef::enumeration(ex + QStringLiteral("BTYPE"), QStringLiteral("Extrusion Type"),
                                    items({{"TYPE1", "Type 1"}, {"TYPE2", "Type 2"}, {"TYPE3", "Type 3"}, {"TYPE4", "Type 4"}, {"TYPE5", "Type 5"},
                                           {"TYPE6", "Type 6"}, {"TYPE7", "Type 7"}, {"TYPE8", "Type 8"}, {"TYPE9", "Type 9"}}),
                                    QStringLiteral("TYPE1"))
           << FieldDef::number(ex + QStringLiteral("DEPTH"), QStringLiteral("Extrusion Depth"), 10.0)
           << FieldDef::number(ex + QStringLiteral("BSIZE"), QStringLiteral("Extrusion Size"), 0.0)
           << FieldDef::number(ex + QStringLiteral("SHADING_ANGLE"), QStringLiteral("Extrusion Shading Angle"), 30.0)
           << FieldDef::boolean(ex + QStringLiteral("BACKFACE"), QStringLiteral("Visualise Backface"), true)
           << FieldDef::enumeration(QStringLiteral("TEXGEN*MODE"), QStringLiteral("Cubic Mode"), items({{"OFF", "Off"}, {"CUBIC", "Cubic"}}), QStringLiteral("OFF"))
           << FieldDef::floats(QStringLiteral("TEXGEN*CUBIC*SCALING"), QStringLiteral("Texture Scaling"), 3, list({1, 1, 1}))
           << FieldDef::floats(QStringLiteral("TEXGEN*CUBIC*TRANSLATION"), QStringLiteral("Texture Translation"), 3, list({0, 0, 0}))
           << FieldDef::floats(QStringLiteral("TEXGEN*CUBIC*ROTATION"), QStringLiteral("Texture UV Rotation"), 3, list({0, 0, 0}));
    return fields;
}

static QList<FieldDef> textV4BaseFields(const QString &selectAll)
{
    return {
        FieldDef::rawString(QStringLiteral("UTF8_TEXT"), QStringLiteral("Text")),
        // Engine 600 <-> guide "60.0": shown as value / 10 ([I] M4-G9).
        [&] {
            FieldDef f = FieldDef::integer(QStringLiteral("EDITOR*FONT_SIZE"), QStringLiteral("Font Size"), 60.0, 0, 10000)
                             .scaled(0.1)
                             .before(selectAll)
                             .mixedWhenEmpty();
            f.integerDisplay = false;
            return f;
        }(),
        FieldDef::color(QStringLiteral("EDITOR*COLOR"), QStringLiteral("Text Color"), rgba(1, 1, 1)).before(selectAll).mixedWhenEmpty(),
        // TV§10 (M7): the styles of the selected characters. A GET over characters that differ
        // answers nothing (TV§3.1): shown as mixed. The selection itself, to follow the renderer's.
        FieldDef::enumeration(QStringLiteral("EDITOR*MODIFIER"), QStringLiteral("Modifier"),
                              items({{"NONE", "None"}, {"SUBSCRIPT", "Subscript"}, {"SUPERSCRIPT", "Superscript"}}), QStringLiteral("NONE"))
            .before(selectAll)
            .mixedWhenEmpty(),
        FieldDef::boolean(QStringLiteral("EDITOR*UNDERLINE"), QStringLiteral("Underline"), false).before(selectAll).mixedWhenEmpty(),
        FieldDef::number(QStringLiteral("EDITOR*UNDERLINE*THICKNESS_REL"), QStringLiteral("Underline Thickness Relative"), 0.08).before(selectAll).mixedWhenEmpty(),
        FieldDef::number(QStringLiteral("EDITOR*UNDERLINE*THICKNESS_ABS"), QStringLiteral("Underline Thickness Absolute"), 0.0).before(selectAll).mixedWhenEmpty(),
        FieldDef::number(QStringLiteral("EDITOR*UNDERLINE*OFFSET_REL"), QStringLiteral("Underline Offset Relative"), 0.0).before(selectAll).mixedWhenEmpty(),
        FieldDef::number(QStringLiteral("EDITOR*UNDERLINE*OFFSET_ABS"), QStringLiteral("Underline Offset Absolute"), 0.0).before(selectAll).mixedWhenEmpty(),
        FieldDef::enumeration(QStringLiteral("UNDERLINE*POSITIONING"), QStringLiteral("Underline Position"),
                              items({{"BASELINE", "Baseline"}, {"HALF_DESCENDER", "Half Descender"}, {"DESCENDER", "Descender"}}),
                              QStringLiteral("HALF_DESCENDER")),
        FieldDef::text(QStringLiteral("EDITOR*SELECT"), QStringLiteral("Selection")),
        FieldDef::enumeration(QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*HORIZONTAL"), QStringLiteral("Horizontal Alignment"),
                              items({{"LEFT", "Left"}, {"CENTER", "Center"}, {"RIGHT", "Right"}}), QStringLiteral("LEFT")),
        FieldDef::enumeration(QStringLiteral("LAYOUT*HORIZONTAL*ALIGNMENT*VERTICAL"), QStringLiteral("Vertical Alignment"),
                              items({{"TOP", "Top"}, {"MIDDLE", "Middle"}, {"BOTTOM", "Bottom"}}), QStringLiteral("TOP")),
        // TV§14.1 A: each orientation has its own alignment pair (a vertical text: RIGHT / TOP fresh).
        FieldDef::enumeration(QStringLiteral("LAYOUT*VERTICAL*ALIGNMENT*HORIZONTAL"), QStringLiteral("Horizontal Alignment (Vertical Text)"),
                              items({{"LEFT", "Left"}, {"CENTER", "Center"}, {"RIGHT", "Right"}}), QStringLiteral("RIGHT")),
        FieldDef::enumeration(QStringLiteral("LAYOUT*VERTICAL*ALIGNMENT*VERTICAL"), QStringLiteral("Vertical Alignment (Vertical Text)"),
                              items({{"TOP", "Top"}, {"MIDDLE", "Middle"}, {"BOTTOM", "Bottom"}}), QStringLiteral("TOP")),
        FieldDef::enumeration(QStringLiteral("WRAPPING*MODE"), QStringLiteral("Wrapping"),
                              items({{"NONE", "None"}, {"WORD", "Word"}, {"SPACE", "Space"}, {"ANY", "Any"}}),
                              QStringLiteral("NONE")),
        // TV§10: percent fields show the stored value × 100.
        FieldDef::number(QStringLiteral("LINE_HEIGHT*SCALE"), QStringLiteral("Line Height %"), 1.0).scaled(100),
        FieldDef::number(QStringLiteral("LINE_HEIGHT*EXTEND_REL"), QStringLiteral("Line Height Relative"), 0.0),
        FieldDef::number(QStringLiteral("LINE_HEIGHT*EXTEND_ABS"), QStringLiteral("Leading"), 0.0),
        FieldDef::number(QStringLiteral("TEXT_BOX*WIDTH"), QStringLiteral("Text Box Width"), 0.0, 0),
        FieldDef::number(QStringLiteral("TEXT_BOX*HEIGHT"), QStringLiteral("Text Box Height"), 0.0, 0),
        FieldDef::enumeration(QStringLiteral("TEXT_BOX*ADJUSTMENT"), QStringLiteral("Text Box Adjustment"),
                              items({{"NONE", "None"}, {"ALIGNMENT", "Alignment"}, {"FIRST_LINE", "First Line"}}), QStringLiteral("FIRST_LINE")),
        // TV§10 (M6): the orientation, and the direction that belongs to each one.
        FieldDef::enumeration(QStringLiteral("LAYOUT"), QStringLiteral("Orientation"), items({{"HORIZONTAL", "Horizontal"}, {"VERTICAL", "Vertical"}}),
                              QStringLiteral("HORIZONTAL")),
        FieldDef::enumeration(QStringLiteral("LAYOUT*HORIZONTAL*SCRIPT_DIRECTION"), QStringLiteral("Script Direction"),
                              items({{"LEFT_TO_RIGHT", "Left to right"}, {"RIGHT_TO_LEFT", "Right to left"}}), QStringLiteral("LEFT_TO_RIGHT")),
        // A text made vertical has its columns right to left (what LAYOUT SET VERTICAL writes).
        FieldDef::enumeration(QStringLiteral("LAYOUT*VERTICAL*COLUMN_PROGRESSION"), QStringLiteral("Column Order"),
                              items({{"LEFT_TO_RIGHT", "Left to right"}, {"RIGHT_TO_LEFT", "Right to left"}}), QStringLiteral("RIGHT_TO_LEFT")),
        // Letter spacing is a style of the characters: select all first, like the size and the colour.
        FieldDef::number(QStringLiteral("EDITOR*LETTER_SPACING*SCALE"), QStringLiteral("Letter Spacing %"), 1.0).scaled(100).before(selectAll).mixedWhenEmpty(),
        FieldDef::number(QStringLiteral("EDITOR*LETTER_SPACING*EXTEND_REL"), QStringLiteral("Letter Spacing Relative"), 0.0).before(selectAll).mixedWhenEmpty(),
        FieldDef::number(QStringLiteral("EDITOR*LETTER_SPACING*EXTEND_ABS"), QStringLiteral("Letter Spacing Absolute"), 0.0).before(selectAll).mixedWhenEmpty(),
        // TV§10 (M5): automatic font size (the sizes shown as value / 10, like the font size) and tabs.
        FieldDef::boolean(QStringLiteral("AUTO_FONT_SIZE*ACTIVE"), QStringLiteral("Automatic Font Size"), false),
        [] {
            FieldDef f = FieldDef::integer(QStringLiteral("AUTO_FONT_SIZE*MIN_SIZE"), QStringLiteral("Automatic Font Size Minimum"), 10.0, 0, 10000).scaled(0.1);
            f.integerDisplay = false;
            return f;
        }(),
        [] {
            FieldDef f = FieldDef::integer(QStringLiteral("AUTO_FONT_SIZE*MAX_SIZE"), QStringLiteral("Automatic Font Size Maximum"), 60.0, 0, 10000).scaled(0.1);
            f.integerDisplay = false;
            return f;
        }(),
        FieldDef::enumeration(QStringLiteral("WHITESPACE*TAB_MODE"), QStringLiteral("Tab Mode"),
                              items({{"TAB_STOP", "Tab Stop"}, {"SPACE", "Space"}, {"GLYPH", "Glyph"}}), QStringLiteral("TAB_STOP")),
        FieldDef::number(QStringLiteral("WHITESPACE*TAB_STOP_WIDTH"), QStringLiteral("Tab Stop Width"), 240.0, 0),
        FieldDef::enumeration(QStringLiteral("RENDERING*METHOD"), QStringLiteral("Rendering Method"),
                              items({{"GEOMETRY", "Geometry"}, {"RAZOR", "Sharp"}}), QStringLiteral("RAZOR")),
        FieldDef::enumeration(QStringLiteral("RENDERING*BOUNDING_BOX*TYPE"), QStringLiteral("Bounding Box"),
                              items({{"TYPOGRAPHIC", "Typographic"}, {"GEOMETRIC", "Geometric"}, {"TEXT_BOX", "Text Box"}}),
                              QStringLiteral("TYPOGRAPHIC")),
        FieldDef::fontSlot(QStringLiteral("EDITOR*FONT_FACE"), QStringLiteral("Font")).before(selectAll),
    };
}

QList<FieldDef> classicTextFields(bool effects)
{
    QList<FieldDef> f{
        FieldDef::rawString(QStringLiteral("TEXT"), QStringLiteral("Text")).stripTrailingNewline(),
        FieldDef::enumeration(QStringLiteral("ORIENTATION"), QStringLiteral("Horizontal Orientation"),
                              items({{"LEFT", "Left"},
                                     {"RIGHT", "Right"},
                                     {"CENTER", "Center"},
                                     {"JUSTIFIED", "Justify"},
                                     {"SCALE_JUSTIFIED", "Scaled"},
                                     {"CHAR", "Justify to Character"}}),
                              QStringLiteral("LEFT")),
        FieldDef::enumeration(QStringLiteral("VERTICAL_ORIENTATION"), QStringLiteral("Vertical Orientation"),
                              items({{"TOP", "Top"}, {"FIRST_LINE", "First Line"}, {"CENTER", "Center"}, {"BOTTOM", "Bottom"}}),
                              QStringLiteral("FIRST_LINE")),
        FieldDef::fontSlot(QStringLiteral("FONT"), QStringLiteral("Font")),
        // TE§9: "Kerning" is the kerning at the cursor (PROP*KERNING); KERNING is the letter spacing.
        FieldDef::number(QStringLiteral("KERNING"), QStringLiteral("Letter Spacing"), 0.0),
        FieldDef::number(QStringLiteral("WORD_SPACING"), QStringLiteral("Word Spacing"), 0.0),
        FieldDef::number(QStringLiteral("LINE_SPACING"), QStringLiteral("Leading"), 0.0),
        FieldDef::boolean(QStringLiteral("TBOX*STATE"), QStringLiteral("Active"), false),
        FieldDef::enumeration(QStringLiteral("TBOX*ANYCHAR"), QStringLiteral("Wrap"), items({{"0", "Word"}, {"1", "Any"}}), QStringLiteral("0")),
        FieldDef::boolean(QStringLiteral("TBOX*SCALING"), QStringLiteral("Scaling"), true),
        FieldDef::number(QStringLiteral("TBOX*WIDTH"), QStringLiteral("Width"), 500.0, 0),
        FieldDef::number(QStringLiteral("TBOX*HEIGHT"), QStringLiteral("Height"), 500.0, 0),
    };
    if (!effects)
        return f;
    // The tabs of the Classic Text Editor (specs/render/text-effects.md TE§9). The labels are
    // the rows'; the undo labels name the group where a label alone would not tell.
    const pv::EnumItems types = items({{"NONE", "Geometry"}, {"T", "Texture"}, {"PATH", "Path"}, {"VECTTEX", "Sharp"}});
    // "Anisotropic: mip-map or a filter rate" (TE§9); the value is a number (TE§3.1).
    const pv::EnumItems rates = items({{"0", "Mip-Map"}, {"2", "2X"}, {"4", "4X"}, {"8", "8X"}, {"16", "16X"}});
    const auto grey = [](double v, double a) { return QVariant::fromValue(QList<double>{v, v, v, a}); };
    const QString sh = QStringLiteral("DROP_SHADOW*");
    f << FieldDef::rawString(QStringLiteral("CHAR"), QStringLiteral("Justification Char"))
      // Basic
      << FieldDef::boolean(QStringLiteral("USEUNDER_LINE"), QStringLiteral("Underline"), false)
      << FieldDef::number(QStringLiteral("PROP*KERNING"), QStringLiteral("Kerning"), 0.0).withArgument(QStringLiteral("1.0"))
      << FieldDef::boolean(QStringLiteral("USEFIXED"), QStringLiteral("Fixed"), false).undoAs(QStringLiteral("Fixed Letter Spacing"))
      << FieldDef::enumeration(QStringLiteral("UNDERLINE_TYPE"), QStringLiteral("Include Space"),
                               items({{"INCLUDE_SPACE", "Include Space"}, {"EXCLUDE_SPACE", "Exclude Space"}}), QStringLiteral("EXCLUDE_SPACE"))
             .undoAs(QStringLiteral("Underline Include Space"))
      << FieldDef::number(QStringLiteral("UNDERLINE"), QStringLiteral("Position"), 0.0).undoAs(QStringLiteral("Underline Position"))
      << FieldDef::number(QStringLiteral("UNDERLINE_SIZE"), QStringLiteral("Width"), 1.0, 0.1).undoAs(QStringLiteral("Underline Width"))
      << FieldDef::boolean(QStringLiteral("MATERIAL*COLOR_ENABLE"), QStringLiteral("Colored"), false)
      << FieldDef::boolean(QStringLiteral("MATERIAL*ENLIGHTED"), QStringLiteral("Lighted"), false)
      << FieldDef::color(QStringLiteral("MATERIAL*COLOR"), QStringLiteral("Color"), grey(1, 1)).undoAs(QStringLiteral("Text Color"))
      << FieldDef::enumeration(QStringLiteral("TEXT_TYPE"), QStringLiteral("Type"), types, QStringLiteral("NONE")).undoAs(QStringLiteral("Text Type"))
      << FieldDef::enumeration(QStringLiteral("DETAIL"), QStringLiteral("Detail"),
                               items({{"AUTO", "Auto"}, {"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"}, {"5", "5"}, {"6", "6"}}),
                               QStringLiteral("AUTO"))
      << FieldDef::number(QStringLiteral("SHARPEN"), QStringLiteral("Sharpen"), 0.0)
      << FieldDef::enumeration(QStringLiteral("ANISOTROPY"), QStringLiteral("Anisotropic"), rates, QStringLiteral("4"))
      // Shadow
      << FieldDef::boolean(QStringLiteral("DROP_SHADOW"), QStringLiteral("Shadow"), false)
      << FieldDef::fontSlot(sh + QStringLiteral("FONT"), QStringLiteral("Font")).undoAs(QStringLiteral("Shadow Font"))
      << FieldDef::number(sh + QStringLiteral("DIRECTION"), QStringLiteral("Direction"), 320.0, 0, 360).undoAs(QStringLiteral("Shadow Direction"))
      << FieldDef::number(sh + QStringLiteral("DISTANCE"), QStringLiteral("Distance"), 10.0, 0).undoAs(QStringLiteral("Shadow Distance"))
      << FieldDef::number(sh + QStringLiteral("Z_OFFSET"), QStringLiteral("Z-Offset"), -0.5).undoAs(QStringLiteral("Shadow Z-Offset"))
      << FieldDef::number(sh + QStringLiteral("MATERIAL*ALPHA"), QStringLiteral("Alpha"), 100.0, 0, 100).undoAs(QStringLiteral("Shadow Alpha"))
      << FieldDef::boolean(sh + QStringLiteral("MATERIAL*COLOR_ENABLE"), QStringLiteral("Color"), false).undoAs(QStringLiteral("Shadow Colored"))
      << FieldDef::color(sh + QStringLiteral("MATERIAL*COLOR"), QStringLiteral("Color"), grey(0.8, 1)).undoAs(QStringLiteral("Shadow Color"))
      << FieldDef::boolean(sh + QStringLiteral("MATERIAL*ENLIGHTED"), QStringLiteral("Lighted"), false).undoAs(QStringLiteral("Shadow Lighted"))
      << FieldDef::enumeration(sh + QStringLiteral("TEXT_TYPE"), QStringLiteral("Type"), types, QStringLiteral("T")).undoAs(QStringLiteral("Shadow Type"))
      << FieldDef::number(sh + QStringLiteral("SHARPEN"), QStringLiteral("Sharpen"), 0.0).undoAs(QStringLiteral("Shadow Sharpen"))
      << FieldDef::enumeration(sh + QStringLiteral("ANISOTROPY"), QStringLiteral("Anisotropic"), rates, QStringLiteral("4"))
             .undoAs(QStringLiteral("Shadow Anisotropic"))
      // Special
      << FieldDef::enumeration(QStringLiteral("TEXT_DIRECTION"), QStringLiteral("Direction"),
                               items({{"LEFT_TO_RIGHT", "Left to Right"},
                                      {"RIGHT_TO_LEFT", "Right to Left"},
                                      {"TOP_TO_BOTTOM", "Downwards"},
                                      {"BOTTOM_TO_TOP", "Upwards"}}),
                               QStringLiteral("LEFT_TO_RIGHT"))
             .undoAs(QStringLiteral("Text Direction"));
    return f;
}

QString classicTextPosition(const QString &text, int cursor)
{
    const QString before = text.left(std::clamp(cursor, 0, int(text.size())));
    const qsizetype lineStart = before.lastIndexOf(u'\n') + 1;
    return QStringLiteral("%1.%2").arg(before.count(u'\n') + 1).arg(before.mid(lineStart).toUcs4().size());
}

QList<FieldDef> containerFields()
{
    FieldDef name;
    name.key = name.path = QStringLiteral("NAME");
    name.kind = FieldKind::ContainerName;
    name.label = QStringLiteral("Rename Container");
    name.undo = UndoScope::Object;
    // The UI limits the label to 0..15 (palette size, P§4.1); the engine does not.
    return {name, FieldDef::integer(QStringLiteral("GUI_COLOR_INDEX"), QStringLiteral("Color Label"), 0, 0, 15)};
}

// ---------------------------------------------------------------------------
// transformation logic

ScaleLock scaleLockFromEngine(int v)
{
    switch (v) {
    case 0:
        return ScaleLock::Locked;
    case 2:
        return ScaleLock::Proportional;
    default:
        return ScaleLock::Single;
    }
}

int scaleLockToEngine(ScaleLock m)
{
    switch (m) {
    case ScaleLock::Locked:
        return 0;
    case ScaleLock::Single:
        return 1;
    case ScaleLock::Proportional:
        return 2;
    }
    return 0;
}

QList<QPair<int, double>> scalingWrites(ScaleLock mode, int axis, double newValue, const double current[3])
{
    QList<QPair<int, double>> out;
    if (axis < 0 || axis > 2)
        return out;
    if (mode == ScaleLock::Single) {
        out.append({axis, newValue});
        return out;
    }
    const double old = current[axis];
    if (mode == ScaleLock::Proportional && old != 0) {
        const double ratio = newValue / old;
        for (int a = 0; a < 3; ++a)
            out.append({a, a == axis ? newValue : current[a] * ratio});
        return out;
    }
    // Locked, or proportional from 0 (behaves as L, ui §3).
    for (int a = 0; a < 3; ++a)
        out.append({a, newValue});
    return out;
}

QString spacePath(CoordSpace space, const QString &path)
{
    if (space == CoordSpace::Parent)
        return path;
    static const QRegularExpression re(QStringLiteral("^(POSITION|ROTATION|SCALING|CENTER)\\*[XYZ]$"));
    if (!re.match(path).hasMatch())
        return path;
    return (space == CoordSpace::World ? QStringLiteral("W_") : QStringLiteral("L_")) + path;
}

QList<QPair<QString, double>> coneWrites(const QString &key, double value, double inner, double outer)
{
    QList<QPair<QString, double>> out;
    value = std::clamp(value, 0.0, 180.0);
    if (key == QLatin1String("OUTER_CONE_ANGLE")) {
        out.append({key, value});
        if (inner > value)
            out.append({QStringLiteral("INNER_CONE_ANGLE"), value});
    } else if (key == QLatin1String("INNER_CONE_ANGLE")) {
        out.append({key, std::min(value, outer)});
    }
    return out;
}

// ---------------------------------------------------------------------------
// container panel

EditorKind classify(const ContainerData::Property &p)
{
    const QString &k = p.kind;
    if (k == QLatin1String("TRANSFORMATION"))
        return p.typeId == QLatin1String("BoxTransformation") ? EditorKind::BoxTransformation : EditorKind::Transformation;
    if (k == QLatin1String("GEOM")) {
        if (p.typeId == QLatin1String("BUILT_IN*GEOM*TEXT"))
            return EditorKind::TextV4;
        if (p.typeId == QLatin1String("BUILT_IN*GEOM*CLASSIC_TEXT"))
            return EditorKind::TextClassic;
        if (p.typeId == QLatin1String("BUILT_IN*GEOM*QUAD") || p.typeId == QLatin1String("BUILT_IN*GEOM*RECT"))
            return EditorKind::None; // built-ins without a descriptor (P§11.2)
        if (p.typeId.startsWith(QLatin1String("BUILT_IN*GEOM*")))
            return EditorKind::GeometryPlugin;
        return EditorKind::None;
    }
    if (k == QLatin1String("FUNCTION"))
        return EditorKind::FunctionPlugin;
    if (k == QLatin1String("SHADER") && p.typeId.startsWith(QLatin1String("BUILT_IN*SHADER*")))
        return EditorKind::ShaderPlugin; // `{BUILT_IN*SHADER*SoftMask SHADER #c*SHADER}` (PSH§2.5)
    if (k == QLatin1String("RENDERER_SHADER_PLUGIN") && p.typeId.startsWith(QLatin1String("BUILT_IN*RENDERER_SHADER*")))
        return EditorKind::ShaderPlugin; // the generic page at #c*RENDERER_SHADER_PLUGIN (SKA§34.4)
    if (k == QLatin1String("SCRIPT"))
        return EditorKind::Script; // `{SCRIPT SCRIPT #c*SCRIPT {ICON …}}` (M6§8.1)
    if (k == QLatin1String("MATERIAL"))
        return EditorKind::MaterialClassic;
    if (k == QLatin1String("MATERIAL_DEFINITION")) {
        if (p.typeId.endsWith(QLatin1String("RenderSystemMaterialPhong")))
            return EditorKind::MaterialPhong;
        if (p.typeId.endsWith(QLatin1String("RenderSystemMaterialPBR")))
            return EditorKind::MaterialPbr;
        if (p.typeId.endsWith(QLatin1String("RenderSystemMaterialInvisible")))
            return EditorKind::MaterialInvisible;
        return EditorKind::None;
    }
    if (k == QLatin1String("TEXTURE"))
        return EditorKind::Texture;
    if (k == QLatin1String("ALPHA"))
        return EditorKind::Alpha;
    if (k == QLatin1String("KEY"))
        return EditorKind::Key;
    if (k == QLatin1String("EXPERT"))
        return EditorKind::Expert;
    if (k == QLatin1String("EXTRUSION"))
        return EditorKind::Extrusion;
    if (k == QLatin1String("MASK_SOURCE"))
        return EditorKind::MaskSource;
    if (k == QLatin1String("MASK_TARGET"))
        return EditorKind::MaskTarget;
    if (k == QLatin1String("SHADOW_CASTER"))
        return EditorKind::ShadowCaster;
    if (k == QLatin1String("SHADOW_RECEIVER"))
        return EditorKind::ShadowReceiver;
    if (k == QLatin1String("LIGHT_LAYER_PLUGIN"))
        return EditorKind::LightLayer;
    if (k == QLatin1String("MASKING_PLUGIN"))
        return EditorKind::Masking;
    if (k == QLatin1String("TEXTURE_SLOT_PLUGIN"))
        return EditorKind::TextureSlot;
    if (k == QLatin1String("LIGHT"))
        return EditorKind::LightV4;
    static const QHash<QString, EditorKind> b4f = {
        {QStringLiteral("GLOW"), EditorKind::Glow},
        {QStringLiteral("CLIPPER_TARGET"), EditorKind::ClipperTarget},
        {QStringLiteral("LOOK_AT"), EditorKind::LookAt},
        {QStringLiteral("PRIORITY"), EditorKind::ZSortPriority},
        {QStringLiteral("WINDOW_MASK"), EditorKind::WindowMask},
        {QStringLiteral("INSTANCING_PLUGIN"), EditorKind::Instancing},
        {QStringLiteral("INSTANCING_PRODUCER_PLUGIN"), EditorKind::InstancingProducer},
        {QStringLiteral("PROJECTOR"), EditorKind::Projector},
        {QStringLiteral("PROJECTION_TARGET"), EditorKind::ProjectionTarget},
        {QStringLiteral("VIRTUAL_WINDOW"), EditorKind::VirtualWindow},
    };
    return b4f.value(k, EditorKind::None);
}

QString editorKindName(EditorKind k)
{
    switch (k) {
    case EditorKind::Transformation: return QStringLiteral("Transformation");
    case EditorKind::BoxTransformation: return QStringLiteral("Box Transformation");
    case EditorKind::Alpha: return QStringLiteral("Alpha");
    case EditorKind::Key: return QStringLiteral("Key");
    case EditorKind::Expert: return QStringLiteral("Expert");
    case EditorKind::MaskSource: return QStringLiteral("Mask Source");
    case EditorKind::MaskTarget: return QStringLiteral("Mask Target");
    case EditorKind::ShadowCaster: return QStringLiteral("Shadow Caster");
    case EditorKind::ShadowReceiver: return QStringLiteral("Shadow Receiver");
    case EditorKind::LightLayer: return QStringLiteral("Light Layer");
    case EditorKind::Masking: return QStringLiteral("Masking");
    case EditorKind::TextureSlot: return QStringLiteral("Texture Slot");
    case EditorKind::Glow: return QStringLiteral("Glow");
    case EditorKind::ClipperTarget: return QStringLiteral("Clipper");
    case EditorKind::LookAt: return QStringLiteral("Look-At");
    case EditorKind::ZSortPriority: return QStringLiteral("Z-Sort Priority");
    case EditorKind::WindowMask: return QStringLiteral("Window Mask");
    case EditorKind::Instancing: return QStringLiteral("Instancing");
    case EditorKind::InstancingProducer: return QStringLiteral("Instancing Producer");
    case EditorKind::Projector: return QStringLiteral("Projector Source");
    case EditorKind::ProjectionTarget: return QStringLiteral("Projector Target");
    case EditorKind::VirtualWindow: return QStringLiteral("Virtual Window");
    case EditorKind::Extrusion: return QStringLiteral("Extrusion");
    case EditorKind::MaterialClassic: return QStringLiteral("Material");
    case EditorKind::MaterialPhong: return QStringLiteral("Phong Material");
    case EditorKind::MaterialPbr: return QStringLiteral("PBR Material");
    case EditorKind::MaterialInvisible: return QStringLiteral("Invisible Material");
    case EditorKind::Texture: return QStringLiteral("Texture");
    case EditorKind::LightV4: return QStringLiteral("Light");
    case EditorKind::TextV4: return QStringLiteral("Text");
    case EditorKind::TextClassic: return QStringLiteral("Classic Text");
    case EditorKind::GeometryPlugin: return QStringLiteral("Geometry");
    case EditorKind::FunctionPlugin: return QStringLiteral("Function");
    case EditorKind::ShaderPlugin: return QStringLiteral("Shader");
    case EditorKind::Script: return QStringLiteral("Script");
    case EditorKind::None: break;
    }
    return QStringLiteral("Property");
}

QString pluginIdOf(const ContainerData::Property &p)
{
    if (p.typeId.startsWith(QLatin1String("BUILT_IN*")))
        return p.typeId;
    if (p.kind == QLatin1String("FUNCTION")) {
        const QString name = p.location.section(QStringLiteral("*FUNCTION*"), 1);
        if (!name.isEmpty())
            return QStringLiteral("BUILT_IN*FUNCTION*") + name;
    }
    return {};
}

TreeItem iconItemFor(const ContainerData::Property &p, const QList<TreeItem> &rowItems)
{
    TreeItem::Kind want = TreeItem::Kind::Other;
    QString name;
    if (p.kind == QLatin1String("TRANSFORMATION"))
        want = TreeItem::Kind::Transformation;
    else if (p.kind == QLatin1String("GEOM"))
        want = TreeItem::Kind::Geometry;
    else if (p.kind == QLatin1String("MATERIAL"))
        want = TreeItem::Kind::Material;
    else if (p.kind == QLatin1String("TEXTURE"))
        want = TreeItem::Kind::Texture;
    else if (p.kind == QLatin1String("MATERIAL_DEFINITION"))
        want = TreeItem::Kind::MaterialDefinition;
    else if (p.kind == QLatin1String("SUBSCENE"))
        want = TreeItem::Kind::Subscene;
    else if (p.kind == QLatin1String("FUNCTION")) {
        want = TreeItem::Kind::Function;
        name = p.location.section(QStringLiteral("*FUNCTION*"), 1);
    } else {
        want = TreeItem::Kind::BuiltIn;
        name = p.kind;
    }
    // The shader's class is in the type id (`BUILT_IN*SHADER*SoftMask`): its class icon.
    const QString shader = p.kind == QLatin1String("SHADER") && p.typeId.startsWith(QLatin1String("BUILT_IN*SHADER*")) ? p.typeId.mid(16) : QString();
    for (const TreeItem &i : rowItems)
        if (i.kind == want && (name.isEmpty() || i.name == name)) {
            TreeItem out = i;
            if (!shader.isEmpty())
                out.cls = shader;
            return out;
        }
    if (!shader.isEmpty()) {
        TreeItem out = TreeItem::fromToken(p.location);
        out.cls = shader;
        return out;
    }
    if (!p.icon.isEmpty() && p.icon.contains(u'#'))
        return TreeItem::fromToken(p.icon);
    return TreeItem::fromToken(p.location);
}

QString activationLabel(const ContainerData::Property &p, bool on)
{
    QString kind = p.kind;
    if (kind == QLatin1String("FUNCTION"))
        kind = p.location.section(QStringLiteral("*FUNCTION*"), 1);
    return (on ? QStringLiteral("Activating ") : QStringLiteral("Deactivating ")) + kind;
}

// ---------------------------------------------------------------------------
// refresh policy

QStringList undoReplyLocations(const QString &payload)
{
    QStringList out;
    for (const ReplyValue &g : ReplyParser::parse(payload)) {
        if (!g.isList())
            continue;
        // {<class> <location> {<remembered locations>}}
        const QString loc = g.at(1).toString();
        if (!loc.isEmpty() && !out.contains(loc))
            out << loc;
        for (const QString &r : g.at(2).toStringList())
            if (!r.isEmpty() && !out.contains(r))
                out << r;
    }
    return out;
}

bool touchesAny(const QStringList &locations, const QStringList &objects)
{
    auto under = [](const QString &a, const QString &b) {
        // a is b, or a is below b on a '*' boundary.
        return a == b || (a.startsWith(b) && a.size() > b.size() && a[b.size()] == u'*');
    };
    for (const QString &l : locations)
        for (const QString &o : objects)
            if (!l.isEmpty() && !o.isEmpty() && (under(l, o) || under(o, l)))
                return true;
    return false;
}

RefreshTrigger parseRefreshTrigger(const QString &textIn)
{
    RefreshTrigger t;
    QString text = textIn.trimmed();
    if (text.startsWith(QLatin1String("NO_DELAY ")))
        text = text.mid(9);
    const QStringList w = text.split(u' ', Qt::SkipEmptyParts);
    if (w.isEmpty())
        return t;
    if (w.value(0) == QLatin1String("UNDO_REDO") && w.value(1) == QLatin1String("UPDATE")) {
        t.kind = RefreshTrigger::Kind::UndoRedoUpdate;
    } else if (w.value(0) == QLatin1String("ICON_CHANGED")) {
        // ICON_CHANGED #d MATERIAL_DEFINITION*#d #c*MATERIAL_DEFINITION, or #c*TEXTURE alone
        t.kind = RefreshTrigger::Kind::IconChanged;
        t.object = w.value(1);
        t.location = w.size() >= 4 ? w.value(3) : (w.value(1).contains(u'*') ? w.value(1) : QString());
    } else if (w.value(0) == QLatin1String("CONTAINER_EDITOR") && w.value(1) == QLatin1String("TRANSFORMATION")) {
        t.kind = RefreshTrigger::Kind::ContainerTransformation;
        t.location = w.value(2);
    } else if (w.value(0) == QLatin1String("GUI_REBUILD_CONTAINER")) {
        t.kind = RefreshTrigger::Kind::ContainerRebuilt;
        t.location = w.value(1);
    } else if (w.value(0) == QLatin1String("ANIMATOR") && w.value(1).startsWith(QLatin1String("SET_TIME"))) {
        t.kind = RefreshTrigger::Kind::AnimatorTick;
    }
    return t;
}

} // namespace obc::props
