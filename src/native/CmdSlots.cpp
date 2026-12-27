// NC§9: adding, removing and switching container properties from the parts
// templates (persistence.md NP§4.3), and the dispatch of `#c*<KIND>…`.
#include "Catalog.h"
#include "Commands.h"
#include "Elements.h"
#include "Format.h"
#include "Merged.h"
#include "Model.h"
#include "Persistence.h"
#include "Props.h"
#include "ScriptBridge.h"
#include "Templates.h"

#include "codec/AssetId.h"
#include "render/Plugin.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>

namespace obc::native {

using namespace el;

namespace {

const Element *part(Runtime &rt, const char *parts, const char *container)
{
    return rt.templates().partsContainer(QString::fromLatin1(parts), QString::fromLatin1(container));
}

// Copies the child `id` of a template container into `c` (replacing), placed
// after the flag `afterId` when it is new (S§3.1: flag + element).
bool installObject(Element *c, const Element *tpl, quint16 id, quint16 afterId)
{
    const Element *src = tpl ? tpl->child(id) : nullptr;
    if (!src)
        return false;
    if (Element *cur = c->child(id)) {
        *cur = *src;
        return true;
    }
    const int f = c->childIndex(afterId);
    if (f >= 0 && f + 1 < int(c->children.size()))
        c->insertChild(c->partOfChild(f + 1), *src);
    else
        c->appendChild(*src);
    return true;
}

// Copies the value (0410) of slot `key` of a template container.
bool installSlot(Element *c, const Element *tpl, quint32 key)
{
    const Element *src = tableValue(tpl, key);
    Element *dst = tableValue(c, key);
    if (!dst)
        return false;
    if (!src) { // slot 23 without a value (S§6.2): drop the value
        if (Element *e = tableEntry(c, key))
            removeChildren(e, 0x0410);
        return true;
    }
    *dst = *src;
    return true;
}

void clearSlot(Element *c, quint32 key, bool object)
{
    Element *v = tableValue(c, key);
    if (!v)
        return;
    v->children.clear();
    v->parts.clear();
    if (object) {
        Element h(0x0006);
        h.setPayload(QByteArray(6, '\0'));
        v->appendChild(std::move(h));
    } else {
        v->setPayload(QByteArray(1, '\0'));
    }
}

void setFlag(Element *c, quint16 flagId, bool on)
{
    setU8(kid(c, flagId), on ? 1 : 0);
}

// One stored entry from a catalogue descriptor (S§8.5).
void appendDescriptor(Element &b, const ParamDescriptor &p)
{
    auto triple = [&](const QString &name, quint32 type) {
        b.appendChild(Element::leaf(0x062E, stringBytes(name)));
        b.appendChild(Element::leaf(0x0631, u32Bytes(type)));
    };
    const QString &t = p.type;
    if (t == QLatin1String("FLOAT") || t == QLatin1String("SLIDER_FLOAT")) {
        triple(p.name, t == QLatin1String("FLOAT") ? 1 : 29);
        b.appendChild(Element::leaf(0x062A, f32Bytes({float(p.def)})));
    } else if (t == QLatin1String("INT")) {
        triple(p.name, 2);
        b.appendChild(Element::leaf(0x062D, u32Bytes(quint32(qint32(p.def)))));
    } else if (t == QLatin1String("BOOL")) {
        triple(p.name, 3);
        b.appendChild(Element::leaf(0x0625, QByteArray(1, char(p.def != 0))));
    } else if (t == QLatin1String("COLOR")) {
        triple(p.name, 4);
        b.appendChild(Element::leaf(0x0626, u32Bytes(p.colorDefault)));
    } else if (t == QLatin1String("RADIO")) {
        triple(p.name, 5);
        b.appendChild(Element::leaf(0x062D, u32Bytes(quint32(qint32(p.def)))));
    } else if (t == QLatin1String("PUSHBUTTON")) {
        triple(p.name, 6);
    } else if (t == QLatin1String("FILE")) {
        // PB4H§0 [V]: type 7, a 0629 string (the default directory).
        triple(p.name, 7);
        b.appendChild(Element::leaf(0x0629, stringBytes(p.defText)));
    } else if (t == QLatin1String("FONT")) {
        // PB4M§14 [V kind 14 and the reference string; the value element id is I].
        triple(p.name, 14);
        b.appendChild(Element::leaf(0x062B, stringBytes(p.defText)));
    } else if (t == QLatin1String("STRING")) {
        triple(p.name, 8);
        b.appendChild(Element::leaf(0x062F, stringBytes(p.defText)));
    } else if (t == QLatin1String("TEXT")) {
        triple(p.name, 11);
        b.appendChild(Element::leaf(0x0630, stringBytes(p.defText)));
    } else if (t == QLatin1String("LIST")) {
        triple(p.name, 12);
        b.appendChild(Element::leaf(0x062D, u32Bytes(quint32(qint32(p.def)))));
    } else if (t == QLatin1String("IMAGE")) {
        triple(p.name, 13);
        b.appendChild(Element::leaf(0x062C, stringBytes({})));
    } else if (t == QLatin1String("CONTAINER")) {
        triple(p.name, 16);
        b.appendChild(Element::leaf(0x0627, stringBytes({})));
    } else if (t == QLatin1String("DATA")) {
        triple(p.name, 17);
        b.appendChild(Element::leaf(0x062D, u32Bytes(0)));
    } else if (t == QLatin1String("DROPDOWN")) {
        // PB4H§0 [V]: type 31, a 062D index.
        triple(p.name, 31);
        b.appendChild(Element::leaf(0x062D, u32Bytes(quint32(qint32(p.def)))));
    }
}

// A hidden stored parameter of a loaded class (not in the catalogue's descriptor), with its default.
void appendHidden(Element &b, const pluginhost::ParamInfo &p)
{
    auto byte = [](float c) { return char(std::lround(std::clamp(double(c), 0.0, 1.0) * 255.0)); };
    b.appendChild(Element::leaf(0x062E, stringBytes(p.name)));
    b.appendChild(Element::leaf(0x0631, u32Bytes(p.type)));
    switch (p.type) {
    case OBC_PARAM_FLOAT:
    case OBC_PARAM_SLIDER_FLOAT: b.appendChild(Element::leaf(0x062A, f32Bytes({float(p.def)}))); break;
    case OBC_PARAM_INT:
    case OBC_PARAM_RADIO:
    case OBC_PARAM_LIST:
    case OBC_PARAM_DATA:
    case OBC_PARAM_STORED_DROPDOWN: b.appendChild(Element::leaf(0x062D, u32Bytes(quint32(qint32(p.def))))); break;
    case OBC_PARAM_BOOL: b.appendChild(Element::leaf(0x0625, QByteArray(1, char(p.def != 0)))); break;
    case OBC_PARAM_COLOR: {
        QByteArray c(4, '\0');
        for (int i = 0; i < 4; ++i)
            c[i] = byte(p.defColor[size_t(i)]);
        b.appendChild(Element::leaf(0x0626, c));
        break;
    }
    case OBC_PARAM_STORED_FILE: b.appendChild(Element::leaf(0x0629, stringBytes(p.defText))); break;
    case OBC_PARAM_STORED_FONT: b.appendChild(Element::leaf(0x062B, stringBytes(p.defText))); break;
    case OBC_PARAM_STRING: b.appendChild(Element::leaf(0x062F, stringBytes(p.defText))); break;
    case OBC_PARAM_TEXT: b.appendChild(Element::leaf(0x0630, stringBytes(p.defText))); break;
    case OBC_PARAM_IMAGE: b.appendChild(Element::leaf(0x062C, stringBytes({}))); break;
    case OBC_PARAM_CONTAINER: b.appendChild(Element::leaf(0x0627, stringBytes({}))); break;
    default: break; // buttons: name + type only
    }
}

// A parameter block 0624 from catalogue descriptors (S§8.5). With the loaded class of a function
// plugin, its hidden stored parameters (stored, not in the descriptor: MoViz ClipRate, imageClip's
// clip fields, PB4H§0; PathFinder fTotalTime, LOD fade, PB4E§0) are written at their declared places,
// and so is a declared INFO entry (the DataPool plugins store `info` first, PB4I§1). A class flagged
// OBC_CLASS_OWN_INFO (ABI 1.8) gets no trailing INFO entry.
Element paramBlock(const QList<ParamDescriptor> &params, const pluginhost::ClassRecord *pc = nullptr, bool info = true)
{
    Element b(0x0624);
    QList<const pluginhost::ParamInfo *> hidden;
    if (pc)
        for (const pluginhost::ParamInfo &p : pc->params)
            if (((p.flags & OBC_PF_HIDDEN) && (p.flags & OBC_PF_NOT_IN_DESCRIPTOR) && !(p.flags & OBC_PF_NOT_STORED)) || p.type == OBC_PARAM_INFO
                || ((p.flags & OBC_PF_NOT_STORED) && p.type >= OBC_PARAM_UNIFORM_18 && p.type <= OBC_PARAM_UNIFORM_26))
                hidden << &p; // a shader's uniforms: name + type only (PB4G§0, PSH§2.6 [V])
    // B4n: also a loaded class without hidden parameters whose initial value differs from the
    // descriptor's (BarValues Bar_Anim 1 under a descriptor 24, ControlChart max_count, PB4N§1 [V]).
    const bool ownDefaults = pc && std::any_of(pc->params.cbegin(), pc->params.cend(), [&](const pluginhost::ParamInfo &p) {
        return p.numeric() && std::any_of(params.cbegin(), params.cend(), [&](const ParamDescriptor &d) {
                   return d.name == p.name && d.type != QLatin1String("PUSHBUTTON") && d.def != p.def;
               });
    });
    if (hidden.isEmpty() && !ownDefaults) {
        for (const ParamDescriptor &p : params)
            appendDescriptor(b, p);
    } else {
        // The class's declaration order is the stored order; descriptor entries by name.
        QSet<QString> done;
        for (const pluginhost::ParamInfo &p : pc->params) {
            const ParamDescriptor *d = nullptr;
            for (const ParamDescriptor &x : params)
                if (x.name == p.name)
                    d = &x;
            if (d) {
                // A loaded class's initial value where it differs from the descriptor's default
                // (BarChart DataXDetectLimits stores 1 under a descriptor 0, PB4M§1 [V]).
                ParamDescriptor x = *d;
                if (p.numeric() && x.type != QLatin1String("PUSHBUTTON") && p.def != x.def)
                    x.def = p.def;
                appendDescriptor(b, x);
                done.insert(d->name);
            } else if (hidden.contains(&p)) {
                appendHidden(b, p); // INFO: name + type 10 only
            }
        }
        for (const ParamDescriptor &p : params)
            if (!done.contains(p.name))
                appendDescriptor(b, p);
    }
    if (info && (!pc || !(pc->flags & OBC_CLASS_OWN_INFO))) {
        b.appendChild(Element::leaf(0x062E, stringBytes(QStringLiteral("info")))); // the INFO entry the engine stores last
        b.appendChild(Element::leaf(0x0631, u32Bytes(10)));
    }
    return b;
}

// A plugin instance (0524 / 04E1 / 0A80) for `name` from a template instance.
void makeInstance(Element *inst, const QString &name, const PluginClass *cls)
{
    setString(kid(inst, 0x0623), name);
    const pluginhost::ClassRecord *pc = nullptr;
    if (cls && cls->kind == QLatin1String("FUNCTION")) {
        pc = render::pluginHost().findClass(OBC_KIND_CONTAINER_FUNCTION, name);
        if (!pc)
            pc = render::pluginHost().findClass(OBC_KIND_SCENE_FUNCTION, name);
    } else if (cls && cls->kind == QLatin1String("GEOM")) {
        // A geometry class's hidden stored parameters too (chart DataMin / DataMax, Dexter `loaded`, PB4M§14).
        pc = render::pluginHost().findClass(OBC_KIND_GEOMETRY, name);
    } else if (cls && cls->kind == QLatin1String("SHADER")) {
        // A shader class's hidden uniforms and stored values at their declared places (PSH§2.6 [V]).
        pc = render::pluginHost().findClass(OBC_KIND_SHADER, name);
    }
    if (Element *b = kid(inst, 0x0624))
        *b = paramBlock(cls ? cls->params : QList<ParamDescriptor>{}, pc);
    removeChildren(inst, 0x0223); // no channels on a new instance
}

} // namespace

// The classic material slot `0314` with the default material (P-10), for a
// material asset assignment that fills it afterwards (CmdMaterialAssets.cpp).
bool installClassicMaterial(Runtime &rt, Container &k)
{
    return installObject(&k.mut().el, part(rt, "parts_v3", "tex"), 0x0314, 0x07B0);
}

std::shared_ptr<ContainerData> freshContainer(Runtime &rt);

Element *writableSlot(Runtime &rt, Container &k, quint32 key)
{
    Element *c = &k.mut().el;
    if (Element *v = tableValue(c, key))
        return v;
    const Element *tv = tableValue(part(rt, "parts_v4", "func"), key);
    Element value(0x0410);
    if (tv)
        value = *tv;
    else
        value.appendChild(Element::leaf(0x0006, QByteArray(6, '\0'))); // an empty slot
    if (Element *e = tableEntry(c, key)) {
        e->appendChild(std::move(value));
        return e->child(0x0410);
    }
    Element entry = Element::leaf(0x0007, u32Bytes(key));
    entry.appendChild(std::move(value));
    const int t = indexOf(c, 0x2101);
    Element &e = t >= 0 ? c->insertChild(c->partOfChild(t), std::move(entry)) : c->appendChild(std::move(entry));
    return e.child(0x0410);
}

// Assigns a new handle for `slot` (the old object is gone: its handle stays dead).
void renewObject(Runtime &rt, Container &k, const QString &slot, Obj kind)
{
    ContainerData &d = k.mut();
    if (const Handle old = d.objects.value(slot))
        rt.release(old);
    const Handle h = rt.allocate(kind, k.scene, k.handle, slot);
    d.objects.insert(slot, h);
}

void dropObject(Runtime &rt, Container &k, const QString &slot)
{
    ContainerData &d = k.mut();
    if (const Handle old = d.objects.take(slot))
        rt.release(old);
}

void dropChannels(Runtime &rt, Container &k, const QString &owner)
{
    ContainerData &d = k.mut();
    for (const ChannelId &ch : d.channels.take(owner))
        rt.releaseChannel(ch);
}

// GEOM SET BUILT_IN*GEOM*<Name> (P-01, P-02): a new geometry in the slot.
bool setGeometryPlugin(Runtime &rt, const Catalog &cat, Container &k, const QString &name)
{
    Element *c = &k.mut().el;
    const Element *tpl = nullptr;
    if (name == QLatin1String("TEXT"))
        tpl = part(rt, "parts_v4", "text");
    else if (name == QLatin1String("CLASSIC_TEXT"))
        tpl = part(rt, "parts_v3", "ctext");
    else
        tpl = part(rt, "parts_v4", "rect");
    const PluginClass *cls = cat.plugin(QStringLiteral("GEOM"), name);
    const bool special = name == QLatin1String("TEXT") || name == QLatin1String("CLASSIC_TEXT") || name == QLatin1String("RECT")
                         || name == QLatin1String("QUAD");
    if (!tpl || (!special && (!cls || cls->parameterError)))
        return false;
    // A subscene in the slot is removed (T§5.1).
    clearSlot(c, 23, false);
    setU8(tableValue(c, 24), 0);
    dropObject(rt, k, QStringLiteral("SUBSCENE"));
    dropChannels(rt, k, QStringLiteral("GEOM"));
    installObject(c, tpl, 0x030D, 0x030E);
    setFlag(c, 0x030E, true);
    Element *geo = model::geometryObject(c);
    if (name == QLatin1String("TEXT")) {
        if (Element *t = tableValue(kid(tableValue(path(geo, {0x0500, 0x20F3}), 1), 0x20F4), 1))
            setString(t, QString());
    } else if (name == QLatin1String("CLASSIC_TEXT")) {
        setString(path(geo, {0x0500, 0x0550, 0x056E}), QStringLiteral("\n"));
    } else if (name == QLatin1String("RECT") || name == QLatin1String("QUAD")) {
        // The built-in RECT (kind 12) / QUAD (kind 11): the plugin geometry
        // header without a body [I: no engine-saved RECT template].
        setU32(kid(geo, 0x0572), name == QLatin1String("RECT") ? 12 : 11);
        setString(kid(geo, 0x0522), name == QLatin1String("RECT") ? QStringLiteral("Rect") : QStringLiteral("Quad"));
        removeChildren(geo, 0x0500);
    } else {
        makeInstance(model::geometryPlugin(c), name, cls);
    }
    renewObject(rt, k, QStringLiteral("GEOM"), Obj::Geometry);
    if (model::geometryPlugin(c))
        renewObject(rt, k, QStringLiteral("GEOM_PLUGIN"), Obj::GeometryPlugin);
    else
        dropObject(rt, k, QStringLiteral("GEOM_PLUGIN"));
    return true;
}

// Inserts `e` before children[index] (at the end when there is none).
static void insertBeforeChild(Element *c, int index, Element e)
{
    const int part = index >= 0 && index < int(c->children.size()) ? c->partOfChild(index) : -1;
    if (part >= 0)
        c->insertChild(part, std::move(e));
    else
        c->appendChild(std::move(e));
}

// The container's SHADER*ACTIVE flag 0336 (PSH§2.6 [V]): directly before the shader slot 0335,
// else where the slot would go (after 0334).
static void setShaderActive(Element *c, bool on)
{
    if (Element *a = kid(c, 0x0336)) {
        setU8(a, on);
        return;
    }
    int at = c->childIndex(0x0335);
    if (at < 0) {
        const int f = c->childIndex(0x0334);
        at = f >= 0 ? f + 1 : 0;
    }
    insertBeforeChild(c, at, Element::leaf(0x0336, QByteArray(1, char(on))));
}

bool addFunction(Runtime &rt, const Catalog &cat, Container &k, const QString &kind, const QString &name)
{
    Element *c = &k.mut().el;
    if (kind == QLatin1String("SHADER")) {
        const PluginClass *cls = cat.plugin(QStringLiteral("SHADER"), name);
        if (!cls || cls->parameterError)
            return false;
        const Element *tpl = part(rt, "parts_v4", "func");
        const Element *item = tpl ? path(tpl, {0x030C, 0x04E0, 0x04E1, 0x0001, 0x04E1}) : nullptr;
        if (!item)
            return false;
        Element inst = *item;
        inst.id = 0x0A80;
        makeInstance(&inst, name, cls);
        // The shader's uniforms (name + type only) lie at their declared places among the
        // parameters and the INFO entry comes last (makeInstance; PSH§2.6 [V for SoftMask], PB4G§0).
        // The recorded catalogue does not list them: they come from the loaded class, if any.
        Element slot(0x0335);
        slot.appendChild(std::move(inst));
        dropChannels(rt, k, QStringLiteral("SHADER"));
        // SHADER*ACTIVE (0336) is 1 after the SET and lies directly before the slot (PSH§2.5, §2.6 [V]).
        setShaderActive(c, true);
        if (Element *cur = kid(c, 0x0335))
            *cur = std::move(slot);
        else
            insertBeforeChild(c, c->childIndex(0x0336) + 1, std::move(slot));
        renewObject(rt, k, QStringLiteral("SHADER"), Obj::Shader);
        return true;
    }
    if (model::functionItem(c, name))
        return false; // P-04: a second instance of the same plugin does nothing
    const PluginClass *cls = cat.plugin(QStringLiteral("FUNCTION"), name);
    if (!cls || cls->parameterError)
        return false;
    const Element *tpl = part(rt, "parts_v4", "func");
    if (!tpl)
        return false;
    if (!kid(c, 0x030C))
        installObject(c, tpl, 0x030C, 0x030B), path(c, {0x030C, 0x04E0, 0x04E1})->children.clear(),
            path(c, {0x030C, 0x04E0, 0x04E1})->parts.clear();
    Element *list = path(c, {0x030C, 0x04E0, 0x04E1});
    const Element *item = path(tpl, {0x030C, 0x04E0, 0x04E1, 0x0001});
    if (!list || !item)
        return false;
    Element it = *item;
    makeInstance(kid(&it, 0x04E1), name, cls);
    list->appendChild(std::move(it));
    renewObject(rt, k, QStringLiteral("FUNCTION*") + name, Obj::Function);
    return true;
}

// A scene plugin (DataPool, …): 0690 → <04E0 <04E0 <04E1 <0001 <04E1 instance>>>>> (S§8 "plugins
// B1"). The wrappers are those of the container function list's template (030C → 04E0 → 04E1);
// the outer 04E0 carries no payload [I: no engine-saved scene plugin list was decoded for its
// header bytes]. Returns false when the class is unknown or already on the scene.
bool addSceneFunction(Runtime &rt, const Catalog &cat, Element *doc, const QString &name)
{
    if (!doc)
        return false;
    const PluginClass *cls = cat.plugin(QStringLiteral("FUNCTION"), name);
    if (!cls || cls->parameterError)
        return false;
    const Element *tpl = part(rt, "parts_v4", "func");
    const Element *inner = tpl ? path(tpl, {0x030C, 0x04E0}) : nullptr;
    const Element *item = tpl ? path(tpl, {0x030C, 0x04E0, 0x04E1, 0x0001}) : nullptr;
    if (!inner || !item)
        return false;
    Element *list = path(doc, {0x04E0, 0x04E0, 0x04E1});
    if (list) {
        for (const Element &e : list->children)
            if (e.id == 0x0001 && getString(path(&e, {0x04E1, 0x0623})) == name)
                return false;
    } else {
        Element outer(0x04E0);
        Element in = *inner;
        if (Element *l = in.child(0x04E1)) {
            l->children.clear();
            l->parts.clear();
        }
        outer.appendChild(std::move(in));
        doc->appendChild(std::move(outer));
        list = path(doc, {0x04E0, 0x04E0, 0x04E1});
        if (!list)
            return false;
    }
    Element it = *item;
    makeInstance(kid(&it, 0x04E1), name, cls);
    list->appendChild(std::move(it));
    return true;
}

// The names of the scene plugins.
QStringList sceneFunctionNames(const Element *doc)
{
    QStringList out;
    if (const Element *list = doc ? doc->path({0x04E0, 0x04E0, 0x04E1}) : nullptr)
        for (const Element &e : list->children)
            if (e.id == 0x0001)
                out << getString(path(&e, {0x04E1, 0x0623}));
    return out;
}

namespace {

// P-03: the property kinds an icon drag copies (scene-tree commands §5.1). A kind is a
// container object with its on/off flag (S§3.1), or a V4 slot whose flag is the next slot
// (S§6.2). Function plugins are items of the list 030C and are not in the table.
struct CopyKind {
    const char *kind;
    quint16 object, flag, anchor; // the object element, its flag (0: none); a new object goes after `anchor`
    quint32 slot, cls;            // the slot key (0: a container object), the class of a slot plugin
};
const CopyKind kCopyKinds[] = {
    {"GEOM", 0x030D, 0x030E, 0x030E, 0, 0},
    {"MATERIAL", 0x0314, 0, 0x07B0, 0, 0},
    {"TEXTURE", 0x0322, 0x0323, 0x0323, 0, 0},
    {"ALPHA", 0x0302, 0x0303, 0x0303, 0, 0},
    {"KEY", 0x0311, 0x0312, 0x0312, 0, 0},
    {"EXPERT", 0x0308, 0x0309, 0x0309, 0, 0},
    {"EXTRUSION", 0x030A, 0x030B, 0x030B, 0, 0},
    {"MASK_SOURCE", 0x0304, 0x0305, 0x0305, 0, 0},
    {"MASK_TARGET", 0x0306, 0x0307, 0x0307, 0, 0},
    {"SHADOW_CASTER", 0x031E, 0x031F, 0x031F, 0, 0},
    {"SHADOW_RECEIVER", 0x0320, 0x0321, 0x0321, 0, 0},
    {"GLOW", 0x0345, 0x0346, 0x0346, 0, 0},
    {"CLIPPER_TARGET", 0x032F, 0x032E, 0x032E, 0, 0},
    {"LOOK_AT", 0x0328, 0x0329, 0x0329, 0, 0},
    {"PRIORITY", 0x0319, 0x031A, 0x031A, 0, 0},
    {"WINDOW_MASK", 0x0331, 0x0332, 0x0332, 0, 0},
    {"PROJECTOR", 0x031C, 0x031D, 0x031D, 0, 0},
    {"PROJECTION_TARGET", 0x0327, 0x031B, 0x031B, 0, 0},
    {"SHADER", 0x0335, 0, 0x0334, 0, 0},
    {"SCRIPT", 0x0700, 0x0701, 0x0701, 0, 0},
    {"MATERIAL_DEFINITION", 0, 0, 0, 1, 0},
    {"LIGHT", 0, 0, 0, 3, 0},
    {"GLOBAL_ILLUM_SETTINGS", 0, 0, 0, 6, 0},
    {"LIGHT_LAYER_PLUGIN", 0, 0, 0, 0x0D, 0x0132},
    {"MASKING_PLUGIN", 0, 0, 0, 0x0F, 0x0133},
    {"TEXTURE_SLOT_PLUGIN", 0, 0, 0, 0x1B, 0x016A},
    {"INSTANCING_PLUGIN", 0, 0, 0, 0x13, 0x0152},
    {"INSTANCING_PRODUCER_PLUGIN", 0, 0, 0, 0x15, 0x0151},
    {"VIRTUAL_WINDOW", 0, 0, 0, 0x1F, 0x017A},
    {"SUBSCENE", 0, 0, 0, 23, 0},
};

const CopyKind *copyKind(const QString &path)
{
    for (const CopyKind &ck : kCopyKinds)
        if (path == QLatin1String(ck.kind))
            return &ck;
    return nullptr;
}

// Whether the container has the property, as the scene tree lists it.
bool hasCopyKind(const CopyKind &ck, const Element *container)
{
    Element *c = const_cast<Element *>(container);
    if (ck.object)
        return model::has(c, ck.object);
    switch (ck.slot) {
    case 1:
        return model::hasMaterialDefinition(c);
    case 3:
        return model::hasV4Light(c);
    case 6:
        return model::hasGiSettings(c);
    case 23:
        return model::hasSubscene(c);
    default:
        return model::slotObjectClass(c, ck.slot) == ck.cls;
    }
}

// The item 0001 of the function plugin `name` in a list 04E1.
Element *functionListItem(Element *list, const QString &name)
{
    if (list)
        for (Element &item : list->children)
            if (item.id == 0x0001 && getString(path(&item, {0x04E1, 0x0623})) == name)
                return &item;
    return nullptr;
}

} // namespace

bool Commands::isCopyableProperty(const QString &path)
{
    return copyKind(path) || (path.startsWith(QLatin1String("FUNCTION*")) && path.size() > 9 && !path.mid(9).contains(u'*'));
}

Reply Commands::copyProperty(Container &k, const QString &owner, const Container &src)
{
    if (&src == &k)
        return ok();
    const CopyKind *ck = copyKind(owner);
    const QString name = ck ? QString() : owner.mid(9); // the function plugin
    const Element *se = &src.get().el;
    Scene *scene = m_rt.scene(k.scene);
    if (!scene)
        return fail(why::notInitialized());
    if (ck ? !hasCopyKind(*ck, se) : !model::functionItem(const_cast<Element *>(se), name))
        return ok(); // nothing to copy: the target keeps what it has

    // The property alone, in a container element of its own: the object with its flag, the
    // slot with its flag slot, or the function list with the one item.
    Element part(0x0300);
    if (!ck) {
        Element list = *se->child(0x030C);
        if (Element *l = path(&list, {0x04E0, 0x04E1}))
            for (int i = int(l->children.size()) - 1; i >= 0; --i)
                if (&l->children[size_t(i)] != functionListItem(l, name))
                    l->removeChild(i);
        part.appendChild(std::move(list));
    } else if (ck->object) {
        part.appendChild(*se->child(ck->object));
        if (ck->flag)
            part.appendChild(Element::leaf(ck->flag, QByteArray(1, char(getU8(kid(const_cast<Element *>(se), ck->flag), 1)))));
        // A running script's instance (its parameters) goes with the script.
        if (const Element *instance = ck->object == 0x0700 ? se->child(model::ScriptInstanceId) : nullptr)
            part.appendChild(*instance);
    } else {
        for (const quint32 key : {ck->slot, ck->slot + 1})
            if (const Element *entry = tableEntry(const_cast<Element *>(se), key))
                part.appendChild(*entry);
    }
    // Animation channels stay with the source.
    if (ck && ck->object)
        removeChildren(part.child(ck->object), 0x0223);
    model::removeChannelList(&part, owner);
    // A source in another scene: its references by their index in this scene's list.
    if (src.scene != k.scene) {
        const Scene *from = m_rt.scene(src.scene);
        const QList<codec::AssetId> refs = from ? from->references : QList<codec::AssetId>{};
        persist::remapReferences(part, [&](quint32 i) { return i < quint32(refs.size()) ? quint32(referenceIndex(*scene, refs[int(i)])) : i; });
    }

    // The slots first: a container without the slot table cannot take the property, as with
    // a plain add of the kind.
    if (ck && ck->slot && (!writableSlot(m_rt, k, ck->slot) || !writableSlot(m_rt, k, ck->slot + 1)))
        return fail(why::notAvailable());
    const bool geometry = owner == QLatin1String("GEOM"), subscene = owner == QLatin1String("SUBSCENE");
    if ((geometry || subscene) && merged::hasTree(k)) {
        // A merged geometry is replaced with its tree and directors.
        merged::dropTree(m_rt, *scene, k);
        m_rt.structureChanged(*scene);
        k.mut().referenceDeactivated = false;
    }
    ContainerData &d = k.mut();
    Element *c0 = &d.el;
    bool added = false;
    if (!ck) {
        if (!kid(c0, 0x030C)) {
            // The list's wrappers as the source has them.
            installObject(c0, &part, 0x030C, 0x030B);
            added = true;
        } else {
            Element *list = path(c0, {0x030C, 0x04E0, 0x04E1});
            Element *item = functionListItem(path(&part, {0x030C, 0x04E0, 0x04E1}), name);
            if (!list || !item)
                return fail(why::atLocation(QStringLiteral("FUNCTION")));
            if (Element *cur = functionListItem(list, name)) {
                *cur = *item;
            } else {
                list->appendChild(*item);
                added = true;
            }
        }
    } else if (ck->object) {
        if (geometry) {
            // One geometry slot: a subscene in it is removed (T§5.1).
            clearSlot(c0, 23, false);
            setU8(tableValue(c0, 24), 0);
            dropObject(m_rt, k, QStringLiteral("SUBSCENE"));
        }
        if (ck->object == 0x0304 || ck->object == 0x0306) {
            // A container is a mask source or a mask target (RK§1): the other kind goes.
            const bool source = ck->object == 0x0304;
            removeChildren(c0, source ? 0x0306 : 0x0304);
            setFlag(c0, source ? 0x0307 : 0x0305, false);
            for (auto it = d.side.begin(); it != d.side.end();)
                it = it.key().startsWith(QLatin1String("MASK_")) ? d.side.erase(it) : std::next(it);
        }
        if (ck->flag && !kid(c0, ck->flag))
            c0->appendChild(Element::leaf(ck->flag, QByteArray(1, '\0')));
        installObject(c0, &part, ck->object, ck->anchor);
        if (ck->flag)
            setFlag(c0, ck->flag, getU8(kid(&part, ck->flag), 1));
        if (ck->object == 0x0700) {
            removeChildren(c0, model::ScriptInstanceId);
            if (const Element *instance = part.child(model::ScriptInstanceId))
                c0->appendChild(*instance);
        }
    } else {
        if (subscene && model::hasGeometry(c0)) {
            // One geometry slot: the geometry is removed (SU-01).
            removeChildren(c0, 0x030D);
            setFlag(c0, 0x030E, false);
            dropChannels(m_rt, k, QStringLiteral("GEOM"));
            dropObject(m_rt, k, QStringLiteral("GEOM"));
            dropObject(m_rt, k, QStringLiteral("GEOM_PLUGIN"));
        }
        // The value (a subscene placeholder has none) and the flag.
        if (const Element *value = tableValue(&part, ck->slot))
            *tableValue(c0, ck->slot) = *value;
        else
            removeChildren(tableEntry(c0, ck->slot), 0x0410);
        setU8(tableValue(c0, ck->slot + 1), getU8(tableValue(&part, ck->slot + 1), 1));
    }

    // New handles for the copied objects, none for the channels left behind, and the values
    // kept beside the element.
    dropChannels(m_rt, k, owner);
    for (auto it = d.objects.begin(); it != d.objects.end();) {
        const QString &slot = it.key();
        const bool image = owner == QLatin1String("TEXTURE") && slot == QLatin1String("IMAGE"); // shared by the image's users: not released
        if (slot == owner || slot.startsWith(owner + u'*') || (geometry && slot == QLatin1String("GEOM_PLUGIN")) || image) {
            if (!image)
                m_rt.release(it.value());
            it = d.objects.erase(it);
        } else {
            ++it;
        }
    }
    model::allocateObjects(m_rt, k.scene, d);
    m_rt.registerObjects(k);
    for (auto it = d.side.begin(); it != d.side.end();)
        it = it.key().startsWith(owner + u'*') ? d.side.erase(it) : std::next(it);
    for (auto it = src.get().side.cbegin(); it != src.get().side.cend(); ++it)
        if (it.key().startsWith(owner + u'*'))
            d.side.insert(it.key(), it.value());

    // As after a plain add of the kind.
    if (owner == QLatin1String("SCRIPT")) {
        m_in.scripts().host().destroyHolder(k.handle);
        m_in.scripts().holder(&k, *scene);
    }
    m_rt.containerChanged(k);
    if (added)
        controlPluginAdded(k, name);
    if (subscene && model::subsceneRef(c0) >= 0) {
        if (src.scene != k.scene) {
            // The subscene's template is loaded for this scene.
            const Handle kh = k.handle;
            const codec::AssetId id = scene->references.value(model::subsceneRef(c0));
            return withAssets({id}, [kh, id](Commands &cmd) -> Reply { return cmd.assignSubscene(kh, id); });
        }
        m_rt.structureChanged(*scene);
    }
    return ok();
}

// A V4 renderer shader plugin (kind RENDERER_SHADER, SKA§34.4; particles.md §5.3 [V]). On the container:
// `#c*RENDERER_SHADER_PLUGIN SET BUILT_IN*RENDERER_SHADER*<Name>` puts a new material definition of class
// RenderSystemMaterialPlugin holding a fresh instance (default parameters) into the V4 material slot 1 (a
// second SET replaces it, also a Phong / PBR definition) with the slot flag 2 set; `SET ""` is an invalid
// parameter; GET answers `BUILT_IN*RENDERER_SHADER*<Name>` (empty without one); the parameters are not
// addressed here (invalid command): they belong to the material, `#m*RENDERER_SHADER_PLUGIN*<param>`
// (rendererShaderOfMaterial).
Reply Commands::rendererShaderPlugin(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first + 1);
    const QString &v = c.verb;
    Element *rd = const_cast<Element *>(&k.get().el);
    if (!steps.isEmpty())
        return fail(why::invalidCommand(v));
    if (v == QLatin1String("GET")) {
        const Element *inst = model::rendererShaderPlugin(rd);
        return ok(inst ? QStringLiteral("BUILT_IN*RENDERER_SHADER*") + getString(kid(inst, 0x0623)) : QString());
    }
    if (v != QLatin1String("SET"))
        return fail(why::invalidCommand(v));
    const QString id = c.args.value(0);
    const QString prefix = QStringLiteral("BUILT_IN*RENDERER_SHADER*");
    const PluginClass *cls = id.startsWith(prefix) ? catalog().plugin(QStringLiteral("RENDERER_SHADER"), id.mid(prefix.size())) : nullptr;
    if (!cls || cls->parameterError)
        return fail(why::invalidParameter());
    Element *dst = writableSlot(m_rt, k, 1);
    if (!dst)
        return fail(why::notAvailable());
    // The stored block: the descriptor's parameters in order, no hidden entries (particles.md §5.3 [V]).
    dropChannels(m_rt, k, QStringLiteral("RENDERER_SHADER_PLUGIN"));
    dropChannels(m_rt, k, QStringLiteral("MATERIAL_DEFINITION"));
    *dst = model::rendererShaderSlotValue(cls->name, paramBlock(cls->params, nullptr, false));
    setU8(writableSlot(m_rt, k, 2), 1);
    ContainerData &d = k.mut();
    for (auto it = d.side.begin(); it != d.side.end();)
        it = it.key().startsWith(QLatin1String("MATERIAL_DEFINITION*")) ? d.side.erase(it) : std::next(it);
    renewObject(m_rt, k, QStringLiteral("MATERIAL_DEFINITION"), Obj::MaterialDefinition);
    m_rt.containerChanged(k);
    return ok();
}

// `#m*RENDERER_SHADER_PLUGIN…` / `#c*MATERIAL_DEFINITION*RENDERER_SHADER_PLUGIN…` (particles.md §5.3 [V]):
// GET → the class id; `*<param> SET|GET|INVOKE`, `*DATA GET[_WITH_ESCAPED_CHARS]` as for the other plugin
// kinds; `*ACTIVE` the material slot's flag (OBC). `first` indexes the step after RENDERER_SHADER_PLUGIN.
Reply Commands::rendererShaderOfMaterial(Container &k, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString &v = c.verb;
    Element *rd = const_cast<Element *>(&k.get().el);
    const Element *inst = model::rendererShaderPlugin(rd);
    if (!inst)
        return fail(why::atLocation(QStringLiteral("RENDERER_SHADER_PLUGIN")));
    if (steps.isEmpty() && v == QLatin1String("GET"))
        return ok(QStringLiteral("BUILT_IN*RENDERER_SHADER*") + getString(kid(inst, 0x0623)));
    if (steps.size() == 1 && steps.first() == QLatin1String("ACTIVE") && (v == QLatin1String("GET") || v == QLatin1String("SET"))) {
        if (v == QLatin1String("GET"))
            return ok(QString::number(getU8(tableValue(rd, 2), 1) != 0 ? 1 : 0));
        const QString t = c.raw.trimmed();
        const auto f = fmt::number(t);
        const bool on = t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || t.compare(QLatin1String("on"), Qt::CaseInsensitive) == 0 || (f && *f != 0);
        setU8(writableSlot(m_rt, k, 2), on);
        m_rt.containerChanged(k);
        return ok();
    }
    return plugin(k, QStringLiteral("RENDERER_SHADER_PLUGIN"), c, first);
}

Reply Commands::propertySlot(Container &k, const QString &kind, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first + 1);
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *rd = const_cast<Element *>(&k.get().el);
    const QString C = loc(k.handle);
    auto changed = [&] { m_rt.containerChanged(k); };

    // P-03: a property icon dragged from another container, `#dst*<KIND> SET
    // #src*<KIND>`, copies the property with its parameters (scene-tree
    // commands §5.1). An unknown source is answered by the kind's own SET below.
    if (set && c.args.size() == 1 && c.args.value(0).startsWith(u'#')) {
        const QString path = (QStringList{kind} + steps).join(u'*');
        if (c.args.value(0).section(u'*', 1) == path && isCopyableProperty(path)) {
            if (Container *src = containerOf(c.args.value(0).section(u'*', 0, 0)))
                return copyProperty(k, path, *src);
            if (kind == QLatin1String("MATERIAL") || kind == QLatin1String("FUNCTION"))
                return fail(why::invalidParameter());
        }
    }

    // Function plugins: FUNCTION*<Name>…
    if (kind == QLatin1String("FUNCTION")) {
        if (steps.isEmpty()) {
            if (set) {
                const QString id = c.args.value(0);
                if (!id.startsWith(QLatin1String("BUILT_IN*FUNCTION*")))
                    return ok();
                if (!catalog().plugin(QStringLiteral("FUNCTION"), id.mid(18)))
                    return fail(QStringLiteral("FUNCTION   not found!")); // a class the engine does not have (HopsManager, PC4C§7 [V])
                // V:04: no SCENE_PLUGIN_EDITOR broadcast for a container plugin (B-17 is
                // listed in QUESTIONS.md, implementation side).
                if (addFunction(m_rt, catalog(), k, QStringLiteral("FUNCTION"), id.mid(18))) {
                    changed();
                    controlPluginAdded(k, id.mid(18));
                    const Handle kh = k.handle;
                    if (Container *again = m_rt.container(kh))
                        functionAdded(*again, id.mid(18));
                }
                return ok();
            }
            if (get) {
                // "FUNCTION*<a> FUNCTION*<b>", in list order (PCT§1 [V]: no container handle).
                QStringList names;
                for (const QString &f : model::functionNames(rd))
                    names << QStringLiteral("FUNCTION*") + f;
                return ok(names.join(u' '));
            }
            return fail(why::invalidCommand(v));
        }
        const QString name = steps.first();
        if (!model::functionItem(rd, name))
            return fail(why::atLocation(QStringLiteral("FUNCTION")));
        if (steps.size() == 1 && v == QLatin1String("DELETE")) {
            Element *list = path(&k.mut().el, {0x030C, 0x04E0, 0x04E1});
            for (int i = 0; list && i < int(list->children.size()); ++i)
                if (list->children[size_t(i)].id == 0x0001 && getString(path(&list->children[size_t(i)], {0x04E1, 0x0623})) == name) {
                    list->removeChild(i);
                    break;
                }
            if (list && list->children.empty())
                removeChildren(&k.mut().el, 0x030C);
            dropChannels(m_rt, k, QStringLiteral("FUNCTION*") + name);
            dropObject(m_rt, k, QStringLiteral("FUNCTION*") + name);
            changed();
            return ok();
        }
        return plugin(k, QStringLiteral("FUNCTION*") + name, c, first + 2);
    }

    // `<KIND>*ACTIVE` flags (P-15).
    struct FlagOf {
        const char *kind;
        quint16 flag;
        int slot;
    };
    static const FlagOf flags[] = {{"GEOM", 0x030E, 0},  {"TEXTURE", 0x0323, 0}, {"ALPHA", 0x0303, 0}, {"KEY", 0x0312, 0},
                                   {"EXPERT", 0x0309, 0}, {"MATERIAL_DEFINITION", 0, 2}, {"LIGHT", 0, 4}, {"GLOBAL_ILLUM_SETTINGS", 0, 7},
                                   {"SCRIPT", 0x0701, 0}};
    if (steps.size() == 1 && steps.first() == QLatin1String("ACTIVE")) {
        for (const FlagOf &f : flags) {
            if (kind != QLatin1String(f.kind))
                continue;
            Element *fe = f.flag ? kid(rd, f.flag) : tableValue(rd, quint32(f.slot));
            const bool inverted = kind == QLatin1String("ALPHA"); // V:04: ALPHA*ACTIVE reads inverted
            if (get) {
                const bool on = getU8(fe, 1) != 0;
                return ok((inverted ? !on : on) ? QStringLiteral("1") : QStringLiteral("0"));
            }
            if (set) {
                Element *w = f.flag ? kid(&k.mut().el, f.flag) : tableValue(&k.mut().el, quint32(f.slot));
                if (inverted || kind == QLatin1String("KEY")) {
                    // BOOL read-back class (PB4F§0, §6): 1 / ON / TRUE → 1, anything else 0.
                    const QString a = c.args.value(0);
                    setU8(w, a == QLatin1String("1") || a.compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0
                                     || a.compare(QLatin1String("TRUE"), Qt::CaseInsensitive) == 0);
                } else {
                    QString r;
                    const auto n = parseFloat(c.args, &r);
                    if (!n)
                        return fail(r);
                    setU8(w, *n != 0);
                }
                changed();
                return ok();
            }
            return fail(why::invalidCommand(v));
        }
        if (kind == QLatin1String("MATERIAL"))
            return fail(why::invalidCommand(v));
    }

    if (kind == QLatin1String("GEOM")) {
        if (steps.isEmpty()) {
            if (set) {
                const QString id = c.args.value(0);
                if (c.args.isEmpty() || id.isEmpty())
                    return fail(why::arguments()); // PC2§4.3 [V]: the geometry stays
                // A merged geometry is replaced with its tree and directors.
                const bool replaces = id.startsWith(QLatin1String("BUILT_IN*GEOM*")) || id.startsWith(u'<') || id.startsWith(QLatin1String("GEOM*"));
                if (replaces && merged::hasTree(k)) {
                    if (id.startsWith(u'<') || id.startsWith(QLatin1String("GEOM*"))) {
                        if (!assetIdOf(id))
                            return fail(id.startsWith(u'<') ? why::invalidParameter() : QStringLiteral("parameter is invalid location "));
                    }
                    if (Scene *sc = m_rt.scene(k.scene)) {
                        merged::dropTree(m_rt, *sc, k);
                        m_rt.structureChanged(*sc);
                    }
                    k.mut().referenceDeactivated = false;
                }
                if (id.startsWith(QLatin1String("BUILT_IN*GEOM*"))) {
                    if (setGeometryPlugin(m_rt, catalog(), k, id.mid(14)))
                        changed();
                    return ok();
                }
                if (id.startsWith(u'<') || id.startsWith(QLatin1String("GEOM*"))) {
                    // A geometry asset (R2i, AD§3.5): referenced, loaded with its closure.
                    const auto aid = assetIdOf(id);
                    if (!aid)
                        return fail(id.startsWith(u'<') ? why::invalidParameter() : QStringLiteral("parameter is invalid location "));
                    const Handle kh = k.handle;
                    const codec::AssetId target = *aid;
                    return withAssets({target}, [kh, target](Commands &cmd) -> Reply { return cmd.assignGeometry(kh, target); });
                }
                return ok();
            }
            if (v == QLatin1String("DELETE")) {
                if (merged::hasTree(k)) {
                    if (Scene *sc = m_rt.scene(k.scene)) {
                        merged::dropTree(m_rt, *sc, k);
                        m_rt.structureChanged(*sc);
                    }
                    k.mut().referenceDeactivated = false;
                }
                Element *c0 = &k.mut().el;
                removeChildren(c0, 0x030D);
                setFlag(c0, 0x030E, false);
                dropChannels(m_rt, k, QStringLiteral("GEOM"));
                dropObject(m_rt, k, QStringLiteral("GEOM"));
                dropObject(m_rt, k, QStringLiteral("GEOM_PLUGIN"));
                changed();
                return ok();
            }
            if (v == QLatin1String("GET_GROUP")) {
                // MS§2: GROUP = children and no geometry, UNGROUP = a merged geometry
                // (embedded or referenced), NONE = anything else.
                if (!model::hasGeometry(rd))
                    return ok(k.children.isEmpty() ? QStringLiteral("NONE") : QStringLiteral("GROUP"));
                if (merged::hasTree(k) || (model::geometryKind(rd) == 0 && kid(model::geometryObject(rd), 0x07C0)))
                    return ok(QStringLiteral("UNGROUP"));
                if (const codec::AssetId id = geometryReference(m_rt, k); !id.isNull())
                    if (const auto info = geometryInfo(m_rt, id); info && info->tree)
                        return ok(QStringLiteral("UNGROUP"));
                return ok(QStringLiteral("NONE"));
            }
            // T-29, T-30 (MS§3, §4); GROUP / UNGROUP are listed with the same arguments [I: aliases].
            if (v == QLatin1String("MERGE") || v == QLatin1String("GROUP"))
                return mergeContainer(k, c);
            if (v == QLatin1String("SPLIT") || v == QLatin1String("UNGROUP"))
                return splitContainer(k, c);
            // MS§7.1: the container has no save command (the pool form saves the object).
            if (v == QLatin1String("SAVE_AS") || v == QLatin1String("SAVE_TO_DATABASE"))
                return fail(why::atLocation(QStringLiteral("<FUNC>")));
            if (get)
                return model::hasGeometry(rd) ? ok(QStringLiteral("GEOM*") + loc(k.get().objects.value(QStringLiteral("GEOM")))) : ok();
            if (v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
                return animationOf(k, QStringLiteral("GEOM"), c, first + 1);
            return fail(why::invalidCommand(v));
        }
        if (!model::hasGeometry(rd))
            return fail(why::atLocation(QStringLiteral("GEOM")));
        if (steps.first() == QLatin1String("ANIMATION"))
            return animationOf(k, QStringLiteral("GEOM"), c, first + 1);
        return geometry(k, c, first + 1);
    }

    if (kind == QLatin1String("MATERIAL")) {
        if (steps.isEmpty()) {
            if (v == QLatin1String("CREATE")) {
                // P-10: the classic default material (parts_v3 `tex`, untouched).
                Element *c0 = &k.mut().el;
                installObject(c0, part(m_rt, "parts_v3", "tex"), 0x0314, 0x07B0);
                k.mut().side.remove(QStringLiteral("MATERIAL*@NAME"));
                renewObject(m_rt, k, QStringLiteral("MATERIAL"), Obj::Material);
                changed();
                return ok();
            }
            if (v == QLatin1String("DELETE")) {
                removeChildren(&k.mut().el, 0x0314);
                dropObject(m_rt, k, QStringLiteral("MATERIAL"));
                changed();
                return ok();
            }
            if (get)
                return model::has(rd, 0x0314) ? ok(QStringLiteral("MATERIAL*") + loc(k.get().objects.value(QStringLiteral("MATERIAL"))))
                                              : ok();
            if (set) {
                // P-11: a material asset by path ("MATERIAL SET /folder/name",
                // the scripts' most frequent command after EXTRUSION, A9). The
                // engine answers "" also for a path that does not exist (live
                // check); DEFAULT drops the classic material. Applying a pool
                // material is class D natively: accepted, logged, no effect.
                if (c.args.value(0) == QLatin1String("DEFAULT")) {
                    if (model::has(rd, 0x0314)) {
                        removeChildren(&k.mut().el, 0x0314);
                        dropObject(m_rt, k, QStringLiteral("MATERIAL"));
                        changed();
                    }
                    return ok();
                }
                const QString arg = fmt::engineString(c.args.value(0));
                if (arg.startsWith(u'<') || arg.startsWith(QLatin1String("MATERIAL*"))) {
                    // P-11: an embedded copy of the material asset (S§9.1, AD§4).
                    const auto aid = assetIdOf(arg);
                    if (!aid)
                        return arg.startsWith(u'<') ? fail(why::invalidParameter()) : ok(); // a missing path answers ""
                    const Handle kh = k.handle;
                    const codec::AssetId target = *aid;
                    return withAssets({target}, [kh, target](Commands &cmd) -> Reply { return cmd.assignMaterialAsset(kh, target, false); });
                }
                qCDebug(lcNative).noquote() << "MATERIAL SET" << c.args.value(0) << ": not a material asset (P-11)";
                return ok();
            }
            return fail(why::invalidCommand(v));
        }
        if (!model::has(rd, 0x0314))
            return fail(why::atLocation(QStringLiteral("MATERIAL")));
        const QString prop = steps.join(u'*');
        if (get && (prop == QLatin1String("NAME") || prop == QLatin1String("UUID") || prop == QLatin1String("LOCATION_PATH"))) {
            // MA-1: an embedded instance, named after the asset it was copied from.
            const QString h = loc(k.get().objects.value(QStringLiteral("MATERIAL")));
            if (prop == QLatin1String("UUID"))
                return ok(fmt::nullUuid());
            if (prop == QLatin1String("LOCATION_PATH"))
                return ok(QStringLiteral("MATERIAL*") + h);
            return ok(k.get().side.value(QStringLiteral("MATERIAL*@NAME"), h));
        }
        bool ch = false;
        Element *m = get ? path(rd, {0x0314, 0x0600}) : path(&k.mut().el, {0x0314, 0x0600});
        Reply r = classicMaterialProps(m, prop, c, &ch);
        if (!r.error && (ch || (set && prop == QLatin1String("ALPHA"))))
            changed();
        if (ch && !r.error) {
            const QString h = loc(k.get().objects.value(QStringLiteral("MATERIAL")));
            command(QStringLiteral("ICON_CHANGED %1 MATERIAL*%1 %2*MATERIAL").arg(h, C));
        }
        return r;
    }

    if (kind == QLatin1String("IMAGE")) {
        // P-13: `#c*IMAGE SET <uuid>` assigns the classic texture; a Live channel
        // (BUILT_IN*IMAGE*LIVE<n>) becomes the texture's media asset (LI§2.1).
        if (steps.isEmpty() && set) {
            if (const int live = codec::mediaPictureOfImageName(fmt::engineString(c.raw)))
                return assignLiveTexture(k, live, true);
            if (const QString a = fmt::engineString(c.raw);
                a == QLatin1String("BUILT_IN*IMAGE*DYNAMIC_TEXTURE") || a == QLatin1String("BUILT_IN*IMAGE*DYNAMIC_SCENE"))
                return assignDynamicTexture(k, a.endsWith(QLatin1String("SCENE"))); // DT§1
            return assignClassicTexture(k, c);
        }
        if (steps.isEmpty() && get)
            return fail(why::invalidCommand(v));
        return fail(why::invalidCommand(v));
    }
    if (kind == QLatin1String("TEXTURE")) {
        if (steps.isEmpty() && v == QLatin1String("DELETE")) {
            Element *c0 = &k.mut().el;
            removeChildren(c0, 0x0322);
            setFlag(c0, 0x0323, false);
            dropObject(m_rt, k, QStringLiteral("TEXTURE"));
            dropObject(m_rt, k, QStringLiteral("IMAGE"));
            changed();
            return ok();
        }
        if (!model::has(rd, 0x0322))
            return fail(why::atLocation(QStringLiteral("TEXTURE")));
        return classicTexture(k, c, first + 1);
    }

    if (kind == QLatin1String("MATERIAL_DEFINITION"))
        return materialDefinition(k, c, first + 1);
    if (kind == QLatin1String("LIGHT"))
        return v4Light(k, c, first + 1);
    if (kind == QLatin1String("SUBSCENE"))
        return subscene(k, c, first + 1, m_async);
    if (kind == QLatin1String("SCRIPT")) {
        if (steps.isEmpty() && set) {
            if (c.args.value(0) != QLatin1String("SCRIPT*SCRIPT"))
                return fail(why::invalidParameter());
            Element *c0 = &k.mut().el;
            const Element *tpl = part(m_rt, "parts_v4", "script_kid");
            if (!model::hasScript(c0) && tpl) {
                installObject(c0, tpl, 0x0700, 0x0701);
                setString(path(c0, {0x0700, 0x0700, 0x0704, 0x0704, 0x0702}), QString());
            }
            setFlag(c0, 0x0701, true);
            renewObject(m_rt, k, QStringLiteral("SCRIPT"), Obj::Script);
            // The holder exists from now on (COMPILE_ALL runs in holder creation order, VR§3.2).
            m_in.scripts().host().destroyHolder(k.handle);
            m_in.scripts().holder(&k, *m_rt.scene(k.scene));
            changed(); // no broadcast: SOURCE_CODE SET sends SCRIPT SET (V:07, V:08)
            return ok();
        }
        if (steps.isEmpty() && v == QLatin1String("DELETE")) {
            Element *c0 = &k.mut().el;
            removeChildren(c0, 0x0700);
            removeChildren(c0, model::ScriptInstanceId);
            setFlag(c0, 0x0701, false);
            dropObject(m_rt, k, QStringLiteral("SCRIPT"));
            m_in.scripts().host().destroyHolder(k.handle); // VS-SC36: no callbacks
            changed();
            return ok();
        }
        if (!model::hasScript(rd))
            return fail(why::atLocation(QStringLiteral("SCRIPT")));
        Scene *s = m_rt.scene(k.scene);
        return script(&k, *s, c, first + 1);
    }
    if (kind == QLatin1String("RENDERER_SHADER_PLUGIN"))
        return rendererShaderPlugin(k, c, first);
    if (kind == QLatin1String("SHADER")) {
        if (steps.isEmpty() && set) {
            const QString id = c.args.value(0);
            if (id.startsWith(QLatin1String("BUILT_IN*SHADER*")) && addFunction(m_rt, catalog(), k, QStringLiteral("SHADER"), id.mid(16)))
                changed();
            return ok();
        }
        if (steps.isEmpty() && v == QLatin1String("DELETE")) {
            const bool flag = kid(rd, 0x0336) != nullptr;
            removeChildren(&k.mut().el, 0x0335);
            if (flag)
                setShaderActive(&k.mut().el, false); // 00 on a container without shader (PSH§2.6 [V])
            dropChannels(m_rt, k, QStringLiteral("SHADER"));
            dropObject(m_rt, k, QStringLiteral("SHADER"));
            changed();
            return ok();
        }
        // (`#c*SHADER*<Name>*ACTIVE` is the same flag.)
        const bool activeStep = (steps.size() == 1 && steps.first() == QLatin1String("ACTIVE"))
                             || (steps.size() == 2 && steps.last() == QLatin1String("ACTIVE") && model::has(rd, 0x0335)
                                 && steps.first() == getString(path(rd, {0x0335, 0x0A80, 0x0623})));
        if (activeStep && (get || set)) {
            // SHADER*ACTIVE is the container's field 0336 (PSH§2.5, §2.6 [V]): 1 after SHADER SET, 0 on
            // a container without shader; only 1 / ON / TRUE switch it on (`SET 2` reads back 0). A
            // file without the field: an existing shader is on.
            const bool has = model::has(rd, 0x0335);
            if (get)
                return ok(QString::number(getU8(kid(rd, 0x0336), has ? 1 : 0) != 0 ? 1 : 0));
            const QString t = c.raw.trimmed();
            const auto f = fmt::number(t);
            const bool on = t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || t.compare(QLatin1String("on"), Qt::CaseInsensitive) == 0
                         || (f && *f == 1.0 && t.indexOf(u'.') < 0);
            setShaderActive(&k.mut().el, on);
            changed();
            return ok();
        }
        if (steps.isEmpty() && get && !model::has(rd, 0x0335))
            return ok(); // empty without a shader (PSH§2.5 [V])
        if (!model::has(rd, 0x0335))
            return fail(why::atLocation(QStringLiteral("SHADER")));
        // `#c*SHADER*<Name>*<param>` and `#c*SHADER*<param>` both reach the instance.
        const QString name = getString(path(rd, {0x0335, 0x0A80, 0x0623}));
        if (steps.isEmpty() && get)
            return ok(loc(k.handle) + QStringLiteral("*SHADER*") + name); // PSH§2.5, PB4G§0 [V]
        const int skip = steps.value(0) == name ? 1 : 0;
        return plugin(k, QStringLiteral("SHADER"), c, first + 1 + skip);
    }

    // Mask Source / Mask Target (render/masks.md RK§2, §4): flag 0305 + object
    // 0304 › 0261, flag 0307 + object 0306 › 0262; a container has one of the two.
    if (kind == QLatin1String("MASK_SOURCE") || kind == QLatin1String("MASK_TARGET")) {
        const bool source = kind == QLatin1String("MASK_SOURCE");
        const quint16 flag = source ? 0x0305 : 0x0307, object = source ? 0x0304 : 0x0306, inner = source ? 0x0261 : 0x0262;
        const bool present = model::has(rd, object);
        // BOOL class (RK§2, PB4F§0): 1, ON, TRUE → 1; anything else → 0; never an error.
        auto boolArg = [&] {
            const QString a = c.args.value(0);
            return a == QLatin1String("1") || a.compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0
                   || a.compare(QLatin1String("TRUE"), Qt::CaseInsensitive) == 0;
        };
        if (steps.isEmpty()) {
            if (set) {
                // The add form: the location decides, the argument is ignored (RK§2 [V]: `SET
                // MASK_SOURCE*NOPE`, `SET abc`, `SET` and even the other kind's id add this kind).
                // Adding again keeps the built-in and its values (RK§2 [V] 2026-12-16: LAYER
                // `2 5` and INHERITED 0 survive both `SET <id>` and a bare `SET`).
                if (present)
                    return ok();
                Element *c0 = &k.mut().el;
                // The other kind goes (RK§1, obc_r2m_m10); a fresh object with the defaults.
                removeChildren(c0, source ? 0x0306 : 0x0304);
                setFlag(c0, source ? 0x0307 : 0x0305, false);
                Element holder;
                Element &obj = holder.appendChild(Element(object));
                Element &in = obj.appendChild(Element(inner));
                in.appendChild(Element::leaf(0x0260, u32Bytes(1)));
                in.appendChild(Element::leaf(0x0263, u32Bytes(1)));
                in.appendChild(Element::leaf(0x0264, u32Bytes(0)));
                removeChildren(c0, object);
                installObject(c0, &holder, object, flag);
                setFlag(c0, flag, true);
                ContainerData &d = k.mut();
                for (auto it = d.side.begin(); it != d.side.end();)
                    it = it.key().startsWith(QLatin1String("MASK_")) ? d.side.erase(it) : std::next(it);
                changed();
                return ok();
            }
            if (v == QLatin1String("DELETE")) {
                Element *c0 = &k.mut().el;
                removeChildren(c0, object);
                setFlag(c0, flag, false);
                changed();
                return ok();
            }
            if (get)
                return present ? ok(C + u'*' + kind) : ok();
            return fail(why::invalidCommand(v));
        }
        const QString prop = steps.join(u'*');
        auto field = [&](bool write, quint16 id) {
            return write ? path(&k.mut().el, {object, inner, id}) : path(rd, {object, inner, id});
        };
        if (prop == QLatin1String("ACTIVE")) {
            if (get)
                return ok(present && getU8(kid(rd, flag), 0) != 0 ? QStringLiteral("1") : QStringLiteral("0"));
            if (set) {
                if (!present)
                    return ok(); // an empty reply, nothing is created (RK§2 [V])
                setFlag(&k.mut().el, flag, boolArg());
                changed();
                return ok();
            }
            return fail(why::invalidCommand(v));
        }
        if (prop == QLatin1String("OBJECT_TYPE") && get)
            return present ? ok(kind) : fail(why::atLocation(kind));
        const bool layer = prop == QLatin1String("LAYER");
        const bool inherited = source && prop == QLatin1String("INHERITED");
        const bool force = source && prop == QLatin1String("FORCE_VISIBLE");
        if (!layer && !inherited && !force)
            return fail(why::invalidCommand(v)); // TARGET*INHERITED, *INVERT … do not exist (RK§2)
        if (!present)
            return fail(why::atLocation(kind));
        const quint16 id = layer ? 0x0260 : inherited ? 0x0263 : 0x0264;
        if (get) {
            const quint32 bits = getU32(field(false, id), layer ? 1 : inherited ? 1 : 0);
            return ok(layer ? formatLayerSet(bits) : QString::number(bits != 0 ? 1 : 0));
        }
        if (set) {
            quint32 value = 0;
            if (layer) {
                value = parseLayerSet(c.args);
            } else {
                value = boolArg() ? 1 : 0; // INHERITED, FORCE_VISIBLE: 2, 3, -1, abc read back 0 (RK§2)
            }
            setU32(field(true, id), value);
            changed();
            return ok();
        }
        return fail(why::invalidCommand(v));
    }

    // B4f global built-ins (specs/plugins/b4f.md).
    if (isGlobalBuiltIn(kind))
        return globalBuiltIn(k, kind, c, first);

    // R2h built-ins (render/v4/r2h.md R4H§4.2, §8–10).
    if (kind == QLatin1String("SHADOW_CASTER") || kind == QLatin1String("SHADOW_RECEIVER") || kind == QLatin1String("LIGHT_LAYER_PLUGIN")
        || kind == QLatin1String("MASKING_PLUGIN") || kind == QLatin1String("TEXTURE_SLOT_PLUGIN"))
        return v4BuiltIn(k, kind, c, first);

    // Built-ins with an object element: ALPHA, KEY, EXPERT; slot objects GI.
    struct BuiltIn {
        const char *kind;
        quint16 object, flag;
        const char *parts, *container;
        int slot;
    };
    static const BuiltIn builtins[] = {
        {"ALPHA", 0x0302, 0x0303, "parts_v3", "ctext", 0},
        {"KEY", 0x0311, 0x0312, "parts_v4", "builtins", 0},
        {"EXPERT", 0x0308, 0x0309, "parts_v3", "ctext", 0},
        {"GLOBAL_ILLUM_SETTINGS", 0, 0, "parts_v4", "builtins", 6},
        // The extrusion of a geometry (VS-Q5: the users' most frequent script
        // command, "#c*EXTRUSION*PATH*DEPTH SET"): 030B flag + 030A object.
        {"EXTRUSION", 0x030A, 0x030B, "parts_ext", "obc_vsi_ext", 0},
    };
    for (const BuiltIn &b : builtins) {
        if (kind != QLatin1String(b.kind))
            continue;
        const bool present = b.object ? model::has(rd, b.object) : model::hasGiSettings(rd);
        if (steps.isEmpty()) {
            const bool add = (set && c.args.value(0) == QStringLiteral("%1*%1").arg(kind))
                             || (v == QLatin1String("CREATE") && kind == QLatin1String("GLOBAL_ILLUM_SETTINGS"));
            if (add) {
                Element *c0 = &k.mut().el;
                const Element *tpl = part(m_rt, b.parts, b.container);
                if (b.object) {
                    installObject(c0, tpl, b.object, b.flag);
                    setFlag(c0, b.flag, true);
                    if (b.object == 0x0302) {
                        setF32(path(c0, {0x0302, 0x0220, 0x0226}), 1.0f);
                        removeChildren(path(c0, {0x0302, 0x0220}), 0x0223);
                        dropChannels(m_rt, k, QStringLiteral("ALPHA"));
                    }
                } else {
                    installSlot(c0, tpl, quint32(b.slot));
                    installSlot(c0, tpl, quint32(b.slot + 1));
                }
                if (b.object != 0x030A)
                    renewObject(m_rt, k, kind, b.object == 0x0302 ? Obj::Alpha : b.object == 0x0311 ? Obj::Key : b.object == 0x0308 ? Obj::Expert : Obj::GlobalIllum);
                ContainerData &d = k.mut();
                for (auto it = d.side.begin(); it != d.side.end();)
                    it = it.key().startsWith(kind + u'*') ? d.side.erase(it) : std::next(it);
                changed();
                return ok();
            }
            if (set)
                return fail(why::invalidParameter());
            if (v == QLatin1String("DELETE")) {
                Element *c0 = &k.mut().el;
                if (b.object) {
                    removeChildren(c0, b.object);
                    setFlag(c0, b.flag, false);
                } else {
                    clearSlot(c0, quint32(b.slot), true);
                    clearSlot(c0, quint32(b.slot + 1), false);
                }
                if (b.object == 0x0302)
                    dropChannels(m_rt, k, QStringLiteral("ALPHA"));
                dropObject(m_rt, k, kind);
                changed();
                return ok();
            }
            if (v == QLatin1String("CREATE_ANIMATION_CHANNEL") && present && b.object == 0x0302)
                return animationOf(k, QStringLiteral("ALPHA"), c, first + 1);
            if (get && !present && b.object == 0x030A)
                return ok(); // EXTRUSION answers an empty GET (live check, VS-Q5)
            if (get)
                return present ? ok(C + u'*' + kind) : fail(why::atLocation(kind));
            return fail(why::invalidCommand(v));
        }
        if (!present)
            return fail(why::atLocation(kind));
        return builtIn(k, kind, c, first + 1);
    }

    // Other built-ins of GET_MOCKED_PLUGINS (P-07): not available in I1.
    if (steps.isEmpty() && (set || v == QLatin1String("CREATE")))
        return fail(why::notAvailable());
    return fail(why::invalidCommand(v));
}

// A template field plugin was added (specs/plugins/control.md PCT§1, §2.4, §3.1): a class with a
// `field_id` (ControlText, ControlParameter, …). Without a ControlObject on the container or an
// ancestor one is added to the parent (a top-level container: to the container itself); the new
// field gets the default id (the largest purely numeric id of that ControlObject's fields + 1,
// 1 without one) and the container name as description; a ControlText of a classic (V3) scene
// formatted input (richtext 1, escape_richtext 0); a ControlDPObject its DataStructure (PC4C§3).
void Commands::controlPluginAdded(Container &k, const QString &name)
{
    static const QString co = QStringLiteral("ControlObject");
    const PluginClass *cls = catalog().plugin(QStringLiteral("FUNCTION"), name);
    if (name == co || !cls || std::none_of(cls->params.cbegin(), cls->params.cend(), [](const ParamDescriptor &d) { return d.name == QLatin1String("field_id"); }))
        return;
    Container *owner = nullptr;
    for (Container *c = &k; c && !owner; c = c->parent)
        if (model::functionItem(const_cast<Element *>(&c->get().el), co))
            owner = c;
    if (!owner) {
        owner = k.parent ? k.parent : &k;
        if (!addFunction(m_rt, catalog(), *owner, QStringLiteral("FUNCTION"), co))
            return;
        m_rt.containerChanged(*owner);
    }
    auto run = [this](const QString &command) {
        ParsedCommand c = ParsedCommand::parse(command);
        return dispatch(c);
    };
    // The ids registered with `owner`: its own fields and those of the subtree down to a nested
    // ControlObject (which keeps its subtree), plus the manual `entries` lines.
    qint64 largest = 0;
    auto consider = [&](const QString &id) {
        bool numeric = !id.isEmpty();
        for (QChar ch : id)
            numeric = numeric && ch.isDigit();
        if (numeric)
            largest = std::max(largest, id.toLongLong());
    };
    std::function<void(Container &, bool)> visit = [&](Container &c, bool top) {
        if (!top && model::functionItem(const_cast<Element *>(&c.get().el), co))
            return;
        for (const QString &f : model::functionNames(&c.get().el))
            if (&c != &k || f != name) {
                const Reply r = run(QStringLiteral("%1*FUNCTION*%2*field_id GET").arg(loc(c.handle), f));
                if (!r.error)
                    consider(r.payload.trimmed());
            }
        for (Container *child : std::as_const(c.children))
            visit(*child, false);
    };
    visit(*owner, true);
    const Reply entries = run(loc(owner->handle) + QStringLiteral("*FUNCTION*ControlObject*entries GET"));
    for (const QString &line : entries.payload.split(u'\n')) {
        const QString l = line.trimmed();
        if (!l.isEmpty() && !l.startsWith(u'#'))
            consider(l.section(u':', 0, 0));
    }
    const QString f = loc(k.handle) + QStringLiteral("*FUNCTION*") + name;
    run(f + QStringLiteral("*field_id SET ") + QString::number(largest + 1));
    run(f + QStringLiteral("*description SET ") + run(loc(k.handle) + QStringLiteral("*NAME GET")).payload);
    if (name == QLatin1String("ControlText"))
        if (Scene *s = m_rt.scene(k.scene); s && !s->v4) {
            run(f + QStringLiteral("*richtext SET 1"));
            run(f + QStringLiteral("*escape_richtext SET 0"));
        }
    // ControlDPObject brings its DataStructure (after it in the list, FieldName "": PC4C§3 [V]).
    if (name == QLatin1String("ControlDPObject") && !model::functionItem(const_cast<Element *>(&k.get().el), QStringLiteral("DataStructure"))
        && addFunction(m_rt, catalog(), k, QStringLiteral("FUNCTION"), QStringLiteral("DataStructure")))
        m_rt.containerChanged(k);
}

} // namespace obc::native
