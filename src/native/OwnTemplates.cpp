#include "OwnTemplates.h"

#include "Elements.h"

#include "codec/AssetData.h"
#include "codec/AssetId.h"
#include "codec/ImageConvert.h"
#include "codec/LiveChannels.h"
#include "codec/SceneData.h"
#include "codec/VdbFile.h"

#include <QBuffer>
#include <QImage>

#include <cmath>
#include <initializer_list>

#ifndef OBC_VERSION
#define OBC_VERSION "0"
#endif

namespace obc::native::own {

using codec::Element;
using el::f32Bytes;
using el::f64Bytes;
using el::stringBytes;
using el::u16Bytes;
using el::u32Bytes;

namespace {

// --- Element ids ------------------------------------------------------------------------------
// Named after what the specifications call them; the section of the specification is given
// where a group starts.
namespace id {

// Building blocks (ES§6).
constexpr quint16 Box = 0x0001;         // neutral wrapper of a value
constexpr quint16 Reference = 0x0004;   // index into the item's link list 2 (S§3.4)
constexpr quint16 ObjectHeader = 0x0006; // u16 0 + u32 class id
constexpr quint16 TableEntry = 0x0007;  // u32 key + value
constexpr quint16 Value = 0x0410;       // the value of a table entry, a colour, a scaling vector
constexpr quint16 Version = 0x3FFE;
constexpr quint16 TrailerListA = 0x2101, TrailerFlag = 0x3FFB, TrailerListB = 0x3FFC;
constexpr quint16 List = 0x2003, ListCount = 0x2004, ListItems = 0x2005;

// Document (S§4).
constexpr quint16 Document = 0x0690;
constexpr quint16 Stage = 0x0740, DirectorList = 0x0744, DirectorEntry = 0x042F, DirectorChildCount = 0x0430;
constexpr quint16 Globals = 0x06B0;
constexpr quint16 Tree = 0x07C0, TreeRoots = 0x07C3, TreeList = 0x07C5, TreeEntry = 0x07C4;
constexpr quint16 SceneLights = 0x06A0, SceneCameras = 0x06A9;
constexpr quint16 BackgroundImage = 0x0697, ForegroundImage = 0x069A, AuxImage = 0x6606, DepthImage = 0x06FE;
constexpr quint16 ClipperPlanes = 0x06AE, ClipperPlane = 0x0812;
constexpr quint16 ScriptEntries = 0x06B1, ScriptEntryLocation = 0x0706, ScriptEntryHolder = 0x0709;
constexpr quint16 InitializeOnLoad = 0x06CA, InfoText = 0x06CF, ResetClipChannels = 0x06F8;
constexpr quint16 ContentFlags = 0x1821, GlobalIllumination = 0x1950;

// Document table keys (S§13.3, §13.5, §13.2).
constexpr quint32 KeyRenderEngine = 0x0B, KeyEnvironmentImage = 0x0C, KeyEnvironmentRender = 0x0D, KeyEnvironmentRotation = 0x0E;
constexpr quint32 KeyEnvironmentIntensity = 0xA2, KeyEnvironmentUseDefault = 0xA3, KeyReservedClipChannels = 0xA7;

// Scene globals (S§13.1).
constexpr quint16 DefaultCamera = 0x0692, CameraNear = 0x0698, CameraFar = 0x0699, Aspect = 0x06BC;
constexpr quint16 Background = 0x0696, GlobalFlags = 0x0691;
constexpr quint16 MediaChannels = 0x06E4, MediaGroup = 0x1000, MediaList = 0x1004, MediaRecord = 0x1009;
constexpr quint16 LegacyVideo = 0x06AD, LegacyVideoBlock = 0x07E0;
constexpr quint32 KeyPostProcessing = 13;
constexpr quint16 PostProcessingTable = 0x202E;

// Clipper plane (specs/plugins/b4f.md PB4F§2.2).
constexpr quint16 ClipTrackActive = 0x0814, ClipActive = 0x0815, ClipShow = 0x0816, ClipReverse = 0x0817;
constexpr quint16 ClipPosition = 0x0818, ClipRotation = 0x0819;

// Transformation (S§7).
constexpr quint16 Transformation = 0x07B0, Position = 0x0650, Rotation = 0x0670, Scaling = 0x0680, ScalingLock = 0x0681;
constexpr quint16 Center = 0x0290;

// Classic material (S§9.1).
constexpr quint16 Material = 0x0600, Ambient = 0x0602, Diffuse = 0x0604, Emission = 0x0605, Specular = 0x0608;
constexpr quint16 Shininess = 0x0607, Color = 0x0603, MaterialAlpha = 0x0601, Lit = 0x0606;

// Camera (S§10, §13.6).
constexpr quint16 Camera = 0x0270, CameraRotation = 0x0275, FieldOfView = 0x0278, View = 0x0274, CameraName = 0x0291;
constexpr quint16 OrthoFrustum = 0x0285, CenterShift = 0x0286, FocalPlane = 0x0280;
constexpr quint32 KeyDepthOfField = 2;
constexpr quint16 DepthOfFieldTable = 0x202F;

// Lights (S§11).
constexpr quint16 Light = 0x05E0, LightType = 0x05E5, LightActive = 0x05E1, SpotCutoff = 0x05E2, SpotExponent = 0x05E3;
constexpr quint16 LightName = 0x05E4;

// Stage (S§12).
constexpr quint16 Director = 0x0429, DirectorName = 0x0422, DirectorTime = 0x0428, DirectorOffset = 0x0423;
constexpr quint16 DirectorSelected = 0x0426, DirectorReverse = 0x0425, DirectorAutoStart = 0x043A;
constexpr quint16 DirectorEvents = 0x042A, EventChannel = 0x02CE, ActionChannels = 0x042B;
constexpr quint16 ChannelList = 0x0223, Channel = 0x02A0, ChannelDirector = 0x02C0;
constexpr quint16 ChannelTrio02A4 = 0x02A4, ChannelTrio02A5 = 0x02A5, ChannelTrio02A1 = 0x02A1; // after a list's first channel (S§12.3)
constexpr quint16 FloatChannel = 0x02A9, PositionChannel = 0x02B2;
constexpr quint16 ChannelName = 0x02B1, ChannelProperty = 0x02A3, LoopType = 0x02D5;
constexpr quint16 PreSwing = 0x02BA, PostSwing = 0x02B6, PreLoop = 0x02B8, PostLoop = 0x02B4;
constexpr quint16 PreLoopCount = 0x02B9, PostLoopCount = 0x02B5, PreLoopInfinite = 0x02C8, PostLoopInfinite = 0x02C9;
constexpr quint16 Keys = 0x02AE, ClosePath = 0x02C6, AutoRearrange = 0x02D1;
constexpr quint16 RangeHasMin = 0x02AB, RangeMin = 0x02B0, RangeHasMax = 0x02AA, RangeMax = 0x02AF; // float channels
constexpr quint16 FloatKey = 0x05B9, PositionKey = 0x05C4, EventKey = 0x05B7;
constexpr quint16 KeyName = 0x05BF, KeyTime = 0x05C6, KeyValue = 0x05C7, KeyIndex = 0x05C8;
constexpr quint16 EventDirection = 0x05B8, EventPause = 0x05D2; // direction: 1 BOTH, 2 NORMAL, 3 REVERSE
constexpr quint16 Handle = 0x0240, LeftBias = 0x0241, LeftWeight = 0x0243, LeftMode = 0x0242;
constexpr quint16 RightBias = 0x0245, RightWeight = 0x0247, RightMode = 0x0246, HandleLock = 0x0244;
constexpr quint16 Path = 0x0613, PathPoints = 0x061F, PathPoint = 0x0614, PathPointCount = 0x063E;
constexpr quint16 PointValue = 0x0615, PointLeftBias = 0x0616, PointRightBias = 0x0617, PointLeftWeight = 0x0618;
constexpr quint16 PointRightWeight = 0x0619, PointLeftTangent = 0x0644, PointRightTangent = 0x0645, PointKeyName = 0x05D1;
constexpr quint16 PointIndex = 0x063F;

// Container (S§6.1).
constexpr quint16 Container = 0x0300, Name = 0x0317, Uuid = 0x0349, Active = 0x0301, ColorLabel = 0x0330;
constexpr quint16 RowOpen = 0x0318; // cleared on a merged container (CmdMerge.cpp)
constexpr quint16 Locked = 0x0313, RotationOrder = 0x034E;
constexpr quint16 ClassicMaterial = 0x0314;
constexpr quint16 GeometryFlag = 0x030E, Geometry = 0x030D;
constexpr quint16 ShaderAnchor = 0x0334, Shader = 0x0335; // the shader slot follows 0334 (S§8.4)
constexpr quint16 TextureFlag = 0x0323, Texture = 0x0322;
constexpr quint16 AlphaFlag = 0x0303, Alpha = 0x0302;
constexpr quint16 KeyFlag = 0x0312, Key = 0x0311;
constexpr quint16 MaskSourceFlag = 0x0305, MaskTargetFlag = 0x0307;
constexpr quint16 ShadowCasterFlag = 0x031F, ShadowReceiverFlag = 0x0321;
constexpr quint16 ProjectorFlag = 0x031D, ProjectionTargetFlag = 0x031B;
constexpr quint16 ClipperTargetFlag = 0x032E, LookAtFlag = 0x0329;
constexpr quint16 ScriptFlag = 0x0701, Script = 0x0700;
constexpr quint16 ExpertFlag = 0x0309, Expert = 0x0308;
constexpr quint16 WindowMaskFlag = 0x0332, PriorityFlag = 0x031A;
constexpr quint16 ExtrusionFlag = 0x030B, Extrusion = 0x030A, Functions = 0x030C;
constexpr quint16 GlowFlag = 0x0346;

// Container table keys (S§6.2, §13.6; PB4F).
constexpr quint32 SlotMaterial = 1, SlotLight = 3, SlotGlobalIllumination = 6, SlotLightLayer = 0x0D, SlotMasking = 0x0F;
constexpr quint32 SlotInstancing = 0x13, SlotInstancingProducer = 0x15, SlotTextureSlot = 0x1B, SlotVirtualWindow = 0x1F;
constexpr quint32 SlotSubscene = 23, SlotSubsceneActive = 24, SlotTransformation = 26;

// Class ids of polymorphic slots (S§3.3, §11.2).
constexpr quint32 ClassTransformation = 0x006B, ClassPbr = 0x0116, ClassPhong = 0x0153, ClassSpotLight = 0x0121;
constexpr quint32 ClassTextureSlot = 0x011B;

// Geometry (S§8).
constexpr quint16 GeometryObject = 0x0581, GeometryName = 0x0522, GeometryKind = 0x0572, GeometryBody = 0x0500;
// The header fields OBC's geometry writers emit with every geometry object (CmdGeometry.cpp,
// Merged.cpp geometryHeader): four constants and the level-of-detail table.
constexpr quint16 GeometryConst051D = 0x051D, GeometryConst0528 = 0x0528, GeometryConst0584 = 0x0584, GeometryConst0585 = 0x0585;
constexpr quint16 LodTable = 0x0521, LodFirst = 0x051F, LodSecond = 0x0520, GeometryFlags = 0x1820;
constexpr quint16 PluginInstance = 0x0524, PluginName = 0x0623, PluginParameters = 0x0624, PluginActive = 0x0621;
constexpr quint16 FunctionList = 0x04E0, FunctionItems = 0x04E1;
constexpr quint16 V4Text = 0x20F3, V4TextProperties = 0x20F4, V4TextStyle = 0x20F5;
constexpr quint16 ClassicText = 0x0550, ClassicTextString = 0x056E, ClassicTextOrientation = 0x0557;
// Spacing of a classic text (specs/render/text-spacing.md RTS§1).
constexpr quint16 ClassicLineSpacing = 0x0556, ClassicDefaultRecord = 0x0555, ClassicRecord = 0x0558;
constexpr quint16 ClassicKerning = 0x0566, ClassicWordSpacing = 0x056B;

// Built-in properties (S§9).
constexpr quint16 TextureObject = 0x0770, TexMapping = 0x077F, TexEnvironment = 0x0776, TexQuality = 0x077B, TexWrap = 0x0780;
constexpr quint16 TexScaling = 0x077D, TexPosition = 0x077A, TexCenter = 0x0772, TexRotation = 0x077C, TexImage = 0x078B;
constexpr quint16 TexConstantColor = 0x078E, TexStereoMode = 0x078A;
constexpr quint16 AlphaObject = 0x0220, AlphaValue = 0x0226;
constexpr quint16 KeyObject = 0x05A0;
constexpr quint16 ExpertObject = 0x0460;
constexpr quint16 ExtrusionObject = 0x0470;
constexpr quint16 V4TextureSlot = 0x0770, V4TextureImage = 0x0777; // S§9.7

// Script holder (S§14.1).
constexpr quint16 ScriptHolder = 0x0704, ScriptSource = 0x0702, ScriptRunning = 0x0707, ScriptEdited = 0x070A, ScriptName = 0x070D;

// Asset units (V§5.3, §5.4, AD§2, §4).
constexpr quint16 Icon = 0x0003;
constexpr quint16 TransparentSize = 0x20D0, TransparentDims = 0x20D2, TransparentPixels = 0x20D1;
constexpr quint16 CountedList = 0x200C, CountedListCount = 0x200D, CountedListItems = 0x200E; // V§5.2, S§12.7
constexpr quint16 CountedItem = 0x2000, CountedItemIndex = 0x2001, CountedItemValue = 0x2002;   // S§12.7
constexpr quint16 ImageData = 0x0590, ImageOriginal = 0x0B5E;

} // namespace id

// --- Leaves and the recurring shapes (ES§6) -----------------------------------------------

Element u8(quint16 i, quint8 v) { return Element::leaf(i, QByteArray(1, char(v))); }
Element u16(quint16 i, quint16 v) { return Element::leaf(i, u16Bytes(v)); }
Element u32(quint16 i, quint32 v) { return Element::leaf(i, u32Bytes(v)); }
Element f32(quint16 i, float v) { return Element::leaf(i, f32Bytes({v})); }
Element f64(quint16 i, double v) { return Element::leaf(i, f64Bytes(v)); }
Element text(quint16 i, const QString &s) { return Element::leaf(i, stringBytes(s)); }
Element vec(quint16 i, std::initializer_list<float> v) { return Element::leaf(i, f32Bytes(v)); }

Element wrap(quint16 i, Element inner)
{
    Element e(i);
    e.appendChild(std::move(inner));
    return e;
}

// <outer <0001 <inner [f32 × n]>>> (S§2): an animatable vector or colour.
Element boxed(quint16 outer, quint16 inner, std::initializer_list<float> v)
{
    return wrap(outer, wrap(id::Box, vec(inner, v)));
}
Element boxedColor(quint16 outer, std::initializer_list<float> rgba)
{
    return boxed(outer, id::Value, rgba);
}

// <0007 [key] <0410 …>> (ES§6.3).
Element entry(quint32 key, Element value)
{
    Element e = Element::leaf(id::TableEntry, u32Bytes(key));
    e.appendChild(std::move(value));
    return e;
}
Element entry(quint32 key, const QByteArray &payload)
{
    return entry(key, Element::leaf(id::Value, payload));
}
QByteArray byte(quint8 v) { return QByteArray(1, char(v)); }

// <0006 [u16 0, u32 class]> (ES§6.4); class 0: an empty slot.
Element objectHeader(quint32 classId)
{
    return Element::leaf(id::ObjectHeader, QByteArray(2, '\0') + u32Bytes(classId));
}
Element emptySlot()
{
    return wrap(id::Value, objectHeader(0));
}
Element objectSlot(quint32 classId, Element object)
{
    Element v(id::Value);
    v.appendChild(objectHeader(classId));
    v.appendChild(std::move(object));
    return v;
}

// <2004 [u32 n, u32 0]>: the count of a list.
Element listCount(quint32 n)
{
    return Element::leaf(id::ListCount, u32Bytes(n) + u32Bytes(0));
}

// The object trailer with both extension lists empty (ES§6.6).
void appendTrailer(Element &object)
{
    object.appendChild(wrap(id::TrailerListA, listCount(0)));
    object.appendChild(u8(id::TrailerFlag, 0));
    object.appendChild(wrap(id::TrailerListB, wrap(id::List, listCount(0))));
}

// --- Classic material (S§9.1) -------------------------------------------------------------

struct MaterialValues {
    float r = 0.8f, g = 0.8f, b = 0.8f; // the COLOR property
    float alpha = 1;
};

Element classicMaterial(const MaterialValues &m = {})
{
    constexpr float kStoredShininess = 25.6f; // SHININESS 20, stored × 1.28
    Element o(id::Material);
    o.appendChild(boxedColor(id::Ambient, {0.2f, 0.2f, 0.2f, 1}));
    o.appendChild(boxedColor(id::Diffuse, {0.8f, 0.8f, 0.8f, 1}));
    o.appendChild(boxedColor(id::Emission, {0, 0, 0, 1}));
    o.appendChild(boxedColor(id::Specular, {0.2f, 0.2f, 0.2f, 1}));
    o.appendChild(f32(id::Shininess, kStoredShininess));
    o.appendChild(boxedColor(id::Color, {m.r, m.g, m.b, 1}));
    o.appendChild(f32(id::MaterialAlpha, m.alpha));
    o.appendChild(u8(id::Lit, 1));
    appendTrailer(o);
    return o;
}

// --- Stage: handles, keys, channels (S§12) ----------------------------------------------

// A Bézier handle at its defaults (S§12.4.1).
Element handle()
{
    constexpr float kDefaultWeight = 0.3f;
    Element h(id::Handle);
    h.appendChild(f32(id::LeftBias, 0));
    h.appendChild(f32(id::LeftWeight, kDefaultWeight));
    h.appendChild(u32(id::LeftMode, 0));
    h.appendChild(f32(id::RightBias, 0));
    h.appendChild(f32(id::RightWeight, kDefaultWeight));
    h.appendChild(u32(id::RightMode, 0));
    h.appendChild(u32(id::HandleLock, 0));
    return wrap(id::Handle, std::move(h));
}

// A float key (S§12.4): name, time, value, handle.
Element floatKey(double time, float value)
{
    Element k(id::FloatKey);
    k.appendChild(text(id::KeyName, {}));
    k.appendChild(f64(id::KeyTime, time));
    k.appendChild(f32(id::KeyValue, value));
    k.appendChild(handle());
    return k;
}

// A position key (S§12.4): the value is the distance along the path, the index names its
// path point.
Element positionKey(double time, float distance, quint32 index)
{
    Element k(id::PositionKey);
    k.appendChild(text(id::KeyName, {}));
    k.appendChild(f64(id::KeyTime, time));
    k.appendChild(f32(id::KeyValue, distance));
    k.appendChild(handle());
    k.appendChild(u32(id::KeyIndex, index));
    return k;
}

// One point of a position path (S§12.5): the position, the handle angles and weights of the
// path editor, the tangents and the point's index.
Element pathPoint(std::initializer_list<float> position, quint32 index)
{
    constexpr double kDefaultPathWeight = 0.5;
    constexpr double kNeutralRightBias = -0.0; // read back as "-0.000000", as an untouched right handle answers
    Element p(id::PathPoint);
    p.appendChild(vec(id::PointValue, position));
    p.appendChild(f64(id::PointLeftBias, 0));
    p.appendChild(f64(id::PointRightBias, kNeutralRightBias));
    p.appendChild(f64(id::PointLeftWeight, kDefaultPathWeight));
    p.appendChild(f64(id::PointRightWeight, kDefaultPathWeight));
    p.appendChild(vec(id::PointLeftTangent, {0, 0, 0}));
    p.appendChild(vec(id::PointRightTangent, {0, 0, 0}));
    p.appendChild(text(id::PointKeyName, {}));
    p.appendChild(u32(id::PointIndex, index));
    return p;
}

// The header fields every channel class starts with (S§12.3 "Channel header fields").
void appendChannelHeader(Element &body, const QString &name, const QString &property)
{
    body.appendChild(text(id::ChannelName, name));
    body.appendChild(text(id::ChannelProperty, property));
    body.appendChild(u32(id::LoopType, 0));
    for (quint16 flag : {id::PreSwing, id::PostSwing, id::PreLoop, id::PostLoop})
        body.appendChild(u8(flag, 0));
    body.appendChild(u32(id::PreLoopCount, 1));
    body.appendChild(u32(id::PostLoopCount, 1));
    body.appendChild(u8(id::PreLoopInfinite, 0));
    body.appendChild(u8(id::PostLoopInfinite, 0));
}

Element keyList(std::vector<Element> keys)
{
    Element list = u32(id::Keys, quint32(keys.size()));
    for (Element &k : keys)
        list.appendChild(std::move(k));
    return list;
}

// <02A0 [class] <class element> <02C0 director path>> with the three fields a list's first
// channel ends with (S§12.3 "02A4 02A5 02A1": f64 0, u8 1, u8 1).
Element channel(quint32 classId, Element body, const QString &directorPath)
{
    Element ch = u32(id::Channel, classId);
    ch.appendChild(std::move(body));
    ch.appendChild(text(id::ChannelDirector, directorPath));
    ch.appendChild(f64(id::ChannelTrio02A4, 0));
    ch.appendChild(u8(id::ChannelTrio02A5, 1));
    ch.appendChild(u8(id::ChannelTrio02A1, 1));
    return ch;
}

constexpr quint32 kFloatChannelClass = 1, kPositionChannelClass = 5, kAlphaChannelClass = 17;
const QString kFirstDirector = QStringLiteral("0"); // "0": the first director under $root

// A float channel with two keys (the plugin parameter and alpha channels of the parts) and
// its value range, off: the command that creates a channel sets the property's range.
Element floatChannel(quint32 classId, const QString &name, const QString &property, float from, float to)
{
    Element body(id::FloatChannel);
    appendChannelHeader(body, name, property);
    body.appendChild(keyList({floatKey(0, from), floatKey(1, to)}));
    body.appendChild(u8(id::RangeHasMin, 0));
    body.appendChild(f32(id::RangeMin, 0));
    body.appendChild(u8(id::RangeHasMax, 0));
    body.appendChild(f32(id::RangeMax, 0));
    return channel(classId, std::move(body), kFirstDirector);
}

// A position channel with two keys along a straight path.
Element positionChannel()
{
    Element body(id::PositionChannel);
    appendChannelHeader(body, QStringLiteral("Position"), QStringLiteral("POSITION"));
    body.appendChild(keyList({positionKey(0, 0, 0), positionKey(1, 100, 1)}));
    Element points(id::PathPoints);
    points.appendChild(pathPoint({0, 0, 0}, 0));
    points.appendChild(pathPoint({100, 0, 0}, 1));
    Element inner(id::Box);
    inner.appendChild(std::move(points));
    inner.appendChild(u32(id::PathPointCount, 2));
    body.appendChild(wrap(id::Path, std::move(inner)));
    body.appendChild(u8(id::ClosePath, 0));
    body.appendChild(u8(id::AutoRearrange, 1));
    return channel(kPositionChannelClass, std::move(body), kFirstDirector);
}

Element channelList(std::vector<Element> channels)
{
    Element list = u32(id::ChannelList, quint32(channels.size()));
    for (Element &c : channels)
        list.appendChild(std::move(c));
    return list;
}

// A director event (S§12.6): name, time, type (0 STOP), the run direction it applies to
// (CmdStage.cpp: 1 both) and the pause length.
Element eventKey(const QString &name, double time)
{
    Element k(id::EventKey);
    k.appendChild(text(id::KeyName, name));
    k.appendChild(f64(id::KeyTime, time));
    k.appendChild(u32(id::KeyValue, 0));
    k.appendChild(u32(id::EventDirection, 1));
    k.appendChild(f64(id::EventPause, 0));
    return k;
}

// The second copy a director's table holds of its event channel (key 4) and of its action
// channels (key 3) (S§12.7): a list of one item whose value is the copied content.
Element directorCopy(Element content)
{
    Element item(id::CountedItem);
    item.appendChild(u32(id::CountedItemIndex, 0));
    item.appendChild(wrap(id::CountedItemValue, std::move(content)));
    Element list(id::CountedList);
    list.appendChild(Element::leaf(id::CountedListCount, u32Bytes(1) + u32Bytes(0)));
    list.appendChild(wrap(id::CountedListItems, std::move(item)));
    return wrap(id::Value, std::move(list));
}

// A director (S§12.2) with its event channel, no action channel, and the table's copies of both.
Element director(const QString &name, std::vector<Element> events = {})
{
    constexpr quint32 kEventChannelCopy = 4, kActionChannelsCopy = 3;
    Element d(id::Director);
    d.appendChild(text(id::DirectorName, name));
    d.appendChild(f64(id::DirectorTime, 0));
    d.appendChild(f64(id::DirectorOffset, 0));
    d.appendChild(u8(id::DirectorSelected, 0));
    d.appendChild(u8(id::DirectorReverse, 0));
    d.appendChild(u8(id::DirectorAutoStart, 0));
    Element channelBody(id::EventChannel);
    appendChannelHeader(channelBody, {}, {});
    channelBody.appendChild(keyList(std::move(events)));
    d.appendChild(wrap(id::DirectorEvents, channelBody));
    d.appendChild(u32(id::ActionChannels, 0));
    d.appendChild(entry(kEventChannelCopy, directorCopy(std::move(channelBody))));
    d.appendChild(entry(kActionChannelsCopy, directorCopy(wrap(id::List, listCount(0)))));
    return d;
}

// The director tree (S§12.1): pre-order entries, each followed by its child count; the hidden
// root director is first.
Element stage(std::vector<Element> directors = {})
{
    Element list(id::DirectorList);
    list.appendChild(wrap(id::DirectorEntry, director(QStringLiteral("$root"))));
    list.appendChild(u32(id::DirectorChildCount, quint32(directors.size())));
    for (Element &d : directors) {
        list.appendChild(wrap(id::DirectorEntry, std::move(d)));
        list.appendChild(u32(id::DirectorChildCount, 0));
    }
    appendTrailer(list);
    return wrap(id::Stage, wrap(id::Stage, std::move(list)));
}

// --- Transformation (S§7) -----------------------------------------------------------------

Element transformationObject(std::vector<Element> channels = {})
{
    Element t(id::Transformation);
    t.appendChild(boxed(id::Position, id::Position, {0, 0, 0}));
    t.appendChild(boxed(id::Rotation, id::Rotation, {0, 0, 0}));
    Element scaling(id::Scaling);
    scaling.appendChild(u32(id::ScalingLock, 0));
    scaling.appendChild(vec(id::Value, {1, 1, 1}));
    t.appendChild(wrap(id::Scaling, std::move(scaling)));
    t.appendChild(boxed(id::Center, id::Center, {0, 0, 0}));
    if (!channels.empty())
        t.appendChild(channelList(std::move(channels)));
    appendTrailer(t);
    return t;
}

// --- Plugin instances (S§8.3, §8.4) -------------------------------------------------------

// A plugin instance with an empty parameter block: the command that adds a plugin writes the
// name and builds the block from the class's descriptor (CmdSlots.cpp makeInstance).
Element pluginInstance(quint16 instanceId, const QString &name, bool function, std::vector<Element> channels = {})
{
    Element p(instanceId);
    p.appendChild(text(id::PluginName, name));
    p.appendChild(Element(id::PluginParameters));
    if (function)
        p.appendChild(u8(id::PluginActive, 1));
    if (!channels.empty())
        p.appendChild(channelList(std::move(channels)));
    appendTrailer(p);
    return p;
}

// The function list of a container: <030C <04E0 <04E1 <0001 <04E1 instance>> …>>> (S§8.4).
Element functionList(const QString &pluginName)
{
    Element items(id::FunctionItems);
    items.appendChild(wrap(id::Box, pluginInstance(id::FunctionItems, pluginName, true)));
    return wrap(id::Functions, wrap(id::FunctionList, std::move(items)));
}

// --- Geometry (S§8.1, §8.2) ---------------------------------------------------------------

// Geometry kinds (0572).
constexpr quint32 kKindClassicText = 2, kKindPlugin = 4, kKindV4Text = 9;

// The geometry object (S§8.2) with the header OBC's geometry writers give every object: the
// name, the constants 999 / 1 / 1 / 60, the kind and the six pairs of the level-of-detail
// table; then the body and the flag set.
Element geometryHolder(const QString &name, quint32 kind, Element body)
{
    constexpr float kLodPairs[6][2] = {{100, 350}, {80, 250}, {60, 170}, {40, 100}, {20, 50}, {10, 20}};
    Element g(id::GeometryObject);
    g.appendChild(text(id::GeometryName, name));
    g.appendChild(u32(id::GeometryConst051D, 999));
    g.appendChild(f32(id::GeometryConst0528, 1));
    g.appendChild(u32(id::GeometryConst0584, 1));
    g.appendChild(f32(id::GeometryConst0585, 60));
    g.appendChild(u32(id::GeometryKind, kind));
    Element lod = u32(id::LodTable, 1);
    for (quint32 level = 0; level < 6; ++level) {
        lod.appendChild(u32(id::Box, level));
        lod.appendChild(f32(id::LodFirst, kLodPairs[level][0]));
        lod.appendChild(f32(id::LodSecond, kLodPairs[level][1]));
    }
    g.appendChild(std::move(lod));
    g.appendChild(wrap(id::GeometryBody, std::move(body)));
    g.appendChild(u32(id::GeometryFlags, 0));
    appendTrailer(g);
    return wrap(id::Geometry, wrap(id::Geometry, std::move(g)));
}

Element pluginGeometry(const QString &pluginName, std::vector<Element> channels = {})
{
    return geometryHolder(QStringLiteral("Plugin"), kKindPlugin, pluginInstance(id::PluginInstance, pluginName, false, std::move(channels)));
}

// One character style of a V4 text (S§8.6): schema, face index, font size, colour.
constexpr quint32 kTextSchemaKey = 0xFFFF, kTextSchema = 0x00053001;
constexpr quint32 kStyleFace = 1, kStyleFontSize = 2, kStyleColor = 0x3001;
constexpr quint32 kDefaultFontSize = 600;

Element textStyle()
{
    Element s(id::V4TextStyle);
    s.appendChild(entry(kTextSchemaKey, u32Bytes(kTextSchema)));
    s.appendChild(entry(kStyleFace, u16Bytes(0)));
    s.appendChild(entry(kStyleFontSize, u32Bytes(kDefaultFontSize)));
    s.appendChild(entry(kStyleColor, f32Bytes({1, 1, 1, 1})));
    return s;
}

// A V4 text (S§8.6, specs/render/text-fix.md §1): the text, the faces it uses (none: the
// default font), one style record per character + 1, the editor's style, and the layout
// keys the renderer reads.
Element v4TextGeometry(const QString &string)
{
    constexpr quint32 kText = 1, kFaces = 2, kEditorStyle = 4, kRecords = 8;
    constexpr quint32 kBoxWidth = 0x1001, kBoxHeight = 0x1002, kBoxAdjustment = 0x1003, kWrapping = 0x1101;
    constexpr quint32 kLayout2001 = 0x2001, kLayout2002 = 0x2002; // the LAYOUT pair: 1 / 3 HORIZONTAL, 3 / 2 VERTICAL
    constexpr quint32 kHorizontalAlignment = 0x2003, kVerticalAlignment = 0x2004;
    constexpr quint32 kRenderingMethod = 0x3001, kLineHeightScale = 0x4001;
    constexpr quint8 kAlignLeft = 1, kAlignTop = 1, kWrapNone = 1, kAdjustFirstLine = 3, kMethodRazor = 1;

    Element props(id::V4TextProperties);
    props.appendChild(entry(kTextSchemaKey, u32Bytes(kTextSchema)));
    props.appendChild(entry(kText, stringBytes(string)));
    props.appendChild(entry(kFaces, wrap(id::Value, listCount(0))));
    props.appendChild(entry(kEditorStyle, wrap(id::Value, textStyle())));
    const quint32 records = quint32(string.toUcs4().size()) + 1;
    Element items(id::ListItems);
    for (quint32 i = 0; i < records; ++i)
        items.appendChild(textStyle());
    Element list(id::List);
    list.appendChild(listCount(records));
    list.appendChild(std::move(items));
    props.appendChild(entry(kRecords, wrap(id::Value, std::move(list))));
    props.appendChild(entry(kBoxWidth, f32Bytes({0})));
    props.appendChild(entry(kBoxHeight, f32Bytes({0})));
    props.appendChild(entry(kBoxAdjustment, byte(kAdjustFirstLine)));
    props.appendChild(entry(kWrapping, byte(kWrapNone)));
    props.appendChild(entry(kLayout2001, byte(1)));
    props.appendChild(entry(kLayout2002, byte(3)));
    props.appendChild(entry(kHorizontalAlignment, byte(kAlignLeft)));
    props.appendChild(entry(kVerticalAlignment, byte(kAlignTop)));
    props.appendChild(entry(kRenderingMethod, byte(kMethodRazor)));
    props.appendChild(entry(kLineHeightScale, f32Bytes({1})));

    Element table(id::V4Text);
    table.appendChild(entry(1, wrap(id::Value, std::move(props))));
    appendTrailer(table);
    return geometryHolder(QStringLiteral("Text"), kKindV4Text, std::move(table));
}

// A classic text (S§8.2 "Further kinds", specs/render/text.md §1.1, text-spacing.md RTS§1):
// the string with its trailing line feed, the line spacing, the orientation pair and the
// default character record with the kerning and the word spacing.
Element classicTextGeometry(const QString &string)
{
    constexpr quint32 kHorizontalLeft = 1, kVerticalFirstLine = 6;
    Element body(id::ClassicText);
    body.appendChild(text(id::ClassicTextString, string + u'\n'));
    body.appendChild(f32(id::ClassicLineSpacing, 0));
    body.appendChild(Element::leaf(id::ClassicTextOrientation, u32Bytes(kHorizontalLeft) + u32Bytes(kVerticalFirstLine)));
    Element record(id::ClassicRecord);
    record.appendChild(f32(id::ClassicKerning, 0));
    record.appendChild(f32(id::ClassicWordSpacing, 0));
    body.appendChild(wrap(id::ClassicDefaultRecord, std::move(record)));
    return geometryHolder(QStringLiteral("Text"), kKindClassicText, std::move(body));
}

// --- Built-in container properties (S§9) --------------------------------------------------

// GL enums of the classic texture fields (S§2, §9.2).
constexpr quint32 kGlModulate = 0x2100, kGlRepeat = 0x2901;
constexpr quint32 kMappingLinear = 1, kQualityMipmap = 3;

// A classic texture (S§9.2) referencing entry `reference` of the link list.
Element classicTexture(quint32 reference)
{
    Element t(id::TextureObject);
    t.appendChild(u32(id::TexMapping, kMappingLinear));
    t.appendChild(u32(id::TexEnvironment, kGlModulate));
    t.appendChild(u32(id::TexQuality, kQualityMipmap));
    t.appendChild(u32(id::TexWrap, kGlRepeat));
    t.appendChild(vec(id::TexScaling, {1, 1}));
    t.appendChild(vec(id::TexPosition, {0, 0}));
    t.appendChild(vec(id::TexCenter, {0, 0}));
    t.appendChild(vec(id::TexRotation, {0, 0, 0}));
    t.appendChild(wrap(id::TexImage, u32(id::Reference, reference)));
    t.appendChild(vec(id::TexConstantColor, {1, 1, 1, 1}));
    appendTrailer(t);
    return wrap(id::Texture, std::move(t));
}

// The alpha object (S§9.3): value / 100.
Element alpha(float percent, std::vector<Element> channels = {})
{
    Element a(id::AlphaObject);
    a.appendChild(f32(id::AlphaValue, percent / 100.0f));
    if (!channels.empty())
        a.appendChild(channelList(std::move(channels)));
    appendTrailer(a);
    return wrap(id::Alpha, std::move(a));
}

// The key object (S§9.4; specs/plugins/b4f.md PB4F§5), in file order.
Element key()
{
    constexpr quint16 DrawRgb = 0x05A5, DrawKey = 0x05A4, AlphaAsKeyOnly = 0x05A1, AutomaticAlpha = 0x05A3, KeyAlpha = 0x05A2;
    constexpr quint16 RenderMode = 0x05A6, SecondKey = 0x05A7, CombineWithBackground = 0x05A8, DrawDepthOnly = 0x05A9;
    constexpr quint16 SeparateDepthPass = 0x05AA;
    Element k(id::KeyObject);
    k.appendChild(u8(DrawRgb, 1));
    k.appendChild(u8(DrawKey, 1));
    k.appendChild(u8(AlphaAsKeyOnly, 0));
    k.appendChild(u8(AutomaticAlpha, 1));
    k.appendChild(f32(KeyAlpha, 1));
    k.appendChild(u32(RenderMode, 0));
    for (quint16 flag : {SecondKey, CombineWithBackground, DrawDepthOnly, SeparateDepthPass})
        k.appendChild(u8(flag, 0));
    appendTrailer(k);
    return wrap(id::Key, std::move(k));
}

// The expert object (S§9.5): the fields the Expert commands store (CmdProps.cpp kExpertFields)
// at the defaults of its property table.
Element expert()
{
    constexpr quint16 Backside = 0x0461, Lights = 0x0462, LineAntialias = 0x0463, Outline = 0x0464, Wireframe = 0x0465;
    constexpr quint16 WireframeWidth = 0x0466, ZBufferDraw = 0x0467, SeparateSpecular = 0x0468, RenderMode = 0x0469;
    constexpr quint16 TransparencyMode = 0x046A, ShadeModel = 0x046B, ExactPicking = 0x046C, ZBufferRead = 0x046D;
    constexpr quint16 DrawLayer = 0x046E, MultisampleMask = 0x046F, TwoSidedLighting = 0x0222, Mirror = 0x0221;
    constexpr quint32 kBlendingEnabled = 1, kUseProgramPointSize = 3, kGBufferWrite = 4;
    constexpr quint32 kAllLights = 0xFF, kRenderModeBlend = 1, kGlSmooth = 0x1D01, kNoDrawLayer = 0xFFFFFFFFu;
    Element x(id::ExpertObject);
    x.appendChild(u8(Backside, 0));
    x.appendChild(u32(Lights, kAllLights));
    x.appendChild(u8(LineAntialias, 1));
    x.appendChild(u8(Outline, 0));
    x.appendChild(u8(Wireframe, 0));
    x.appendChild(f32(WireframeWidth, 1));
    x.appendChild(u8(ZBufferDraw, 1));
    x.appendChild(u8(SeparateSpecular, 0));
    x.appendChild(u32(RenderMode, kRenderModeBlend));
    x.appendChild(u32(TransparencyMode, 0));
    x.appendChild(u32(ShadeModel, kGlSmooth));
    x.appendChild(u8(ExactPicking, 1));
    x.appendChild(u8(ZBufferRead, 0));
    x.appendChild(u32(DrawLayer, kNoDrawLayer));
    x.appendChild(u32(MultisampleMask, 0));
    x.appendChild(u8(TwoSidedLighting, 0));
    x.appendChild(u32(Mirror, 0));
    x.appendChild(entry(kBlendingEnabled, byte(1)));
    x.appendChild(entry(kUseProgramPointSize, byte(0)));
    x.appendChild(entry(kGBufferWrite, byte(1)));
    appendTrailer(x);
    return wrap(id::Expert, std::move(x));
}

// One point of an extrusion path (specs/plugins/b4a.md PB4A§1.5): the position, its two
// handle positions and a Bézier handle. The points of this legacy spline carry no close
// tokens (ES§5), so each element holds the next one.
Element extrusionPathPoints(std::initializer_list<std::array<float, 3>> points)
{
    constexpr quint16 Point = 0x0737, HandleIn = 0x0733, HandleOut = 0x0734, PointHandle = 0x0735;
    Element list = Element::leaf(Point, u32Bytes(quint32(points.size())) + u32Bytes(0));
    list.ending = Element::Ending::Unterminated;
    Element *tail = &list;
    for (const std::array<float, 3> &p : points) {
        for (quint16 part : {Point, HandleIn, HandleOut}) {
            Element e = Element::leaf(part, f32Bytes({p[0], p[1], p[2]}));
            e.ending = Element::Ending::Unterminated;
            tail = &tail->appendChild(std::move(e));
        }
        Element h(PointHandle);
        h.ending = Element::Ending::Unterminated;
        tail = &tail->appendChild(std::move(h));
        tail->appendChild(handle().children.front());
    }
    return list;
}

Element extrusionPath(quint16 pathId, float depth)
{
    // The spline's three leading fields as PB4A§1.5 lists them (u8 0, u8 0, f32 0.5).
    constexpr quint16 Spline = 0x0730, Spline0736 = 0x0736, Spline0731 = 0x0731, Spline0732 = 0x0732;
    Element s(Spline);
    s.appendChild(u8(Spline0736, 0));
    s.appendChild(u8(Spline0731, 0));
    s.appendChild(f32(Spline0732, 0.5f));
    s.appendChild(extrusionPathPoints({{0, 0, 0}, {0, 0, -depth}}));
    return wrap(pathId, std::move(s));
}

// The extrusion object (PB4A§1.5) at its defaults.
Element extrusion()
{
    constexpr quint16 Flags = 0x047A, ShadingAngle = 0x0477, BevelCloseness = 0x0472, BevelType = 0x0474, BevelSize = 0x0473;
    constexpr quint16 ModePath = 0x0476, DepthPath = 0x0479, FrontColor = 0x0475, BackColor = 0x0471, SideColor = 0x0478;
    constexpr quint32 kBackface = 0x01, kBevelBack = 0x10;
    constexpr float kDefaultDepth = 10;
    Element x(id::ExtrusionObject);
    x.appendChild(u32(Flags, kBackface | kBevelBack));
    x.appendChild(f32(ShadingAngle, 30));
    x.appendChild(f32(BevelCloseness, 2));
    x.appendChild(u32(BevelType, 0));
    x.appendChild(f32(BevelSize, 0));
    x.appendChild(extrusionPath(ModePath, kDefaultDepth));
    x.appendChild(extrusionPath(DepthPath, kDefaultDepth));
    for (quint16 colour : {FrontColor, BackColor, SideColor})
        x.appendChild(boxedColor(colour, {1, 1, 1, 1}));
    return wrap(id::Extrusion, std::move(x));
}

// A script holder (S§14.1): source, the running and edited flags, the plugin name.
Element scriptHolder(const QString &source)
{
    Element h(id::ScriptHolder);
    h.appendChild(text(id::ScriptSource, source));
    h.appendChild(u8(id::ScriptRunning, 0));
    h.appendChild(u8(id::ScriptEdited, 0));
    h.appendChild(text(id::ScriptName, QStringLiteral("Script")));
    return wrap(id::Script, wrap(id::Script, wrap(id::ScriptHolder, std::move(h))));
}

// --- V4 materials and lights (S§9.6, §9.7, §11.2) ------------------------------------------

// A texture sampler: the layout OBC's own writers use (CmdGlobalBuiltins.cpp, the Virtual
// Window fallback texture): a leading u32, `u32 id, u32 value` for the filters and wraps
// (S§9.6: 3 / 4 mag / min filter, 5 mip filter, 6 / 7 wrap U / V; 8, 9 and 10 as that writer
// has them), a closing u32.
QByteArray samplerState(quint32 wrapV = 0)
{
    constexpr quint32 kFilterLinear = 2, kWrapRepeat = 0;
    constexpr quint32 kMagFilter = 3, kMinFilter = 4, kMipFilter = 5, kWrapU = 6, kWrapV = 7, kSampler8 = 8, kSampler9 = 9, kSampler10 = 10;
    QByteArray b = u32Bytes(1);
    for (const auto &[key, v] : {std::pair<quint32, quint32>{kMagFilter, kFilterLinear},
                                 {kMinFilter, kFilterLinear},
                                 {kMipFilter, kFilterLinear},
                                 {kWrapU, kWrapRepeat},
                                 {kWrapV, wrapV},
                                 {kSampler8, kWrapRepeat}}) {
        b += u32Bytes(key);
        b += u32Bytes(v);
    }
    b += u32Bytes(kSampler9);
    b += char(0);
    b += u32Bytes(kSampler10);
    b += f32Bytes({1.0f});
    b += u32Bytes(2);
    return b;
}

// An image slot of a V4 material: the slot (empty, or a reference), its sampler and its
// border colour, each under its own key.
struct ImageSlot {
    quint32 slot, sampler, border;
};

void appendImageSlot(Element &material, const ImageSlot &s, int reference = -1, quint32 wrapV = 0)
{
    if (reference < 0)
        material.appendChild(entry(s.slot, emptySlot()));
    else
        material.appendChild(entry(s.slot, objectSlot(id::ClassTextureSlot, wrap(id::V4TextureSlot, wrap(id::V4TextureImage, u32(id::Reference, quint32(reference)))))));
    material.appendChild(entry(s.sampler, samplerState(wrapV)));
    material.appendChild(entry(s.border, f32Bytes({0, 0, 0, 0})));
}

Element colorValue(std::initializer_list<float> rgba)
{
    return wrap(id::Value, wrap(id::Box, vec(id::Value, rgba)));
}

// The Phong material (S§9.6; the keys CmdMaterial.cpp stores, at the defaults of its property
// table). `colorImage`: the reference index of an image in the colour slot, or -1.
Element phongMaterial(int colorImage)
{
    constexpr quint32 kShininess = 1, kLit = 2, kReflectivity = 5, kAngleUv = 6, kScaleUv = 7, kOffsetUv = 8, kBaseColor = 12;
    constexpr quint32 kAmbientColor = 0x0F, kAmbientIntensity = 0x10, kDiffuseColor = 0x13, kDiffuseIntensity = 0x14;
    constexpr quint32 kSpecularColor = 0x17, kSpecularIntensity = 0x18, kEmissiveColor = 0x1B, kEmissiveIntensity = 0x1C;
    constexpr quint32 kBaseColorSrgb = 0x1D, kPostRotationScaleUv = 42, kPositionUv = 44;
    constexpr ImageSlot kColor{10, 11, 33}, kAmbient{13, 14, 34}, kDiffuse{17, 18, 35}, kSpecular{21, 22, 36}, kEmissive{25, 26, 37};

    Element m(id::Material);
    m.appendChild(u32(id::Version, 1));
    m.appendChild(entry(kShininess, f32Bytes({20})));
    m.appendChild(entry(kLit, byte(1)));
    m.appendChild(entry(kReflectivity, f32Bytes({0.33f})));
    m.appendChild(entry(kAngleUv, f32Bytes({0})));
    m.appendChild(entry(kScaleUv, f32Bytes({1, 1})));
    m.appendChild(entry(kOffsetUv, f32Bytes({0, 0})));
    appendImageSlot(m, kColor, colorImage);
    m.appendChild(entry(kBaseColor, colorValue({1, 1, 1, 1})));
    appendImageSlot(m, kAmbient);
    m.appendChild(entry(kAmbientColor, colorValue({0.2f, 0.2f, 0.2f, 1})));
    m.appendChild(entry(kAmbientIntensity, f32Bytes({1})));
    appendImageSlot(m, kDiffuse);
    m.appendChild(entry(kDiffuseColor, colorValue({0.8f, 0.8f, 0.8f, 1})));
    m.appendChild(entry(kDiffuseIntensity, f32Bytes({1})));
    appendImageSlot(m, kSpecular);
    m.appendChild(entry(kSpecularColor, colorValue({0.2f, 0.2f, 0.2f, 1})));
    m.appendChild(entry(kSpecularIntensity, f32Bytes({1})));
    appendImageSlot(m, kEmissive);
    m.appendChild(entry(kEmissiveColor, colorValue({0, 0, 0, 1})));
    m.appendChild(entry(kEmissiveIntensity, f32Bytes({1})));
    m.appendChild(entry(kBaseColorSrgb, byte(1)));
    m.appendChild(entry(kPostRotationScaleUv, f32Bytes({1, 1})));
    m.appendChild(entry(kPositionUv, f32Bytes({0, 0})));
    appendTrailer(m);
    return m;
}

// The PBR material (S§9.6, §13.5; specs/render/v4/materials.md R4M§4): the keys
// CmdMaterial.cpp stores, at the defaults of its property table.
Element pbrMaterial()
{
    constexpr quint32 kEmissiveIntensity = 0x08, kRoughness = 0x09, kMetallic = 0x0A, kBaseColor = 0x0B, kEmissiveColor = 0x0C;
    constexpr quint32 kScaleUv = 0x0E, kEnvironmentRotation = 0x0F, kOffsetUv = 0x13, kNormalMapIntensity = 0x15;
    constexpr quint32 kRefractiveIndex = 0x16, kAlphaFresnelPower = 0x17, kAlphaFresnelRange = 0x18, kEnvironmentIntensity = 0x1A;
    constexpr quint32 kReflective = 0x1B, kBaseColorSrgb = 0x29, kRoughnessScale = 0x2A, kMetallicScale = 0x2B;
    constexpr quint32 kEmissiveColorFactor = 0x2C, kAoIntensity = 0x30, kPostRotationScaleUv = 0x40, kPositionUv = 0x42;
    constexpr ImageSlot kAmbientOcclusion{0x01, 0x20, 0x31}, kColor{0x02, 0x21, 0x32}, kNormal{0x03, 0x22, 0x33}, kRoughnessMap{0x04, 0x23, 0x34};
    constexpr ImageSlot kMetallicMap{0x05, 0x24, 0x35}, kEnvironment{0x06, 0x25, 0x36}, kEmissive{0x0D, 0x26, 0x37}, kHeight{0x14, 0x27, 0x38};
    constexpr ImageSlot kSpecularMask{0x1F, 0x28, 0x39};
    constexpr quint32 kWrapClamp = 2;
    constexpr float kDefaultRoughness = 1.0f / 3.0f;

    Element m(id::Material);
    m.appendChild(u32(id::Version, 1));
    for (const ImageSlot &s : {kAmbientOcclusion, kColor, kNormal, kRoughnessMap, kMetallicMap})
        appendImageSlot(m, s);
    appendImageSlot(m, kEnvironment, -1, kWrapClamp); // an environment image clamps V
    m.appendChild(entry(kEmissiveIntensity, f32Bytes({1})));
    m.appendChild(entry(kRoughness, f32Bytes({kDefaultRoughness})));
    m.appendChild(entry(kMetallic, f32Bytes({0})));
    m.appendChild(entry(kBaseColor, colorValue({1, 1, 1, 1})));
    m.appendChild(entry(kEmissiveColor, colorValue({0, 0, 0, 1})));
    appendImageSlot(m, kEmissive);
    m.appendChild(entry(kScaleUv, f32Bytes({1, 1})));
    m.appendChild(entry(kEnvironmentRotation, f32Bytes({0})));
    m.appendChild(entry(kOffsetUv, f32Bytes({0, 0})));
    appendImageSlot(m, kHeight);
    m.appendChild(entry(kNormalMapIntensity, f32Bytes({1})));
    m.appendChild(entry(kRefractiveIndex, f32Bytes({0})));
    m.appendChild(entry(kAlphaFresnelPower, f32Bytes({0})));
    m.appendChild(entry(kAlphaFresnelRange, f32Bytes({0, 1})));
    m.appendChild(entry(kEnvironmentIntensity, f32Bytes({1})));
    m.appendChild(entry(kReflective, byte(0)));
    appendImageSlot(m, kSpecularMask);
    m.appendChild(entry(kBaseColorSrgb, u32Bytes(1)));
    m.appendChild(entry(kRoughnessScale, f32Bytes({1})));
    m.appendChild(entry(kMetallicScale, f32Bytes({1})));
    m.appendChild(entry(kEmissiveColorFactor, colorValue({1, 1, 1, 1})));
    m.appendChild(entry(kAoIntensity, f32Bytes({1})));
    m.appendChild(entry(kPostRotationScaleUv, f32Bytes({1, 1})));
    m.appendChild(entry(kPositionUv, f32Bytes({0, 0})));
    appendTrailer(m);
    return m;
}

// A V4 light (S§11.2, §13.6; specs/render/v4/lights.md): the key table of a container light
// at the defaults of CmdMaterial.cpp's property table. Angles are stored in radians.
Element v4Light()
{
    constexpr quint32 kColor = 1, kIntensity = 2, kRadius = 4, kInnerConeAngle = 6, kOuterConeAngle = 7;
    constexpr quint32 kDiffuseIntensity = 0x0A, kSpecularIntensity = 0x0B, kLayer = 0x0C, kShadowEnabled = 0x0E, kShadowCascades = 0x0F;
    constexpr quint32 kShadowOffsetFactor = 0x12, kShadowOffsetUnits = 0x13, kShadowCascadesLambda = 0x14, kPureShadowLight = 0x18;
    constexpr quint32 kShadowLightMask = 0x19;
    constexpr float kQuarterTurn = float(M_PI / 4), kHalfTurn = float(M_PI / 2); // 45° and 90°
    Element l(id::Light);
    l.appendChild(entry(kColor, colorValue({1, 1, 1, 1})));
    l.appendChild(entry(kIntensity, f32Bytes({1})));
    l.appendChild(entry(kRadius, f32Bytes({100})));
    l.appendChild(entry(kInnerConeAngle, f32Bytes({kQuarterTurn})));
    l.appendChild(entry(kOuterConeAngle, f32Bytes({kHalfTurn})));
    l.appendChild(entry(kDiffuseIntensity, f32Bytes({1})));
    l.appendChild(entry(kSpecularIntensity, f32Bytes({1})));
    l.appendChild(entry(kLayer, u32Bytes(0)));
    l.appendChild(entry(kShadowEnabled, byte(0)));
    l.appendChild(entry(kShadowCascades, u32Bytes(2)));
    l.appendChild(entry(kShadowOffsetFactor, f32Bytes({5})));
    l.appendChild(entry(kShadowOffsetUnits, f32Bytes({1})));
    l.appendChild(entry(kShadowCascadesLambda, f32Bytes({0.5f})));
    l.appendChild(entry(kPureShadowLight, byte(0)));
    l.appendChild(entry(kShadowLightMask, f32Bytes({1})));
    appendTrailer(l);
    return l;
}

// --- Container (S§6) ----------------------------------------------------------------------

// What a parts container holds besides the fields every container has.
struct ContainerParts {
    QString name = QStringLiteral("noname");
    bool active = true, locked = false;
    quint8 colorLabel = 0;
    std::vector<Element> transformChannels;
    std::optional<Element> classicMaterial, geometry, texture, alpha, key, expert, extrusion, functions, script;
    std::optional<Element> materialDefinition, light; // values (0410) of slots 1 and 3
};

// The on/off flag of an optional object and, when present, the object after it (S§3.1).
void appendFlagged(Element &c, quint16 flag, std::optional<Element> &object)
{
    c.appendChild(u8(flag, object ? 1 : 0));
    if (object)
        c.appendChild(std::move(*object));
}

// An object slot pair of the V4 table (S§6.2): the object under `key`, its active flag under
// `key + 1`.
void appendSlotPair(Element &c, quint32 key, std::optional<Element> &value)
{
    const bool present = value.has_value();
    c.appendChild(entry(key, present ? std::move(*value) : emptySlot()));
    c.appendChild(entry(key + 1, byte(present ? 1 : 0)));
}

Element container(ContainerParts p)
{
    Element c(id::Container);
    c.appendChild(u32(id::Version, 1));
    c.appendChild(text(id::Name, p.name));
    c.appendChild(text(id::Uuid, codec::AssetId::createRandom().toEngineString()));
    c.appendChild(u8(id::Active, p.active ? 1 : 0));
    c.appendChild(u8(id::RowOpen, 1));
    c.appendChild(u8(id::ColorLabel, p.colorLabel));
    const Element transformation = transformationObject(std::move(p.transformChannels));
    c.appendChild(wrap(id::Transformation, transformation));
    if (p.classicMaterial)
        c.appendChild(wrap(id::ClassicMaterial, std::move(*p.classicMaterial)));
    appendFlagged(c, id::GeometryFlag, p.geometry);
    c.appendChild(u8(id::ShaderAnchor, 0));
    appendFlagged(c, id::TextureFlag, p.texture);
    appendFlagged(c, id::AlphaFlag, p.alpha);
    appendFlagged(c, id::KeyFlag, p.key);
    // Built-ins the commands create on demand (CmdGlobalBuiltins.cpp, CmdBuiltinsV4.cpp, the
    // mask commands): their flags, off.
    for (quint16 flag : {id::MaskSourceFlag, id::MaskTargetFlag, id::ShadowCasterFlag, id::ShadowReceiverFlag, id::ProjectorFlag,
                         id::ProjectionTargetFlag, id::ClipperTargetFlag, id::LookAtFlag})
        c.appendChild(u8(flag, 0));
    appendFlagged(c, id::ScriptFlag, p.script);
    appendFlagged(c, id::ExpertFlag, p.expert);
    c.appendChild(u8(id::WindowMaskFlag, 0));
    c.appendChild(u8(id::PriorityFlag, 0));
    appendFlagged(c, id::ExtrusionFlag, p.extrusion);
    if (p.functions)
        c.appendChild(std::move(*p.functions));
    c.appendChild(u8(id::GlowFlag, 0));
    c.appendChild(u8(id::Locked, p.locked ? 1 : 0));
    c.appendChild(u32(id::RotationOrder, 0));

    // The V4 property slots (S§6.2).
    std::optional<Element> none;
    appendSlotPair(c, id::SlotMaterial, p.materialDefinition);
    appendSlotPair(c, id::SlotLight, p.light);
    for (quint32 slot : {id::SlotGlobalIllumination, id::SlotLightLayer, id::SlotMasking, id::SlotInstancing, id::SlotInstancingProducer,
                         id::SlotTextureSlot, id::SlotVirtualWindow})
        appendSlotPair(c, slot, none);
    // The subscene reference has no value until a scene is assigned; its flag is key 24.
    c.appendChild(Element::leaf(id::TableEntry, u32Bytes(id::SlotSubscene)));
    c.appendChild(entry(id::SlotSubsceneActive, byte(0)));
    // The second copy of the transformation, the one the engine reads (S§6.2, §7).
    c.appendChild(entry(id::SlotTransformation, objectSlot(id::ClassTransformation, transformation)));
    appendTrailer(c);
    return c;
}

// --- Scene lights and cameras (S§10, §11.1) -----------------------------------------------

constexpr int kSceneLights = 8, kSceneCameras = 16;
constexpr quint32 kLightInfinite = 3;

Element sceneLight(int number)
{
    // The eight lights stand on the corners of a box around the origin and point at it:
    // light 1 left, above, in front; the next ones mirror x, then z, then y.
    const int corner = number - 1;
    const float x = corner & 1 ? 650 : -650, y = corner & 4 ? -850 : 850, z = corner & 2 ? -1200 : 1200;
    Element l(id::Light);
    l.appendChild(boxed(id::Position, id::Position, {x, y, z}));
    l.appendChild(boxed(id::Rotation, id::Rotation, {-x, -y, -z}));
    l.appendChild(wrap(id::Material, classicMaterial()));
    l.appendChild(u32(id::LightType, kLightInfinite));
    l.appendChild(u8(id::LightActive, number == 1 ? 1 : 0));
    l.appendChild(f32(id::SpotCutoff, 90));
    l.appendChild(f32(id::SpotExponent, 70));
    l.appendChild(text(id::LightName, QStringLiteral("Light%1").arg(number)));
    appendTrailer(l);
    return l;
}

// The depth-of-field table of a camera (S§13.6; specs/render/v4/r2h.md R4H§6).
Element depthOfField()
{
    constexpr quint32 kBlurKernel = 0x101, kCocScaleNear = 0x102, kCocScaleFar = 0x103, kFocusOffset = 0x104, kFocusRange = 0x105;
    constexpr quint32 kFStopOverride = 0x106, kFStop = 0x107, kFocalLengthOverride = 0x108, kFocalLength = 0x109;
    Element t(id::DepthOfFieldTable);
    t.appendChild(entry(kBlurKernel, u32Bytes(0)));
    t.appendChild(entry(kCocScaleNear, f32Bytes({1})));
    t.appendChild(entry(kCocScaleFar, f32Bytes({1})));
    t.appendChild(entry(kFocusOffset, f32Bytes({0})));
    t.appendChild(entry(kFocusRange, f32Bytes({0})));
    t.appendChild(entry(kFStopOverride, byte(0)));
    t.appendChild(entry(kFStop, f32Bytes({40})));
    t.appendChild(entry(kFocalLengthOverride, byte(0)));
    t.appendChild(entry(kFocalLength, f32Bytes({30})));
    return t;
}

// Camera `number` (1-based); camera 1 is the default camera of a new scene.
Element sceneCamera(int number)
{
    constexpr float kDistance = 500;       // the camera looks at the origin from z = 500
    constexpr float kVerticalFov = 45;     // ZOOM, degrees
    constexpr float kOutputAspect = 16.0f / 9.0f;
    constexpr float kDegrees = float(M_PI / 180);
    // S§10: the first value is the horizontal angle derived from the vertical one, kept for
    // the default camera only.
    const float horizontalFov = number == 1 ? 2 * std::atan(std::tan(kVerticalFov * kDegrees / 2) * kOutputAspect) / kDegrees : 0.0f;
    // Cameras 2, 3 and 4 stand beside the default one (100 left, 100 right, 200 right) and
    // are panned by a tenth of the offset; the others share the default position.
    const float offset = number == 2 ? -100 : number == 3 ? 100 : number == 4 ? 200 : 0;
    Element c(id::Camera);
    c.appendChild(boxed(id::Position, id::Position, {offset, 0, kDistance}));
    c.appendChild(boxed(id::CameraRotation, id::Rotation, {0, offset / 10, 0}));
    c.appendChild(vec(id::FieldOfView, {horizontalFov, kVerticalFov}));
    c.appendChild(u32(id::View, 0));
    c.appendChild(text(id::CameraName, {}));
    c.appendChild(f32(id::FocalPlane, kDistance));
    c.appendChild(vec(id::OrthoFrustum, {-kDistance, kDistance, -kDistance, kDistance}));
    c.appendChild(vec(id::CenterShift, {0, 0}));
    c.appendChild(entry(id::KeyDepthOfField, wrap(id::Value, depthOfField())));
    appendTrailer(c);
    return c;
}

// --- Scene globals (S§13.1, §13.4) --------------------------------------------------------

// The value a scene setting has in a new scene (S§13.1, §13.4, §13.5), by its property path
// in the codec's table of settings (codec::sceneSettingKeys); a setting not listed starts at 0.
struct SettingDefault {
    const char *prop;
    std::array<double, 3> value;
};
const SettingDefault kSettingDefaults[] = {
    {"ENABLE_SHADOWS", {1}},
    {"BACKGROUND*ALPHA", {4}}, // AUTO_KEY
    {"GLOBALS*GAMMA_CORRECTION", {1}},
    {"GLOBALS*SSR", {1}},
    {"GLOBALS*JITTER", {1}},
    {"GLOBALS*SHADOW_COLOR", {1}},
    {"GLOBALS*MSAA_SAMPLES", {1}},
    {"GLOBALS*BLOOM*THRESHOLD", {1}},
    {"GLOBALS*BLOOM*SOFT_THRESHOLD", {0.5}},
    {"GLOBALS*BLOOM*INTENSITY", {1}},
    {"GLOBALS*BLOOM*ITERATIONS", {2}},
    {"GLOBALS*SSR*MAX_RAYS", {16}},
    {"GLOBALS*SSR*MIN_RAYS", {2}},
    {"GLOBALS*SSR*MAX_ITERATIONS", {64}},
    {"GLOBALS*SSR*MAX_HISTORY", {2}},
    {"GLOBALS*SSR*REPROJECT_FACTOR", {0.2}},
    {"GLOBALS*SSR*MAX_ROUGHNESS", {0.6}},
    {"GLOBALS*SSR*MAX_THICKNESS", {30}},
    {"GLOBALS*SSR*BRDF_BIAS", {0.7}},
    {"GLOBALS*SSR*VIGNETTE", {0.5}},
    {"GLOBALS*SSR*STRENGTH", {0.4}},
    {"GLOBALS*SSR*ROUGHNESS_SCALE", {0.5}},
    {"GLOBALS*SSR*DENOISE", {1}},
    {"GLOBALS*SSR*DENOISE_STRENGTH", {3}},
    {"GLOBALS*SSR*FADE_DISTANCE", {5000}},
    {"GLOBALS*SSAO*SAMPLES", {16}},
    {"GLOBALS*SSAO*RANGE", {10}},
    {"GLOBALS*SSAO*THRESHOLD", {2}},
    {"GLOBALS*SSAO*COMPENSATE", {3}},
    {"GLOBALS*SSAO*FACTOR", {1}},
    {"GLOBALS*SSAO*BLUR_FACTOR", {3}},
    {"GLOBALS*SSAO*BLUR_KERNEL", {1}},
    {"GLOBALS*SSAO*CULLING", {2}},
    {"GLOBALS*SSAO*BLUR_ITERATIONS", {2}},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_G", {2, 0}},
    {"GLOBALS*CHROMATIC_ABERRATION*OFFSET_B", {0, 2}},
    {"GLOBALS*FOG*INTENSITY", {0.5}},
    {"GLOBALS*FOG*START", {1000}},
    {"GLOBALS*FOG*LENGTH", {10000}},
    {"GLOBALS*FOG*DENSITY", {1}},
    {"GLOBALS*FOG*COLOR", {0.8, 0.8, 0.8}},
    {"GLOBALS*LIGHT_GLARES*THRESHOLD", {1}},
    {"GLOBALS*LIGHT_GLARES*SOFT_THRESHOLD", {0.15}},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR1", {1, 0, 0}},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR2", {0, 1, 0}},
    {"GLOBALS*LIGHT_GLARES*SPECTRAL_COLOR3", {0, 0, 1}},
    {"GLOBALS*LIGHT_GLARES*SAMPLES", {50}},
    {"GLOBALS*LIGHT_GLARES*STREAK_COUNT", {4}},
    {"GLOBALS*LIGHT_GLARES*ANGLE_OFFSET", {15}},
    {"GLOBALS*LIGHT_GLARES*ANGLE_STEP", {45}},
    {"GLOBALS*LIGHT_GLARES*LENGTH", {5}},
    {"GLOBALS*LIGHT_GLARES*SPREAD", {1.2}},
    {"GLOBALS*LIGHT_GLARES*INTENSITY", {5}},
    {"GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MAX", {1}},
    {"GLOBALS*COLOR_LIMITS*LIMIT_OUTPUT", {1}},
    {"GLOBALS*TONEMAPPING*SATURATION", {1}},
    {"GLOBALS*TONEMAPPING*CONTRAST", {1}},
    {"GLOBALS*TONEMAPPING*SHOULDER_STRENGTH", {0.22}},
    {"GLOBALS*TONEMAPPING*LINEAR_STRENGTH", {0.3}},
    {"GLOBALS*TONEMAPPING*LINEAR_ANGLE", {0.1}},
    {"GLOBALS*TONEMAPPING*TOE_STRENGTH", {0.2}},
    {"GLOBALS*TONEMAPPING*TOE_NUMERATOR", {0.01}},
    {"GLOBALS*TONEMAPPING*TOE_DENOMINATOR", {0.3}},
    {"GLOBALS*TONEMAPPING*WHITE_POINT", {11.2}},
    {"GLOBALS*TONEMAPPING*GAMMA", {1, 1, 1}},
    {"GLOBALS*TONEMAPPING*GAIN", {1, 1, 1}},
    {"GLOBALS*SHADOWMAPS*RESOLUTION", {11}},
    {"GLOBALS*SHADOWMAPS*ALPHA_DISCARD_THRESHOLD", {0.5}},
    {"GLOBALS*TAA*CLIP_BOX_SCALE", {100}},
    {"GLOBALS*TAA*CONTRIBUTION", {10}},
    {"ENVIRONMENT_MAP*INTENSITY", {100}},
    {"ENVIRONMENT_MAP*USE_DEFAULT", {1}},
};

std::array<double, 3> settingDefault(const codec::SceneSettingKey &key)
{
    for (const SettingDefault &d : kSettingDefaults)
        if (qstrcmp(d.prop, key.prop) == 0)
            return d.value;
    return {0, 0, 0};
}

// A setting's stored payload: the wire value divided by the row's scale, in the row's type.
QByteArray settingPayload(const codec::SceneSettingKey &key, const std::array<double, 3> &wire)
{
    using K = codec::SceneSettingKey;
    auto stored = [&](int i) { return float(wire[size_t(i)] / key.scale); };
    switch (key.kind) {
    case K::U8: return byte(quint8(wire[0]));
    case K::U32:
    case K::Enum:
    case K::Layers: return u32Bytes(quint32(wire[0]));
    case K::Bit16: return u16Bytes(wire[0] != 0 ? quint16(key.bit) : quint16(0));
    case K::F32: return f32Bytes({stored(0)});
    case K::F32x2: return f32Bytes({stored(0), stored(1)});
    case K::F32x3: return f32Bytes({stored(0), stored(1), stored(2)});
    }
    return {};
}

// Appends every setting of the codec's table that lives in `where`, at its default.
void appendSettings(Element &parent, codec::SceneSettingKey::Where where, bool table)
{
    int count = 0;
    const codec::SceneSettingKey *keys = codec::sceneSettingKeys(&count);
    for (int i = 0; i < count; ++i) {
        const codec::SceneSettingKey &key = keys[i];
        if (key.where != where)
            continue;
        const QByteArray payload = settingPayload(key, settingDefault(key));
        if (table) {
            parent.appendChild(entry(key.id, payload));
        } else if (Element *have = parent.child(quint16(key.id))) {
            // Several rows share one field (the bits of 0691): the bits add up.
            QByteArray merged = have->payload();
            for (qsizetype b = 0; b < merged.size() && b < payload.size(); ++b)
                merged[b] = char(merged[b] | payload[b]);
            have->setPayload(merged);
        } else {
            parent.appendChild(Element::leaf(quint16(key.id), payload));
        }
    }
}

// The border colour of a channel's content (LI§3.4): rgba as a blob of four floats,
// <1161 <2006 <2007 [4, 0]> <2008 <0005 …>>>>.
Element mediaBorderColor()
{
    constexpr quint16 BorderColor = 0x1161, FloatArray = 0x2006, FloatArrayCount = 0x2007, FloatArrayData = 0x2008;
    Element array(FloatArray);
    array.appendChild(Element::leaf(FloatArrayCount, u32Bytes(4) + u32Bytes(0)));
    array.appendChild(wrap(FloatArrayData, Element::blobElement(f32Bytes({0, 0, 0, 1}))));
    return wrap(BorderColor, std::move(array));
}

// The common fields of a media-asset channel record (specs/render/live-inputs.md LI§3.3,
// §3.4): index, target, name, priority, active; a channel that can be shown as a DVE has its
// content's border colour too. The channel commands add any other field of a record when it
// is first set.
Element mediaRecord(const codec::MediaKindInfo &kind, int channel, int placeInList)
{
    constexpr quint16 Index = 0x1101, Target = 0x1102, ChannelName = 0x113A, Priority = 0x110C, RecordActive = 0x113B;
    constexpr quint16 ChannelImage = 0x18D1; // an Image channel's IMAGE string (specs/render/image-channels.md IC§3)
    QString name;
    switch (kind.kind) {
    case codec::MediaKind::Live: name = QStringLiteral("Live%1").arg(channel); break;
    case codec::MediaKind::Clip: name = QStringLiteral("Clip%1").arg(channel); break;
    default: name = QLatin1String(kind.id) + QString::number(channel); break;
    }
    Element r(kind.record);
    r.appendChild(u32(Index, quint32(channel - 1)));
    r.appendChild(u32(Target, codec::TargetInactive));
    r.appendChild(text(ChannelName, name));
    if (codec::pictureOf(kind.kind, channel) != 0)
        r.appendChild(mediaBorderColor());
    r.appendChild(u32(Priority, quint32(placeInList)));
    r.appendChild(u8(RecordActive, 1));
    if (kind.kind == codec::MediaKind::Image)
        r.appendChild(text(ChannelImage, {}));
    appendTrailer(r);
    return wrap(id::MediaRecord, std::move(r));
}

// The media-asset channel block (LI§3.3; specs/ui/global-media-assets.md GMA§3.1): the header
// fields and one record per channel, kind after kind.
Element mediaChannels(bool v4)
{
    constexpr quint16 BackgroundTarget = 0x1001, ForegroundTarget = 0x1002, ForegroundPriority = 0x1003, VbiChannel = 0x1005;
    constexpr quint16 VbiKind = 0x100A, ShowInputChannels = 0x1007, GfxOut = 0x1008;
    constexpr quint32 kTargetDve = 1, kPriorityV4 = 300, kPriorityV3 = 2;
    Element group(id::MediaGroup);
    group.appendChild(u32(BackgroundTarget, kTargetDve));
    group.appendChild(u32(ForegroundTarget, kTargetDve));
    group.appendChild(u32(ForegroundPriority, v4 ? kPriorityV4 : kPriorityV3));
    group.appendChild(u32(VbiChannel, 0));
    group.appendChild(text(VbiKind, QStringLiteral("LIVE")));
    group.appendChild(u8(ShowInputChannels, 1));
    group.appendChild(u32(GfxOut, 0xFFFFFFFFu));
    Element list(id::MediaList);
    int place = 0;
    for (codec::MediaKind kind : {codec::MediaKind::Live, codec::MediaKind::Clip, codec::MediaKind::Gfx, codec::MediaKind::Super,
                                  codec::MediaKind::Image, codec::MediaKind::Aux}) {
        const codec::MediaKindInfo &info = codec::mediaKindInfo(kind);
        for (int n = 1; n <= info.count; ++n)
            list.appendChild(mediaRecord(info, n, ++place));
    }
    group.appendChild(std::move(list));
    return wrap(id::MediaChannels, std::move(group));
}

// The second copy of the graphics targets and the foreground priority (GMA§3.1).
Element legacyVideo(bool v4)
{
    constexpr quint16 BackgroundTarget = 0x07E1, ForegroundTarget = 0x07E2, ForegroundPriority = 0x07E3;
    Element block(id::LegacyVideoBlock);
    block.appendChild(u32(BackgroundTarget, 1));
    block.appendChild(u32(ForegroundTarget, 1));
    block.appendChild(u32(ForegroundPriority, v4 ? 300 : 2));
    return wrap(id::LegacyVideo, std::move(block));
}

Element globals(bool v4)
{
    using Where = codec::SceneSettingKey;
    Element g(id::Globals);
    g.appendChild(u32(id::DefaultCamera, 0));
    g.appendChild(f32(id::CameraNear, 50));
    g.appendChild(f32(id::CameraFar, 20000));
    g.appendChild(f32(id::Aspect, 4.0f / 3.0f));
    g.appendChild(wrap(id::Background, classicMaterial({0, 0, 0, 0}))); // black, and no key of its own
    appendSettings(g, Where::Globals, false);
    g.appendChild(legacyVideo(v4));
    g.appendChild(mediaChannels(v4));
    appendSettings(g, Where::GlobalsTable, true);
    Element post(id::PostProcessingTable);
    appendSettings(post, Where::PostTable, true);
    g.appendChild(entry(id::KeyPostProcessing, wrap(id::Value, std::move(post))));
    return wrap(id::Globals, std::move(g));
}

// --- Document (S§4) -----------------------------------------------------------------------

// One of the scene's image slots (S§4, GMA§3.1): a texture object without an image (the
// image holder 078B is added when an image is set).
Element imageZone(quint16 slot)
{
    Element t(id::TextureObject);
    t.appendChild(u32(id::TexStereoMode, 0));
    return wrap(slot, std::move(t));
}

// The six scene clipper planes (PB4F§2.2).
Element clipperPlanes()
{
    constexpr int kPlanes = 6;
    Element list(id::ClipperPlanes);
    for (int i = 0; i < kPlanes; ++i) {
        Element p(id::ClipperPlane);
        for (quint16 flag : {id::ClipTrackActive, id::ClipActive, id::ClipShow, id::ClipReverse})
            p.appendChild(u8(flag, 0));
        p.appendChild(boxed(id::ClipPosition, id::Position, {0, 0, 0}));
        p.appendChild(boxed(id::ClipRotation, id::Rotation, {0, 0, 0}));
        list.appendChild(std::move(p));
    }
    return wrap(id::ClipperPlanes, std::move(list));
}

// The scene tree (S§5): each container in a 07C4 entry followed by its has-children byte;
// the children of an entry follow it in a 07C5 list.
struct TreeNode {
    Element container;
    std::vector<TreeNode> children;
};

Element treeList(std::vector<TreeNode> nodes)
{
    Element list(id::TreeList);
    for (TreeNode &n : nodes) {
        Element e(id::TreeEntry);
        e.appendChild(std::move(n.container));
        e.appendPayload(byte(n.children.empty() ? 0 : 1));
        list.appendChild(std::move(e));
        if (!n.children.empty())
            list.appendChild(treeList(std::move(n.children)));
    }
    return list;
}

Element sceneTree(std::vector<TreeNode> roots)
{
    Element r = u8(id::TreeRoots, roots.empty() ? 0 : 1);
    if (!roots.empty())
        r.appendChild(treeList(std::move(roots)));
    return wrap(id::Tree, wrap(id::Tree, std::move(r)));
}

struct SceneParts {
    bool v4 = true;
    std::vector<TreeNode> containers;
    std::vector<Element> directors;
};

// The document: the stream root with its one child 0690.
Element document(SceneParts p)
{
    constexpr quint32 kRenderEngineV4 = 4, kRenderEngineV3 = 3;
    using Where = codec::SceneSettingKey;
    Element doc(id::Document);
    doc.appendChild(stage(std::move(p.directors)));
    doc.appendChild(globals(p.v4));
    doc.appendChild(sceneTree(std::move(p.containers)));

    Element lights = u16(id::SceneLights, kSceneLights);
    for (int i = 1; i <= kSceneLights; ++i)
        lights.appendChild(sceneLight(i));
    doc.appendChild(std::move(lights));
    Element cameras = u16(id::SceneCameras, kSceneCameras);
    for (int i = 1; i <= kSceneCameras; ++i)
        cameras.appendChild(sceneCamera(i));
    doc.appendChild(std::move(cameras));

    for (quint16 slot : {id::BackgroundImage, id::ForegroundImage, id::AuxImage, id::DepthImage})
        doc.appendChild(imageZone(slot));
    doc.appendChild(clipperPlanes());
    doc.appendChild(scriptHolder({}));
    doc.appendChild(u8(id::InitializeOnLoad, 0));
    doc.appendChild(text(id::InfoText, {}));
    doc.appendChild(u8(id::ResetClipChannels, 0));
    doc.appendChild(u32(id::ContentFlags, 0));
    doc.appendChild(u8(id::GlobalIllumination, 0));

    doc.appendChild(entry(id::KeyRenderEngine, u32Bytes(p.v4 ? kRenderEngineV4 : kRenderEngineV3)));
    doc.appendChild(entry(id::KeyEnvironmentImage, emptySlot()));
    appendSettings(doc, Where::DocumentTable, true);
    doc.appendChild(entry(id::KeyReservedClipChannels, stringBytes({})));
    appendTrailer(doc);

    Element root(0);
    root.appendChild(std::move(doc));
    return root;
}

// --- Asset units (V§5) --------------------------------------------------------------------

// A unit: its name, its parameter when it has one (V§4.1), the framed stream.
codec::AssetUnit unit(quint16 index, const QByteArray &name, const QByteArray &parameter, const QByteArray &stream)
{
    codec::AssetUnit u;
    u.index = index;
    u.attributes = {name};
    if (!parameter.isEmpty())
        u.attributes.append(parameter);
    u.framed = true;
    u.bytes = stream.isEmpty() ? QByteArray() : codec::BlockFraming::frame(stream);
    return u;
}

// A plain icon (V§5.3): a JPEG of one grey, <0690 <0003 format, length, size <0005 jpeg>>>.
QByteArray iconStream(int width, int height)
{
    constexpr int kGrey = 96;
    QImage picture(width, height, QImage::Format_RGB888);
    picture.fill(QColor(kGrey, kGrey, kGrey));
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    picture.save(&buffer, "JPEG", 90);
    QByteArray header = stringBytes(QStringLiteral("JPEG"));
    header += u32Bytes(quint32(jpeg.size()));
    header += u16Bytes(quint16(width));
    header += u16Bytes(quint16(height));
    Element icon = Element::leaf(id::Icon, header);
    icon.appendChild(Element::blobElement(jpeg));
    Element root(0);
    root.appendChild(wrap(id::Document, std::move(icon)));
    return codec::ElementStream::serialize(root);
}

// The transparent icon of a scene (V§5.4): 640 × 360 RGBA, all clear.
QByteArray transparentIconStream()
{
    constexpr quint32 kWidth = 640, kHeight = 360, kBytesPerPixel = 4;
    const quint32 bytes = kWidth * kHeight * kBytesPerPixel;
    Element root(0);
    root.appendChild(u32(id::TransparentSize, bytes));
    root.appendChild(Element::leaf(id::TransparentDims, u32Bytes(kWidth) + u32Bytes(kHeight)));
    root.appendChild(wrap(id::TransparentPixels, Element::blobElement(QByteArray(int(bytes), '\0'))));
    return codec::ElementStream::serialize(root);
}

// The Dependencies unit (V§5.2): a list of no items.
QByteArray dependenciesStream()
{
    Element list(id::CountedList);
    list.appendChild(Element::leaf(id::CountedListCount, u32Bytes(0) + u32Bytes(0)));
    Element root(0);
    root.appendChild(wrap(id::Document, wrap(id::Reference, std::move(list))));
    return codec::ElementStream::serialize(root);
}

// The VERSION unit (V§5.5, §5.6): OBC is the writer, in the XML and in the note.
codec::AssetUnit versionUnit(quint16 index)
{
    const QByteArray xml = QByteArrayLiteral("<version><app><name>obc</name><ver>" OBC_VERSION "</ver></app></version>");
    codec::AssetUnit u;
    u.index = index;
    u.attributes = {QByteArrayLiteral("VERSION")};
    u.framed = false;
    u.bytes = codec::VersionUnit::fresh(xml, 0, 0, QByteArrayLiteral("app=obc;ver=" OBC_VERSION)).serialize();
    return u;
}

void appendIcons(codec::AssetItem &item, int iconWidth, int iconHeight)
{
    item.units.append(unit(0, "IconSmall", "s=64*64", iconStream(64, 64)));
    item.units.append(unit(1, "Icon", QStringLiteral("s=%1*%2").arg(iconWidth).arg(iconHeight).toLatin1(), iconStream(iconWidth, iconHeight)));
    item.units.append(unit(2, "IconLarge", "s=640*360", iconStream(640, 360)));
}

constexpr quint16 kTypeMaterial = 47, kTypeScene = 48, kTypeImage = 49;

// A scene item (V§5.2): the units of a 5.3 scene in their order. The Data unit's parameter
// names the render engine (rev=4 / rev=3).
codec::AssetItem sceneItem(const QByteArray &name, const Element &root, bool v4, const QList<codec::AssetId> &references = {})
{
    codec::AssetItem item;
    item.name = name;
    item.type = kTypeScene;
    appendIcons(item, 153, 115);
    item.units.append(unit(3, "Data", v4 ? "rev=4" : "rev=3", codec::ElementStream::serialize(root)));
    item.units.append(unit(4, "ExternalFileReferences", {}, {}));
    item.units.append(unit(5, "Dependencies", {}, dependenciesStream()));
    item.units.append(unit(6, "GlobalIlluminationData", {}, {}));
    item.units.append(unit(7, "TransparentIcon", {}, transparentIconStream()));
    item.units.append(versionUnit(8));
    for (const codec::AssetId &id : references) {
        codec::AssetItem::Reference r;
        r.id = id;
        r.type = kTypeImage;
        item.references.append(r);
    }
    return item;
}

// The picture of the image template: a 16 × 16 grey square.
QImage templatePicture()
{
    constexpr int kSize = 16, kGrey = 128;
    QImage picture(kSize, kSize, QImage::Format_RGBA8888);
    picture.fill(QColor(kGrey, kGrey, kGrey));
    return picture;
}

// An image item (AD§1, §2): icons, Data, Original, Dependencies, VERSION.
codec::AssetItem imageItem()
{
    const QByteArray name = QByteArrayLiteral("obc_image");
    const QImage picture = templatePicture();
    const QByteArray size = QStringLiteral("s=%1*%2").arg(picture.width()).arg(picture.height()).toLatin1();
    const QByteArray data = codec::ImageAsset::encodeData(name, codec::imageToPicture(picture));
    // Original (AD§2.3): the same picture, <0590 <0B5E <0591 picture>>>.
    Element original(0);
    const codec::ParseResult parsed = codec::ElementStream::parse(data);
    if (const Element *p = parsed.ok ? parsed.root.path({id::ImageData, 0x0592, 0x0591}) : nullptr)
        original.appendChild(wrap(id::ImageData, wrap(id::ImageOriginal, *p)));

    codec::AssetItem item;
    item.name = name;
    item.type = kTypeImage;
    appendIcons(item, 64, 64);
    codec::AssetUnit dataUnit = unit(3, "Data", size, data);
    dataUnit.attributes.append(QByteArrayLiteral("it=PICTURE"));
    item.units.append(dataUnit);
    item.units.append(unit(4, "Original", size, codec::ElementStream::serialize(original)));
    item.units.append(unit(5, "Dependencies", {}, dependenciesStream()));
    item.units.append(versionUnit(6));
    return item;
}

// A material item (AD§1, §4): icons, Data (a classic material), Dependencies, VERSION.
codec::AssetItem materialItem()
{
    Element root(0);
    root.appendChild(classicMaterial());
    codec::AssetItem item;
    item.name = QByteArrayLiteral("obc_material");
    item.type = kTypeMaterial;
    appendIcons(item, 64, 64);
    item.units.append(unit(3, "Data", "-1", codec::ElementStream::serialize(root)));
    item.units.append(unit(4, "Dependencies", "-1", dependenciesStream()));
    item.units.append(versionUnit(5));
    return item;
}

// --- The parts scenes ---------------------------------------------------------------------
// One container per kind of object the commands create (specs/native/persistence.md NP§4.3).
// The names are the ones the commands look up.

TreeNode node(ContainerParts parts, std::vector<TreeNode> children = {})
{
    return TreeNode{container(std::move(parts)), std::move(children)};
}

constexpr quint32 kTemplateImage = 0; // the parts scenes' one reference: the image template

// parts_v4: rect, phong_img, pbr, builtins, light, text, func with its child script_kid.
SceneParts partsV4()
{
    SceneParts s;
    s.v4 = true;

    ContainerParts rect;
    rect.name = QStringLiteral("rect");
    rect.transformChannels.push_back(positionChannel());
    std::vector<Element> width;
    width.push_back(floatChannel(kFloatChannelClass, QStringLiteral("width"), QStringLiteral("width"), 100, 200));
    rect.geometry = pluginGeometry(QStringLiteral("Rectangle"), std::move(width));
    s.containers.push_back(node(std::move(rect)));

    ContainerParts phong;
    phong.name = QStringLiteral("phong_img");
    phong.geometry = pluginGeometry(QStringLiteral("Cube"));
    phong.materialDefinition = objectSlot(id::ClassPhong, phongMaterial(int(kTemplateImage)));
    s.containers.push_back(node(std::move(phong)));

    ContainerParts pbr;
    pbr.name = QStringLiteral("pbr");
    pbr.geometry = pluginGeometry(QStringLiteral("Sphere"));
    pbr.materialDefinition = objectSlot(id::ClassPbr, pbrMaterial());
    s.containers.push_back(node(std::move(pbr)));

    ContainerParts builtins;
    builtins.name = QStringLiteral("builtins");
    std::vector<Element> alphaChannels;
    alphaChannels.push_back(floatChannel(kAlphaChannelClass, QStringLiteral("Alpha"), QStringLiteral("ALPHA"), 0, 1));
    builtins.alpha = alpha(50, std::move(alphaChannels));
    builtins.key = key();
    builtins.expert = expert();
    s.containers.push_back(node(std::move(builtins)));

    ContainerParts light;
    light.name = QStringLiteral("light");
    light.light = objectSlot(id::ClassSpotLight, v4Light());
    s.containers.push_back(node(std::move(light)));

    ContainerParts textPart;
    textPart.name = QStringLiteral("text");
    textPart.geometry = v4TextGeometry(QStringLiteral("Text"));
    s.containers.push_back(node(std::move(textPart)));

    ContainerParts func;
    func.name = QStringLiteral("func");
    func.functions = functionList(QStringLiteral("Coco"));
    ContainerParts scriptKid;
    scriptKid.name = QStringLiteral("script_kid");
    scriptKid.script = scriptHolder({});
    std::vector<TreeNode> kids;
    kids.push_back(node(std::move(scriptKid)));
    s.containers.push_back(node(std::move(func), std::move(kids)));

    std::vector<Element> events;
    events.push_back(eventKey(QStringLiteral("stop1"), 1));
    s.directors.push_back(director(QStringLiteral("Main"), std::move(events)));
    return s;
}

// parts_v3: tex (Rectangle with a classic material) and ctext (classic text with alpha and
// expert).
SceneParts partsV3()
{
    SceneParts s;
    s.v4 = false;
    ContainerParts tex;
    tex.name = QStringLiteral("tex");
    tex.geometry = pluginGeometry(QStringLiteral("Rectangle"));
    tex.classicMaterial = classicMaterial();
    s.containers.push_back(node(std::move(tex)));

    ContainerParts ctext;
    ctext.name = QStringLiteral("ctext");
    ctext.geometry = classicTextGeometry(QStringLiteral("Text"));
    ctext.alpha = alpha(100);
    ctext.expert = expert();
    s.containers.push_back(node(std::move(ctext)));
    return s;
}

// parts_v3b: tex with a classic material and a classic texture.
SceneParts partsV3b()
{
    SceneParts s;
    s.v4 = false;
    ContainerParts tex;
    tex.name = QStringLiteral("tex");
    tex.geometry = pluginGeometry(QStringLiteral("Rectangle"));
    tex.classicMaterial = classicMaterial();
    tex.texture = classicTexture(kTemplateImage);
    s.containers.push_back(node(std::move(tex)));
    return s;
}

// parts_ext: a geometry with an extrusion.
SceneParts partsExt()
{
    SceneParts s;
    s.v4 = false;
    ContainerParts ext;
    ext.name = QStringLiteral("obc_vsi_ext");
    ext.geometry = pluginGeometry(QStringLiteral("Noggi"));
    ext.extrusion = extrusion();
    s.containers.push_back(node(std::move(ext)));
    return s;
}

} // namespace

TemplateSet buildTemplates()
{
    TemplateSet set;
    SceneParts fresh;
    fresh.v4 = true;
    set.v4 = sceneItem(QByteArrayLiteral("obc_new_v4"), document(std::move(fresh)), true);
    SceneParts freshV3;
    freshV3.v4 = false;
    set.v3 = sceneItem(QByteArrayLiteral("obc_new_v3"), document(std::move(freshV3)), false);
    set.image = imageItem();
    set.image.id = codec::AssetId::createRandom();
    set.material = materialItem();

    const QList<codec::AssetId> imageReference{set.image.id};
    struct Parts {
        const char *name;
        SceneParts (*build)();
        bool referencesImage;
    };
    for (const Parts &p : {Parts{"parts_v4", partsV4, true}, Parts{"parts_v3", partsV3, false}, Parts{"parts_v3b", partsV3b, true},
                           Parts{"parts_ext", partsExt, false}}) {
        SceneParts parts = p.build();
        const bool v4 = parts.v4;
        Element root = document(std::move(parts));
        const QString name = QString::fromLatin1(p.name);
        set.parts.insert(name, sceneItem(QByteArrayLiteral("obc_") + p.name, root, v4, p.referencesImage ? imageReference : QList<codec::AssetId>{}));
        set.partsDocs.insert(name, std::move(root));
    }
    return set;
}

} // namespace obc::native::own
