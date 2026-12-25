// Application-level engine session: connection, editor view, current scene.
#pragma once

#include "EngineBackend.h"
#include "SceneLoadBusy.h"
#include "engine/CommandBackend.h"
#include "engine/SceneCloseSequence.h"
#include "model/Playback.h"
#include "model/PluginCatalog.h"
#include "model/SceneLifecycle.h"
#include "model/SceneSession.h"
#include "model/SceneTree.h"
#include "model/StageSession.h"

#include <QColor>
#include <QTimer>
#include <QObject>
#include <QPixmap>
#include <QHash>
#include <QSet>

#include <functional>
#include <memory>

namespace obc::gh {
class AssetServerClient;
}

namespace obc {

class EngineHost;

// One scene OBC has in memory (editor-commands-m6.md §3.5, ui §2.7).
struct OpenScene {
    QString handle;     // "#55051"
    QString uuid;       // empty for never-saved scenes
    QString name;       // "obc_m6_s1"; empty until read
    QString path;       // "/vizartist-qt-test/obc_m6_s1"
    bool created = false;  // SCENE NEW by us
    bool loaded = false;   // SCENE LOAD by us
    bool shared = false;   // another client had it in memory: never closed / locked by us
    bool readOnly = false; // locked by another user: not locked, Save disabled (E§3.7)
    bool dirty = false;    // SCENE IS_CHANGED (E§3.3)
    QString lockNote;      // "locked by <nick>"
    bool cleanAfterShow = false; // freshly loaded: the flag set by showing it is cleared once (QUESTIONS M6-I1, G6)
    bool editedSinceLoad = false; // an edit was sent since the load (G6: then the flag is never cleared)
    bool startup = false;  // the lazily created start-up scene (G2): closed when replaced
    bool owned() const { return (created || loaded) && !shared; }
    bool saved() const { return !uuid.isEmpty(); }
    QString displayName() const;
};

class EngineController : public QObject
{
    Q_OBJECT
public:
    explicit EngineController(QObject *parent = nullptr);
    ~EngineController() override;

    CommandBackend *link() { return m_backend.get(); }
    CommandBackend *backend() { return m_backend.get(); }
    IconService *icons() { return m_backend->icons(); }
    SceneTreeModel *sceneTree() { return &m_tree; }
    SceneSession *session() { return &m_session; }
    // M5: the scene's stage and its playback (animation-commands.md).
    anim::StageSession *stage() { return &m_stage; }
    anim::PlaybackController *playback() { return &m_playback; }
    // Colour-label palette (CONFIGURATION*TREE_COLORS, 16 entries; index 0 = no label).
    const QList<QColor> &treeColors() const { return m_treeColors; }
    // Re-reads the colour labels (after the handshake and the Config dialog, G3).
    void readTreeColors();
    // The stage's field rate from the output format (A§1.2); USER_DEFINED and
    // FULLSCREEN take the rate of CONFIGURATION*VIDEO*USER_DEFINED.
    void readOutputFormat();
    // The renderer was handed a hub login after the handshake (SL§8): DATABASE STATUS is
    // read again (each second, up to `attempts` times, until CONNECTED) and the
    // connection details ("asset server CONNECTED …") follow.
    void refreshAssetServerStatus(int attempts = 20);
    // Another client (e.g. the original GUI) has scene editors with windows:
    // we then never push/pop undo instances (scene-tree-commands.md §3.3).
    bool foreignGuiPresent() const { return m_backend->foreignClientsPresent(); }
    const PluginCatalog &plugins() const { return m_plugins; }

    // The Viz backend's render host (owned by the main window; ignored by
    // backends that do not host a foreign window).
    void setEngineHost(EngineHost *host);
    // The Scene Editor view (NB§2.1); call once, before start().
    SceneViewHandle createView(QWidget *parent);
    // A scene will be opened right after start (--open-scene / --load-scene /
    // restore): no start-up scene is created for the view (G2).
    void setStartupScenePending(bool pending);

    void start();
    // Releases what we created (our scenes, the view). Returns false if the
    // engine did not confirm that it released our view window.
    // `keepOpen`: scene handles left open in the engine (SL§5.2: scenes on a program layer
    // when the renderer stays on air); every other scene of ours runs the close sequence.
    bool shutdown(const QStringList &keepOpen = {});

    QString editorLocation() const { return m_editor; }   // "EDITOR*N"
    QString sceneHandle() const { return m_scene; }       // "#3161"
    QString sceneName() const { return m_sceneName; }
    QString renderEngine() const { return m_renderEngine; } // "V3"/"V4"
    // The scene switched pipeline (Scene tab, undo): updates the value and
    // emits renderEngineChanged (ui/property-editors.md §10.1).
    void setRenderEngine(const QString &renderEngine);
    // Re-reads #S*RENDERENGINE_VERSION (after undo / redo).
    void queryRenderEngine();

    // "<302429AC-F7C9-D145-B1FE3218BECFA514>" or without brackets. A scene that
    // another client already has in memory is shown shared: we never lock,
    // unlock or close it. Scenes we load ourselves are locked in the asset
    // server (DATABASE LOCK) and closed + unlocked when replaced.
    // M6: with `keepCurrent` the scene shown before stays in memory (the
    // "Ignore" answer, ui §2.3); otherwise it is closed after the switch. A
    // scene that is already in our list is switched to (ui §2.7). `readOnly`:
    // open without DATABASE LOCK, Save disabled (E§3.7).
    void loadSceneByUuid(const QString &uuid, bool keepCurrent = false, bool readOnly = false,
                         const QString &lockNote = {});
    // SCENE SAVE of the current scene; emits saveAsRequested() if it was never saved.
    void saveScene(std::function<void(bool ok)> done = {});
    // SCENE SAVE_AS to "/folder/name" (asset-server path below the root), then
    // reopens the saved copy as our scene (spec gh-corba.md §10.5).
    void saveSceneAs(const QString &ghPath, std::function<void(bool ok, const QString &uuidOrError)> done = {});
    QString sceneUuid() const;  // empty for unsaved scenes
    bool sceneIsShared() const;
    // The scene is shown by a view of the backend.
    bool hasEditor() const { return !m_editor.isEmpty(); }
    // World-space values are valid (G12): always natively, else when the scene is shown.
    bool worldSpaceValid() const { return m_backend->capabilities().worldSpaceAlwaysValid || hasEditor(); }
    // Parses `SCENE INFO`: handle ("#4792") -> uuid ("<…>").
    static QHash<QString, QString> parseSceneInfo(const QString &payload);
    void newScene(bool keepCurrent = false, bool startup = false);
    void refreshTree();

    // --- M6: several scenes in memory (editor-commands-m6.md §3) ----------------------
    const QList<OpenScene> &openScenes() const { return m_open; }
    const OpenScene *openScene(const QString &handle) const;
    const OpenScene *currentScene() const { return openScene(m_scene); }
    bool sceneDirty() const;
    bool sceneReadOnly() const;
    // Switches the edited scene without a reload, keeping the current one in
    // memory (E§3.5): MAIN_LAYER SET_OBJECT, undo instance PUSH, re-reads.
    void switchToScene(const QString &handle);
    // Shows a scene the renderer already has in memory (e.g. the one a control client put on
    // the main layer while on air): shared, so never locked or closed by us.
    void showRendererScene(const QString &handle);
    // Closes one of our scenes without saving: the active one is replaced by
    // another open scene (or a new one) first; a background scene is closed
    // directly (E§3.5). Shared scenes are only dropped from the list.
    void closeScene(const QString &handle, std::function<void()> done = {});
    void closeOtherScenes();
    // Revert to the saved version (E§3.6): RELOAD, MARK_UNCHANGED, fresh undo
    // history, all handles re-read.
    // A background scene (`handle` not shown) is reverted as verified in E§3.6
    // (never shown in an editor); its undo instance is discarded and starts
    // fresh on the next switch.
    void revertScene(std::function<void(bool ok, const QString &error)> done = {}, const QString &handle = {});
    // SCENE IS_CHANGED of one scene (updates the list and emits dirtyChanged).
    void queryDirty(const QString &handle, std::function<void(bool dirty)> cb = {});
    void pollDirty(); // the active scene, now
    SceneLifecycle *lifecycle() { return &m_lifecycle; }
    // EDITOR*N*<property> SET 0/1 on our own editor (view toggles).
    void setEditorFlag(const QString &property, bool on);
    void queryEditorFlag(const QString &property, QObject *context, std::function<void(bool)> cb);

    static QString normalizeUuid(const QString &uuid);

    // Load-busy state of the editor while a scene loads (ui/editor-m6.md §2.8).
    SceneLoadBusy *loadBusy() { return &m_loadBusy; }
    // Asks the hub for a scene's name and the number of assets it uses
    // (`refs` < 0 = unknown); the answer sizes the progress bar.
    using SceneDetailsLookup = std::function<void(const QString &uuid, QObject *ctx,
                                                  std::function<void(const QString &name, int refs)>)>;
    void setSceneDetailsLookup(SceneDetailsLookup lookup) { m_detailsLookup = std::move(lookup); }

    // --- S2 lifecycle (SL§3.2 step 4, §5.4, §6.2–§6.3) ---
    void retryConnect();
    void startRenderer();
    QString rendererDiagnostics() const;
    void toggleShowCommands();
    bool showCommandsOn() const;
    // SL§5.4: adopt the listed scenes into our list (undo history kept by the renderer) and show the first.
    void recoverScenes(const QList<RecoverableScene> &scenes);
    // SL§5.4 "Discard": close them with the usual sequence.
    void discardRecovered(const QList<RecoverableScene> &scenes);
    // SL§6.3: load these saved scenes again.
    void reopenScenes(const QStringList &uuids);

signals:
    void statusMessage(const QString &text, int timeoutMs);
    void engineInformation(const QString &text);
    void engineInformationEnd();
    void connectionChanged(bool connected, const QString &details);
    void editorReady(const QString &editor);
    void sceneChanged(const QString &handle, const QString &name, const QString &renderEngine);
    void renderEngineChanged(const QString &renderEngine);
    void pluginsChanged();
    void errorMessage(const QString &text);
    // Quit: the close sequence runs (text = what it is doing / waiting for);
    // empty text = it ended. Emitted from inside shutdown()'s local loop.
    void shutdownProgress(const QString &text);
    void saveAsRequested();
    void sceneSaved(const QString &uuid, const QString &path);
    // M6
    void openScenesChanged();
    void dirtyChanged(const QString &handle, bool dirty);
    void sceneReverted(const QString &handle);
    void saveFailed(const QString &handle, const QString &error);
    void sceneOpened(const QString &uuid, const QString &path, const QString &name); // recent scenes
    // The engine cannot host editors (e.g. MAIN*STARTUP_MODE = CONFIG); we do
    // not retry. The text explains what to do.
    void engineBlocked(const QString &message);
    void treeColorsChanged();
    // --- S2 lifecycle (SL§3, §5.4, §6) ---
    // The renderer process state for the engine indicator and the crash bar
    // (state: EngineBackend::RendererState as int to keep the UI off the backend type).
    void rendererStateChanged(int state, const QString &text);
    // A previous editor session's scenes can be recovered from the renderer's memory.
    void recoverOffered(const QList<obc::RecoverableScene> &scenes);
    // A restarted renderer is up: the saved scenes that were open can be reopened.
    void reopenOffered(const QStringList &uuids);

private:
    static std::unique_ptr<CommandBackend> makeBackend();
    void onConnected();
    void onHandshake(const EngineInfo &info);
    QString connectionDetails(const EngineInfo &info) const;
    void onViewReady(const QString &editor);
    // Shows `handle` on our editor; closes `closeAfter` (one of ours) once the
    // editor no longer shows it.
    // Ends the load-busy state `busy` (a SceneLoadBusy generation, 0 = none)
    // once the scene is shown and its tree read.
    void setSceneOnEditor(const QString &handle, const QString &closeAfter = {}, int busy = 0);
    void readSceneIdentity(const QString &handle);
    OpenScene *findOpen(const QString &handle);
    void addOpen(const OpenScene &s);
    void removeOpen(const QString &handle);
    // Plan for closing `handles` (ours only); `quitting` adds the editor
    // teardown. The pushed undo instances are handed to the plan.
    SceneCloseSequence::Plan closePlanFor(const QStringList &handles, bool quitting);
    void querySceneInfo();
    void fetchPlugins();
    // Closes scenes we own (crash-hazard order, no editor involved), then runs `then`.
    void closeBackground(const QStringList &handles, std::function<void()> then = {});

    std::unique_ptr<CommandBackend> m_backend = makeBackend();
    SceneTreeModel m_tree;
    SceneSession m_session{m_backend.get(), &m_tree};
    anim::StageSession m_stage{m_backend.get()};
    anim::PlaybackController m_playback{m_backend.get()};
    PluginCatalog m_plugins;
    QList<QColor> m_treeColors;

    QString m_editor;
    QString m_scene;
    QString m_sceneName;
    QString m_renderEngine;
    QList<OpenScene> m_open; // M6: every scene we have in memory, in open order
    SceneLifecycle m_lifecycle{m_backend.get()};
    QTimer *m_dirtyPoll = nullptr;
    QTimer *m_dirtySoon = nullptr;
    bool m_shutdown = false;
    bool m_startupPending = false;
    QString m_pendingLoad;
    int m_sceneRequest = 0;
    SceneLoadBusy m_loadBusy;
    SceneDetailsLookup m_detailsLookup;
    QStringList m_lastOpenUuids; // saved scenes open when the link was lost (SL§6.3)
};

} // namespace obc
