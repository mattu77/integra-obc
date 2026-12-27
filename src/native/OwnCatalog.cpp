#include "OwnCatalog.h"

#include "codec/LiveChannels.h"
#include "render/Plugin.h"

#include <QSet>

#include <algorithm>

namespace obc::native::own {

namespace {

enum Engines : unsigned { V3 = 1, V4 = 2, Both = V3 | V4 };

// --- The built-in classes of the native backend ---------------------------------------------
// Container properties and geometries that are part of the backend itself (CmdSlots.cpp,
// CmdGlobalBuiltins.cpp, CmdBuiltinsV4.cpp, CmdMaterial.cpp), not plugin modules. `group` is the
// third field of a GET_MOCKED_PLUGINS entry: empty for a container property, GEOM for a
// built-in geometry, MATERIAL_DEFINITION for a material class.
struct BuiltIn {
    const char *id;
    const char *display;
    const char *group;
    unsigned engines;
    bool visible; // offered in the plugin panel (false: present on every container, or added another way)
};

const BuiltIn kBuiltIns[] = {
    {"ALPHA", "Alpha", "", Both, true},
    {"BUILT_IN*GEOM*CLASSIC_TEXT", "Classic Text", "GEOM", V3, false},
    {"BUILT_IN*GEOM*QUAD", "Quad", "GEOM", V4, true},
    {"BUILT_IN*GEOM*RECT", "Rect", "GEOM", V4, true},
    {"BUILT_IN*GEOM*TEXT", "Text", "GEOM", V4, true},
    {"CLIPPER_TARGET", "Clipper", "", Both, true},
    {"EXPERT", "Expert", "", Both, true},
    {"EXTRUSION", "Extrusion", "", Both, true},
    {"GLOW", "Glow", "", V3, true},
    {"INSTANCING_PLUGIN", "Instancing", "", V4, true},
    {"INSTANCING_PRODUCER_PLUGIN", "InstancingProducer", "", V4, true},
    {"KEY", "Key", "", Both, true},
    {"LIGHT", "Light", "", V4, true},
    {"LIGHT_LAYER_PLUGIN", "LightLayer", "", V4, true},
    {"LOOK_AT", "LookAt", "", Both, true},
    {"MASKING_PLUGIN", "Masking", "", V4, true},
    {"MASK_SOURCE", "MaskSource", "", Both, true},
    {"MASK_TARGET", "MaskTarget", "", Both, true},
    {"MATERIAL", "Material", "", V3, true},
    {"MATERIAL_DEFINITION*RenderSystemMaterialInvisible", "InvisibleMaterial", "MATERIAL_DEFINITION", V4, true},
    {"MATERIAL_DEFINITION*RenderSystemMaterialPBR", "PBRMaterial", "MATERIAL_DEFINITION", V4, true},
    {"MATERIAL_DEFINITION*RenderSystemMaterialPhong", "PhongMaterial", "MATERIAL_DEFINITION", V4, true},
    {"PRIORITY", "ZSort", "", Both, true},
    {"PROJECTION_TARGET", "ProjectionTarget", "", V3, true},
    {"PROJECTOR", "ProjectionSource", "", V3, true},
    {"SCRIPT", "Script", "", Both, true},
    {"SHADOW_CASTER", "ShadowCaster", "", Both, true},
    {"SHADOW_RECEIVER", "ShadowReceiver", "", Both, true},
    {"SUBSCENE", "Subscene", "", Both, true},
    {"TEXTURE", "Texture", "", Both, false},
    {"TEXTURE_SLOT_PLUGIN", "TextureSlot", "", V4, true},
    {"TRANSFORMATION", "Transformation", "", Both, true},
    {"VIRTUAL_WINDOW", "VirtualWindow", "", Both, true},
    {"WINDOW_MASK", "WindowMask", "", Both, true},
};

// The folder of the built-in geometries in the geometry list.
const char *const kBuiltInGeometryFolder = "Default";

// The media-asset channels that can be a texture image (codec/LiveChannels.h): one class per
// channel, named BUILT_IN*IMAGE*<prefix><n>, grouped by kind.
struct ImageGroup {
    codec::MediaKind kind;
    const char *folder;
};
const ImageGroup kImageGroups[] = {
    {codec::MediaKind::Live, "Live Channels"},
    {codec::MediaKind::Clip, "Clip Channels"},
    {codec::MediaKind::Gfx, "GFX Channels"},
    {codec::MediaKind::Image, "Image Channels"},
};

QString engineTags(unsigned engines, const char *separator = " ")
{
    QStringList t;
    if (engines & V3)
        t << QStringLiteral("V3");
    if (engines & V4)
        t << QStringLiteral("V4");
    return t.join(QLatin1String(separator));
}

// A class without a descriptor: GUI_TYPE, TABS, PARAMETER and DISPLAY_NAME answer an error.
PluginClass plainClass(const QString &id)
{
    PluginClass c;
    c.id = id;
    const QStringList parts = id.split(u'*');
    c.kind = parts.value(1);
    c.name = parts.mid(2).join(u'*');
    c.guiTypeError = c.parameterError = c.displayNameError = true;
    return c;
}

// A class of a loaded module: the replies the plugin host formats from its descriptor.
PluginClass moduleClass(const pluginhost::ClassRecord &r)
{
    PluginClass c;
    c.id = r.catalogId();
    const QStringList parts = c.id.split(u'*');
    c.kind = parts.value(1);
    c.name = parts.mid(2).join(u'*');
    c.guiType = QStringLiteral("PLUGIN_GUI_TYPE_GENERATED"); // the host generates every page
    c.parameterReply = r.descriptorText();
    c.displayName = r.displayName;
    c.params = Catalog::parseDescriptors(c.parameterReply);
    c.creatable = true;
    return c;
}

// One GET_BUILT_IN_GROUPS entry of a module class: id, folder, display name, engines.
QString moduleGroupEntry(const pluginhost::ClassRecord &r)
{
    return QStringLiteral("{ %1 {%2} {%3} {%4}}").arg(r.catalogId(), r.folder, r.displayName, engineTags(r.enginesListed));
}

QString groupsCommand(uint32_t kind)
{
    switch (kind) {
    case OBC_KIND_GEOMETRY: return groupCommands().at(0);
    case OBC_KIND_CONTAINER_FUNCTION: return groupCommands().at(1);
    case OBC_KIND_SCENE_FUNCTION: return groupCommands().at(2);
    case OBC_KIND_SHADER: return groupCommands().at(3);
    case OBC_KIND_RENDERER_SHADER: return groupCommands().at(4); // ABI 1.22 (SKA§34.4)
    default: return {};
    }
}

} // namespace

QStringList groupCommands()
{
    return {QStringLiteral("GEOM GET_BUILT_IN_GROUPS NO_VIP_NAME INCLUDE_DISPLAY_NAME"),
            QStringLiteral("FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_CONTAINER NO_VIP_NAME INCLUDE_DISPLAY_NAME"),
            QStringLiteral("FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_SCENE NO_VIP_NAME INCLUDE_DISPLAY_NAME"),
            QStringLiteral("SHADER GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME"),
            QStringLiteral("RENDERER_SHADER_PLUGIN GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME"),
            QStringLiteral("IMAGE GET_BUILT_IN_GROUPS")};
}

CatalogData buildCatalog()
{
    CatalogData out;
    QHash<QString, QStringList> groups;
    for (const QString &command : groupCommands())
        groups.insert(command, {});

    // The built-in classes: the mocked list and, for geometries, a class and a group entry.
    QStringList mocked;
    for (const BuiltIn &b : kBuiltIns) {
        const QString id = QString::fromLatin1(b.id);
        mocked << QStringLiteral("{%1 \"%2\" \"%3\" { %4} %5}")
                      .arg(id, QString::fromLatin1(b.display), QString::fromLatin1(b.group), engineTags(b.engines))
                      .arg(b.visible ? 1 : 0);
        ++out.builtInClasses;
        if (QLatin1String(b.group) != QLatin1String("GEOM"))
            continue;
        out.classes.append(plainClass(id));
        groups[groupsCommand(OBC_KIND_GEOMETRY)] << QStringLiteral("{%1 {%2} {} {%3}}").arg(id, QLatin1String(kBuiltInGeometryFolder), engineTags(b.engines));
    }
    out.mocked = mocked.join(u' ');

    // The media-asset channel images.
    QString images;
    for (const ImageGroup &g : kImageGroups) {
        const codec::MediaKindInfo &info = codec::mediaKindInfo(g.kind);
        for (int n = 1; n <= info.count; ++n) {
            const QString id = QStringLiteral("BUILT_IN*IMAGE*%1%2").arg(QLatin1String(info.image)).arg(n);
            out.classes.append(plainClass(id));
            ++out.builtInClasses;
            images += QStringLiteral("{%1 {%2} {}}").arg(id, QLatin1String(g.folder));
        }
    }

    // The classes of the loaded plugin modules, by id.
    std::vector<const pluginhost::ClassRecord *> classes = render::pluginHost().classes();
    std::sort(classes.begin(), classes.end(), [](const pluginhost::ClassRecord *a, const pluginhost::ClassRecord *b) {
        const int c = a->catalogId().compare(b->catalogId(), Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a->kind < b->kind;
    });
    QSet<QString> seen;
    for (const pluginhost::ClassRecord *r : classes) {
        const QString command = groupsCommand(r->kind);
        if (command.isEmpty() || !r->alive())
            continue;
        groups[command] << moduleGroupEntry(*r);
        // A function registered for containers and for scenes is one class.
        if (seen.contains(r->catalogId()))
            continue;
        seen.insert(r->catalogId());
        out.classes.append(moduleClass(*r));
        ++out.moduleClasses;
    }

    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        out.groups.insert(it.key(), it.value().join(QStringLiteral("  ")));
    out.groups.insert(groupCommands().last(), images);
    return out;
}

} // namespace obc::native::own
