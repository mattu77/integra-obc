// Scene tree editing session against the engine: reads the tree, follows the
// engine's id-0 notifications, keeps the selection in sync both ways and sends
// every edit with the exact command sequences of
// specs/protocol/scene-tree-commands.md (undo brackets included).
//
// Lives in obccore (no widgets) so the sequences can be unit-tested against
// FakeEngine.
#pragma once

#include "SceneTree.h"
#include "TreeCommands.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>

#include <deque>
#include <functional>

namespace obc {

class CommandBackend;
struct EngineReply;

class SceneSession : public QObject
{
    Q_OBJECT
public:
    enum class DropMode { Move, Copy, MoveKeepWorld };

    explicit SceneSession(CommandBackend *link, SceneTreeModel *model, QObject *parent = nullptr);
    ~SceneSession() override;

    SceneTreeModel *model() const { return m_model; }

    // Our own scene editor ("EDITOR*14"): picks reported for it may name
    // containers we do not know yet (→ re-read); picks in other editors are
    // only followed when they name containers of our scene.
    void setEditor(const QString &editor) { m_editor = editor; }
    // The scene is shared with another client (shown in its editors too):
    // selection changes from any editor apply (G5, T§6.2).
    void setSceneShared(bool shared) { m_sceneShared = shared; }
    QString editor() const { return m_editor; }

    // Switches to `scene` ("#3161"; empty = none). With `ownUndoInstance` the
    // session pushes an undo instance named after the scene: `PUSH #S` creates
    // it or re-activates it with its history (E§1.4). Instances are popped only
    // when their scene is closed or reverted (forgetInstance / the close
    // sequence), never on a switch. Shared scenes must not push (§3.3).
    void setScene(const QString &scene, bool ownUndoInstance);
    QString scene() const { return m_scene; }
    void setRenderEngine(const QString &re) { m_renderEngine = re; }
    QString renderEngine() const { return m_renderEngine; }
    // Pops every undo instance we pushed (on shutdown without a close sequence).
    void releaseUndoInstance();
    // The current scene's instance if we pushed it ("#S"), else empty.
    QString pushedInstance() const { return m_pushed.contains(m_scene) ? m_scene : QString(); }
    bool hasPushed(const QString &scene) const { return m_pushed.contains(scene); }
    QStringList pushedInstances() const { return QStringList(m_pushed.cbegin(), m_pushed.cend()); }
    // Hands the instance of `scene` over to a close sequence (which pops it
    // after SCENE CLOSE): true if we had pushed it.
    bool takeInstance(const QString &scene) { return m_pushed.remove(scene); }
    QString takePushedInstance()
    {
        const QString i = pushedInstance();
        if (!i.isEmpty())
            m_pushed.remove(i);
        return i;
    }
    // Re-activates the current scene's instance (after a POP of another one).
    void repushInstance();
    // Revert (E§3.6): POP + PUSH the current scene's instance (fresh history).
    void resetHistory();

    // Reading
    void refresh();         // TREE GET_EX now
    void scheduleRefresh(); // debounced (100 ms)
    // Feeds an id-0 `COMMAND …` message (text after "COMMAND ").
    void handleEngineCommand(const QString &text);
    // After a scene load: CURRENT_CAMERA GET → EDITED_OBJECTS SET #S*CAMERA<n>
    // (engine-command-link.md, "Scene editor view setup").
    void editCurrentCamera();
    // Camera tab row click: EDITED_OBJECTS SET #S*CAMERA<n> (ui §8); clears
    // the container selection locally.
    void editCamera(int camera);

    // Undo (§3)
    const UndoStackState &undoState() const { return m_undo; }
    void refreshUndoStack();
    void undo();
    void redo();
    // History dock (E§1.2): jump to position `n` (0 = before the first step).
    void gotoStep(int n);

    // Selection (§6): primary first.
    QList<int> selection() const { return m_selection; }
    void select(const QList<int> &handles); // sends EDITED_OBJECTS SET
    void clearSelection() { select({}); }
    // Selects a container named elsewhere (a container slot) and shows its row: collapsed ancestors
    // are opened as after a pick. False when the tree does not hold it.
    bool selectAndReveal(int handle);

    // Structural edits (§4)
    void createContainer(TreePos pos, int target, const QString &label = QStringLiteral("Create Containers"));
    void createAboveSelection(); // toolbar button / Ctrl+Insert
    void createAtEnd(const QString &label = QStringLiteral("Create Container")); // dropped on empty space
    void moveContainers(const QList<int> &handles, int target, TreePos pos, DropMode mode = DropMode::Move);
    void moveContainersToEnd(const QList<int> &handles, DropMode mode = DropMode::Move);
    // The clipboard keeps the source scene (E§2.1): it survives scene
    // switches, so a copy in scene A pastes into scene B (E§2.2).
    void copyToClipboard(const QList<int> &handles);
    void cutToClipboard(const QList<int> &handles);
    bool hasClipboard() const { return !m_clipboard.isEmpty(); }
    QString clipboardScene() const { return m_clipboardScene; }
    QList<int> clipboardHandles() const { return m_clipboard; }
    bool clipboardIsCut() const { return m_clipboardCut; }
    // The source scene was closed or reverted (its handles are gone, E§2.5, E§3.6).
    void invalidateClipboard(const QString &scene);
    // Selected target -> first child; nothing selected -> after the last root
    // container; empty scene -> through a helper container (E§2.3). Sources
    // from another scene are checked with OBJECT_TYPE first (E§2.5).
    void paste();
    // E§2.4: `TREE COPY #c #c BOTTOM` per container in one bracket; selects the copies.
    void duplicate(const QList<int> &handles);
    void deleteContainers(const QList<int> &handles);
    void group(const QList<int> &handles);
    void ungroup(const QList<int> &handles);
    // MS§3.2 / §4.1: the four merge modes and the two split modes. The toolbar
    // buttons and shortcuts use the engine configuration's default mode
    // (CONFIGURATION*MERGE_MODE / SPLIT_MODE, read each time).
    void merge(int handle, bool actionsAndEvents = true, bool newDirector = true);
    void split(int handle, bool toExistingDirectors = false);
    void mergeDefault(int handle);
    void splitDefault(int handle);

    // Property edits (no tree re-read, rows updated locally; §1.6)
    void rename(const QList<int> &handles, const QString &name); // '#' numbers several containers
    void setActive(const QList<int> &handles, bool on);
    void setLocked(const QList<int> &handles, bool on);
    void setOpen(int handle, bool open);
    void expandAll();
    void collapseAll();
    void openSubtree(int handle);     // #S*TREE OPEN_ALL #c [P] + re-read
    void collapseSubtree(int handle); // OPEN SET 0 on the container and its open descendants

    // Adding / removing properties (§5)
    void addProperty(const QList<int> &handles, const PropertySource &src);
    // A plugin dropped onto empty tree space (OBC rule, user 2026-11-01; the engine's
    // GUI ignores it, ui §3.5): a new bottom container named after the plugin holds it.
    void addPropertyInNewContainer(const PropertySource &src, const QString &name);
    void deleteProperty(int handle, const TreeItem &item);
    void copyProperty(int srcHandle, const TreeItem &item, int dstHandle);
    // Image from the asset server: onto a container (target > 0) or onto empty
    // tree space (target = 0 → new container). V4 scenes only (§5.2).
    bool dropImage(int target, const QString &uuid, const QString &fallbackName);
    // A Live channel (live-inputs.md LI§2.1, LI-Q1): onto a container its texture
    // (V3 `IMAGE SET`, V4 an unlit Phong with the channel in COLOR, as an image);
    // onto empty space (target 0) a new container named after the channel.
    bool dropMediaAsset(int target, int channel);
    // A geometry asset (R2i, AD§3.5): onto a row it becomes that container's
    // geometry; onto empty space a new container named after it holds it.
    bool dropGeometry(int target, const QString &uuid, const QString &fallbackName);
    // Material and font assets onto a container row (ui §3.5, scene-tree
    // commands §5.5 [D]/[I]): one REMEMBER bracket with
    //   Material            `#c*MATERIAL SET <uuid>`               (V3 scenes)
    //   MaterialDefinition  `#c*MATERIAL_DEFINITION SET <uuid>`    (V4 scenes)
    //   Font                `#c*GEOM*FONT SET <uuid>`              (classic text)
    //   FontFace            `#c*GEOM*EDITOR*SELECT ALL`, `#c*GEOM*EDITOR*FONT_FACE SET <uuid>` (V4 text)
    // Fonts need a text geometry (read with DATA_EX first); refused drops send
    // no mutation and emit errorMessage. Returns false when refused at once.
    enum class AssetDrop { Material, MaterialDefinition, Font, FontFace };
    bool dropAsset(int target, AssetDrop kind, const QString &uuid);
    bool dropFontAsNewContainer(AssetDrop kind, const QString &uuid, const QString &fallbackName);
    // Drag of a material / material definition icon to an Asset View folder
    // (MA-3 [V]): `#c*<SLOT> GET` → `<SLOT>*#o` (checked), then the pool form
    // `<SLOT> SAVE_AS "#o" "/folder/name"` → `<uuid>`.
    // Saves a container's geometry (merged or not) as a geometry asset (MS§7.1):
    // `#c*GEOM GET` → `GEOM*#g`, then `GEOM SAVE_TO_DATABASE "#g" "/folder/name"` → `<uuid>`.
    void saveGeometryAsset(int handle, const QString &path, std::function<void(const QString &uuid, const QString &error)> done);
    void saveMaterialAsset(int handle, bool definition, const QString &path,
                           std::function<void(const QString &uuid, const QString &error)> done);

    // Drops onto the Scene Editor view (§5.4). Coordinates in render-view pixels.
    void viewDropHover(int x, int y, const QString &typeId);
    void viewDropCancel();
    void viewDrop(int x, int y, const PropertySource &src);
    int viewDropTarget() const { return m_viewDropTarget; }

    // One REMEMBER bracket on containers with the given mutations (subscene,
    // script add / remove: E§4.1, E§8.1). `rereadTree`: re-read GET_EX after.
    void containerEdit(const QList<int> &handles, const QString &label, const QStringList &mutations,
                       bool rereadTree = true, std::function<void()> after = {});
    // A tree bracket around `mutations` (E§4.4 subscene GROUP / UNGROUP: no
    // step is recorded, but the bracket triggers the re-read).
    void treeBracket(const QString &label, const QStringList &mutations, std::function<void()> after = {});
    // Runs `op` in the session's queue (between other edits).
    void runQueued(std::function<void(std::function<void()> done)> op) { enqueue(std::move(op)); }

    // Search (§4.10). mode: FIRST, NEXT, PREVIOUS, LAST, ALL.
    void search(const QString &text, bool matchCase, bool exact, bool regex, const QString &mode);

    bool busy() const { return m_opRunning || !m_ops.empty(); }

signals:
    void treeRefreshed(bool reset);
    void undoStateChanged(const obc::UndoStackState &state);
    // fromEngine: the engine changed the selection (pick, search) – the view
    // should reveal the primary row.
    void selectionChanged(const QList<int> &handles, bool fromEngine);
    void searchFinished(int count, const QList<int> &hits);
    void iconChanged(const QString &object, const QString &location);
    // Reply of our own @UNDOREDO UNDO / REDO (restored objects, P§2.3).
    void undoRedoApplied(const QString &payload);
    void statusMessage(const QString &text);
    void errorMessage(const QString &text);
    void viewDropTargetChanged(int handle);
    // One of our own edits finished (dirty-flag poll trigger, E§3.3).
    void editFinished();
    // An edit that a plugin may have followed with stage changes (a function added: Toggle makes
    // its directors, TL§1.2): the stage should be read again.
    void stageMayHaveChanged();
    // A cross-scene cut-paste changed `scene` too (it gets no notification, E§2.2).
    void otherSceneChanged(const QString &scene);
    void clipboardChanged();

private:
    using Done = std::function<void()>;
    using Op = std::function<void(Done)>;
    void enqueue(Op op);
    void runNext();

    // TREE GET_EX; `after` runs when the reply arrived (also on error).
    void sendTreeRead(std::function<void()> after = {});
    void requestUndoStack(std::function<void()> after);
    void applySelectionFromEngine(const QList<int> &handles);
    void revealAndSelect(const QList<int> &handles); // opens collapsed ancestors (OPEN SET 1)
    QList<int> orderedSelection(const QList<int> &handles) const;
    QList<int> topLevelOnly(const QList<int> &handles) const; // drops handles whose ancestor is in the list
    static QList<int> parseHandles(const QString &text);
    void structural(const QString &label, const std::function<void()> &mutations, Done done,
                    bool clearSelectionAfter, bool readBeforeEnd = true);
    void propertyAndRefresh(const QList<int> &handles, const QString &label, const QStringList &mutations, Done done);
    void property(const QList<int> &handles, const QString &label, const QStringList &mutations, Done done,
                  bool rereadTree);
    void pasteResolved(const QList<int> &src, const QString &srcScene, bool cut, Done done);
    void selectedAfterRead(const QList<int> &handles);

    QPointer<CommandBackend> m_link;
    SceneTreeModel *m_model = nullptr;
    QString m_scene;
    QString m_editor;
    bool m_sceneShared = false;
    QString m_renderEngine;
    QSet<QString> m_pushed; // undo instances we pushed (E§1.4)
    int m_generation = 0;
    UndoStackState m_undo;
    QList<int> m_selection;
    QList<int> m_clipboard;
    QString m_clipboardScene;
    bool m_clipboardCut = false;
    QTimer m_refreshTimer;
    QList<int> m_pendingEngineSelection; // selection to apply after the next re-read
    bool m_pendingEngineSelectionValid = false;

    std::deque<Op> m_ops;
    bool m_opRunning = false;

    // View drop throttling (§7.4): at most one outstanding DROP request.
    bool m_dropOutstanding = false;
    bool m_dropHasPending = false;
    int m_dropX = 0, m_dropY = 0;
    QString m_dropType;
    int m_viewDropTarget = 0;

    // Search
    QString m_lastSearchPattern;
};

} // namespace obc
