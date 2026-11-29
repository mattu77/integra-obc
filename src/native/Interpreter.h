// The native command interpreter (specs/native/command-coverage.md NC§n,
// scene-runtime.md NR§n): the engine's text language on live scenes built
// from obccodec SceneData. One thread (the GUI thread in the editor); any
// number of client contexts share one broadcast bus (NB§5).
#pragma once

#include "Runtime.h"

#include <QHash>
#include <QImage>
#include <QLoggingCategory>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <unordered_map>

namespace obc::gh {
class AssetServerClient;
} // namespace obc::gh

namespace obc::native {

Q_DECLARE_LOGGING_CATEGORY(lcNative)

class AssetStore;
class Catalog;
class ClipPlayerControl;
class LiveInputControl;
class ScriptBridge;
class ViewFeed;
class NativeViewHost;
struct ParsedCommand;

// One command's answer: the payload exactly as the engine would send it, or
// an error (`ERROR <echo > : reason`).
struct Reply {
    QString payload;
    bool error = false;
    QString reason;

    static Reply ok(const QString &p = {}) { return {p, false, {}}; }
    QString wire(const QString &echo) const
    {
        return error ? QStringLiteral("ERROR <%1 > : %2").arg(echo, reason) : payload;
    }
};

// A client of the interpreter (NB§5): the editor's backend, later the 6100
// server. Undo instances are per scene and per client (NC§1.4 X1).
struct ClientContext {
    enum class Profile { Editor, External };
    QString name = QStringLiteral("editor");
    Profile profile = Profile::Editor;
    QStringList undoInstances; // pushed names, the last is current
    // The scene scope of the client (o5.md O5§5.2): 0 = the default session
    // (6100, the GUI); a MUX / preview session's own number. SCENE LOAD finds
    // and creates scenes of this scope only (private instances per session).
    int muxSession = 0;
    bool noScriptInit = false; // preview copies with preview.noActions: no script initialisation (O5§4.2)
};

class Interpreter : public QObject
{
    Q_OBJECT
public:
    // The result of execute(): a reply now, or later (hub I/O). For `async`
    // the caller waits for `done` before the next command (reply order).
    struct Outcome {
        Reply reply;
        std::function<void(std::function<void(Reply)> done)> async;
    };

    explicit Interpreter(QObject *parent = nullptr);
    ~Interpreter() override;

    // A command without its request id ("#123*NAME GET").
    Outcome execute(const QString &command, ClientContext &client);
    // Convenience for synchronous commands (tests, the view's own commands):
    // asynchronous ones run their event loop until done.
    Reply run(const QString &command, ClientContext &client);
    // The action keys passed since the last call (S§12.7), once per logic tick. The number of commands run.
    int runDirectorActions(ClientContext &client);
    // A copy of a loaded scene in `client`'s scope (O5§5.2 GET_LAYER_FROM_MAIN_SESSION,
    // preview.cloneScenes): the scene as a save would write it, rebuilt, with
    // the identity, run-time state and director times of the original. 0 with `why`.
    Handle cloneScene(Handle source, ClientContext &client, QString *why = nullptr);

    Runtime &runtime() { return *m_rt; }
    // The view interface of view `number` (EDITOR*n), created on first use;
    // its commands run as `client` (the editor's, NV§4.2).
    ViewHost *viewHost(int number, ClientContext *client = nullptr);
    std::shared_ptr<ViewFeed> viewFeed(int number);
    // Deletes view `number` (its host and runtime state; EDITOR*n CLOSE, SG§5.2).
    void closeView(int number);
    void setAssetStore(std::shared_ptr<AssetStore> store);
    AssetStore *assetStore() const { return m_store.get(); }
    // Renders a frame of a scene as it is now at `size` (RGBA8888 premultiplied, the key in
    // alpha), waiting for it; null when it cannot. Set by the host that has a renderer: a
    // scene save draws the scene's icons with it, as the engine does. Unset: the icons stay.
    using SceneFrameRenderer = std::function<QImage(Scene &scene, QSize size)>;
    void setSceneFrameRenderer(SceneFrameRenderer renderer) { m_sceneFrame = std::move(renderer); }
    const SceneFrameRenderer &sceneFrameRenderer() const { return m_sceneFrame; }
    // The Live channel sources' keys (LiveInputControl.h); null: not available.
    void setLiveInputControl(std::shared_ptr<LiveInputControl> control) { m_liveInputs = std::move(control); }
    LiveInputControl *liveInputControl() const { return m_liveInputs.get(); }
    // The Clip channel players (ClipPlayerControl.h); null: none (the channels answer as
    // the original's INACTIVE ones, clip-channels.md CL§2).
    void setClipPlayerControl(std::shared_ptr<ClipPlayerControl> control) { m_clipPlayers = std::move(control); }
    ClipPlayerControl *clipPlayerControl() const { return m_clipPlayers.get(); }
    const Catalog &catalog() const;
    // VizScript (specs/script/, ScriptBridge.h).
    ScriptBridge &scripts() { return *m_scripts; }
    // The ARCHIVE object's state (NC§21; CmdArchive.cpp).
    struct ArchiveState;
    ArchiveState &archive();

signals:
    // id-0 payloads ("COMMAND UNDO_REDO UPDATE"), to every client, in order.
    void broadcast(const QString &payload);
    // A view's info line changed (NV§6.3).
    void viewStatus(int number, const QString &text);
    // Println of a running script (VR§11): the holder's owner ("#c") and the text.
    void scriptOutput(const QString &owner, const QString &text);

private:
    friend class Commands;
    std::unique_ptr<Runtime> m_rt;
    std::shared_ptr<AssetStore> m_store;
    SceneFrameRenderer m_sceneFrame;
    std::shared_ptr<LiveInputControl> m_liveInputs;
    std::shared_ptr<ClipPlayerControl> m_clipPlayers;
    std::unordered_map<int, std::unique_ptr<NativeViewHost>> m_hosts;
    std::shared_ptr<ArchiveState> m_archive;
    std::unique_ptr<ScriptBridge> m_scripts;
};

} // namespace obc::native
