// The renderer's Clip channel players as the interpreter sees them (clip-channels.md
// CL§2.2–§2.6, clip-players.md CP§4): the host installs a control (obc-renderer and the
// in-process harness: livein::ClipPlayerManager through livein/ClipControl.h); without
// one, or for a channel the control does not make available, a Clip channel answers as
// the original's INACTIVE channels did when the transcripts were taken (no player:
// NAME GET empty, POSITION 0 …). Every call returns at once (files open on the players'
// threads); probe() reads a file header with a deadline.
#pragma once

#include <QString>
#include <QStringList>

#include <optional>

namespace obc::native {

struct ClipPlayerParams {
    bool loopMode = false;
    int repeatMode = 0;       // 0 NONE, 1 FIELD, 2 FRAME
    bool upscaleLuma = false;
    double speed = 1;
    bool autorun = false;
    double loopIn = 0, loopOut = -1; // seconds (loopOut < 0: no 4-point loop)
    int loopCount = 0;        // −1 infinite
    bool loopOnContinue = false;
};

// A file as the media library sees it (CL§2.6).
struct ClipMedia {
    bool ok = false;          // opened
    bool exists = false;      // the name resolves to a file
    qint64 frames = 0;
    double fps = 25;
    bool still = false;
    QString info;             // the INFO GET block
    double length() const { return fps > 0 ? double(frames) / fps : 0; }
};

class ClipPlayerControl
{
public:
    virtual ~ClipPlayerControl() = default;
    // Channel n (1 … 32) has a player (the renderer configuration's usable channels).
    virtual bool available(int channel) = 0;
    // `name` as given (path variables, <clip_root>, aliases resolved by the control);
    // `scene` = the scene's absolute name (/folder/scene) for <base_scene_name> …
    virtual ClipMedia probe(const QString &name, const QString &scene) = 0;
    virtual void load(int channel, const QString &name, double in, double out, const ClipPlayerParams &params, const QString &scene) = 0;
    virtual void loadPending(int channel, const QString &name, double in, double out, const QString &scene) = 0;
    // PLAY PAUSE CONTINUE STOP FLUSH INC_FRAME DEC_FRAME (pending: also SWAP SWAP_EOF).
    virtual void control(int channel, const QString &command, bool pending) = 0;
    virtual void setParams(int channel, const ClipPlayerParams &params) = 0;
    virtual ClipPlayerParams params(int channel) = 0;
    virtual void setInOut(int channel, double in, double out) = 0; // seconds, −1 keeps
    virtual void cue(int channel, double seconds) = 0;
    // QUEUE INSERT / REPLACE / DELETE / MOVE / FLUSH / LIST (CL§2.2): the reply, or an
    // error text starting with "ERROR:".
    virtual QString queue(int channel, const QString &verb, const QStringList &args, double frameRate, const QString &scene) = 0;
    // Run-time reads: NAME, NAME_RELATIVE, POSITION, LENGTH, STATUS, PLAYER, IN, OUT
    // (seconds), STATE, PENDING*NAME, LOADED (1 when a clip is in the player).
    virtual QString read(int channel, const QString &what) = 0;
    // CONFIGURATION*OBC_CLIPIN*… (CP§4.1): nullopt for an unknown key; set: empty when applied.
    virtual std::optional<QString> configGet(const QString &key) = 0;
    virtual QString configSet(const QString &key, const QString &value) = 0;
};

} // namespace obc::native
