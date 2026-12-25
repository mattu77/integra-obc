#include "HelpIds.h"

#include <utility>

namespace obc::help {

namespace {

// Dock object name (MainWindow::makeDock) → anchor.
const std::pair<const char *, const char *> kDocks[] = {
    {"SceneTree", "editor-dock-scene-tree"},
    {"SceneEditor", "editor-dock-scene-editor"},
    {"Container", "editor-dock-container"},
    {"Camera", "editor-dock-camera"},
    {"Light", "editor-dock-light"},
    {"Media", "editor-dock-media"},
    {"Scene", "editor-dock-scene"},
    {"Plugins", "editor-dock-plugins"},
    {"AssetView", "editor-dock-asset-view"},
    {"Stage", "editor-dock-stage"},
    {"History", "editor-dock-history"},
    {"ScriptEditor", "editor-dock-script-editor"},
    {"SceneOverview", "editor-dock-scene-overview"},
    {"FontManagement", "editor-dock-font-management"},
    {"Preview", "editor-dock-preview"},
    {"RendererConsole", "editor-dock-renderer-console"},
    {"TransitionLogic", "editor-dock-transition-logic"},
};

// Property editor page (props::editorKindName) → anchor of docs/manual/editor-properties.md.
const std::pair<const char *, const char *> kPages[] = {
    {"Transformation", "editor-props-transformation"},
    {"Box Transformation", "editor-props-box-transformation"},
    {"Alpha", "editor-props-alpha-key"},
    {"Key", "editor-props-alpha-key"},
    {"Expert", "editor-props-expert"},
    {"Mask Source", "editor-props-masks"},
    {"Mask Target", "editor-props-masks"},
    {"Shadow Caster", "editor-props-shadows"},
    {"Shadow Receiver", "editor-props-shadows"},
    {"Light Layer", "editor-props-shadows"},
    {"Masking", "editor-props-shadows"},
    {"Texture Slot", "editor-props-texture-slot"},
    {"Glow", "editor-props-global"},
    {"Clipper", "editor-props-global"},
    {"Look-At", "editor-props-global"},
    {"Z-Sort Priority", "editor-props-global"},
    {"Window Mask", "editor-props-global"},
    {"Instancing", "editor-props-global"},
    {"Instancing Producer", "editor-props-global"},
    {"Projector Source", "editor-props-global"},
    {"Projector Target", "editor-props-global"},
    {"Virtual Window", "editor-props-global"},
    {"Extrusion", "editor-props-extrusion"},
    {"Material", "editor-props-material-legacy"},
    {"Phong Material", "editor-props-material-modern"},
    {"PBR Material", "editor-props-material-modern"},
    {"Invisible Material", "editor-props-material-modern"},
    {"Texture", "editor-props-texture"},
    {"Light", "editor-props-light"},
    {"Text", "editor-props-text"},
    {"Classic Text", "editor-props-text"},
    {"Script", "editor-scripts-parameters"},
};

// Configuration page (its label in ConfigDialog's list) → anchor of
// docs/manual/editor-configuration.md.
const std::pair<const char *, const char *> kConfigPages[] = {
    {"Communication", "editor-config-communication"},
    {"Database", "editor-config-database"},
    {"Local Settings", "editor-config-local"},
    {"Path Aliases", "editor-config-path-aliases"},
    {"Output Formats", "editor-config-output-formats"},
    {"Render Options", "editor-config-render-options"},
    {"Scene Default Values", "editor-config-scene-defaults"},
    {"User Interface", "editor-config-user-interface"},
    {"Video Input: Clip players", "editor-config-clip-players"},
    {"Video Input: Clip Input", "editor-config-clip-players"},
    {"Video Input: Live Input", "editor-config-live-input"},
    {"Video Output", "editor-config-video-output"},
};

} // namespace

QString configPageAnchor(const QString &pageLabel)
{
    for (const auto &[name, anchor] : kConfigPages)
        if (pageLabel == QLatin1String(name))
            return QString::fromLatin1(anchor);
    return {};
}

QStringList configPageNames()
{
    QStringList out;
    for (const auto &p : kConfigPages)
        out << QString::fromLatin1(p.first);
    return out;
}

QString propertyPageAnchor(const QString &editorName)
{
    for (const auto &[name, anchor] : kPages)
        if (editorName == QLatin1String(name))
            return QString::fromLatin1(anchor);
    return {};
}

QStringList propertyPageNames()
{
    QStringList out;
    for (const auto &p : kPages)
        out << QString::fromLatin1(p.first);
    return out;
}

QString editorDockAnchor(const QString &dockId)
{
    for (const auto &[name, anchor] : kDocks)
        if (dockId == QLatin1String(name))
            return QString::fromLatin1(anchor);
    return {};
}

QStringList editorDockIds()
{
    QStringList out;
    for (const auto &d : kDocks)
        out << QString::fromLatin1(d.first);
    return out;
}

QString pluginAnchor(const QString &pluginIdOrName)
{
    QString out;
    bool dash = false;
    for (const QChar c : pluginIdOrName.section(u'*', -1).toLower()) {
        if ((c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9')) {
            if (dash && !out.isEmpty())
                out += u'-';
            out += c;
            dash = false;
        } else {
            dash = true;
        }
    }
    return out.isEmpty() ? QString() : QStringLiteral("plugin-") + out;
}

QString fallbackId(const QString &id)
{
    if (id.startsWith(QLatin1String("plugin-")))
        return QString::fromLatin1(id::EditorPluginsEditors);
    return {};
}

QStringList allIds()
{
    QStringList out;
    for (const char *s : {id::Contents, id::Installation, id::Editor, id::EditorTopBar, id::EditorMenu, id::EditorStatusBar,
                          id::EditorWorkspaces, id::EditorConfiguration, id::EditorConfigLiveInput, id::EditorSettingsFiles, id::EditorImport, id::EditorArchive, id::EditorOpenScene,
                          id::EditorSaveScene, id::EditorLogin, id::EditorSnapshot, id::EditorConnectRenderer, id::EditorOnAir,
                          id::EditorPost, id::Renderer, id::RendererConsole, id::Database, id::DatabaseInit, id::DatabaseTray, id::DatabaseWeb,
                          id::Control, id::ControlRenderers, id::ControlRemoteAccess, id::ControlActionEditor, id::ControlCanvas, id::ControlLog,
                          id::ControlActionGroup, id::ControlAssetPicker, id::ControlPickContainer, id::ControlDatabaseLogin,
                          id::ControlTabs, id::ControlTemplates, id::ControlTlTemplates, id::ControlPlaylists, id::CommandLine, id::TroubleshootingPlugins})
        out << QString::fromLatin1(s);
    for (const auto &d : kDocks)
        out << QString::fromLatin1(d.second);
    for (const auto &p : kPages)
        if (!out.contains(QString::fromLatin1(p.second)))
            out << QString::fromLatin1(p.second);
    for (const auto &p : kConfigPages)
        if (!out.contains(QString::fromLatin1(p.second)))
            out << QString::fromLatin1(p.second);
    for (const char *s : {id::EditorPropsCommon, id::EditorPropsCamera, id::EditorPropsLight, id::EditorPropsScene, id::EditorPropsMedia,
                          id::EditorPropsSubscene, id::EditorPlugins, id::EditorPluginsEditors, id::Plugins, id::EditorAssetView,
                          id::EditorAssetSearch, id::EditorAssetExport, id::EditorAssetsFonts,
                          id::EditorScriptsEditor, id::EditorScriptsParameters, id::EditorScriptsLanguage})
        out << QString::fromLatin1(s);
    return out;
}

} // namespace obc::help
