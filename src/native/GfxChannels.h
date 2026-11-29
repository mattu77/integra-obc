// The scenes of the 32 engine-global GFX channels for the renderers of the process
// (specs/render/gfx-channels.md GFX§6, §8.2; user decision 2026-11-20: GFX channels are
// engine-global). The interpreter thread hands over (Runtime::publishGfx) each channel's scene
// as a SceneSource with its director clocks, camera and size; a renderer that shows the channel
// in a frame (render::GfxPass, through render::gfx::setSource) asks for the channel's scene
// evaluated at the frame's time and draws it on its own GPU, inside its own frame — no read-back,
// no thread of its own, no second context.
//
// Per channel one mirror, built on a worker when the scene changes (the old one is shown
// meanwhile), evaluated at most once per distinct time (fast updates as the program layers do);
// every renderer of the process (program layers, editor views, snapshots) shares it. The program
// asks for its next tick ahead, so its render thread normally only takes a finished evaluation.
#pragma once

#include "ViewFeed.h"

#include "render/GfxPass.h"

#include <QSize>

#include <memory>

namespace obc::native {

class GfxScenes
{
public:
    struct Job {
        std::shared_ptr<const SceneSource> source; // null: the channel shows nothing
        QList<DirectorClock> clocks;               // baseNs on the steady clock
        int camera = 1;                            // 1-based camera of the scene
        std::shared_ptr<const codec::Element> mainCamera; // MAIN_SCENE: this camera element replaces camera 1
        QSize size{1920, 1080};
        quint64 serial = 0;          // grows with every change (a new evaluation)
        const void *owner = nullptr; // the Runtime that published it
    };

    // The process's table (registers itself as render::gfx's source).
    static GfxScenes &instance();
    ~GfxScenes();

    // Interpreter thread.
    void setJob(int channel, Job job);
    void clearOwner(const void *owner); // a Runtime goes: its channels show nothing
    // Render threads: channel n's scene at `timeNs` (steady clock).
    render::gfx::Frame frame(int channel, qint64 timeNs);
    // A renderer's next frame is at `nextNs`: while a director runs the scene is evaluated for it
    // on a worker (the next frame() at that time takes it).
    void ahead(int channel, qint64 nextNs);
    // Evaluations of channel n so far (tests).
    quint64 evaluations(int channel) const;

private:
    GfxScenes();
    struct Channel;
    std::shared_ptr<render::EvaluatedScene> evaluate(Channel &c, const QHash<QString, double> &times, bool copy = false);
    std::unique_ptr<Channel> m_channels[33];
};

} // namespace obc::native
