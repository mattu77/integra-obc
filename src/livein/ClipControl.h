// The interpreter's view of the Clip channel players (native/ClipPlayerControl.h) over
// livein::ClipPlayerManager: names resolved with the players' clip roots and aliases,
// seconds handed on, the run-time reads and the configuration keys of
// clip-players.md CP§4.1 (`CONFIGURATION*OBC_CLIPIN*…`). obc-renderer adds a hook that
// keeps the changed keys in its configuration file; the in-process harness has none.
#pragma once

#include "ClipPlayers.h"

#include "native/ClipPlayerControl.h"

#include <functional>
#include <memory>

namespace obc::livein {

class ClipControl : public native::ClipPlayerControl
{
public:
    // `saved(fileKey, value)`: a configuration key changed (clipin.root …).
    using Saved = std::function<void(const QString &fileKey, const QString &value)>;
    explicit ClipControl(std::shared_ptr<ClipPlayerManager> players, Saved saved = {});

    bool available(int channel) override;
    native::ClipMedia probe(const QString &name, const QString &scene) override;
    void load(int channel, const QString &name, double in, double out, const native::ClipPlayerParams &params, const QString &scene) override;
    void loadPending(int channel, const QString &name, double in, double out, const QString &scene) override;
    void control(int channel, const QString &command, bool pending) override;
    void setParams(int channel, const native::ClipPlayerParams &params) override;
    native::ClipPlayerParams params(int channel) override;
    void setInOut(int channel, double in, double out) override;
    void cue(int channel, double seconds) override;
    QString queue(int channel, const QString &verb, const QStringList &args, double frameRate, const QString &scene) override;
    QString read(int channel, const QString &what) override;
    std::optional<QString> configGet(const QString &key) override;
    QString configSet(const QString &key, const QString &value) override;

    ClipPlayerManager &players() { return *m_players; }
    // clip_load_on_scene_load (CL§1.3): a scene load gives its stored clips to the players.
    void setLoadOnSceneLoad(bool on) { m_loadOnSceneLoad = on; }

private:
    ClipLoad loadOf(const QString &name, double in, double out, const QString &scene) const;
    std::shared_ptr<ClipPlayerManager> m_players;
    Saved m_saved;
    bool m_loadOnSceneLoad = true;
};

// Timecode `hh:mm:ss:ff` at `fps` (or plain seconds) → seconds; nullopt when not one.
std::optional<double> clipTimecodeSeconds(const QString &text, double fps);

} // namespace obc::livein
