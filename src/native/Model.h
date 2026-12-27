// Building and reading the live model (scene-runtime.md NR§2–§3): a scene
// from a stored item or a template, the handles of its objects, the typed
// questions the command tables ask about a container's element.
#pragma once

#include "Runtime.h"

#include "codec/AssetPackage.h"

#include <QString>
#include <QStringList>

namespace obc::native::model {

// Decodes `item` (its Data unit) into `s`: the document, the containers with
// their objects and channels, the directors; every object gets a handle in a
// deterministic order (the scene first, then the document in file order;
// NR§2.1). The scene handle is kept (SCENE RELOAD gives new handles to the
// content only).
bool populate(Runtime &rt, Scene &s, const codec::AssetItem &item, QString *error);
// A fresh scene object around `item` (SCENE NEW from a template, SCENE LOAD).
std::unique_ptr<Scene> build(Runtime &rt, const codec::AssetItem &item, QString *error);
// Releases every handle of the scene's content (before a reload).
void clearContent(Runtime &rt, Scene &s);

// Handles for the objects of a container element (load, template copies).
void allocateObjects(Runtime &rt, Handle scene, ContainerData &d);
// Channel ids for every channel list of the container (load).
void allocateChannels(Runtime &rt, Handle scene, ContainerData &d);
// New handles for one channel element 02A0: the channel, its keys and its sub-channels'
// (S§12.3 split form), the keys bound to their channel when `container` is given.
ChannelId channelIds(Runtime &rt, Handle scene, Element *channel02A0, Handle container = 0, const QString &owner = {});
// The sub-channels 02A9 of a split channel (the children of its body's 02D8), in order.
QList<Element *> subChannels(Element *channel02A0);

// Channel lists of a container by owner ("", "TRANSFORMATION", "ALPHA",
// "GEOM", "FUNCTION*<Name>", "SHADER"); `create` adds an empty 0223 list.
Element *channelList(Element *container, const QString &owner, bool create = false);
// Removes the channel list of `owner`, if it has one (a property copied without its animation).
void removeChannelList(Element *container, const QString &owner);
QStringList channelOwners(const Element *container);
// The function plugin item 04E1 of `name`, and all of them in order.
Element *functionItem(Element *container, const QString &name);
QStringList functionNames(const Element *container);
// The geometry plugin instance 0524, the geometry object 0581.
Element *geometryObject(Element *container);
Element *geometryPlugin(Element *container);
QString geometryPluginName(const Element *container);
quint32 geometryKind(const Element *container);
bool hasGeometry(const Element *container);
// The transformation 07B0 (inner) and its slot-26 copy.
Element *transformation(Element *container);
Element *transformationCopy(Element *container);
// The same with an index hint into the container's children (kept by the caller).
Element *transformationCopy(Element *container, int *hint);
// The container's value slots for its current data (resolved when the data or
// its version changed). Writers make the data unique (mutValues) first.
const Container::ValueSlots &valueSlots(Container &k);
// A three-float value element read without copies (defaults when absent or
// not 12 bytes); one component written in place.
void readVec3(const Element *e, float out[3], float def);
void writeVecComponent(Element *e, int component, float v);
float readF32(const Element *e, float def);
void writeF32(Element *e, float v);
// Copies the 07B0 transformation into slot 26 (S§6.2, NR§11 rule 1).
void syncTransformCopy(Element *container);

// V4 slots (S§6.2).
Element *slotValue(Element *container, quint32 key);
quint32 slotObjectClass(Element *container, quint32 key);
bool hasMaterialDefinition(Element *container);
// A V4 renderer shader plugin (SKA§34.4): a material definition of class 0x0146 in slot 1 whose key 1 holds
// the instance (class 0x0147, item 2027; codec::kRendererShaderMaterialClass, particles.md §5.3 [V]).
// The 2027 item when slot 1 holds one, else null; the slot-1 value for a fresh instance of `name` with
// the parameter block `params` (0624).
Element *rendererShaderPlugin(Element *container);
Element rendererShaderSlotValue(const QString &name, Element params);
// V4 material-definition classes (S§6.2, PIM§3.1): Phong 0x0153, PBR 0x0116,
// Invisible 0x0128; the command class name of one ("" for others).
constexpr quint32 kMdPhong = 0x0153, kMdPbr = 0x0116, kMdInvisible = 0x0128, kMdPlugin = 0x0146; // + RenderSystemMaterialPlugin (SKA§34.4)
QString materialDefinitionClassName(quint32 cls);
// The slot-1 value of a fresh Invisible definition (PIM§3.1 defaults):
// <0410 <0006 class> <0600 keys 1 … 3, trailer>>.
Element invisibleMaterialValue();
// Its 0600 alone.
Element invisibleMaterialObject();
bool hasV4Light(Element *container);
bool hasGiSettings(Element *container);
// Subscene: slot 23 reference index, -1 when none; slot 24 flag.
int subsceneRef(Element *container);
bool hasSubscene(Element *container);

// Optional objects "flag + element" (S§3.1).
bool has(const Element *container, quint16 objectId);

// The script holder of a container (0700) and its source (0702).
Element *scriptHolder(Element *owner);
bool hasScript(Element *container);
// A running container script's plugin instance (persistence.md VP§2: its
// parameters and animation channels) lives in the container element under
// this private id while the scene is in memory; a save moves it to 06B1.
constexpr quint16 ScriptInstanceId = 0x7F06;
Element *scriptInstance(Element *container, bool create = false); // the 04E1 item
Element scriptInstanceTemplate();

// Pre-order walk of a document's container entries (07C5 lists).
void forEachContainerElement(Element *doc, const std::function<void(Element *container, int depth)> &f);

} // namespace obc::native::model
