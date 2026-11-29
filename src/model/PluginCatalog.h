// Plugin catalogue parsed from the *_GET_BUILT_IN_GROUPS replies.
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc {

struct PluginInfo {
    enum class Kind {
        Geometry, ContainerFunction, SceneFunction, Shader, RendererShader, Image,
        BuiltIn,            // MAIN GET_MOCKED_PLUGINS entries with an empty kind (ALPHA, EXPERT, LIGHT, …)
        MaterialDefinition, // MATERIAL_DEFINITION*RenderSystemMaterial* (PBR, Phong, …)
    };
    Kind kind = Kind::Geometry;
    QString id;          // e.g. "BUILT_IN*GEOM*QUAD"
    QString category;    // e.g. "Default"
    QString displayName; // e.g. "Quad"
    QStringList renderEngines; // e.g. {"V4"}; empty = all
    // Engines in which OBC offers the entry beyond the original (EXTRUSION in V4, PB4A§1.4):
    // listed there with an "OBC extension" mark.
    QStringList extensionEngines;

    bool supports(const QString &renderEngine) const
    {
        return renderEngines.isEmpty() || renderEngine.isEmpty() || renderEngines.contains(renderEngine)
            || extensionEngines.contains(renderEngine);
    }
};

class PluginCatalog
{
public:
    // One command per plugin kind, as the original sends them at startup.
    static QString commandFor(PluginInfo::Kind kind);
    static QList<PluginInfo::Kind> allKinds();

    // Parses `{ <id> {<category>} {<display name>} {<versions>} }...`
    // (image groups have no display-name field).
    static QList<PluginInfo> parseGroups(PluginInfo::Kind kind, const QString &payload);
    // Parses `MAIN GET_MOCKED_PLUGINS`: id -> display name.
    static QHash<QString, QString> parseMockedNames(const QString &payload);
    // Built-in container properties ("Global" category) and Viz Engine
    // material definitions from `MAIN GET_MOCKED_PLUGINS`
    // (`{id "display" "kind" {versions} visible}`); only visible entries that
    // can be added to a container.
    static QList<PluginInfo> parseMockedProperties(const QString &payload);
    // Kinds that a drop onto a container can add (scene-tree-commands.md §5.1).
    static bool isContainerProperty(PluginInfo::Kind kind);
    // "CLASSIC_TEXT" -> "Classic Text", "2DLine" stays "2DLine".
    static QString prettifyId(const QString &id);

    void clear();
    void setPlugins(PluginInfo::Kind kind, const QList<PluginInfo> &plugins);
    void setDisplayNameOverrides(const QHash<QString, QString> &names);

    QList<PluginInfo> plugins() const; // geometry first, then functions, shaders, images
    QStringList categories() const;    // sorted, unique
    QList<PluginInfo> filtered(const QString &category, const QString &renderEngine, const QString &search) const;
    bool isEmpty() const;

private:
    QHash<int, QList<PluginInfo>> m_byKind;
    QHash<QString, QString> m_names;
};

} // namespace obc
