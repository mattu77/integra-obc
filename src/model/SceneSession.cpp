#include "SceneSession.h"

#include "MediaAssets.h"

#include "engine/CommandBackend.h"

#include <QLoggingCategory>
#include <QRegularExpression>

namespace obc {

Q_LOGGING_CATEGORY(lcTree, "obc.tree")

SceneSession::SceneSession(CommandBackend *link, SceneTreeModel *model, QObject *parent)
    : QObject(parent)
    , m_link(link)
    , m_model(model)
{
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(100);
    connect(&m_refreshTimer, &QTimer::timeout, this, &SceneSession::refresh);
    qRegisterMetaType<obc::UndoStackState>();
    if (m_link)
        connect(m_link, &CommandBackend::engineCommand, this, &SceneSession::handleEngineCommand);
}

SceneSession::~SceneSession() = default;

// ---------------------------------------------------------------------------
// Operation queue: one edit at a time, so undo brackets never interleave.

void SceneSession::enqueue(Op op)
{
    m_ops.push_back(std::move(op));
    if (!m_opRunning)
        runNext();
}

void SceneSession::runNext()
{
    if (m_ops.empty()) {
        m_opRunning = false;
        return;
    }
    m_opRunning = true;
    Op op = std::move(m_ops.front());
    m_ops.pop_front();
    const int gen = m_generation;
    auto finished = std::make_shared<bool>(false);
    op([this, gen, finished] {
        if (*finished || gen != m_generation)
            return; // a scene switch already reset the queue
        *finished = true;
        emit editFinished();
        // Continue on the next event-loop turn (keeps the call stack flat).
        QTimer::singleShot(0, this, &SceneSession::runNext);
    });
}

// ---------------------------------------------------------------------------
// Scene

void SceneSession::setScene(const QString &scene, bool ownUndoInstance)
{
    ++m_generation;
    m_refreshTimer.stop();
    m_ops.clear();
    m_opRunning = false;
    m_selection.clear();
    // The clipboard survives scene switches (E§2.2); it is dropped only when
    // its source scene is closed or reverted (invalidateClipboard).
    m_pendingEngineSelectionValid = false;
    m_viewDropTarget = 0;
    m_dropOutstanding = false;
    m_dropHasPending = false;
    if (m_link && ownUndoInstance && !scene.isEmpty()) {
        // PUSH creates the instance or re-activates it with its history (E§1.4).
        // Instances are engine-wide (§3.3): only for scenes we own.
        m_link->send(cmd::instancePush(scene));
        m_pushed.insert(scene);
    }
    m_scene = scene;
    emit selectionChanged(m_selection, false);
    if (m_scene.isEmpty()) {
        m_model->clear();
        m_undo = {};
        emit undoStateChanged(m_undo);
        emit treeRefreshed(true);
        return;
    }
    refresh();
    refreshUndoStack();
}

void SceneSession::releaseUndoInstance()
{
    if (m_link)
        for (const QString &i : std::as_const(m_pushed))
            m_link->send(cmd::instancePop(i));
    m_pushed.clear();
}

void SceneSession::repushInstance()
{
    if (m_link && !m_scene.isEmpty() && m_pushed.contains(m_scene)) {
        m_link->send(cmd::instancePush(m_scene));
        refreshUndoStack();
    }
}

void SceneSession::resetHistory()
{
    if (!m_link || m_scene.isEmpty() || !m_pushed.contains(m_scene))
        return;
    // POP discards the instance and its history; PUSH starts a fresh one (E§1.4, E§3.6).
    m_link->send(cmd::instancePop(m_scene));
    m_link->send(cmd::instancePush(m_scene));
    refreshUndoStack();
}

// ---------------------------------------------------------------------------
// Reading

void SceneSession::sendTreeRead(std::function<void()> after)
{
    if (!m_link || m_scene.isEmpty())
        return;
    const int gen = m_generation;
    m_refreshTimer.stop(); // this read covers any pending debounced one
    m_link->send(cmd::treeGetEx(m_scene), this, [this, gen, after](const EngineReply &r) {
        if (gen != m_generation)
            return;
        if (!r.ok()) {
            emit errorMessage(tr("Cannot read the scene tree: %1").arg(r.errorReason));
            if (after)
                after();
            return;
        }
        const bool reset = m_model->setRows(parseTreeGetEx(r.payload));
        // The tree names a classic shader as `#c*SHADER` only: its class (for the icon) is read
        // per container, on every read, since a SET, an undo or a copy may have replaced it.
        for (int h : m_model->shaderHandles())
            m_link->send(cmd::shaderGet(h), this, [this, gen, h](const EngineReply &g) {
                if (gen == m_generation && g.ok())
                    m_model->setShaderClass(h, cmd::shaderClassOf(g.payload));
            });
        // Drop selected handles that no longer exist.
        QList<int> kept;
        for (int h : std::as_const(m_selection))
            if (m_model->contains(h))
                kept.append(h);
        const bool selChanged = kept != m_selection;
        m_selection = kept;
        emit treeRefreshed(reset);
        if (m_pendingEngineSelectionValid) {
            m_pendingEngineSelectionValid = false;
            const QList<int> pending = m_pendingEngineSelection;
            QList<int> known;
            for (int h : pending)
                if (m_model->contains(h))
                    known.append(h);
            applySelectionFromEngine(known);
        } else if (selChanged || reset) {
            emit selectionChanged(m_selection, false);
        }
        if (after)
            after();
    });
}

void SceneSession::refresh()
{
    sendTreeRead();
}

void SceneSession::scheduleRefresh()
{
    if (!m_scene.isEmpty())
        m_refreshTimer.start();
}

QList<int> SceneSession::parseHandles(const QString &text)
{
    QList<int> out;
    static const QRegularExpression re(QStringLiteral("#(\\d+)"));
    auto it = re.globalMatch(text);
    while (it.hasNext())
        out.append(it.next().captured(1).toInt());
    return out;
}

void SceneSession::handleEngineCommand(const QString &textIn)
{
    const QString text = textIn.trimmed();
    if (m_scene.isEmpty())
        return;
    // Ignore the high-rate animator ticks quickly.
    if (text.startsWith(QLatin1String("ANIMATOR")) || text.startsWith(QLatin1String("NO_DELAY ANIMATOR")))
        return;
    if (text.startsWith(QLatin1String("UNDO_REDO UPDATE"))) {
        scheduleRefresh();
        refreshUndoStack();
        return;
    }
    if (text.startsWith(QLatin1String("GUI_REBUILD_CONTAINER")) || text.startsWith(QLatin1String("STAGE_EDITOR REBUILD"))
        || text.startsWith(QLatin1String("CONTROL_CHANNEL_EDITOR REBUILD"))
        || text.startsWith(QLatin1String("NO_DELAY TREE_EDITOR CONTAINER"))) { // script icon states (E§11)
        scheduleRefresh();
        return;
    }
    if (text.startsWith(QLatin1String("ICON_CHANGED"))) {
        // ICON_CHANGED #d MATERIAL_DEFINITION*#d #c*MATERIAL_DEFINITION
        const QStringList w = text.split(u' ', Qt::SkipEmptyParts);
        emit iconChanged(w.value(1), w.value(3));
        return;
    }
    if (!text.startsWith(QLatin1String("EDITOR*")))
        return;
    // EDITOR*<n> <verb> [{#c …}]
    const qsizetype sp = text.indexOf(u' ');
    if (sp < 0)
        return;
    const QString editor = text.left(sp);
    const QString rest = text.mid(sp + 1).trimmed();
    const bool ours = !m_editor.isEmpty() && editor == m_editor;
    if (rest.startsWith(QLatin1String("REBUILD_SCENETREE_AND_EDIT_CONTAINER"))) {
        const QList<int> handles = parseHandles(rest);
        m_pendingEngineSelection = handles;
        m_pendingEngineSelectionValid = true;
        sendTreeRead([this, handles] { revealAndSelect(handles); });
        return;
    }
    if (rest.startsWith(QLatin1String("EDIT_CONTAINER"))) {
        const QList<int> handles = parseHandles(rest);
        bool allKnown = !handles.isEmpty();
        for (int h : handles)
            allKnown = allKnown && m_model->contains(h);
        if (allKnown) {
            applySelectionFromEngine(handles);
            return;
        }
        if (ours) {
            // A pick in our own view naming containers we do not know: the
            // tree changed behind our back. Re-read, then select.
            m_pendingEngineSelection = handles;
            m_pendingEngineSelectionValid = true;
            sendTreeRead();
        }
        // Other editors' picks of unknown containers belong to other scenes.
        return;
    }
    if (rest.startsWith(QLatin1String("EDIT_NONE"))) {
        // G5: the same rule as EDIT_CONTAINER: a selection change of our scene,
        // from our view or from another client's view of the shared scene. An
        // EDIT_NONE of another client's editor showing another scene is not ours.
        if (!ours && !m_sceneShared)
            return;
        if (!m_selection.isEmpty()) {
            m_selection.clear();
            emit selectionChanged(m_selection, true);
        }
        return;
    }
}

void SceneSession::applySelectionFromEngine(const QList<int> &handles)
{
    // The GUI does not echo EDITED_OBJECTS SET after a pick (§6.2).
    m_selection = handles;
    // Open collapsed ancestors so the row can be shown (the original opens
    // them; the open state lives in the scene).
    for (int h : handles) {
        for (int a : m_model->ancestors(h)) {
            const SceneTreeRow *r = m_model->row(a);
            if (r && r->open == 0) {
                if (m_link)
                    m_link->post(cmd::openSet(a, true));
                m_model->setOpen(a, 1);
            }
        }
    }
    emit selectionChanged(m_selection, true);
}

void SceneSession::revealAndSelect(const QList<int> &handles)
{
    QList<int> known;
    for (int h : handles)
        if (m_model->contains(h))
            known.append(h);
    applySelectionFromEngine(known);
}

void SceneSession::editCamera(int camera)
{
    if (!m_link || m_scene.isEmpty() || camera < 1 || camera > 16)
        return;
    // The scene editor then looks through that camera (engine-command-link.md);
    // the container selection is replaced by the camera.
    m_link->post(cmd::editCamera(m_scene, camera));
    if (!m_selection.isEmpty()) {
        m_selection.clear();
        emit selectionChanged(m_selection, false);
    }
}

void SceneSession::editCurrentCamera()
{
    if (!m_link || m_scene.isEmpty())
        return;
    const QString scene = m_scene;
    const int gen = m_generation;
    m_link->send(cmd::currentCameraGet(scene), this, [this, scene, gen](const EngineReply &r) {
        if (gen != m_generation)
            return;
        // Only a valid number may be spliced into the location.
        const std::optional<int> n = reply::toInt(r);
        if (!n || *n < 0) {
            qCWarning(lcTree) << "CURRENT_CAMERA GET gave no camera number:" << r.payload.left(120);
            return;
        }
        // Never EDITOR*N SET_CAMERA on the main scene editor (it turns black).
        m_link->post(cmd::editCamera(scene, *n));
    });
}

// ---------------------------------------------------------------------------
// Undo

void SceneSession::refreshUndoStack()
{
    requestUndoStack({});
}

void SceneSession::requestUndoStack(std::function<void()> after)
{
    if (!m_link) {
        if (after)
            after();
        return;
    }
    const int gen = m_generation;
    m_link->send(cmd::stackGet(), this, [this, gen, after](const EngineReply &r) {
        if (gen != m_generation)
            return;
        if (r.ok()) {
            const UndoStackState s = UndoStackState::parse(r.payload);
            if (!(s == m_undo)) {
                m_undo = s;
                emit undoStateChanged(m_undo);
            }
        }
        if (after)
            after();
    });
}

void SceneSession::undo()
{
    enqueue([this](Done done) {
        if (!m_link || m_scene.isEmpty() || !m_undo.canUndo())
            return done();
        m_link->send(cmd::undo(), this, [this](const EngineReply &r) {
            // The reply names the restored objects (P§2.3): open editors re-read.
            if (r.ok())
                emit undoRedoApplied(r.payload);
        });
        refreshUndoStack();
        sendTreeRead();
        m_link->send(cmd::editedObjectsGet(m_scene), this, [this, done](const EngineReply &r) {
            if (r.ok()) {
                QList<int> sel;
                for (int h : parseHandles(r.payload))
                    if (m_model->contains(h))
                        sel.append(h);
                m_selection = sel;
                emit selectionChanged(m_selection, false);
            }
            done();
        });
        m_link->send(cmd::editedObjectGet(m_scene));
    });
}

void SceneSession::redo()
{
    enqueue([this](Done done) {
        if (!m_link || m_scene.isEmpty() || !m_undo.canRedo())
            return done();
        m_link->send(cmd::redo(), this, [this](const EngineReply &r) {
            // The reply names the restored objects (P§2.3): open editors re-read.
            if (r.ok())
                emit undoRedoApplied(r.payload);
        });
        refreshUndoStack();
        sendTreeRead();
        m_link->send(cmd::editedObjectsGet(m_scene), this, [this, done](const EngineReply &r) {
            if (r.ok()) {
                QList<int> sel;
                for (int h : parseHandles(r.payload))
                    if (m_model->contains(h))
                        sel.append(h);
                m_selection = sel;
                emit selectionChanged(m_selection, false);
            }
            done();
        });
        m_link->send(cmd::editedObjectGet(m_scene));
    });
}

void SceneSession::gotoStep(int n)
{
    enqueue([this, n](Done done) {
        // Out of range is answered empty by the engine and changes nothing;
        // we do not send it at all (E§1.2).
        if (!m_link || m_scene.isEmpty() || n < 0 || n > int(m_undo.labels.size()) || n == m_undo.position)
            return done();
        m_link->send(cmd::stackGoto(n), this, [this](const EngineReply &r) {
            if (r.ok() && !r.trimmed().isEmpty())
                emit undoRedoApplied(r.payload);
        });
        // E§1.2: re-read STACK, the tree (always; SCENETREE groups are common)
        // and the selection.
        refreshUndoStack();
        sendTreeRead();
        m_link->send(cmd::editedObjectsGet(m_scene), this, [this, done](const EngineReply &r) {
            if (r.ok()) {
                QList<int> sel;
                for (int h : parseHandles(r.payload))
                    if (m_model->contains(h))
                        sel.append(h);
                m_selection = sel;
                emit selectionChanged(m_selection, false);
            }
            done();
        });
    });
}

// ---------------------------------------------------------------------------
// Selection

QList<int> SceneSession::orderedSelection(const QList<int> &handles) const
{
    QList<int> out;
    for (int h : handles)
        if (!out.contains(h) && m_model->contains(h))
            out.append(h);
    return out;
}

QList<int> SceneSession::topLevelOnly(const QList<int> &handles) const
{
    QList<int> out;
    for (int h : handles) {
        bool covered = false;
        for (int other : handles)
            if (other != h && m_model->isAncestor(other, h))
                covered = true;
        if (!covered && !out.contains(h))
            out.append(h);
    }
    return out;
}

void SceneSession::select(const QList<int> &handles)
{
    const QList<int> sel = orderedSelection(handles);
    if (sel == m_selection)
        return;
    m_selection = sel;
    if (m_link && !m_scene.isEmpty())
        m_link->post(cmd::editedObjectsSet(m_scene, m_selection));
    emit selectionChanged(m_selection, false);
}

bool SceneSession::selectAndReveal(int handle)
{
    if (!m_model->contains(handle))
        return false;
    if (m_link && !m_scene.isEmpty() && m_selection != QList<int>{handle})
        m_link->post(cmd::editedObjectsSet(m_scene, {handle}));
    applySelectionFromEngine({handle});
    return true;
}

// ---------------------------------------------------------------------------
// Structural edits

void SceneSession::structural(const QString &label, const std::function<void()> &mutations, Done done,
                              bool clearSelectionAfter, bool readBeforeEnd)
{
    if (!m_link || m_scene.isEmpty()) {
        done();
        return;
    }
    m_link->send(cmd::beginTree(label));
    mutations();
    if (readBeforeEnd) {
        // create / move / copy / paste (§4.1, §4.3, §4.4):
        // BEGIN, mutations, GET_EX, END, STACK GET
        sendTreeRead();
        m_link->send(cmd::endTree());
        requestUndoStack(done);
    } else {
        // group / ungroup / delete / merge / split (§4.5, §4.6, §4.8):
        // BEGIN, mutations, END, STACK GET, GET_EX
        m_link->send(cmd::endTree());
        refreshUndoStack();
        sendTreeRead(done);
    }
    if (clearSelectionAfter) {
        m_selection.clear();
        m_link->post(cmd::editedObjectsSet(m_scene, {}));
        emit selectionChanged(m_selection, false);
    }
}

void SceneSession::createContainer(TreePos pos, int target, const QString &label)
{
    enqueue([this, pos, target, label](Done done) {
        if (!m_link || m_scene.isEmpty())
            return done();
        const QString scene = m_scene;
        m_link->send(cmd::beginTree(label));
        m_link->send(cmd::treeCreate(scene, pos, target), this, [this, done](const EngineReply &r) {
            // The NAME SET needs the new handle; never splice an ERROR reply.
            // The GUI names new containers "group" (engine default: noname).
            if (const auto h = reply::toHandle(r))
                m_link->post(cmd::nameSet(h->mid(1).toInt(), QStringLiteral("group")));
            else
                emit errorMessage(tr("Create container failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
            // Always close the bracket.
            sendTreeRead();
            m_link->send(cmd::endTree());
            requestUndoStack(done);
        });
    });
}

void SceneSession::createAboveSelection()
{
    // No selection: first at root (CREATE TOP); else before the first selected.
    createContainer(TreePos::Top, m_selection.isEmpty() ? 0 : m_selection.first());
}

void SceneSession::createAtEnd(const QString &label)
{
    const int last = m_model->lastRootHandle();
    if (last)
        createContainer(TreePos::Bottom, last, label);
    else
        createContainer(TreePos::Top, 0, label);
}

void SceneSession::moveContainers(const QList<int> &handlesIn, int target, TreePos pos, DropMode mode)
{
    QList<int> handles = topLevelOnly(orderedSelection(handlesIn));
    // A container cannot go into itself or its own subtree; a copy can be placed next to its
    // original (the duplicate, E§2.4).
    const bool beside = mode == DropMode::Copy && pos != TreePos::Right;
    QList<int> valid;
    for (int h : handles)
        if ((h != target || beside) && !m_model->isAncestor(h, target))
            valid.append(h);
    if (valid.isEmpty() || !target)
        return;
    // Keep the dragged order: TOP inserts each before the target in order;
    // BOTTOM / RIGHT insert right after / as first child, so go backwards.
    QList<int> order = valid;
    // Sort by tree order first.
    const QList<int> all = m_model->handlesInOrder();
    std::sort(order.begin(), order.end(), [&all](int a, int b) { return all.indexOf(a) < all.indexOf(b); });
    if (pos != TreePos::Top)
        std::reverse(order.begin(), order.end());
    enqueue([this, order, target, pos, mode](Done done) {
        const QString scene = m_scene;
        structural(
            QStringLiteral("Create Containers"),
            [this, order, target, pos, mode, scene] {
                for (int h : order) {
                    switch (mode) {
                    case DropMode::Move:
                        m_link->post(cmd::treeMove(scene, h, target, pos));
                        break;
                    case DropMode::Copy:
                        m_link->post(cmd::treeCopy(scene, h, target, pos));
                        break;
                    case DropMode::MoveKeepWorld:
                        m_link->post(cmd::treeAccumMove(scene, h, target, pos));
                        break;
                    }
                }
            },
            done, false, true);
    });
}

void SceneSession::moveContainersToEnd(const QList<int> &handles, DropMode mode)
{
    // "Empty area below the last row": BOTTOM relative to the last root container (§4.3).
    const int last = m_model->lastRootHandle();
    if (!last)
        return;
    QList<int> list = handles;
    if (mode != DropMode::Copy)
        list.removeAll(last); // it is there already; its copy goes after it
    if (list.isEmpty())
        return;
    moveContainers(list, last, TreePos::Bottom, mode);
}

void SceneSession::copyToClipboard(const QList<int> &handles)
{
    m_clipboard = topLevelOnly(orderedSelection(handles));
    m_clipboardScene = m_clipboard.isEmpty() ? QString() : m_scene;
    m_clipboardCut = false; // nothing is sent until paste (§4.4)
    emit clipboardChanged();
}

void SceneSession::cutToClipboard(const QList<int> &handles)
{
    m_clipboard = topLevelOnly(orderedSelection(handles));
    m_clipboardScene = m_clipboard.isEmpty() ? QString() : m_scene;
    m_clipboardCut = true;
    emit clipboardChanged();
}

void SceneSession::invalidateClipboard(const QString &scene)
{
    if (m_clipboard.isEmpty() || (!scene.isEmpty() && scene != m_clipboardScene))
        return;
    m_clipboard.clear();
    m_clipboardScene.clear();
    m_clipboardCut = false;
    emit clipboardChanged();
}

void SceneSession::paste()
{
    if (m_clipboard.isEmpty() || m_scene.isEmpty())
        return;
    const QString srcScene = m_clipboardScene;
    const bool cut = m_clipboardCut;
    if (srcScene == m_scene || srcScene.isEmpty()) {
        QList<int> src;
        for (int h : std::as_const(m_clipboard))
            if (m_model->contains(h))
                src.append(h);
        if (src.isEmpty())
            return;
        if (cut) {
            m_clipboard.clear(); // a cut pastes once
            m_clipboardCut = false;
            emit clipboardChanged();
        }
        enqueue([this, src, srcScene, cut](Done done) { pasteResolved(src, srcScene, cut, done); });
        return;
    }
    // Another scene's containers (E§2.2): check they still exist (E§2.5).
    const QList<int> candidates = m_clipboard;
    if (cut) {
        m_clipboard.clear();
        m_clipboardCut = false;
        emit clipboardChanged();
    }
    enqueue([this, candidates, srcScene, cut](Done done) {
        auto valid = std::make_shared<QList<int>>();
        auto remaining = std::make_shared<int>(int(candidates.size()));
        const int gen = m_generation;
        for (int h : candidates) {
            m_link->send(cmd::objectTypeGet(h), this, [this, h, valid, remaining, gen, srcScene, cut, candidates, done](const EngineReply &r) {
                if (r.ok() && r.trimmed() == QLatin1String("CONTAINER"))
                    valid->append(h);
                if (--*remaining > 0 || gen != m_generation)
                    return;
                QList<int> ordered;
                for (int c : candidates)
                    if (valid->contains(c))
                        ordered.append(c);
                if (ordered.isEmpty()) {
                    emit errorMessage(tr("The copied containers no longer exist (their scene was closed or reloaded)."));
                    invalidateClipboard(srcScene);
                    return done();
                }
                pasteResolved(ordered, srcScene, cut, done);
            });
        }
    });
}

void SceneSession::pasteResolved(const QList<int> &src, const QString &srcScene, bool cut, Done done)
{
    if (!m_link || m_scene.isEmpty() || src.isEmpty())
        return done();
    const QString scene = m_scene;
    const bool crossScene = !srcScene.isEmpty() && srcScene != scene;
    int target = m_selection.isEmpty() ? 0 : m_selection.first();
    TreePos pos = TreePos::Right; // first child of the selected container (E§2.3)
    if (!target) {
        target = m_model->lastRootHandle(); // after the last root container
        pos = TreePos::Bottom;
    }
    // BOTTOM / RIGHT insert right after the target: go backwards to keep the order.
    QList<int> order = src;
    std::reverse(order.begin(), order.end());
    auto verb = [this, scene, cut](int h, int dst, TreePos p) {
        m_link->post(cut ? cmd::treeMove(scene, h, dst, p) : cmd::treeCopy(scene, h, dst, p));
    };
    auto finish = [this, crossScene, cut, srcScene, done] {
        sendTreeRead();
        m_link->send(cmd::endTree());
        requestUndoStack([this, crossScene, cut, srcScene, done] {
            if (crossScene && cut)
                emit otherSceneChanged(srcScene); // the source scene gets no notification
            done();
        });
    };
    m_link->send(cmd::beginTree(QStringLiteral("Create Containers")));
    if (target) {
        for (int h : order)
            verb(h, target, pos);
        finish();
        return;
    }
    // Empty destination scene: no target to name (E§2.3). One bracket with a
    // helper container: CREATE TOP -> #h, COPY/MOVE ... #h BOTTOM, delete #h.
    m_link->send(cmd::treeCreate(scene, TreePos::Top), this, [this, scene, order, verb, finish](const EngineReply &r) {
        const auto h = reply::toHandle(r);
        if (!h) {
            emit errorMessage(tr("Paste failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
            finish();
            return;
        }
        const int helper = h->mid(1).toInt();
        for (int c : order)
            verb(c, helper, TreePos::Bottom);
        m_link->post(cmd::deleteContainers(scene, {helper}));
        finish();
    });
}

void SceneSession::duplicate(const QList<int> &handlesIn)
{
    const QList<int> handles = topLevelOnly(orderedSelection(handlesIn));
    if (handles.isEmpty())
        return;
    enqueue([this, handles](Done done) {
        if (!m_link || m_scene.isEmpty())
            return done();
        const QString scene = m_scene;
        auto copies = std::make_shared<QList<int>>();
        m_link->send(cmd::beginTree(QStringLiteral("Create Containers")));
        for (int h : handles)
            m_link->send(cmd::treeCopy(scene, h, h, TreePos::Bottom), this, [copies](const EngineReply &r) {
                if (const auto c = reply::toHandle(r))
                    copies->append(c->mid(1).toInt());
            });
        sendTreeRead();
        m_link->send(cmd::endTree());
        requestUndoStack([this, copies, done] {
            selectedAfterRead(*copies);
            done();
        });
    });
}

void SceneSession::selectedAfterRead(const QList<int> &handles)
{
    QList<int> known;
    for (int h : handles)
        if (m_model->contains(h))
            known.append(h);
    if (known.isEmpty())
        return;
    m_selection = known;
    if (m_link)
        m_link->post(cmd::editedObjectsSet(m_scene, m_selection));
    emit selectionChanged(m_selection, true);
}

void SceneSession::containerEdit(const QList<int> &handles, const QString &label, const QStringList &mutations,
                                 bool rereadTree, std::function<void()> after)
{
    if (handles.isEmpty())
        return;
    enqueue([this, handles, label, mutations, rereadTree, after](Done done) {
        property(handles, label, mutations,
                 [done, after] {
                     if (after)
                         after();
                     done();
                 },
                 rereadTree);
    });
}

void SceneSession::treeBracket(const QString &label, const QStringList &mutations, std::function<void()> after)
{
    enqueue([this, label, mutations, after](Done done) {
        structural(
            label,
            [this, mutations] {
                for (const QString &m : mutations)
                    m_link->send(m);
            },
            [done, after] {
                if (after)
                    after();
                done();
            },
            false, false);
    });
}

void SceneSession::deleteContainers(const QList<int> &handlesIn)
{
    const QList<int> handles = orderedSelection(handlesIn);
    if (handles.isEmpty())
        return;
    enqueue([this, handles](Done done) {
        const QString scene = m_scene;
        structural(
            QStringLiteral("Delete Container(s)"),
            [this, handles, scene] { m_link->post(cmd::deleteContainers(scene, handles)); }, done, true, false);
    });
}

void SceneSession::group(const QList<int> &handlesIn)
{
    // The selection, in EDITED_OBJECTS order (primary first).
    const QList<int> handles = orderedSelection(handlesIn);
    if (handles.isEmpty())
        return;
    enqueue([this, handles](Done done) {
        const QString scene = m_scene;
        structural(QStringLiteral("Group"), [this, handles, scene] { m_link->post(cmd::group(scene, handles)); },
                   done, true, false);
    });
}

void SceneSession::ungroup(const QList<int> &handlesIn)
{
    QList<int> handles;
    for (int h : orderedSelection(handlesIn)) {
        const SceneTreeRow *r = m_model->row(h);
        if (r && r->hasChildren())
            handles.append(h);
    }
    if (handles.isEmpty())
        return;
    enqueue([this, handles](Done done) {
        const QString scene = m_scene;
        structural(
            QStringLiteral("Ungroup"),
            [this, handles, scene] {
                for (int h : handles)
                    m_link->post(cmd::ungroup(scene, h));
            },
            done, false, false);
    });
}

void SceneSession::merge(int handle, bool actionsAndEvents, bool newDirector)
{
    const SceneTreeRow *r = m_model->row(handle);
    // Merge only makes sense for containers with children (§4.8).
    if (!r || !r->hasChildren() || r->merged())
        return;
    enqueue([this, handle, actionsAndEvents, newDirector](Done done) {
        structural(QStringLiteral("Merge"), [this, handle, actionsAndEvents, newDirector] {
            m_link->post(cmd::merge(handle, actionsAndEvents, newDirector));
        }, done, false, false);
        m_link->send(cmd::dataEx(handle));
    });
}

void SceneSession::split(int handle, bool toExistingDirectors)
{
    const SceneTreeRow *r = m_model->row(handle);
    if (!r || !r->merged())
        return;
    enqueue([this, handle, toExistingDirectors](Done done) {
        structural(QStringLiteral("Split"), [this, handle, toExistingDirectors] { m_link->post(cmd::split(handle, toExistingDirectors)); },
                   done, false, false);
        m_link->send(cmd::dataEx(handle));
    });
}

void SceneSession::mergeDefault(int handle)
{
    if (!m_link)
        return;
    // MS§3.2: M, M_TO_SUBDIR, M_W_ACT_EVENTS, M_W_ACT_EVENTS_TO_SUBDIR; unknown → with actions & events.
    m_link->send(QStringLiteral("CONFIGURATION*MERGE_MODE GET"), this, [this, handle](const EngineReply &r) {
        const QString mode = r.ok() ? r.payload.trimmed() : QString();
        const bool plain = mode == QLatin1String("M") || mode == QLatin1String("M_TO_SUBDIR");
        merge(handle, !plain, !mode.endsWith(QLatin1String("_TO_SUBDIR")));
    });
}

void SceneSession::splitDefault(int handle)
{
    if (!m_link)
        return;
    m_link->send(QStringLiteral("CONFIGURATION*SPLIT_MODE GET"), this, [this, handle](const EngineReply &r) {
        split(handle, r.ok() && r.payload.trimmed() == QLatin1String("S_TO_EXISTING_DIR"));
    });
}

// ---------------------------------------------------------------------------
// Property edits

void SceneSession::property(const QList<int> &handles, const QString &label, const QStringList &mutations, Done done,
                            bool rereadTree)
{
    if (!m_link || m_scene.isEmpty() || handles.isEmpty()) {
        done();
        return;
    }
    QStringList locs;
    for (int h : handles)
        locs << cmd::loc(h);
    m_link->send(cmd::rememberStart(locs, label));
    for (const QString &m : mutations)
        m_link->post(m);
    m_link->post(cmd::rememberEnd());
    if (rereadTree) {
        refreshUndoStack();
        sendTreeRead(done);
    } else {
        requestUndoStack(done);
    }
}

void SceneSession::rename(const QList<int> &handlesIn, const QString &nameIn)
{
    const QList<int> handles = orderedSelection(handlesIn);
    const QString name = cmd::sanitizeName(nameIn);
    if (handles.isEmpty() || name.isEmpty())
        return;
    enqueue([this, handles, name](Done done) {
        QStringList mutations;
        QHash<int, QString> names;
        // With several containers a '#' numbers them (docs).
        const bool number = handles.size() > 1 && name.contains(u'#');
        int i = 1;
        for (int h : handles) {
            QString n = number ? QString(name).replace(u'#', QString::number(i++)) : name;
            mutations << cmd::nameSet(h, n);
            names.insert(h, n);
        }
        property(handles, QStringLiteral("Rename Container"), mutations, done, false);
        // The engine stores spaces as '_' (§8): read the rows back.
        for (int h : handles) {
            m_link->send(cmd::dataEx(h), this, [this, h](const EngineReply &r) {
                if (r.ok())
                    m_model->applyContainerData(h, parseDataEx(r.payload));
            });
        }
    });
}

void SceneSession::setActive(const QList<int> &handlesIn, bool on)
{
    QList<int> handles;
    for (int h : orderedSelection(handlesIn))
        if (m_model->row(h) && m_model->row(h)->active != on)
            handles.append(h);
    if (handles.isEmpty())
        return;
    enqueue([this, handles, on](Done done) {
        QStringList mutations;
        for (int h : handles) {
            mutations << cmd::activeSet(h, on);
            m_model->setActive(h, on);
        }
        property(handles, on ? QStringLiteral("Showing Container") : QStringLiteral("Hiding Container"), mutations,
                 done, false);
    });
}

void SceneSession::setLocked(const QList<int> &handlesIn, bool on)
{
    QList<int> handles;
    for (int h : orderedSelection(handlesIn))
        if (m_model->row(h) && m_model->row(h)->locked != on)
            handles.append(h); // the GUI sent nothing when all were already locked
    if (handles.isEmpty())
        return;
    enqueue([this, handles, on](Done done) {
        QStringList mutations;
        for (int h : handles) {
            mutations << cmd::lockSet(h, on);
            m_model->setLocked(h, on);
        }
        property(handles, on ? QStringLiteral("Locking Container") : QStringLiteral("Unlocking Container"), mutations,
                 done, false);
    });
}

void SceneSession::setOpen(int handle, bool open)
{
    const SceneTreeRow *r = m_model->row(handle);
    if (!m_link || !r || !r->hasChildren() || (r->open == 1) == open)
        return;
    m_model->setOpen(handle, open ? 1 : 0);
    m_link->post(cmd::openSet(handle, open)); // no undo, no re-read (§4.9)
}

void SceneSession::expandAll()
{
    if (!m_link || m_scene.isEmpty() || m_model->containerCount() == 0)
        return; // nothing on an empty scene
    m_link->post(cmd::treeOpenAll(m_scene));
    sendTreeRead();
}

void SceneSession::collapseAll()
{
    if (!m_link || m_scene.isEmpty() || m_model->containerCount() == 0)
        return;
    m_link->post(cmd::treeCollapseAll(m_scene));
    sendTreeRead();
}

void SceneSession::openSubtree(int handle)
{
    const SceneTreeRow *r = m_model->row(handle);
    if (!m_link || m_scene.isEmpty() || !r || !r->hasChildren())
        return;
    m_link->post(m_scene + QStringLiteral("*TREE OPEN_ALL ") + cmd::loc(handle));
    sendTreeRead();
}

void SceneSession::collapseSubtree(int handle)
{
    QList<int> list{handle};
    list += m_model->descendants(handle);
    for (int h : std::as_const(list))
        setOpen(h, false);
}

// ---------------------------------------------------------------------------
// Adding properties

void SceneSession::propertyAndRefresh(const QList<int> &handles, const QString &label, const QStringList &mutations,
                                      Done done)
{
    // REMEMBER bracket, then the row refresh (DATA_EX GET 1), the undo stack,
    // and a tree re-read: plugins can restructure the subtree (Toggle,
    // Control*) or the parent, so we always re-read (§5.1, ui §5.2).
    if (!m_link || m_scene.isEmpty() || handles.isEmpty()) {
        done();
        return;
    }
    QStringList locs;
    for (int h : handles)
        locs << cmd::loc(h);
    m_link->send(cmd::rememberStart(locs, label));
    for (const QString &m : mutations)
        m_link->post(m);
    m_link->post(cmd::rememberEnd());
    for (int h : handles)
        m_link->send(cmd::dataEx(h));
    refreshUndoStack();
    sendTreeRead(done);
}

bool SceneSession::dropMediaAsset(int target, int channel)
{
    if (media::isImage(channel)) {
        // The editor offers an Image channel as DVE only (image-channels.md IC§5).
        emit errorMessage(tr("Image channels work as DVE only"));
        return false;
    }
    if (!m_link || m_scene.isEmpty() || channel < 1 || channel > media::GfxPictureBase + 32) // Live 1 … 32, Clip 33 … 64, GFX 65 … 96 (media::liveChannelOf)
        return false;
    const bool v4 = m_renderEngine != QLatin1String("V3");
    auto apply = [this, channel, v4](int c, std::function<void()> after) {
        const QStringList cmds = media::textureDrop(c, channel, v4);
        for (qsizetype i = 0; i + 1 < cmds.size(); ++i)
            m_link->post(cmds[i]);
        m_link->send(cmds.last(), this, [this, after](const EngineReply &r) {
            if (!r.ok())
                emit errorMessage(r.errorReason); // "Media asset is already used as DVE!" (LI§2.1)
            after();
        });
    };
    if (target > 0) {
        enqueue([this, target, apply](Done done) {
            const QString c = cmd::loc(target);
            m_link->send(cmd::rememberStart({c}, QStringLiteral("Add Media Asset")));
            apply(target, [this, target, done] {
                m_link->post(cmd::rememberEnd());
                refreshUndoStack();
                m_link->send(cmd::dataEx(target));
                sendTreeRead(done);
            });
        });
        return true;
    }
    enqueue([this, channel, v4, apply](Done done) {
        const QString scene = m_scene;
        const int last = m_model->lastRootHandle();
        m_link->send(cmd::beginTree(QStringLiteral("Create Container with Media Asset")));
        const QString create = last ? cmd::treeCreate(scene, TreePos::Bottom, last) : cmd::treeCreate(scene, TreePos::Top);
        m_link->send(create, this, [this, scene, channel, v4, apply, done](const EngineReply &r) {
            const auto h = reply::toHandle(r);
            auto finish = [this, done] {
                sendTreeRead();
                m_link->send(cmd::endTree());
                requestUndoStack(done);
                m_selection.clear();
                m_link->post(cmd::editedObjectsSet(m_scene, {}));
                emit selectionChanged(m_selection, false);
            };
            if (!h || scene != m_scene) {
                emit errorMessage(tr("Create container failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
                finish();
                return;
            }
            const int c = h->mid(1).toInt();
            m_link->post(cmd::nameSet(c, media::channelLabel(channel))); // Live<n> / Clip<n>
            if (!v4) {
                apply(c, finish); // V3: the texture alone draws as an image quad of the picture's aspect (RP§13)
                return;
            }
            // V4: a rectangle carries the picture, scaled to the channel's aspect as an image drop is (§5.2).
            m_link->post(cmd::loc(c) + QStringLiteral("*GEOM SET BUILT_IN*GEOM*RECT"));
            apply(c, [this, c, scene, channel, finish] {
                m_link->send(media::propertyGet(scene, channel, QStringLiteral("RESOLUTION")), this, [this, c, finish](const EngineReply &s) {
                    const QStringList wh = reply::toText(s).value_or(QString()).split(u' ', Qt::SkipEmptyParts);
                    const int w = wh.value(0).toInt(), hgt = wh.value(1).toInt();
                    if (w > 0 && hgt > 0)
                        for (const QString &m : cmd::imageScaling(c, w, hgt))
                            m_link->post(m);
                    finish();
                });
            });
        });
    });
    return true;
}

void SceneSession::addProperty(const QList<int> &handlesIn, const PropertySource &src)
{
    const QList<int> handles = orderedSelection(handlesIn);
    if (handles.isEmpty())
        return;
    if (src.kind == PropertySource::Kind::MediaAsset) {
        for (int h : handles)
            dropMediaAsset(h, media::liveChannelOf(src.id));
        return;
    }
    if (!src.valid()) {
        emit errorMessage(tr("%1 cannot be added to a container (not specified yet).").arg(src.id));
        return;
    }
    enqueue([this, handles, src](Done done) {
        QStringList mutations;
        for (int h : handles)
            mutations << cmd::addProperty(h, src);
        // A function can build directors and channels when added (Toggle, TL§1.2): the stage too.
        const bool function = src.id.contains(QLatin1String("FUNCTION*"));
        propertyAndRefresh(handles, src.undoLabel(), mutations, [this, function, done] {
            if (function)
                emit stageMayHaveChanged();
            done();
        });
    });
}

void SceneSession::addPropertyInNewContainer(const PropertySource &src, const QString &name)
{
    if (!m_link || m_scene.isEmpty())
        return;
    if (src.kind == PropertySource::Kind::MediaAsset) {
        dropMediaAsset(0, media::liveChannelOf(src.id));
        return;
    }
    if (!src.valid()) {
        emit errorMessage(tr("%1 cannot be added to a container (not specified yet).").arg(src.id));
        return;
    }
    enqueue([this, src, name](Done done) {
        const QString scene = m_scene;
        const int last = m_model->lastRootHandle();
        m_link->send(cmd::beginTree(QStringLiteral("Create Container with ") + src.undoLabel().section(u' ', 1)));
        const QString create = last ? cmd::treeCreate(scene, TreePos::Bottom, last) : cmd::treeCreate(scene, TreePos::Top);
        m_link->send(create, this, [this, scene, src, name, done](const EngineReply &r) {
            const auto h = reply::toHandle(r);
            auto finish = [this, done] {
                sendTreeRead();
                m_link->send(cmd::endTree());
                requestUndoStack(done);
                m_selection.clear();
                m_link->post(cmd::editedObjectsSet(m_scene, {}));
                emit selectionChanged(m_selection, false);
            };
            if (!h || scene != m_scene) {
                emit errorMessage(tr("Create container failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
                finish();
                return;
            }
            const int c = h->mid(1).toInt();
            if (!name.isEmpty())
                m_link->post(cmd::nameSet(c, name));
            const QStringList adds = cmd::addProperty(c, src);
            for (qsizetype k = 0; k + 1 < adds.size(); ++k)
                m_link->post(adds[k]);
            if (adds.isEmpty()) {
                finish();
                return;
            }
            m_link->send(adds.last(), this, [this, src, finish](const EngineReply &a) {
                if (a.error)
                    emit errorMessage(tr("%1 not added: %2").arg(src.id, a.errorReason));
                finish();
            });
        });
    });
}

void SceneSession::deleteProperty(int handle, const TreeItem &item)
{
    const QString path = item.propertyPath();
    if (!item.deletable() || path.isEmpty() || !m_model->contains(handle))
        return;
    enqueue([this, handle, path](Done done) {
        // Label "Delete <TYPE>" (§3.1), e.g. "Delete MATERIAL_DEFINITION".
        propertyAndRefresh({handle}, QStringLiteral("Delete ") + path.section(u'*', 0, 0),
                           {cmd::deleteProperty(handle, path)}, done);
    });
}

void SceneSession::copyProperty(int srcHandle, const TreeItem &item, int dstHandle)
{
    // The transformation icon copies the whole transformation (OBC rule, user
    // 2026-11-02): `#dst*TRANSFORMATION SET #src*TRANSFORMATION`.
    const QString path = item.kind == TreeItem::Kind::Transformation ? QStringLiteral("TRANSFORMATION") : item.propertyPath();
    if (!item.copyable() || path.isEmpty() || srcHandle == dstHandle || !m_model->contains(dstHandle))
        return;
    // The animation icon is dragged to the trash only: the channels belong to the properties
    // of their container and are not copied with them (P-03).
    if (item.kind == TreeItem::Kind::Animation)
        return;
    // "Add Geom" for a geometry icon (§5.1).
    QString label = path.section(u'*', 0, 0).toLower();
    label = label.left(1).toUpper() + label.mid(1);
    enqueue([this, srcHandle, dstHandle, path, label](Done done) {
        propertyAndRefresh({dstHandle}, QStringLiteral("Add ") + label, {cmd::copyProperty(dstHandle, srcHandle, path)},
                           done);
    });
}

bool SceneSession::dropImage(int target, const QString &uuid, const QString &fallbackName)
{
    if (!m_link || m_scene.isEmpty())
        return false;
    // Classic scenes: the image is the container's classic texture (P§6.1, ST§3.5).
    const bool classic = m_renderEngine == QLatin1String("V3");
    if (target > 0) {
        enqueue([this, target, uuid, classic](Done done) {
            const QString c = cmd::loc(target);
            // Two nested brackets, as the original (§5.2).
            m_link->send(cmd::rememberStart({c}, QStringLiteral("Add Image")));
            m_link->send(cmd::rememberStart({c}, QStringLiteral("Add images")));
            if (classic) {
                cmd::sendImageAssignment(m_link, cmd::classicImage(target, uuid), this); // G11
            } else {
                for (const QString &m : cmd::imageMaterial(target, uuid)) {
                    if (cmd::isImageAssignment(m))
                        cmd::sendImageAssignment(m_link, m, this); // G11
                    else
                        m_link->post(m);
                }
            }
            m_link->post(cmd::rememberEnd());
            refreshUndoStack();
            m_link->send(cmd::dataEx(target));
            m_link->post(cmd::rememberEnd());
            refreshUndoStack();
            sendTreeRead(done);
        });
        return true;
    }
    // Onto empty tree space: a new container named after the image (§5.2).
    enqueue([this, uuid, fallbackName, classic](Done done) {
        const QString scene = m_scene;
        const int last = m_model->lastRootHandle();
        m_link->send(cmd::beginTree(QStringLiteral("Create Containers with Image")));
        const QString create = last ? cmd::treeCreate(scene, TreePos::Bottom, last) : cmd::treeCreate(scene, TreePos::Top);
        m_link->send(create, this, [this, scene, uuid, fallbackName, classic, done](const EngineReply &r) {
            const auto h = reply::toHandle(r);
            auto finish = [this, done] {
                sendTreeRead();
                m_link->send(cmd::endTree());
                requestUndoStack(done);
                // After a drop that creates a container the GUI clears the selection.
                m_selection.clear();
                m_link->post(cmd::editedObjectsSet(m_scene, {}));
                emit selectionChanged(m_selection, false);
            };
            if (!h || scene != m_scene) {
                emit errorMessage(tr("Create container failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
                finish();
                return;
            }
            const int c = h->mid(1).toInt();
            m_link->post(cmd::editedObjectsSet(scene, {c}));
            m_link->send(uuid + QStringLiteral("*NAME GET"), this, [this, c, uuid, fallbackName, classic, finish](const EngineReply &n) {
                QString name = reply::toText(n).value_or(QString());
                if (name.isEmpty())
                    name = fallbackName;
                if (!name.isEmpty())
                    m_link->post(cmd::nameSet(c, name));
                m_link->send(cmd::rememberStart({cmd::loc(c)}, QStringLiteral("Add images")));
                if (classic) { // no geometry: the texture alone draws as an image quad of the image's aspect (RP§13)
                    cmd::sendImageAssignment(m_link, cmd::classicImage(c, uuid), this); // G11
                    m_link->post(cmd::rememberEnd());
                    refreshUndoStack();
                    finish();
                    return;
                }
                m_link->post(cmd::loc(c) + QStringLiteral("*GEOM SET BUILT_IN*GEOM*RECT"));
                m_link->send(uuid + QStringLiteral("*SIZE GET"), this, [this, c, finish](const EngineReply &s) {
                    const QStringList wh = reply::toText(s).value_or(QString()).split(u' ', Qt::SkipEmptyParts);
                    bool okW = false, okH = false;
                    const int w = wh.value(0).toInt(&okW);
                    const int hgt = wh.value(1).toInt(&okH);
                    if (okW && okH && w > 0 && hgt > 0) {
                        for (const QString &m : cmd::imageScaling(c, w, hgt))
                            m_link->post(m);
                    }
                    m_link->post(cmd::rememberEnd());
                    refreshUndoStack();
                    finish();
                });
                for (const QString &m : cmd::imageMaterial(c, uuid)) {
                    if (cmd::isImageAssignment(m))
                        cmd::sendImageAssignment(m_link, m, this); // G11
                    else
                        m_link->post(m);
                }
            });
        });
    });
    return true;
}

bool SceneSession::dropGeometry(int target, const QString &uuid, const QString &fallbackName)
{
    if (!m_link || m_scene.isEmpty())
        return false;
    if (target > 0) {
        enqueue([this, target, uuid](Done done) {
            const QString c = cmd::loc(target);
            m_link->send(cmd::rememberStart({c}, QStringLiteral("Add Geom")));
            m_link->send(c + QStringLiteral("*GEOM SET ") + uuid, this, [this, target, done](const EngineReply &r) {
                if (r.error)
                    emit errorMessage(tr("Geometry not assigned: %1").arg(r.errorReason));
                m_link->post(cmd::rememberEnd());
                refreshUndoStack();
                m_link->send(cmd::dataEx(target));
                sendTreeRead(done);
            });
        });
        return true;
    }
    enqueue([this, uuid, fallbackName](Done done) {
        const QString scene = m_scene;
        const int last = m_model->lastRootHandle();
        m_link->send(cmd::beginTree(QStringLiteral("Create Container with Geometry")));
        const QString create = last ? cmd::treeCreate(scene, TreePos::Bottom, last) : cmd::treeCreate(scene, TreePos::Top);
        m_link->send(create, this, [this, scene, uuid, fallbackName, done](const EngineReply &r) {
            const auto h = reply::toHandle(r);
            auto finish = [this, done] {
                sendTreeRead();
                m_link->send(cmd::endTree());
                requestUndoStack(done);
                m_selection.clear();
                m_link->post(cmd::editedObjectsSet(m_scene, {}));
                emit selectionChanged(m_selection, false);
            };
            if (!h || scene != m_scene) {
                emit errorMessage(tr("Create container failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
                finish();
                return;
            }
            const int c = h->mid(1).toInt();
            m_link->send(uuid + QStringLiteral("*NAME GET"), this, [this, c, uuid, fallbackName, finish](const EngineReply &n) {
                QString name = reply::toText(n).value_or(QString());
                if (name.isEmpty())
                    name = fallbackName;
                if (!name.isEmpty())
                    m_link->post(cmd::nameSet(c, name));
                m_link->send(cmd::loc(c) + QStringLiteral("*GEOM SET ") + uuid, this, [this, finish](const EngineReply &g) {
                    if (g.error)
                        emit errorMessage(tr("Geometry not assigned: %1").arg(g.errorReason));
                    finish();
                });
            });
        });
    });
    return true;
}

bool SceneSession::dropAsset(int target, AssetDrop kind, const QString &uuid)
{
    if (!m_link || m_scene.isEmpty() || target <= 0 || uuid.isEmpty())
        return false;
    const bool v3 = m_renderEngine == QLatin1String("V3");
    if (kind == AssetDrop::Material && !v3) {
        emit errorMessage(tr("Classic materials can only be used in Legacy (V3) scenes."));
        return false;
    }
    if (kind == AssetDrop::MaterialDefinition && v3) {
        emit errorMessage(tr("Material definitions can only be used in Modern scenes."));
        return false;
    }
    // One bracket, the checked assignment last, then the row, the undo stack
    // and the tree (as the image and geometry drops).
    auto assign = [this, target](const QString &label, const QStringList &pre, const QString &set, Done done) {
        const QString c = cmd::loc(target);
        m_link->send(cmd::rememberStart({c}, label));
        for (const QString &m : pre)
            m_link->post(m);
        m_link->send(set, this, [this, target, label, done](const EngineReply &r) {
            if (r.error)
                emit errorMessage(tr("%1 failed: %2").arg(label, r.errorReason));
            m_link->post(cmd::rememberEnd());
            refreshUndoStack();
            m_link->send(cmd::dataEx(target));
            sendTreeRead(done);
        });
    };
    const QString c = cmd::loc(target);
    if (kind == AssetDrop::Material || kind == AssetDrop::MaterialDefinition) {
        const QString slot = kind == AssetDrop::Material ? QStringLiteral("MATERIAL") : QStringLiteral("MATERIAL_DEFINITION");
        enqueue([assign, c, slot, uuid](Done done) {
            assign(QStringLiteral("Add Material"), {}, c + u'*' + slot + QStringLiteral(" SET ") + uuid, done);
        });
        return true;
    }
    // Fonts: a font face goes onto Viz Engine text, a classic font onto
    // classic text. A container without that text first gets one (the drop is
    // how a text is made, guide "Text Editor"); a text of the other kind is
    // refused rather than replaced.
    enqueue([this, assign, c, kind, uuid, target](Done done) {
        m_link->send(cmd::dataEx(target), this, [this, assign, c, kind, uuid, done](const EngineReply &r) {
            const ContainerData d = parseDataEx(r.payload);
            QString geom;
            for (const ContainerData::Property &p : d.properties)
                if (p.kind == QLatin1String("GEOM"))
                    geom = p.typeId;
            const QString v4TextId = QStringLiteral("BUILT_IN*GEOM*TEXT");
            const QString classicTextId = QStringLiteral("BUILT_IN*GEOM*CLASSIC_TEXT");
            const bool v4Text = geom == v4TextId;
            const bool classicText = geom == classicTextId;
            if ((kind == AssetDrop::Font && v4Text) || (kind == AssetDrop::FontFace && classicText)) {
                emit errorMessage(kind == AssetDrop::Font
                                      ? tr("Legacy fonts apply to Legacy text; use a font face for Modern text.")
                                      : tr("Font faces apply to Modern text; use a Legacy font for Legacy text."));
                done();
                return;
            }
            QStringList pre;
            if (kind == AssetDrop::FontFace) {
                if (!v4Text)
                    pre << c + QStringLiteral("*GEOM SET ") + v4TextId;
                pre << c + QStringLiteral("*GEOM*EDITOR*SELECT ALL");
                assign(QStringLiteral("Add Font"), pre, c + QStringLiteral("*GEOM*EDITOR*FONT_FACE SET ") + uuid, done);
                return;
            }
            if (!classicText) {
                // A fresh classic text is empty and draws nothing; give it a word.
                pre << c + QStringLiteral("*GEOM SET ") + classicTextId << c + QStringLiteral("*GEOM*TEXT SET Text");
            }
            assign(QStringLiteral("Add Font"), pre, c + QStringLiteral("*GEOM*FONT SET ") + uuid, done);
        });
    });
    return true;
}

// A font dropped on empty tree space: a new bottom container named after the
// font, then the same assignment as a drop onto that row.
bool SceneSession::dropFontAsNewContainer(AssetDrop kind, const QString &uuid, const QString &fallbackName)
{
    if (!m_link || m_scene.isEmpty() || uuid.isEmpty())
        return false;
    enqueue([this, kind, uuid, fallbackName](Done done) {
        const QString scene = m_scene;
        const int last = m_model->lastRootHandle();
        const QString create = last ? cmd::treeCreate(scene, TreePos::Bottom, last) : cmd::treeCreate(scene, TreePos::Top);
        m_link->send(create, this, [this, scene, kind, uuid, fallbackName, done](const EngineReply &r) {
            const auto h = reply::toHandle(r);
            if (!h || scene != m_scene) {
                emit errorMessage(tr("Create container failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
                sendTreeRead(done);
                return;
            }
            const int c = h->mid(1).toInt();
            if (!fallbackName.isEmpty())
                m_link->post(cmd::nameSet(c, fallbackName));
            dropAsset(c, kind, uuid);
            done();
        });
    });
    return true;
}

void SceneSession::saveGeometryAsset(int handle, const QString &path, std::function<void(const QString &, const QString &)> done)
{
    if (!m_link || m_scene.isEmpty() || handle <= 0) {
        if (done)
            done({}, tr("No scene"));
        return;
    }
    // MS§7.1: a pool command on the geometry object; the id must be a GEOM object
    // (never pass an object of another pool, as for materials, MA-3).
    m_link->send(cmd::loc(handle) + QStringLiteral("*GEOM GET"), this, [this, path, done](const EngineReply &g) {
        const QString obj = g.payload.trimmed();
        if (g.error || !obj.startsWith(QLatin1String("GEOM*#"))) {
            if (done)
                done({}, tr("The container has no geometry."));
            return;
        }
        m_link->send(cmd::geometrySave(obj.mid(5), path), this, [done](const EngineReply &r) {
            if (!done)
                return;
            if (r.error)
                done({}, r.errorReason.isEmpty() ? r.payload : r.errorReason);
            else
                done(r.payload.trimmed(), {});
        });
    });
}

void SceneSession::saveMaterialAsset(int handle, bool definition, const QString &path,
                                     std::function<void(const QString &, const QString &)> done)
{
    if (!m_link || m_scene.isEmpty() || handle <= 0) {
        if (done)
            done({}, tr("No scene"));
        return;
    }
    // MA-3: the pool form with the object id read from the container. The id
    // must be of the slot's own kind: a mismatched id crashes the original.
    const QString slot = definition ? QStringLiteral("MATERIAL_DEFINITION") : QStringLiteral("MATERIAL");
    m_link->send(cmd::loc(handle) + u'*' + slot + QStringLiteral(" GET"), this, [this, slot, path, done](const EngineReply &g) {
        const QString obj = g.payload.trimmed();
        const QString prefix = slot + QStringLiteral("*#");
        if (g.error || !obj.startsWith(prefix)) {
            if (done)
                done({}, tr("The container has no %1.").arg(slot == QLatin1String("MATERIAL") ? tr("material") : tr("material definition")));
            return;
        }
        const QString id = obj.mid(slot.size() + 1);
        m_link->send(QStringLiteral("%1 SAVE_AS \"%2\" \"%3\"").arg(slot, id, path), this, [done](const EngineReply &r) {
            if (!done)
                return;
            if (r.error)
                done({}, r.errorReason.isEmpty() ? r.payload : r.errorReason);
            else
                done(r.payload.trimmed(), {});
        });
    });
}

// ---------------------------------------------------------------------------
// Scene editor view drops (§5.4)

void SceneSession::viewDropHover(int x, int y, const QString &typeId)
{
    if (!m_link || m_editor.isEmpty() || m_scene.isEmpty())
        return;
    m_dropX = x;
    m_dropY = y;
    m_dropType = typeId;
    if (m_dropOutstanding) {
        m_dropHasPending = true; // throttled: at most one request in flight
        return;
    }
    m_dropOutstanding = true;
    m_dropHasPending = false;
    const int gen = m_generation;
    m_link->send(cmd::editorDrop(m_editor, x, y, typeId), this, [this, gen](const EngineReply &r) {
        if (gen != m_generation)
            return;
        m_dropOutstanding = false;
        const auto h = reply::toHandle(r);
        const int target = h ? h->mid(1).toInt() : 0;
        if (target != m_viewDropTarget) {
            m_viewDropTarget = target;
            emit viewDropTargetChanged(target);
        }
        if (m_dropHasPending)
            viewDropHover(m_dropX, m_dropY, m_dropType);
    });
}

void SceneSession::viewDropCancel()
{
    if (!m_link || m_editor.isEmpty())
        return;
    m_dropHasPending = false;
    m_link->send(cmd::editorDropEnd(m_editor));
    m_viewDropTarget = 0;
    emit viewDropTargetChanged(0);
}

void SceneSession::viewDrop(int x, int y, const PropertySource &src)
{
    if (!m_link || m_editor.isEmpty() || m_scene.isEmpty())
        return;
    // Make sure the release position was asked for.
    if (m_dropHasPending || (x != m_dropX || y != m_dropY)) {
        m_dropHasPending = false;
        m_dropOutstanding = true;
        const int gen = m_generation;
        m_link->send(cmd::editorDrop(m_editor, x, y, src.id), this, [this, gen](const EngineReply &r) {
            if (gen != m_generation)
                return;
            m_dropOutstanding = false;
            const auto h = reply::toHandle(r);
            m_viewDropTarget = h ? h->mid(1).toInt() : 0;
        });
    }
    const int gen = m_generation;
    m_link->send(cmd::editorDropEnd(m_editor), this, [this, gen, x, y, src](const EngineReply &) {
        if (gen != m_generation)
            return;
        // Replies arrive in order: m_viewDropTarget is the container under the
        // release point now.
        const int target = m_viewDropTarget;
        m_viewDropTarget = 0;
        emit viewDropTargetChanged(0);
        if (!target)
            return;
        m_link->send(cmd::dataEx(target));
        m_link->send(cmd::editorUnproject(m_editor, x, y));
        addProperty({target}, src);
    });
}

// ---------------------------------------------------------------------------
// Search (§4.10)

void SceneSession::search(const QString &text, bool matchCase, bool exact, bool regex, const QString &mode)
{
    if (!m_link || m_scene.isEmpty() || text.isEmpty())
        return;
    const QString pattern = cmd::searchPattern(text, exact, regex);
    const QString scene = m_scene;
    const int gen = m_generation;
    const bool newPattern = pattern != m_lastSearchPattern;
    if (mode == QLatin1String("FIRST") || mode == QLatin1String("ALL") || newPattern)
        m_link->send(cmd::searchReset(scene));
    m_lastSearchPattern = pattern;
    // NEXT/PREVIOUS on a pattern the engine has not seen start with FIRST.
    const QString m = (newPattern && mode != QLatin1String("ALL") && mode != QLatin1String("LAST"))
                          ? QStringLiteral("FIRST")
                          : mode;
    m_link->send(cmd::searchRegex(scene, m, pattern, !matchCase), this, [this, gen, scene](const EngineReply &r) {
        if (gen != m_generation)
            return;
        const QList<int> hits = r.ok() ? parseHandles(r.payload) : QList<int>{};
        // The engine selects the hit itself; re-read and reveal it.
        sendTreeRead([this, hits, scene, gen] {
            if (gen != m_generation)
                return;
            if (!hits.isEmpty())
                revealAndSelect(hits);
            m_link->send(cmd::searchResultGet(scene), this, [this, hits, gen](const EngineReply &c) {
                if (gen != m_generation)
                    return;
                emit searchFinished(reply::toInt(c).value_or(int(hits.size())), hits);
            });
        });
    });
}

} // namespace obc
