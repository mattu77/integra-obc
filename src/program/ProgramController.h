// The on-air engine's command semantics (specs/output/protocol-6100.md PO§3,
// §4) on the native interpreter: the `external` permission profile, the
// layers of the program channel (RENDERER*<LAYER>, MAIN_SCENE …), scene
// references by hub path, CUE, the system and information reads, frame
// tagging (OT§5.3), and the per-tick logic (VR§6) driven by the program
// clock. It is the CommandExecutor of the 6100 server in obc-renderer and,
// later, of OBC Editor's On Air mode (OA§2), on the editor's own interpreter.
// Control (interpreter) thread only.
#pragma once

#include "ProgramChannel.h"

#include "native/Interpreter.h"
#include "server/CommandServer.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSize>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QOffscreenSurface;
class QSurfaceFormat;

namespace obc::server {
class ShmServer;
struct ShmMessage;
} // namespace obc::server

namespace obc::program {

class Feedback;
class PreviewRenderer;
struct PreviewLayer;

// What CONFIGURATION*COMMUNICATION*… GET answers (o5.md O5§7.2): the
// effective configuration, ports as bound (-1 = closed → NONE).
struct CommunicationSettings {
    int shmTcp = -1, shmUdp = -1, shmMulticast = -1;
    QString shmMulticastAddress = QStringLiteral("224.2.2.2");
    int shmThreads = 1;
    int shmLogMode = 0;           // 0 off, 1 on, 2 verbose
    int udpMode = 0;              // ENABLE_UDP_MULTICAST: 0 off, 1 udp, 2 multicast, 3 both (O5-Q7)
    QString multicastIp = QStringLiteral("224.1.1.1");
    int udpPort = -1;             // -1: = the command port
    int muxIsolated = 50007, muxShared = 50008, muxFixed = 50009, preview = 50010;
    QString feedbackVersion = QStringLiteral("VERSION_2.8_EXT");
    int gfxPort = -1;             // GFX_CHANNEL_TCP_PORT: the first GFX port, -1 NONE (gfx-channels.md GFX§8.3)
};

struct ControllerSettings {
    QString versionReply;            // communication.versionReply ("5.3.0.0 OBC <version>")
    quint16 port = 6100;             // communication.port (CONFIGURATION*COMMUNICATION*SERVICE)
    bool allowExit = false;          // communication.allowExit (OD7)
    bool readOnlyHub = false;        // communication.readOnlyHub
    QString snapshotDirectory;       // snapshot.directory (PO-52)
    QString onAirFormat;             // program.onAirFormat (CONFIGURATION*FORMAT*ONAIR)
    QString hubLabel;                // "VizDbServer@127.0.0.1" for GET_INFO; empty = not connected
    QString hubVersion;
    // The interpreter profile of the server's clients: External on 6100. A GUI
    // channel (6999-like, the editor driving obc-renderer) uses Editor; its
    // command semantics come with the split design (specs/native/split/).
    native::ClientContext::Profile profile = native::ClientContext::Profile::External;
    bool onAirSwitchable = false;    // OBC Editor: ON_AIR 0 is refused too (OA§2.2); obc-renderer: always on air
    bool onAir = true;               // false in `--mode edit` (SL§2.3): IS_ON_AIR 0, GET_ONAIR OFFAIR
    // Hooks of the application (any may be empty).
    std::function<void()> exitRequested;           // MAIN EXIT with allowExit
    std::function<bool()> windowsVisible;          // RENDERER*VGA_PREVIEW GET
    std::function<void(bool)> setWindowsVisible;   // RENDERER*VGA_PREVIEW SET
    std::function<void(bool)> setKeyPreview;       // RENDERER*KEY SET (window key preview, PO-49)
    CommunicationSettings comm;                    // O5§7.2
    // Previews and sessions (O5§4, §5).
    bool previewCurrentAllLayers = true;           // preview.currentAllLayers
    bool previewCloneScenes = false;               // preview.cloneScenes
    bool previewNoActions = false;                 // preview.noActions
    int maxSessions = 64;                          // mux.maxSessions
    int sharedGraceMs = 10000;                     // a shared session lives on this long after its last connection
    // The OpenGL fallback surface for the preview renderer (made on the GUI thread); empty: its own.
    std::function<QOffscreenSurface *(const QSurfaceFormat &)> previewGlSurface;
    // CONFIGURATION*COMMUNICATION*<KEY> SET (gfx-channels.md GFX§8.4): checked, applied and saved by
    // the renderer; empty: every SET refused. Returns the answer.
    std::function<server::Answer(const QString &echo, const QString &key, const QString &value)> communicationSet;
};

class ProgramController : public QObject, public server::CommandExecutor
{
    Q_OBJECT
public:
    // The interpreter and the channel must outlive the controller. The
    // channel's layer feeds become the interpreter's program views.
    ProgramController(native::Interpreter &interpreter, ProgramChannel &channel, const ControllerSettings &settings,
                      QObject *parent = nullptr);
    ~ProgramController() override;

    // The server whose clients GET_PEER_INFO lists (optional).
    // Interpreter broadcasts (`0 COMMAND …`, `0 INFORMATION …`) are forwarded to it.
    void setServer(server::CommandServer *server) { m_server = server; }
    server::CommandServer *server() const { return m_server; }
    // Edit mode (SL§2.3): MAIN IS_ON_AIR answers 0, GET_ONAIR OFFAIR.
    void setOnAir(bool on) { m_settings.onAir = on; }
    void setOnAirFormat(const QString &name) { m_settings.onAirFormat = name; }
    // The channel's format changed (or at start): field rate, output frame and
    // aspect of the runtime; every view redraws with them.
    void applyFormat();

    bool onAir() const { return m_settings.onAir; }
    const ControllerSettings &settings() const { return m_settings; }
    ProgramChannel &channel() { return m_channel; }
    void setHubInfo(const QString &label, const QString &version);
    void setPort(quint16 port) { m_settings.port = port; }
    void setCommunication(const CommunicationSettings &c) { m_settings.comm = c; }
    // The MUX / still-preview servers (O5§5, §6) driving this executor (peer
    // info, session limits); their ServerConfig::kind selects the session policy.
    void addSessionServer(server::CommandServer *server);
    // The 32 GFX port listeners (GFX§8.3; peer info lists their clients).
    void setGfxServers(const QList<server::CommandServer *> &servers);
    QList<server::CommandServer *> sessionServers() const;
    // The shared-memory input (O5§1): its messages are applied at the next logic tick.
    void setShmServer(server::ShmServer *shm) { m_shm = shm; }
    server::ShmServer *shmServer() const { return m_shm; }
    // Command feedback (O5§3).
    void setFeedback(Feedback *feedback) { m_feedback = feedback; }
    Feedback *feedback() const { return m_feedback; }
    // The preview render thread (made on first use).
    PreviewRenderer *previewRenderer();
    // Sessions alive (MAIN*ONAIR*STATISTICS sessions=, the On Air footer).
    int sessionCount() const { return int(m_sessions.size()); }
    // Applies the queued shared-memory writes now (also done at every logic tick).
    int applyShm();

    // CommandExecutor (the 6100 server).
    Outcome execute(quint64 client, const QString &command) override;
    void clientConnected(const server::ClientInfo &info) override;
    void clientDisconnected(quint64 client) override;

    // In-process use (command line --load, the benchmark, tests): runs a
    // command as the internal client and waits for its answer (event loop).
    server::Answer run(const QString &command, int timeoutMs = 30000);
    static constexpr quint64 InternalClient = 0;

    // The scene on a layer (0 = empty).
    native::Handle layerScene(LayerId layer) const;
    // The program views' numbers in the interpreter (EDITOR*n is not used for them).
    static int viewNumber(LayerId layer);

    // Publishes the interpreter's pending changes as one journal transaction.
    quint64 publish();

private:
    // A MUX / preview session (O5§5.2): own layer slots (never drawn), own
    // scene scope (private instances), own PREVIEW_SIZE. The default session
    // (6100, internal clients) is the program: `session` null.
    struct Session {
        enum class Kind { Isolated, Shared, Fixed, Preview };
        int id = 0;
        Kind kind = Kind::Isolated;
        QString key;          // "shared:<ip>" / "fixed:<ip>"; empty for per-connection kinds
        std::array<native::Handle, kLayers> layers{};
        std::array<bool, kLayers> active{true, true, true};
        QSize previewSize{-1, -1};
        int refs = 0;
        qint64 idleSinceMs = -1; // shared: last connection closed
        native::ClientContext previewContext; // the scope of its preview copies (preview.cloneScenes = false)
    };
    struct Client {
        native::ClientContext context;
        server::ClientInfo info;
        quint64 previousTransaction = 0; // of the client's previous command (COMMAND_FRAME)
        quint64 lastTransaction = 0;
        bool batch = false;
        qint64 batchSinceMs = 0;
        int sendAnswer = 126;
        std::shared_ptr<Session> session; // null: the default session (the program)
        bool refused = false;             // over mux.maxSessions: closed, its commands ignored
    };
    struct Cmd;
    using Done = std::function<void(server::Answer)>;

    Client &client(quint64 id);
    Outcome dispatch(Client &c, const Cmd &cmd);
    Outcome runInterpreter(Client &c, const QString &command, const QString &echo, bool rootOnly);
    Outcome mainGroup(Client &c, const Cmd &cmd);
    Outcome configurationGroup(Client &c, const Cmd &cmd);
    Outcome rendererGroup(Client &c, const Cmd &cmd);
    Outcome sceneGroup(Client &c, const Cmd &cmd);
    Outcome setObject(Client &c, const Cmd &cmd, int layer, const QString &sceneRef);
    Outcome cue(Client &c, const Cmd &cmd, const QString &sceneRef, const QString &tail);
    Outcome snapshot(Client &c, const Cmd &cmd);
    Outcome commandFrame(Client &c, const Cmd &cmd);
    Outcome preview(Client &c, const Cmd &cmd);
    Outcome peakGetIcon(Client &c, const Cmd &cmd);
    std::optional<Outcome> vizCommunication(Client &c, const Cmd &cmd); // nullopt: the interpreter's
    Outcome muxGroup(Client &c, const Cmd &cmd);
    void cleanup(Client &c);
    void setLayer(int layer, native::Handle scene);
    void setLayer(Client &c, int layer, native::Handle scene);
    void autoStart(native::Scene &s);
    // Sessions.
    std::array<native::Handle, kLayers> &layersOf(Client &c) { return c.session ? c.session->layers : m_layers; }
    const std::array<native::Handle, kLayers> &layersOf(const Client &c) const { return c.session ? c.session->layers : m_layers; }
    static int scopeOf(const Client &c) { return c.context.muxSession; }
    bool accessible(const Client &c, native::Handle h) const;
    void openSession(Client &c);
    void releaseSession(const std::shared_ptr<Session> &s);
    void freeSession(Session &s);
    void closeScope(int scope, const std::array<native::Handle, kLayers> *keep);
    server::CommandServer *serverOf(const Client &c) const;
    // Previews: snapshots of scenes and their director times (O5§4.2).
    PreviewLayer previewLayer(native::Handle scene, const QList<QPair<QString, double>> &pairs);
    void renderPreview(QList<PreviewLayer> layers, QSize outputSize, std::function<void(QImage, QString)> done);
    QSize previewSizeOf(const Client &c) const;
    // Command feedback hooks (O5§3.3).
    void feedbackLayer(int layer, native::Handle scene);
    void feedbackDirectors();
    void feedbackFlush();
    QString scenePath(native::Handle scene) const;

    // Scene references (PO§4.8): "#h", "SCENE*#h", "<uuid>", "SCENE*<uuid>",
    // "SCENE*<path>", layer aliases. Calls back with the handle (loads first)
    // or an error reason.
    void resolveScene(Client &c, const QString &ref, std::function<void(native::Handle, QString)> then);
    // The same in another scope (a session's preview copies).
    void resolveScene(Client &c, native::ClientContext &ctx, const QString &ref, std::function<void(native::Handle, QString)> then);
    native::Handle layerAlias(const Client &c, const QString &token, bool *isAlias = nullptr) const;
    native::Handle loadedByUuid(const QString &uuid, int scope) const;
    native::Handle findLoaded(const Client &c, const QString &ref) const;

    QString onAirInfo() const;
    QString peerInfo() const;
    QString statistics() const;

    void onTick(qint64 tick);

    native::Interpreter &m_in;
    ProgramChannel &m_channel;
    ControllerSettings m_settings;
    QPointer<server::CommandServer> m_server;
    QHash<quint64, std::shared_ptr<Client>> m_clients;
    std::array<native::Handle, kLayers> m_layers{};
    QString m_middleObject; // RENDERER*MIDDLE_LAYER (PO-41): stored, not drawn
    bool m_key = false;
    QHash<QString, QString> m_pathCache; // hub path → uuid (PO§4.8)
    QElapsedTimer m_uptime;
    qint64 m_lastLogicTick = -1;
    // O5.
    QList<QPointer<server::CommandServer>> m_sessionServers;
    QList<QPointer<server::CommandServer>> m_gfxServers;
    QHash<int, std::shared_ptr<Session>> m_sessions;
    QHash<QString, std::shared_ptr<Session>> m_keyedSessions; // shared / fixed by peer
    int m_nextSession = 1;
    native::ClientContext m_previewContext; // the program session's preview copies
    server::ShmServer *m_shm = nullptr;
    Feedback *m_feedback = nullptr;
    std::unique_ptr<PreviewRenderer> m_preview;
    QSize m_previewSize{-1, -1};            // RENDERER PREVIEW_SIZE of the default session
    struct PendingFeedback {
        quint64 transaction = 0;
        QByteArray text;
        qint64 sinceMs = 0;
    };
    QList<PendingFeedback> m_feedbackPending; // RENDERER CURRENT at the frame that shows it
    struct DirectorSeen {
        int direction = 0;
        qint64 baseNs = 0;
        bool running = false;
        double stopAt = 0;
    };
    QHash<native::Handle, DirectorSeen> m_directorsSeen;
    qint64 m_directorsTickNs = -1; // the clock at the last feedbackDirectors() (-1: none yet)
    std::vector<qint64> m_shmLatencyNs; // ring (A20)
    size_t m_shmLatencyPos = 0;
};

} // namespace obc::program
