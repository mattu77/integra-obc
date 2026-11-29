// The editor's view of "an engine" (specs/native/backend.md, cited NB§n;
// split/gui-channel.md SG§3): one interface for every engine on the 6999 text
// link (the original Viz Engine and obc-renderer, both through EngineBackend)
// and for the in-process native backend (obcnative, test harness). The editor
// (src/app, src/model) holds only a CommandBackend*; no editor code branches
// on which engine it is (N§0, SA2): engine differences are capabilities the
// engine reports (MAIN*OBC_CAPABILITIES GET; an error = the empty set).
#pragma once

#include "ReplyParser.h"

#include <QByteArray>
#include <QFuture>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class QImage;
class QWidget;

namespace obc {

struct EngineReply {
    qint64 id = 0;
    QString command;  // the request as sent (without id)
    QString payload;  // reply text (without id), may be empty, may contain '\n'
    bool error = false;
    QString errorReason;   // for ERROR replies or transport failures
    bool transportError = false; // connection lost before the reply arrived

    bool ok() const { return !error; }
    QList<ReplyValue> values() const { return ReplyParser::parse(payload); }
    QString trimmed() const { return payload.trimmed(); }
};

// Safe extraction of values from replies that are about to be spliced into
// new commands. Every helper returns nullopt for ERROR / transport failures and
// for payloads of the wrong shape, so an error text can never end up inside a
// location (e.g. "#S*CAMERAERROR <…>").
namespace reply {
// "7" -> 7 (the whole trimmed payload must be an integer).
std::optional<int> toInt(const EngineReply &r);
// "#4667", "SCENE*#3161" or "4667" -> "#4667".
std::optional<QString> toHandle(const EngineReply &r);
// "<7B852091-DC4F-D74B-BBBA42D985CB555C>" -> the same text (validated).
std::optional<QString> toUuid(const EngineReply &r);
// Non-error payload, trimmed (empty payload is a valid value).
std::optional<QString> toText(const EngineReply &r);
// Handle validation for strings from any source: "#123" -> true.
bool isHandle(const QString &s);
} // namespace reply

// Results of the startup handshake (NB§2.3). There is no licence field: the
// editor reads no licence information from any backend (N§1.4, gap G1).
struct EngineInfo {
    QString version;        // "5.3.0.60024"; native: "OBC <x.y.z>"
    QString startupMode;    // "ARTIST"
    bool trioActive = false;
    bool onAir = false;
    int dbGlobalTimeout = 0;
    int dbOpenServerTimeout = 0;
    QString dataRoot;
    // DATABASE STATUS: state, user, server name, naming host, naming port, timeout
    QString dbState;
    QString dbUser;
    QString dbServer;
    QString dbNamingHost;
    int dbNamingPort = 0;
    int dbTimeout = 0;
    QString dbFailover;
    QString videoOutput;    // CONFIGURATION*VIDEO*OUTPUT
    QSize outputSize;       // MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE
    bool outputInterlaced = false;
    // MAIN*OBC_CAPABILITIES GET (SG§3.1): the engine's token line; empty when
    // the engine answered with an error (Viz.exe) = the Viz defaults.
    QString capabilities;
    QStringList handshakeErrors; // commands that answered with ERROR
};

// What the editor may rely on (NB§1.3). The editor asks for capabilities,
// never "is this Viz.exe".
struct BackendCapabilities {
    enum class IconSource { Engine6998, OwnSvg, OwnRendered };
    // From the engine's token line (SG§3.1); unknown tokens are ignored, a
    // missing token keeps the Viz value. The empty line is the Viz column.
    static BackendCapabilities fromEngineTokens(const QString &line);
    bool hasToken(const QString &token) const { return tokens.contains(token); }
    QString tokenValue(const QString &name) const; // "exit=owner" → "owner"; empty when absent
    QStringList tokens;                 // the raw tokens, as reported
    bool worldSpaceAlwaysValid = false; // Local/World transformation spaces (G12)
    bool rendersWithoutView = false;    // playback, INFO_STATE, BOUNDING_BOX of a scene not shown
    bool pushesPlaybackState = false;   // stateChanged() carries director states (NB§1.4)
    bool pushesPropertyChanges = false; // the property poll may slow down (NF§4)
    bool sharedWithOtherClients = true; // "shared scene" and "foreign GUI" rules
    bool hostsForeignWindow = true;     // obchost / XEmbed / map watchdog
    bool hasScripting = true;           // VizScript compiles and runs (native I1: placeholder)
    bool canWriteEngineConfig = true;   // whitelisted CONFIGURATION SETs reach an engine file
    bool canMergeGeometry = true;       // GEOM MERGE / SPLIT (native I1: deferred, NC T-29)
    bool canUngroupSubscene = true;     // SUBSCENE UNGROUP / GROUP (native I1: deferred, NC SU-08)
    bool perClientUndo = false;         // undo instances per client (SD5): foreign GUIs do not matter
    bool rendererEditor = false;        // EDITOR*1 exists from the start, no host window needed (SG§5.1)
    bool localPaths = false;            // archive / import paths are local (no Wine Z: mapping)
    IconSource iconSource = IconSource::Engine6998;
};

// Optional pushed state of the native backend (NB§1.4). The editor works
// with polling alone; this only lets it poll less.
struct BackendState {
    struct Director {
        QString handle;  // "#123"
        bool running = false;
        double time = 0;
    };
    QString scene;              // "#S" the state belongs to
    QList<Director> directors;  // changed directors
    std::optional<bool> dirty;  // the scene's changed flag, when it changed
    QStringList changedObjects; // locations of objects that changed ("#c", "#c*TRANSFORMATION")
};

// A scene view created by the backend for the Scene Editor dock (NB§2.1).
struct SceneViewHandle {
    QWidget *widget = nullptr;  // placed where the engine's host container was (owned by the dock)
    QString editorLocation;     // "EDITOR*n"; may arrive later through sceneViewReady()
};

// Services that replace engine-only ports and objects (NB§3).
class IconService
{
public:
    virtual ~IconService() = default;
    using IconHandler = std::function<void(const QByteArray &png, const QString &error)>;
    // An object or plugin icon ("GEOM*#4127", "BUILT_IN*GEOM*Cube") as PNG;
    // an error (or empty PNG) makes the caller use its SVG fallback.
    virtual void requestIconPng(const QString &key, int w, int h, QObject *context, IconHandler handler) = 0;
    virtual bool isAvailable() const = 0;
};

class PathService
{
public:
    virtual ~PathService() = default;
    // A local (Linux) path as the backend wants it in ARCHIVE commands
    // (NB§3.2) and in the file-import commands (NB§3.3): the Viz adapter maps
    // it to the Wine `Z:` forms (backslashes for archives, E§5; forward
    // slashes for imports, E§6.1), the native backend takes it as it is.
    virtual QString archivePath(const QString &localPath) const = 0;
    virtual QString importPath(const QString &localPath) const = 0;
};

// S6 (lifecycle.md SL§9, QUESTIONS SP-Q8): the editor's files for a renderer on
// another machine. Paths in `ARCHIVE …` and `… IMPORT` commands are the renderer's;
// the editor uploads a local file into the renderer's staging folder first (and
// downloads what the renderer wrote there). Null for an engine on this machine.
class FileTransfer
{
public:
    virtual ~FileTransfer() = default;
    // `remotePath`: the renderer's path of the file; empty with `error` on a failure.
    using PathDone = std::function<void(const QString &remotePath, const QString &error)>;
    using Done = std::function<void(const QString &error)>;
    // Copies a local file into the staging folder (the same local file again: the cached copy
    // when its size and modification time did not change).
    virtual void upload(const QString &localPath, QObject *context, PathDone done) = 0;
    // A fresh path in the staging folder for the renderer to write (ARCHIVE STORE).
    virtual void stagePath(const QString &fileName, QObject *context, PathDone done) = 0;
    // Copies a staged file back to `localPath` (written next to it, then renamed).
    virtual void download(const QString &remotePath, const QString &localPath, QObject *context, Done done) = 0;
    // Removes a staged file (best effort).
    virtual void remove(const QString &remotePath) = 0;
};

class CommandBackend : public QObject
{
    Q_OBJECT
public:
    using ReplyHandler = std::function<void(const EngineReply &)>;
    // Quit: the editor closed its scenes, release everything; Disconnect: the
    // editor's close sequence did not complete, keep what an engine may still use.
    enum class ShutdownMode { Quit, Disconnect };

    explicit CommandBackend(QObject *parent = nullptr);
    ~CommandBackend() override;

    // Commands OBC Editor must never send (scene-tree-commands.md §7,
    // editor-commands-m6.md §0, NC§2.2): a property of the language shared by
    // both backends, so a refused command is refused identically. Returns the
    // reason, or an empty string when the command may be sent.
    static QString refusalReason(const QString &command);
    // The configuration keys OBC may SET (E§9.3): "IMPORT*3*PATH",
    // "ARCHIVE*1*ALIAS", "IMPORT*PATH_DEFAULT", "IMPORT_DEFAULT_TYPE".
    static bool isConfigurationWriteAllowed(const QString &key);
    // `CONFIGURATION*COMMUNICATION*<row> SET …` of the Communication page (gfx-channels.md GFX§8.4):
    // allowed only toward an engine reporting `config=communication`.
    static bool isCommunicationWrite(const QString &command);

    // --- commands (EngineLink semantics, NB§1.2) ---------------------------------
    // With a reply id; the handler is called from the event loop, in request
    // order, never inside send(). Returns the id, or -1 when not connected
    // (the handler then gets a transport error asynchronously).
    virtual qint64 send(const QString &command, ReplyHandler handler = {}) = 0;
    // As above, but the handler is dropped if `context` is destroyed first.
    virtual qint64 send(const QString &command, QObject *context, ReplyHandler handler) = 0;
    virtual QFuture<EngineReply> request(const QString &command) = 0;
    // Fire-and-forget (`-1 <command>`): no reply; errors are not reported.
    virtual bool post(const QString &command) = 0;
    virtual int pendingCount() const = 0;
    // Blocks until everything queued has been handed over (used on shutdown).
    virtual bool flush(int msecs = 1000) = 0;
    virtual bool isConnected() const = 0;
    virtual void setLoggingEnabled(bool on) = 0;
    virtual bool loggingEnabled() const = 0;

    // --- session --------------------------------------------------------------------
    // Viz: connect + handshake; native: create the runtime and fill
    // engineInfo(). Both end with handshakeFinished() (or handshakeFailed()).
    virtual void start() {}
    // Releases what the backend holds after the editor closed its scenes
    // (NB§2.2). Returns false when an engine did not confirm that it released
    // our view window (the caller must then keep it alive).
    virtual bool shutdown(ShutdownMode mode = ShutdownMode::Quit)
    {
        Q_UNUSED(mode);
        return true;
    }
    virtual const EngineInfo &engineInfo() const = 0;
    virtual bool handshakeDone() const = 0;
    virtual BackendCapabilities capabilities() const = 0;
    // "Viz Engine 5.3.0.60024" / "OBC Renderer 0.1.0" (top bar indicator),
    // from the capabilities' product= / version= tokens (SG§3.1).
    virtual QString displayName() const;

    // --- view (NB§2.1, view.md) -------------------------------------------------
    // Creates the Scene Editor view. The widget is valid at once; the editor
    // location may come later (sceneViewReady()). The default has no view.
    virtual SceneViewHandle createSceneView(QWidget *parent)
    {
        Q_UNUSED(parent);
        return {};
    }
    virtual void destroySceneView(const SceneViewHandle &view) { Q_UNUSED(view); }
    // The last presented scene frame of the backend's own view (self-tests,
    // NB§4); a null image when the backend cannot grab its view.
    virtual QImage grabSceneFrame(bool withOverlays = false);
    // The Snap button (ui/scene-editor-snapshot.md): the view's scene frame
    // rendered at `size` without overlays, the key in its alpha (premultiplied
    // RGBA8); null when the backend cannot render its view at another size.
    virtual QImage snapshotFrame(QSize size);

    // Makes sure the view is visible (the Viz host's map watchdog,
    // render-host.md); how the view is hosted, for the status bar.
    virtual void ensureViewVisible() {}
    virtual QString viewDescription() const { return {}; }

    // --- engine quirks the editor must handle, as properties of the backend ----
    // Brackets a scene load (NB§2.4: the Viz adapter's bulk-update guard
    // GLOBAL*IGNORE_GUI_REBUILD / SCENE_EDITOR*UPDATE / RENDERER*UPDATE; no-op natively).
    virtual void beginBulkUpdate() {}
    virtual void endBulkUpdate() {}
    // Showing a freshly loaded scene sets its changed flag (QUESTIONS M6-I1);
    // the editor then clears it once, if nothing was edited (G6, NC§1.4 X7).
    virtual bool showMarksSceneChanged() const { return false; }
    // Other clients have editor windows on this engine: the editor leaves
    // undo instances alone (scene-tree-commands.md §3.3, Q17/Q28).
    virtual bool foreignClientsPresent() const { return false; }

    // --- services (NB§3) ------------------------------------------------------------
    virtual IconService *icons() { return nullptr; }
    virtual const PathService *paths() const;
    // S6: non-null when the engine is on another machine (its files are not ours).
    virtual FileTransfer *fileTransfer() { return nullptr; }

signals:
    void connected();
    void disconnected();
    void connectionError(const QString &message);
    void handshakeFinished(const obc::EngineInfo &info);
    void handshakeFailed(const QString &message);

    // Unsolicited id-0 messages.
    void information(const QString &text);   // 0 INFORMATION <text>
    void informationEnd();                   // 0 INFORMATION_END
    void engineCommand(const QString &text); // 0 COMMAND <text>
    void unsolicited(const QString &raw);    // every id-0 message, payload only

    // A command was refused by the guard (see refusalReason()); nothing was sent.
    void commandRefused(const QString &command, const QString &reason);
    // Any reply carrying ERROR.
    void errorReply(qint64 id, const QString &command, const QString &reason);
    // Every line sent ('>') or received ('<'), when logging is enabled.
    void commandLogged(QChar direction, const QString &line);

    // The view's editor location is known (createSceneView()).
    void sceneViewReady(const QString &editorLocation);
    // The view could not be created; `message` explains why (e.g. CONFIG mode).
    void sceneViewFailed(const QString &message);
    // NB§1.4 (native only; optional for Viz).
    void stateChanged(const obc::BackendState &state);
    // A status line for the user (e.g. "Not saved: …", NR§3.3).
    void statusMessage(const QString &text);
    // The Scene Editor dock's info line from the view ("Approximate: …",
    // NV§6.3); empty for an exact frame.
    void viewStatusChanged(const QString &text);
};

} // namespace obc

Q_DECLARE_METATYPE(obc::EngineInfo)
Q_DECLARE_METATYPE(obc::EngineReply)
Q_DECLARE_METATYPE(obc::BackendState)
