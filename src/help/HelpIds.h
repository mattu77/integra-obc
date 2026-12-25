// The context-help ids of the programs: each one is an anchor of the generated HTML manual
// (an explicit {#id} of docs/manual). F1 opens the manual at the id of the focused panel,
// dialog or window (setHelpId on the widget, HelpMenu.h); the Help menus open the id of
// the program. tests/tst_manual checks that every id of allIds() is an anchor of the
// manual, and that the sources give setHelpId no other ids than these.
//
// Keep the ids stable: renaming one means renaming the anchor in docs/manual too.
#pragma once

#include <QString>
#include <QStringList>

namespace obc::help {

namespace id {
// Chapters and programs.
inline constexpr char Contents[] = "contents";
inline constexpr char Installation[] = "installation";
inline constexpr char Editor[] = "editor-ui";
inline constexpr char EditorTopBar[] = "editor-top-bar";
inline constexpr char EditorMenu[] = "editor-main-menu";
inline constexpr char EditorStatusBar[] = "editor-status-bar";
inline constexpr char EditorWorkspaces[] = "editor-workspaces";
inline constexpr char EditorConfiguration[] = "editor-configuration";
inline constexpr char EditorConfigLiveInput[] = "editor-config-live-input";
inline constexpr char EditorSettingsFiles[] = "editor-settings-files";
inline constexpr char EditorImport[] = "editor-import";
inline constexpr char EditorArchive[] = "editor-archive";
inline constexpr char EditorOpenScene[] = "editor-open-scene";
inline constexpr char EditorSaveScene[] = "editor-save-scene";
inline constexpr char EditorLogin[] = "editor-login";
inline constexpr char EditorAssetView[] = "editor-asset-view";
inline constexpr char EditorAssetSearch[] = "editor-asset-search";
inline constexpr char EditorAssetExport[] = "editor-asset-export";
inline constexpr char EditorAssetsFonts[] = "editor-assets-fonts";
inline constexpr char EditorScriptsEditor[] = "editor-scripts-editor";
inline constexpr char EditorScriptsParameters[] = "editor-scripts-parameters";
inline constexpr char EditorScriptsLanguage[] = "editor-scripts-language";
inline constexpr char EditorSnapshot[] = "editor-snapshot";
inline constexpr char EditorConnectRenderer[] = "editor-connect-renderer";
inline constexpr char EditorOnAir[] = "editor-onair";
inline constexpr char EditorPost[] = "editor-post";
inline constexpr char EditorPropsCommon[] = "editor-props-common";
inline constexpr char EditorPropsCamera[] = "editor-props-camera";
inline constexpr char EditorPropsLight[] = "editor-props-light";
inline constexpr char EditorPropsScene[] = "editor-props-scene";
inline constexpr char EditorPropsMedia[] = "editor-props-media";
inline constexpr char EditorPropsSubscene[] = "editor-props-subscene";
inline constexpr char EditorPlugins[] = "editor-plugins";
inline constexpr char EditorPluginsEditors[] = "editor-plugins-editors";
inline constexpr char Plugins[] = "plugins";
inline constexpr char Renderer[] = "renderer";
inline constexpr char RendererConsole[] = "renderer-console";
inline constexpr char Database[] = "database";
inline constexpr char DatabaseInit[] = "database-init";
inline constexpr char DatabaseTray[] = "database-tray";
inline constexpr char DatabaseWeb[] = "database-web";
inline constexpr char Control[] = "control";
inline constexpr char ControlRenderers[] = "control-renderers-channels";
inline constexpr char ControlRemoteAccess[] = "control-remote-access";
inline constexpr char ControlActionEditor[] = "control-action-editor";
inline constexpr char ControlCanvas[] = "control-canvas";
inline constexpr char ControlLog[] = "control-log";
inline constexpr char ControlActionGroup[] = "control-action-group";
inline constexpr char ControlAssetPicker[] = "control-asset-picker";
inline constexpr char ControlPickContainer[] = "control-pick-container";
inline constexpr char ControlDatabaseLogin[] = "control-database-login";
inline constexpr char ControlTabs[] = "control-tabs";
inline constexpr char ControlTemplates[] = "control-templates";
inline constexpr char ControlTlTemplates[] = "control-tl-templates";
inline constexpr char ControlPlaylists[] = "control-playlists";
inline constexpr char CommandLine[] = "command-line";
inline constexpr char TroubleshootingPlugins[] = "troubleshooting-plugins";
} // namespace id

// The anchor of an OBC Editor dock by its object name (SceneTree, AssetView, …):
// editor-dock-scene-tree and so on; empty for an unknown dock.
QString editorDockAnchor(const QString &dockId);
// The object names of the editor's docks that have an anchor.
QStringList editorDockIds();

// The anchor of a property editor page of the Container panel by its editor name
// (props::editorKindName: "Transformation", "Expert", "Phong Material" …); empty for none.
QString propertyPageAnchor(const QString &editorName);
// The editor names propertyPageAnchor knows.
QStringList propertyPageNames();

// The anchor of a Configuration page by its label in the Configuration window's list
// ("User Interface", "Video Input: Clip players" …): editor-config-user-interface and so
// on; empty for an unknown page.
QString configPageAnchor(const QString &pageLabel);
// The page labels configPageAnchor knows.
QStringList configPageNames();

// The anchor of a plugin's entry in the plugin reference by its plugin id or class name
// ("BUILT_IN*GEOM*Noggi" or "Noggi" → plugin-noggi; tools/manual/plugin-reference.py makes
// the same). Plugins the manual does not describe (third-party ones) have no such anchor:
// fallbackId() then gives the generic section.
QString pluginAnchor(const QString &pluginIdOrName);
// The id to show when `id` is not an anchor of the installed manual: the plugin editors'
// section for a plugin anchor; empty for others.
QString fallbackId(const QString &id);

// Every context id the programs use (the ids above and the dock anchors).
QStringList allIds();

} // namespace obc::help
