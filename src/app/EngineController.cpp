#include "EngineController.h"

#include "EngineBackend.h"
#include "engine/SceneCloseSequence.h"
#include "model/SceneLifecycle.h"
#include "platform/EngineHost.h"

#include <QGuiApplication>
#include <QCoreApplication>
#include <QLoggingCategory>
#include <QEventLoop>
#include <QTimer>
#include <QRegularExpression>
#include <QSettings>

namespace obc {

Q_LOGGING_CATEGORY(lcApp, "obc.app")

std::unique_ptr<CommandBackend> EngineController::makeBackend()
{
    // SM§2: every engine on the wire — Viz.exe or obc-renderer — is the one EngineBackend.
    return std::make_unique<EngineBackend>();
}

EngineController::EngineController(QObject *parent)
    : QObject(parent)
{
    CommandBackend *b = m_backend.get();
    connect(b, &CommandBackend::connected, this, &EngineController::onConnected);
    connect(b, &CommandBackend::disconnected, this, [this] {
        // SL§6.2: every model is cleared as if all scenes were closed; the saved
        // ones are remembered for the reopen offer after a restart (SL§6.3).
        m_lastOpenUuids.clear();
        for (const OpenScene &o : std::as_const(m_open))
            if (o.saved() && o.owned() && !m_lastOpenUuids.contains(o.uuid))
                m_lastOpenUuids << o.uuid;
        m_editor.clear();
        m_scene.clear();
        m_open.clear();
        emit openScenesChanged();
        m_session.setScene(QString(), false);
        m_stage.setScene(QString());
        m_playback.reset();
        m_loadBusy.failAny(QStringLiteral("Scene load interrupted: disconnected from the engine"));
        emit connectionChanged(false, QStringLiteral("Disconnected from engine"));
        emit sceneChanged({}, {}, {});
    });
    connect(b, &CommandBackend::connectionError, this, [this](const QString &msg) {
        if (!m_backend->isConnected())
            emit connectionChanged(false, QStringLiteral("Engine: %1").arg(msg));
    });
    connect(b, &CommandBackend::handshakeFinished, this, &EngineController::onHandshake);
    connect(b, &CommandBackend::handshakeFailed, this,
            [this](const QString &e) { emit errorMessage(QStringLiteral("Engine handshake failed: %1").arg(e)); });
    connect(b, &CommandBackend::information, this, &EngineController::engineInformation);
    connect(b, &CommandBackend::information, &m_loadBusy, &SceneLoadBusy::information);
    connect(b, &CommandBackend::informationEnd, this, &EngineController::engineInformationEnd);
    // Tree notifications (id-0 COMMAND …) are handled by the SceneSession.
    connect(b, &CommandBackend::engineCommand, this,
            [](const QString &cmd) { qCDebug(lcApp) << "engine command:" << cmd; });
    connect(b, &CommandBackend::commandRefused, this, [this](const QString &cmd, const QString &why) {
        emit errorMessage(QStringLiteral("Refused to send \"%1\": %2").arg(cmd.left(80), why));
    });
    connect(b, &CommandBackend::statusMessage, this, [this](const QString &t) { emit statusMessage(t, 5000); });
    connect(b, &CommandBackend::sceneViewReady, this, &EngineController::onViewReady);
    connect(b, &CommandBackend::sceneViewFailed, this, [this](const QString &message) {
        emit engineBlocked(message);
    });
    // NB§1.4: pushed state is an addition; the dirty flag follows at once.
    connect(b, &CommandBackend::stateChanged, this, [this](const BackendState &st) {
        if (st.dirty && !st.scene.isEmpty()) {
            OpenScene *o = findOpen(st.scene);
            if (o && o->dirty != *st.dirty) {
                o->dirty = *st.dirty;
                emit dirtyChanged(st.scene, o->dirty);
                emit openScenesChanged();
            }
        }
    });
    if (auto *eb = qobject_cast<EngineBackend *>(b)) {
        connect(eb, &EngineBackend::rendererStateChanged, this, [this](EngineBackend::RendererState st, const QString &text) {
            emit rendererStateChanged(int(st), text);
            if (st != EngineBackend::RendererState::Running)
                emit connectionChanged(false, text);
        });
        connect(eb, &EngineBackend::recoverableScenes, this, &EngineController::recoverOffered);
        connect(eb, &EngineBackend::rendererRestarted, this, [this] {
            if (!m_lastOpenUuids.isEmpty())
                emit reopenOffered(m_lastOpenUuids);
        });
    }
    connect(&m_session, &SceneSession::errorMessage, this, &EngineController::errorMessage);
    // Stage edits refresh the scene's undo stack; our own undo / redo re-reads the stage (A§9).
    m_stage.setStackRefresher([this] { m_session.refreshUndoStack(); });
    connect(&m_session, &SceneSession::undoRedoApplied, &m_stage, &anim::StageSession::notifyUndoRedo);
    connect(&m_session, &SceneSession::stageMayHaveChanged, &m_stage, &anim::StageSession::scheduleRefresh);
    connect(&m_session, &SceneSession::undoRedoApplied, this, &EngineController::queryRenderEngine);
    connect(&m_session, &SceneSession::statusMessage, this,
            [this](const QString &t) { emit statusMessage(t, 4000); });

    // M6 dirty flag (E§3.3): no broadcast announces it. Poll after our own
    // edits, on UNDO_REDO UPDATE and every 2 s while the app is active.
    m_dirtySoon = new QTimer(this);
    m_dirtySoon->setSingleShot(true);
    m_dirtySoon->setInterval(300);
    connect(m_dirtySoon, &QTimer::timeout, this, &EngineController::pollDirty);
    m_dirtyPoll = new QTimer(this);
    m_dirtyPoll->setInterval(2000);
    connect(m_dirtyPoll, &QTimer::timeout, this, [this] {
        if (QGuiApplication::applicationState() == Qt::ApplicationActive)
            pollDirty();
    });
    m_dirtyPoll->start();
    connect(&m_session, &SceneSession::editFinished, m_dirtySoon, qOverload<>(&QTimer::start));
    connect(&m_session, &SceneSession::editFinished, this, [this] {
        // G6: an edit since the load keeps the flag whatever showing the scene did.
        if (OpenScene *o = findOpen(m_scene))
            o->editedSinceLoad = true;
    });
    connect(b, &CommandBackend::engineCommand, this, [this](const QString &c) {
        if (c.startsWith(QLatin1String("UNDO_REDO UPDATE")))
            m_dirtySoon->start();
    });
    connect(&m_session, &SceneSession::otherSceneChanged, this, [this](const QString &scene) {
        // A cross-scene cut changed the source scene too (E§2.2).
        queryDirty(scene);
    });
}

QString OpenScene::displayName() const
{
    QString n = name.isEmpty() ? (saved() ? path.section(u'/', -1) : QStringLiteral("New scene")) : name;
    if (n.isEmpty())
        n = handle;
    return n;
}

EngineController::~EngineController() = default;

void EngineController::setEngineHost(EngineHost *host)
{
    if (auto *viz = qobject_cast<EngineBackend *>(m_backend.get()))
        viz->setEngineHost(host);
}

SceneViewHandle EngineController::createView(QWidget *parent)
{
    return m_backend->createSceneView(parent);
}

void EngineController::setStartupScenePending(bool pending)
{
    m_startupPending = pending;
}

void EngineController::start()
{
    QString text = QStringLiteral("Connecting to engine on %1:%2…").arg(EngineBackend::endpointHost()).arg(EngineBackend::endpointPort());
    if (EngineBackend::selection().mode == EngineSelection::Mode::Spawn)
        text = QStringLiteral("Starting renderer…");
    emit connectionChanged(false, text);
    m_backend->start();
}

void EngineController::retryConnect()
{
    if (auto *eb = qobject_cast<EngineBackend *>(m_backend.get()))
        eb->retryConnect();
}

void EngineController::startRenderer()
{
    if (auto *eb = qobject_cast<EngineBackend *>(m_backend.get()))
        eb->startRenderer();
}

QString EngineController::rendererDiagnostics() const
{
    if (auto *eb = qobject_cast<EngineBackend *>(m_backend.get()))
        return eb->rendererDiagnostics();
    return {};
}

void EngineController::toggleShowCommands()
{
    if (auto *eb = qobject_cast<EngineBackend *>(m_backend.get()))
        eb->toggleShowCommands();
}

bool EngineController::showCommandsOn() const
{
    if (auto *eb = qobject_cast<EngineBackend *>(m_backend.get()))
        return eb->showCommandsOn();
    return false;
}

void EngineController::recoverScenes(const QList<RecoverableScene> &scenes)
{
    // SL§5.4: the renderer kept the scenes (and their undo instances in the
    // adopted context); they become ours again, the first one shown.
    QString first;
    for (const RecoverableScene &r : scenes) {
        OpenScene os;
        os.handle = r.handle;
        os.uuid = normalizeUuid(r.uuid);
        os.name = r.name;
        os.loaded = !os.uuid.isEmpty();
        os.created = os.uuid.isEmpty();
        os.dirty = r.dirty;
        os.editedSinceLoad = r.dirty;
        addOpen(os);
        if (first.isEmpty())
            first = r.handle;
    }
    if (!first.isEmpty() && !m_editor.isEmpty()) {
        ++m_sceneRequest;
        const OpenScene *o = openScene(first);
        // the start-up scene (G2) is closed by the switch
        setSceneOnEditor(first, {}, m_loadBusy.begin(o ? o->displayName() : first));
    } else if (!first.isEmpty()) {
        m_scene = first;
    }
    emit statusMessage(QStringLiteral("Recovered %1 scene(s) from the renderer").arg(scenes.size()), 5000);
}

void EngineController::discardRecovered(const QList<RecoverableScene> &scenes)
{
    QStringList handles;
    for (const RecoverableScene &r : scenes) {
        OpenScene os;
        os.handle = r.handle;
        os.uuid = normalizeUuid(r.uuid);
        os.name = r.name;
        os.loaded = !os.uuid.isEmpty();
        os.created = os.uuid.isEmpty();
        addOpen(os);
        handles << r.handle;
    }
    closeBackground(handles, [this] { m_session.repushInstance(); });
}

void EngineController::reopenScenes(const QStringList &uuids)
{
    for (qsizetype i = 0; i < uuids.size(); ++i)
        loadSceneByUuid(uuids[i], i > 0);
}

void EngineController::onConnected()
{
    emit connectionChanged(true, QStringLiteral("Connected, handshaking…"));
}

void EngineController::readTreeColors()
{
    m_backend->send(QStringLiteral("CONFIGURATION*TREE_COLORS GET"), this, [this](const EngineReply &r) {
        m_treeColors.clear();
        if (r.ok()) {
            for (const QString &w : ReplyParser::words(r.payload)) {
                QString hex = w.trimmed();
                if (!hex.startsWith(u'#'))
                    hex.prepend(u'#');
                const QColor c = QColor::fromString(hex);
                m_treeColors.append(c.isValid() ? c : QColor(0x36, 0x39, 0x3d));
            }
        }
        emit treeColorsChanged();
    });
}

QString EngineController::connectionDetails(const EngineInfo &info) const
{
    return QStringLiteral("%1 (%2) · asset server %3 %4@%5").arg(m_backend->displayName(), info.startupMode, info.dbState, info.dbUser, info.dbServer);
}

void EngineController::refreshAssetServerStatus(int attempts)
{
    auto *link = dynamic_cast<EngineLink *>(m_backend.get());
    if (!link || !link->handshakeDone() || attempts <= 0)
        return;
    link->refreshDatabaseStatus(this, [this, link, attempts](const QString &state) {
        if (link != dynamic_cast<EngineLink *>(m_backend.get()))
            return; // another backend by now
        if (state == QLatin1String("CONNECTED")) {
            emit connectionChanged(true, connectionDetails(link->engineInfo()));
            return;
        }
        QTimer::singleShot(1000, this, [this, attempts] { refreshAssetServerStatus(attempts - 1); });
    });
}

void EngineController::onHandshake(const EngineInfo &info)
{
    emit connectionChanged(true, connectionDetails(info));
    fetchPlugins();
    readTreeColors();
    // Field rate of the output format (A§1.2, M5-Q6).
    m_stage.setRate(anim::FieldRate::fromVideoOutput(info.videoOutput));
    readOutputFormat();
    emit statusMessage(QStringLiteral("Connected to %1").arg(m_backend->displayName()), 4000);
}

void EngineController::readOutputFormat()
{
    CommandBackend *link = m_backend.get();
    if (!link)
        return;
    link->send(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"), this, [this, link](const EngineReply &r) {
        if (!r.ok())
            return;
        const anim::FieldRate named = anim::FieldRate::fromVideoOutput(r.trimmed());
        if (named.known) {
            m_stage.setRate(named);
            return;
        }
        // config-output-formats.md §1.4: w h rate x y; the rate is per frame (progressive).
        link->send(QStringLiteral("CONFIGURATION*VIDEO*USER_DEFINED GET"), this, [this](const EngineReply &u) {
            const double hz = u.ok() ? u.trimmed().section(u' ', 2, 2).toDouble() : 0;
            if (hz <= 0)
                return;
            anim::FieldRate fr;
            fr.known = true;
            fr.interlaced = false;
            fr.fieldsPerSecond = fr.framesPerSecond = hz;
            m_stage.setRate(fr);
        });
    });
}

void EngineController::onViewReady(const QString &editor)
{
    m_editor = editor;
    m_session.setEditor(editor);
    emit editorReady(m_editor);
    if (!m_pendingLoad.isEmpty()) {
        const QString uuid = m_pendingLoad;
        m_pendingLoad.clear();
        loadSceneByUuid(uuid);
    } else if (!m_scene.isEmpty()) {
        setSceneOnEditor(m_scene);
    } else if (!m_startupPending) {
        // G2: an owned start-up scene, closed when another one replaces it,
        // so the user can start building at once (also with the native
        // renderer, user request 2026-10-28; NR§6.1).
        newScene(false, true);
    }
}

void EngineController::newScene(bool keepCurrent, bool startup)
{
    if (m_editor.isEmpty())
        return;
    const int generation = ++m_sceneRequest;
    const int busy = m_loadBusy.begin(QStringLiteral("New scene"));
    m_backend->send(scmd::newScene(), this, [this, generation, busy, keepCurrent, startup](const EngineReply &r) {
        const auto h = reply::toHandle(r); // "SCENE*#3161" -> "#3161"
        if (!h) {
            m_loadBusy.fail(busy, {});
            emit errorMessage(QStringLiteral("SCENE NEW failed: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason));
            return;
        }
        OpenScene os;
        os.handle = *h;
        os.created = true;
        os.startup = startup;
        addOpen(os);
        if (generation != m_sceneRequest) {
            closeBackground({*h}); // superseded by a later request
            return;
        }
        const QString previous = m_scene;
        setSceneOnEditor(*h, keepCurrent ? QString() : previous, busy);
    });
}

const OpenScene *EngineController::openScene(const QString &handle) const
{
    for (const OpenScene &o : m_open)
        if (o.handle == handle)
            return &o;
    return nullptr;
}

OpenScene *EngineController::findOpen(const QString &handle)
{
    for (OpenScene &o : m_open)
        if (o.handle == handle)
            return &o;
    return nullptr;
}

void EngineController::addOpen(const OpenScene &s)
{
    if (OpenScene *o = findOpen(s.handle)) {
        const bool dirty = o->dirty;
        *o = s;
        o->dirty = dirty;
    } else {
        m_open.append(s);
    }
    emit openScenesChanged();
}

void EngineController::removeOpen(const QString &handle)
{
    for (qsizetype i = 0; i < m_open.size(); ++i)
        if (m_open[i].handle == handle) {
            m_open.removeAt(i);
            break;
        }
    m_session.invalidateClipboard(handle); // its container handles are gone (E§2.5)
    emit openScenesChanged();
}

QString EngineController::sceneUuid() const
{
    const OpenScene *o = currentScene();
    return o ? o->uuid : QString();
}

bool EngineController::sceneIsShared() const
{
    const OpenScene *o = currentScene();
    return o && o->shared;
}

bool EngineController::sceneDirty() const
{
    const OpenScene *o = currentScene();
    return o && o->dirty;
}

bool EngineController::sceneReadOnly() const
{
    const OpenScene *o = currentScene();
    return o && o->readOnly;
}

void EngineController::setSceneOnEditor(const QString &handle, const QString &closeAfter, int busy)
{
    if (m_editor.isEmpty()) {
        m_loadBusy.fail(busy, {});
        return;
    }
    m_scene = handle;
    m_sceneName.clear();
    m_renderEngine.clear();
    emit openScenesChanged();
    // Stop reading / playing the previous scene's stage before it is closed or hidden.
    if (m_playback.isPlaying())
        m_playback.stop();
    m_playback.reset();
    m_stage.setScene(QString());
    m_backend->send(QStringLiteral("%1*FRONT_LAYER SET_OBJECT \"NULL\" USE_CONFIG_VALUE").arg(m_editor));
    m_backend->send(QStringLiteral("%1*BACK_LAYER SET_OBJECT \"NULL\" USE_CONFIG_VALUE").arg(m_editor));
    m_backend->send(scmd::showOnEditor(m_editor, handle), this, [this, handle, closeAfter, busy](const EngineReply &r) {
        if (!r.ok())
            emit errorMessage(QStringLiteral("Cannot show scene: %1").arg(r.errorReason));
        if (handle != m_scene)
            return;
        querySceneInfo();
        readSceneIdentity(handle);
        // Our editor no longer shows the previous scene: close it if asked (with
        // reply ids, crash-hazard order), then set up the session on the new one.
        QStringList toClose;
        if (!closeAfter.isEmpty() && closeAfter != handle)
            toClose << closeAfter;
        // G2: the start-up scene is ours; it goes when another scene replaces
        // it, unless the user edited it. Its IS_CHANGED flag is no guide: showing
        // a scene in our editor sets it (QUESTIONS M6-I1), so only our own edits count.
        for (const OpenScene &o : std::as_const(m_open))
            if (o.startup && o.handle != handle && (!o.dirty || !o.editedSinceLoad) && !toClose.contains(o.handle))
                toClose << o.handle;
        closeBackground(toClose, [this, handle, busy] {
            if (handle != m_scene)
                return;
            // Undo instances are engine-wide: only for scenes we own, and never
            // while another GUI is connected (§3.3). PUSH keeps the history of a
            // scene opened earlier (E§1.4).
            const OpenScene *o = openScene(handle);
            const bool owned = o && o->owned();
            m_session.setScene(handle, owned && !foreignGuiPresent());
            m_session.setSceneShared(o && o->shared);
            m_playback.reset();
            m_stage.setScene(handle);
            // Look through the scene's current camera (never SET_CAMERA).
            m_session.editCurrentCamera();
            m_backend->ensureViewVisible();
            if (busy) {
                // Replies come in order: this one follows the tree read setScene() sent.
                m_backend->send(scmd::locationPathGet(handle), this,
                                [this, busy](const EngineReply &) { m_loadBusy.finish(busy); });
            }
            OpenScene *os = findOpen(handle);
            if (os && os->cleanAfterShow && m_backend->showMarksSceneChanged()) {
                // A freshly loaded scene is unchanged on no editor but reports
                // IS_CHANGED = 1 once shown in ours (live, QUESTIONS M6-I1). Nothing
                // of the user's is lost: clear that flag once, right after the show.
                os->cleanAfterShow = false;
                QTimer::singleShot(500, this, [this, handle] {
                    m_lifecycle.queryChanged(handle, this, [this, handle](bool changed, bool ok) {
                        const OpenScene *cur = findOpen(handle);
                        // G6: only when nothing was edited since the load (no
                        // history and no edit sent), else the flag is real.
                        if (ok && changed && handle == m_scene && m_session.undoState().labels.isEmpty() && cur
                            && !cur->editedSinceLoad) {
                            qCInfo(lcApp) << "scene" << handle << "reports a change after being shown: MARK_UNCHANGED (M6-I1)";
                            m_backend->send(scmd::markUnchanged(handle), this, [this, handle](const EngineReply &) { queryDirty(handle); });
                        } else {
                            queryDirty(handle);
                        }
                    });
                });
            } else {
                queryDirty(handle);
            }
        });
    });
}

void EngineController::readSceneIdentity(const QString &h)
{
    // E§3.1: name and asset path (unsaved scenes answer their handle).
    m_backend->send(scmd::locationPathGet(h), this, [this, h](const EngineReply &r) {
        OpenScene *o = findOpen(h);
        if (!o || !r.ok())
            return;
        const QString path = scenePathFromLocation(r.trimmed());
        if (!path.isEmpty() && path != o->path) {
            o->path = path;
            if (o->name.isEmpty())
                o->name = path.section(u'/', -1);
            emit openScenesChanged();
        }
        if (o->saved() && !o->path.isEmpty())
            emit sceneOpened(o->uuid, o->path, o->name);
    });
}

void EngineController::switchToScene(const QString &handle)
{
    if (handle.isEmpty() || handle == m_scene || !openScene(handle) || m_editor.isEmpty())
        return;
    ++m_sceneRequest;
    setSceneOnEditor(handle); // keeps the current scene in memory (E§3.5)
}

void EngineController::showRendererScene(const QString &handle)
{
    if (handle.isEmpty() || handle == m_scene || m_editor.isEmpty())
        return;
    if (openScene(handle)) {
        switchToScene(handle);
        return;
    }
    const int generation = ++m_sceneRequest;
    m_backend->send(scmd::sceneInfo(), this, [this, handle, generation](const EngineReply &info) {
        if (generation != m_sceneRequest || handle == m_scene)
            return;
        OpenScene os;
        os.handle = handle;
        os.shared = true;
        bool found = false;
        if (info.ok())
            for (const SceneInfoEntry &e : parseSceneInfoEntries(info.payload))
                if (e.handle == handle) {
                    if (e.saved())
                        os.uuid = normalizeUuid(e.uuid);
                    found = true;
                }
        if (!found)
            return; // not a scene (or gone meanwhile)
        addOpen(os);
        setSceneOnEditor(handle, {}, m_loadBusy.begin(os.displayName()));
        emit statusMessage(QStringLiteral("Showing %1, the scene on the renderer's main layer (shared, not locked)").arg(os.displayName()), 6000);
    });
}

void EngineController::closeScene(const QString &handle, std::function<void()> done)
{
    const OpenScene *o = openScene(handle);
    if (!o) {
        if (done)
            done();
        return;
    }
    if (handle == m_scene) {
        // Show another scene first (or a new one); the closed one is then closed
        // like a replaced scene. A scene must never be closed while shown.
        QString other;
        for (qsizetype i = m_open.size() - 1; i >= 0; --i)
            if (m_open[i].handle != handle) {
                other = m_open[i].handle;
                break;
            }
        if (other.isEmpty()) {
            newScene(false);
        } else {
            ++m_sceneRequest;
            setSceneOnEditor(other, handle);
        }
        if (done)
            QTimer::singleShot(0, this, done);
        return;
    }
    closeBackground({handle}, [this, done] {
        m_session.repushInstance(); // POP of another instance: make ours current again
        if (done)
            done();
    });
}

void EngineController::closeOtherScenes()
{
    QStringList others;
    for (const OpenScene &o : std::as_const(m_open))
        if (o.handle != m_scene)
            others << o.handle;
    closeBackground(others, [this] { m_session.repushInstance(); });
}

void EngineController::revertScene(std::function<void(bool, const QString &)> done, const QString &handleIn)
{
    const QString h = handleIn.isEmpty() ? m_scene : handleIn;
    const OpenScene *o = openScene(h);
    if (!o || !o->saved() || o->shared) {
        if (done)
            done(false, QStringLiteral("only a saved scene of our own can be reverted"));
        return;
    }
    m_session.invalidateClipboard(h); // every handle of the scene changes (E§3.6)
    if (h != m_scene) {
        // Background scene: RELOAD + MARK_UNCHANGED; POP its instance (its
        // history refers to the old handles); the next switch PUSHes a fresh one.
        const bool pushed = m_session.takeInstance(h) && !foreignGuiPresent();
        m_lifecycle.revert(h, false, this, [this, h, pushed, done](bool ok, const QString &err) {
            if (pushed)
                m_backend->send(cmd::instancePop(h), this, [this](const EngineReply &) { m_session.repushInstance(); });
            if (OpenScene *os = findOpen(h); os && ok)
                os->dirty = false;
            emit dirtyChanged(h, false);
            emit openScenesChanged();
            emit sceneReverted(h);
            queryDirty(h);
            if (!ok)
                emit errorMessage(QStringLiteral("Revert: %1").arg(err));
            if (done)
                done(ok, err);
        });
        return;
    }
    // Stop everything that holds handles of this scene.
    if (m_playback.isPlaying())
        m_playback.stop();
    m_playback.reset();
    m_stage.setScene(QString());
    const bool pushed = m_session.hasPushed(h) && !foreignGuiPresent();
    m_lifecycle.revert(h, pushed, this, [this, h, done](bool ok, const QString &err) {
        if (h != m_scene) {
            if (done)
                done(false, QStringLiteral("scene changed"));
            return;
        }
        // Every container handle changed (E§3.6): re-read everything. The
        // instance was popped and pushed by the revert: no second PUSH.
        m_session.setScene(h, false);
        m_stage.setScene(h);
        m_session.editCurrentCamera();
        if (OpenScene *os = findOpen(h); os && ok)
            os->dirty = false;
        emit dirtyChanged(h, false);
        emit openScenesChanged();
        emit sceneReverted(h);
        emit sceneChanged(m_scene, m_sceneName, m_renderEngine);
        queryDirty(h);
        if (!ok)
            emit errorMessage(QStringLiteral("Revert: %1").arg(err));
        if (done)
            done(ok, err);
    });
}

void EngineController::queryDirty(const QString &handle, std::function<void(bool)> cb)
{
    if (!openScene(handle)) {
        if (cb)
            cb(false);
        return;
    }
    m_lifecycle.queryChanged(handle, this, [this, handle, cb](bool changed, bool ok) {
        OpenScene *o = findOpen(handle);
        if (o && ok && o->dirty != changed) {
            o->dirty = changed;
            emit dirtyChanged(handle, changed);
            emit openScenesChanged();
        }
        if (cb)
            cb(o ? o->dirty : false);
    });
}

void EngineController::pollDirty()
{
    if (!m_scene.isEmpty() && m_backend->isConnected() && m_backend->pendingCount() < 8)
        queryDirty(m_scene);
}

void EngineController::setRenderEngine(const QString &renderEngine)
{
    if (m_scene.isEmpty() || renderEngine.isEmpty() || renderEngine == m_renderEngine)
        return;
    m_renderEngine = renderEngine;
    m_session.setRenderEngine(renderEngine);
    emit renderEngineChanged(renderEngine);
}

void EngineController::queryRenderEngine()
{
    const QString h = m_scene;
    if (h.isEmpty())
        return;
    m_backend->send(QStringLiteral("%1*RENDERENGINE_VERSION GET").arg(h), this, [this, h](const EngineReply &r) {
        if (h == m_scene && r.ok())
            setRenderEngine(r.trimmed());
    });
}

void EngineController::querySceneInfo()
{
    const QString h = m_scene;
    if (h.isEmpty())
        return;
    m_backend->send(QStringLiteral("%1*RENDERENGINE_VERSION GET").arg(h), this, [this, h](const EngineReply &r) {
        if (h != m_scene)
            return;
        m_renderEngine = r.ok() ? r.trimmed() : QString();
        m_session.setRenderEngine(m_renderEngine);
    });
    // OVERVIEW*H_DATA carries the scene name: `{ 1 SCENE <name> <uuid> { } { } #h }`
    m_backend->send(QStringLiteral("%1*MEDIA_ASSETS*OVERVIEW*H_DATA GET").arg(h), this, [this, h](const EngineReply &r) {
        if (h != m_scene)
            return;
        const auto v = r.values();
        QString name;
        if (!v.isEmpty() && v[0].isList() && v[0].at(1).toString() == QLatin1String("SCENE"))
            name = v[0].at(2).toString();
        if (name.startsWith(u'#'))
            name.clear(); // unsaved scene: the name field repeats the handle
        m_sceneName = name.isEmpty() ? QStringLiteral("Untitled") : name;
        if (OpenScene *o = findOpen(h); o && !name.isEmpty() && o->name != name) {
            o->name = name;
            emit openScenesChanged();
        }
        emit sceneChanged(m_scene, m_sceneName, m_renderEngine);
    });
}

void EngineController::refreshTree()
{
    m_session.refresh();
}

QString EngineController::normalizeUuid(const QString &uuid)
{
    QString u = uuid.trimmed();
    u.remove(u'<').remove(u'>').remove(u'{').remove(u'}').remove(u'"');
    static const QRegularExpression re(
        QStringLiteral("^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{16}$"));
    if (!re.match(u).hasMatch())
        return {};
    return u'<' + u.toUpper() + u'>';
}

QHash<QString, QString> EngineController::parseSceneInfo(const QString &payload)
{
    // Lines like "#4792, <02EEB383-B332-A14F-8C9F875B47EE04A8>, #ref=8, channel=0, session=1"
    QHash<QString, QString> out;
    static const QRegularExpression re(QStringLiteral("(#\\d+)\\s*,\\s*(<[0-9A-Fa-f-]+>)"));
    auto it = re.globalMatch(payload);
    while (it.hasNext()) {
        const auto m = it.next();
        out.insert(m.captured(1), m.captured(2).toUpper());
    }
    return out;
}

void EngineController::loadSceneByUuid(const QString &uuidIn, bool keepCurrent, bool readOnly, const QString &lockNote)
{
    const QString uuid = normalizeUuid(uuidIn);
    if (uuid.isEmpty()) {
        emit errorMessage(QStringLiteral("Not a scene UUID: %1 (expected 8-4-4-16 hex)").arg(uuidIn));
        return;
    }
    if (m_editor.isEmpty()) {
        m_pendingLoad = uuid; // loaded as soon as the editor window is open
        emit statusMessage(QStringLiteral("Scene %1 will load when the editor is ready").arg(uuid), 3000);
        return;
    }
    // Already in our list: just switch to it (ui §2.7).
    for (const OpenScene &o : std::as_const(m_open)) {
        if (o.uuid != uuid)
            continue;
        if (o.handle == m_scene)
            emit statusMessage(QStringLiteral("Scene %1 is already open").arg(o.displayName()), 3000);
        else
            switchToScene(o.handle);
        return;
    }
    const int generation = ++m_sceneRequest;
    const QString previous = m_scene;
    const QString closeAfter = keepCurrent ? QString() : previous;
    const int busy = m_loadBusy.begin(uuid);
    if (m_detailsLookup)
        m_detailsLookup(uuid, this, [this, busy](const QString &name, int refs) { m_loadBusy.setDetails(busy, name, refs); });
    // Is the scene already in the engine's memory (e.g. open in another client)?
    // SCENE LOAD would then hand out the same handle; such a scene is shared and
    // we must never close, lock or unlock it. Subscene templates (no session)
    // are not editing copies (E§4.3).
    m_backend->send(scmd::sceneInfo(), this, [this, uuid, generation, busy, closeAfter, readOnly, lockNote](const EngineReply &info) {
        if (generation != m_sceneRequest)
            return;
        QString existing;
        if (info.ok())
            for (const SceneInfoEntry &e : parseSceneInfoEntries(info.payload))
                if (e.uuid == uuid && e.session)
                    existing = e.handle;
        if (!existing.isEmpty()) {
            OpenScene os;
            os.handle = existing;
            os.uuid = uuid;
            os.shared = true;
            addOpen(os);
            setSceneOnEditor(existing, closeAfter, busy);
            emit statusMessage(QStringLiteral("Scene %1 is already open in the engine (%2); shown shared, not locked")
                                   .arg(uuid, existing),
                               6000);
            return;
        }
        // Bulk-update guard as the original does around loads.
        m_backend->beginBulkUpdate();
        m_backend->send(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid), this,
                    [this, uuid, generation, busy, closeAfter, readOnly, lockNote](const EngineReply &r) {
            m_backend->endBulkUpdate();
            const auto h = reply::toHandle(r);
            if (!h) {
                m_loadBusy.fail(busy, {});
                emit errorMessage(QStringLiteral("SCENE LOAD %1 failed: %2").arg(uuid, r.errorReason.isEmpty() ? r.payload : r.errorReason));
                return;
            }
            OpenScene os;
            os.handle = *h;
            os.uuid = uuid;
            os.loaded = true;
            os.readOnly = readOnly;
            os.lockNote = lockNote;
            os.cleanAfterShow = true;
            addOpen(os);
            // Lock it in the asset server while we edit it (spec §10.6, E§3.7);
            // a read-only open (locked by another user) does not lock.
            if (!readOnly)
                m_backend->send(scmd::lock(uuid), this, [this, uuid](const EngineReply &l) {
                    if (!l.ok())
                        emit errorMessage(QStringLiteral("DATABASE LOCK %1: %2").arg(uuid, l.errorReason));
                });
            if (generation != m_sceneRequest) {
                closeBackground({*h}); // superseded by a later request
                return;
            }
            setSceneOnEditor(*h, closeAfter, busy);
            emit statusMessage(QStringLiteral("Loaded scene %1 as %2").arg(uuid, *h), 5000);
        });
    });
}

SceneCloseSequence::Plan EngineController::closePlanFor(const QStringList &handles, bool quitting)
{
    // Only scenes we created or loaded ourselves are closed; shared ones are
    // dropped from our list without any engine command.
    SceneCloseSequence::Plan plan;
    plan.barrier = true;
    for (const QString &h : handles) {
        const OpenScene *o = openScene(h);
        if (!o)
            continue;
        if (o->owned()) {
            SceneCloseSequence::Scene sc;
            sc.handle = h;
            sc.unlockUuid = (o->loaded && !o->readOnly) ? o->uuid : QString();
            sc.undoInstance = m_session.takeInstance(h) ? h : QString();
            plan.scenes.append(sc);
        }
        if (h == m_scene && !quitting)
            continue; // never drop the shown scene from the list here
        removeOpen(h);
    }
    if (quitting) {
        if (!m_editor.isEmpty())
            plan.nullLayersOf << m_editor;
        for (const QString &i : m_session.pushedInstances()) {
            m_session.takeInstance(i);
            plan.popInstances << i;
        }
        // The window teardown is the backend's (NB§2.2: after this plan).
    }
    return plan;
}

void EngineController::closeBackground(const QStringList &handlesIn, std::function<void()> then)
{
    // specs/protocol/engine-command-link.md, "Closing a scene and quitting":
    // SCENE CLOSE with a request id (never fire-and-forget), then DATABASE
    // UNLOCK and the undo POP, then a MAIN VERSION barrier. Never the shown scene.
    QStringList handles;
    for (const QString &h : handlesIn)
        if (h != m_scene)
            handles << h;
    SceneCloseSequence::Plan plan = closePlanFor(handles, false);
    if (plan.scenes.isEmpty()) {
        if (then)
            then();
        return;
    }
    SceneCloseSequence::Waiting waiting = SceneCloseSequence::defaultWaiting();
    waiting.onSlow = [this](const QString &cmd, int waitedMs) {
        emit statusMessage(QStringLiteral("Closing… the engine has not answered %1 for %2 s")
                               .arg(cmd.section(u' ', 0, 1))
                               .arg(waitedMs / 1000),
                           0);
    };
    SceneCloseSequence::run(m_backend.get(), plan, this, [this, then](SceneCloseSequence::Result r) {
        if (r != SceneCloseSequence::Result::Done)
            emit errorMessage(r == SceneCloseSequence::Result::Disconnected
                                  ? QStringLiteral("Closing a scene did not complete (disconnected from the engine)")
                                  : QStringLiteral("Closing a scene did not complete (engine did not answer)"));
        else
            emit statusMessage(QString(), 0);
        if (then)
            then();
    }, waiting);
}

void EngineController::saveScene(std::function<void(bool)> done)
{
    const OpenScene *o = currentScene();
    if (m_scene.isEmpty() || !o) {
        if (done)
            done(false);
        return;
    }
    if (!o->saved()) {
        emit saveAsRequested();
        if (done)
            done(false);
        return;
    }
    if (o->readOnly) {
        emit errorMessage(QStringLiteral("%1 is %2: use Save As").arg(o->displayName(), o->lockNote.isEmpty() ? QStringLiteral("read-only") : o->lockNote));
        emit saveFailed(m_scene, QStringLiteral("read-only"));
        if (done)
            done(false);
        return;
    }
    const QString h = m_scene;
    const QString uuid = o->uuid;
    m_lifecycle.save(h, this, [this, h, uuid, done](bool ok, const QString &err) {
        if (!ok) {
            emit errorMessage(QStringLiteral("Save failed: %1").arg(err));
            emit saveFailed(h, err);
            if (done)
                done(false);
            return;
        }
        emit statusMessage(QStringLiteral("Scene saved (%1)").arg(uuid), 4000);
        emit sceneSaved(uuid, QString());
        queryDirty(h); // cleared by SCENE SAVE (E§3.3)
        if (done)
            done(true);
    });
}

void EngineController::saveSceneAs(const QString &ghPath, std::function<void(bool, const QString &)> done)
{
    if (m_scene.isEmpty()) {
        if (done)
            done(false, QStringLiteral("no scene"));
        return;
    }
    const QString h = m_scene;
    m_backend->send(scmd::saveAs(h, ghPath), this, [this, ghPath, done](const EngineReply &r) {
        if (!r.ok()) {
            emit errorMessage(QStringLiteral("Save As %1 failed: %2").arg(ghPath, r.errorReason));
            if (done)
                done(false, r.errorReason);
            return;
        }
        const QString newUuid = normalizeUuid(r.trimmed());
        if (newUuid.isEmpty()) {
            emit errorMessage(QStringLiteral("Save As %1: unexpected reply \"%2\"").arg(ghPath, r.trimmed()));
            if (done)
                done(false, r.trimmed());
            return;
        }
        emit statusMessage(QStringLiteral("Saved as %1").arg(ghPath), 5000);
        emit sceneSaved(newUuid, ghPath);
        // SAVE_AS stores a copy; the in-memory scene keeps its old identity
        // (and its dirty flag, E§3.2). Like the original, continue on the saved
        // copy: load it (and lock it); our previous scene is closed (and unlocked).
        loadSceneByUuid(newUuid);
        if (done)
            done(true, newUuid);
    });
}

void EngineController::setEditorFlag(const QString &property, bool on)
{
    if (m_editor.isEmpty())
        return;
    m_backend->send(QStringLiteral("%1*%2 SET %3").arg(m_editor, property).arg(on ? 1 : 0));
}

void EngineController::queryEditorFlag(const QString &property, QObject *context, std::function<void(bool)> cb)
{
    if (m_editor.isEmpty())
        return;
    m_backend->send(QStringLiteral("%1*%2 GET").arg(m_editor, property), context, [cb](const EngineReply &r) {
        if (r.ok())
            cb(r.trimmed() == QLatin1String("1"));
    });
}

void EngineController::fetchPlugins()
{
    m_plugins.clear();
    m_backend->send(QStringLiteral("MAIN GET_MOCKED_PLUGINS"), this, [this](const EngineReply &r) {
        if (!r.ok())
            return;
        m_plugins.setDisplayNameOverrides(PluginCatalog::parseMockedNames(r.payload));
        // Built-in container properties ("Global") and material definitions.
        QList<PluginInfo> builtIns, materials;
        for (const PluginInfo &p : PluginCatalog::parseMockedProperties(r.payload))
            (p.kind == PluginInfo::Kind::BuiltIn ? builtIns : materials).append(p);
        m_plugins.setPlugins(PluginInfo::Kind::BuiltIn, builtIns);
        m_plugins.setPlugins(PluginInfo::Kind::MaterialDefinition, materials);
    });
    const auto kinds = PluginCatalog::allKinds();
    for (int i = 0; i < kinds.size(); ++i) {
        const PluginInfo::Kind kind = kinds[i];
        const bool last = i == kinds.size() - 1;
        m_backend->send(PluginCatalog::commandFor(kind), this, [this, kind, last](const EngineReply &r) {
            if (r.ok())
                m_plugins.setPlugins(kind, PluginCatalog::parseGroups(kind, r.payload));
            if (last)
                emit pluginsChanged();
        });
    }
}

bool EngineController::shutdown(const QStringList &keepOpen)
{
    if (m_shutdown)
        return true;
    m_shutdown = true;
    m_loadBusy.failAny({}); // quitting while a scene loads: the quit path runs as usual
    if (!m_backend->isConnected())
        return m_backend->shutdown();
    // Crash-hazard order (engine-command-link.md, "Closing a scene and
    // quitting"), shared by both backends (NB§2.2): every step with a request
    // id, waiting for each reply: MAIN_LAYER NULL → SCENE CLOSE → DATABASE
    // UNLOCK → INSTANCE POP → MAIN VERSION; then the backend releases its view
    // (Viz: WINDOW_CLOSE + GET_WINDOW_INFO; native: render thread, GPU).
    if (m_playback.isPlaying())
        m_playback.stop();
    m_playback.reset();
    m_stage.setScene(QString());
    QStringList all;
    for (const OpenScene &o : std::as_const(m_open))
        if (!keepOpen.contains(o.handle))
            all << o.handle;
    if (!keepOpen.isEmpty())
        qCInfo(lcApp).noquote() << "quit: leaving" << keepOpen.join(u' ') << "open in the engine (on air)";
    SceneCloseSequence::Plan plan = closePlanFor(all, true);
    m_session.setScene(QString(), false);
    qCInfo(lcApp).noquote() << "quit: closing" << plan.scenes.size() << "scene(s) of ours in the engine";
    emit shutdownProgress(QStringLiteral("Closing %1 scene(s) in the engine…").arg(plan.scenes.size()));
    // Slow after 8 s ("Closing…" shows what it waits for), give up after 60 s.
    SceneCloseSequence::Waiting waiting = SceneCloseSequence::defaultWaiting();
    waiting.onSlow = [this](const QString &cmd, int waitedMs) {
        qCWarning(lcApp).noquote() << "quit: the engine has not answered" << cmd << "for" << waitedMs / 1000 << "s; still waiting";
        emit shutdownProgress(QStringLiteral("Closing… waiting for the engine (%1, %2 s)").arg(cmd).arg(waitedMs / 1000));
    };
    const SceneCloseSequence::Result r = SceneCloseSequence::runBlocking(m_backend.get(), plan, waiting);
    if (r != SceneCloseSequence::Result::Done) {
        if (r == SceneCloseSequence::Result::Disconnected)
            qCWarning(lcApp) << "quit sequence did not complete (disconnected from the engine): keeping our windows alive";
        else
            qCWarning(lcApp).noquote() << "quit sequence did not complete (engine did not answer within"
                                       << waiting.giveUpMs / 1000 << "s): keeping our windows alive";
        emit shutdownProgress(QString());
        m_backend->shutdown(CommandBackend::ShutdownMode::Disconnect);
        return false;
    }
    qCInfo(lcApp) << "quit: our scenes are closed";
    emit shutdownProgress(QStringLiteral("Closing the scene editor window…"));
    const bool released = m_backend->shutdown(CommandBackend::ShutdownMode::Quit);
    emit shutdownProgress(QString());
    return released;
}

} // namespace obc
