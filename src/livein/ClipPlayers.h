// OBC's Clip channel players (specs/render/clip-players.md CP, the player side of
// specs/render/clip-channels.md CL): one player per Clip channel 1 … 32 of a
// renderer process, global to every scene, layer and view (CL§1.1). A player plays
// a video file (or a still image) with the transport of CL§2.2 / §5.2, decoding with
// FFmpeg on a thread of its own: frame-accurate seeking (from the keyframe before),
// decode-ahead into a small frame cache, so neither the interpreter nor a render
// thread ever waits for a file. The transport steps once per program tick
// (render::live::programTick, CL§5.1: position += SPEED × clip rate / output rate,
// the shown frame is its floor); stage clip keys drive a player directly by stage
// time (render::live::stageClip, CL§4.3). The pictures go to render::live as
// pictures 33 … 64 (codec::pictureOf), exactly like a Live channel's.
#pragma once

#include <QList>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>

#include <memory>

namespace obc::livein {

constexpr int ClipChannels = 32;

// What a file holds (CL§2.6 `INFO GET`, CP§3).
struct ClipInfo {
    bool ok = false;
    QString error;
    qint64 frames = 0;           // frame count (1 for a still image)
    int width = 0, height = 0;
    int rateNum = 25, rateDen = 1;
    bool interlaced = false;
    QString colorSpace = QStringLiteral("ITUR_BT_709");
    int bpc = 8;
    bool alpha = false;          // an embedded alpha channel
    bool still = false;          // a still image: unbounded (CL§2.3)
    QString keyPath;             // a companion key clip `<name>_key.<ext>` (CL§5.4), or empty
    QString codec;
    double fps() const { return rateDen > 0 && rateNum > 0 ? double(rateNum) / double(rateDen) : 25.0; }
    double duration() const { return frames / fps(); }
};
// Reads the file's header (blocks for at most `timeoutMs`; the interpreter's NAME SET and
// INFO GET use it, CP§3). Results are cached by path, size and modification time.
ClipInfo probeClip(const QString &path, int timeoutMs = 3000);
// The INFO GET block (CL§2.6): frame_count … bpc, one key per line.
QString clipInfoText(const ClipInfo &info);
// FFmpeg built in.
bool clipDecodingAvailable();

// --- clip names and paths (CL§2.5, CP§2) ---------------------------------------------------

struct ClipPaths {
    QStringList roots;                        // <clip_root>: the first that has the file wins
    QList<QPair<QString, QString>> aliases;   // a name prefix (D:/clips/) → a local directory
    bool operator==(const ClipPaths &o) const = default;
};
// $XDG_DATA_HOME/obc/clips (QStandardPaths GenericDataLocation + /obc/clips).
QString defaultClipRoot();
// `root` = directories separated by ';' (empty: the default), `aliases` = `prefix=dir`
// pairs separated by ';'.
ClipPaths parseClipPaths(const QString &roots, const QString &aliases);
QString clipRootsText(const ClipPaths &paths);
QString clipAliasesText(const ClipPaths &paths);
// The variables of a name besides <clip_root> (CL§2.5).
struct ClipNameContext {
    QString baseScene;      // <base_scene_name>
    QString absoluteScene;  // <absolute_scene_name> (/folder/scene)
};
// The local file of a clip name: variables expanded, aliases applied, <clip_root> searched
// in each root; `*relative` = the name without its root (NAME_RELATIVE). Empty when
// nothing matches an existing file (`*expanded` still gets the name with the first root).
QString resolveClipName(const QString &name, const ClipPaths &paths, const ClipNameContext &ctx = {}, QString *relative = nullptr,
                        QString *expanded = nullptr);
// A directory below the first root (`subdir` relative, no ".."): one line per entry,
// `D <name>` for a directory, `F <name> <bytes>` for a file (CP§4.3, the editor's browser
// of a remote renderer). Empty string + error when it cannot be read.
QString listClipDirectory(const ClipPaths &paths, const QString &subdir, QString *error);

// --- the players ------------------------------------------------------------------------------

struct ClipQueueEntry {
    QString name;           // as given
    double in = -1, out = -1; // seconds (−1: the clip's own)
    double loopIn = -1, loopOut = -1;
    int loopCount = 0;
};

// The per-player transport settings (CL§2.3; the scene stores some of them, CL§3.2).
struct ClipParams {
    bool loopMode = false;
    int repeatMode = 0;       // 0 NONE, 1 FIELD, 2 FRAME
    bool upscaleLuma = false;
    double speed = 1;
    bool autorun = false;
    double loopIn = 0, loopOut = -1; // 4-point loop, seconds (loopOut < 0: none)
    int loopCount = 0;        // −1 infinite
    bool loopOnContinue = false;
    bool operator==(const ClipParams &o) const = default;
};

struct ClipLoad {
    QString name;             // as given (NAME GET answers it expanded, CL§2.2)
    QString path;             // the resolved local file
    QString expanded;         // the name with <clip_root> expanded
    QString relative;         // the name without the root
    double in = -1, out = -1; // seconds (−1: whole clip)
};

struct ClipPlayerStatus {
    QString state = QStringLiteral("EMPTY"); // EMPTY LOADING CUED PLAYING PAUSED STOPPED EOF ERROR
    QString name, expanded, relative, path, error;
    qint64 position = 0;      // the shown frame (clip frames)
    qint64 length = 0;        // clip frames (0: none / unknown)
    qint64 markIn = 0, markOut = 0;
    double fps = 0, outputRate = 0;
    bool stage = false;       // driven by stage clip keys at the moment
    QString pendingName, pendingState;
    int queued = 0;
    quint64 shownFrames = 0, lateFrames = 0, decodedFrames = 0;
    double decodeMs = 0, convertMs = 0;
    QSize size;
    bool alpha = false;
};

class ClipPlayerManager
{
public:
    ClipPlayerManager();
    ~ClipPlayerManager();
    ClipPlayerManager(const ClipPlayerManager &) = delete;
    ClipPlayerManager &operator=(const ClipPlayerManager &) = delete;

    // Usable channels 1 … count (CL§2.8 "the number of usable clip channels"); the others
    // answer as the original's INACTIVE channels.
    void setChannels(int count);
    int channels() const;
    bool available(int channel) const;
    void setPaths(const ClipPaths &paths);
    ClipPaths paths() const;
    void setBufferFrames(int frames); // decode-ahead per player (CP§5.2)
    int bufferFrames() const;

    // The clock (CP§5.1): by default the transport steps on every program tick
    // (render::live::programTick) and, while no program ticks come, on an internal clock
    // at the output rate. A manual clock (tests) steps only on tick().
    void setOutputRate(double ticksPerSecond, double framesPerSecond);
    void setManualClock(bool manual);
    void tick();
    // Answers render::live::stageClip (on by default; tests may switch it off).
    void setStageDriven(bool on);

    // Transport (never blocks: files open on the player's thread).
    void load(int channel, const ClipLoad &load, const ClipParams &params);
    void loadPending(int channel, const ClipLoad &load);
    void control(int channel, const QString &command);        // PLAY PAUSE CONTINUE STOP FLUSH INC_FRAME DEC_FRAME
    void pendingControl(int channel, const QString &command); // … SWAP SWAP_EOF
    void setParams(int channel, const ClipParams &params);
    ClipParams params(int channel) const;
    void setInOut(int channel, double in, double out);        // seconds, −1 keeps
    void cue(int channel, double seconds);                    // CUE SET: show that frame
    void queueInsert(int channel, const ClipQueueEntry &entry, int position = -1);
    void queueReplace(int channel, const ClipQueueEntry &entry, int position);
    void queueDelete(int channel, int position);
    void queueMove(int channel, int from, int to);
    void queueFlush(int channel);
    QList<ClipQueueEntry> queue(int channel) const;

    ClipPlayerStatus status(int channel) const;
    // The STATUS GET block (CL§2.6): duration … output_frame_rate.
    QString statusText(int channel) const;
    // The one-line state of the renderer's configuration page (CP§4.2).
    QString statusLine(int channel) const;

    // Tests: waits until the player shows the frame its transport wants (decoded and
    // published), at most `timeoutMs`.
    bool waitShown(int channel, int timeoutMs);
    void stopAll(int timeoutMs = 3000);

    struct Private;

private:
    std::shared_ptr<Private> d;
};

} // namespace obc::livein
