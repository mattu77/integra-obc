// Post rendering (specs/output/post.md PR): post mode (PR§2), the
// `RENDER_TO_DISK` manager of the GUI channel (PR§3) and the offline job
// (PR§4): a snapshot of an editor's scene rendered frame by frame on its own
// offscreen renderer and written by videocodec::PostWriter. Interpreter
// thread, except the job's own thread.
#pragma once

#include "server/CommandServer.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSize>
#include <QString>

#include <functional>
#include <memory>

class QOffscreenSurface;
class QSurfaceFormat;

namespace obc::native {
class Interpreter;
}
namespace obc::program {
class ProgramController;
class ProgramChannel;
} // namespace obc::program

namespace obc::renderer {

class PostController : public QObject
{
    Q_OBJECT
public:
    using Outcome = server::CommandExecutor::Outcome;
    using GlSurfaceFactory = std::function<QOffscreenSurface *(const QSurfaceFormat &)>;

    PostController(native::Interpreter &interpreter, program::ProgramChannel &channel, GlSurfaceFactory glSurface, bool onAir,
                   QObject *parent = nullptr);
    ~PostController() override;

    // The renderer's mode (SL§2.3): post mode is refused on air (PR§2).
    void setOnAir(bool on) { m_onAir = on; }
    bool postMode() const { return m_postMode; }

    // `RENDERER*POST_MODE GET|SET` from `client`.
    Outcome postModeCommand(quint64 client, const QString &verb, const QStringList &args, const QString &echo);
    // `RENDER_TO_DISK…` (steps without the root). `defaultEditor`: the client's lowest scene editor (0: none).
    Outcome command(quint64 client, const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo,
                    int defaultEditor);
    // The client went away: its post mode ends (PR§2).
    void clientGone(quint64 client);

    // PR§4.4: the latest written frame for the editor's preview (6998 `OBC_POST_PREVIEW`):
    // "<frame>\n" and, when it is newer than `since`, a PNG scaled into maxW × maxH.
    QByteArray preview(int maxW, int maxH, qint64 since) const;
    // PR§3.4: where templates are kept (one JSON file each).
    void setTemplateDir(const QString &dir) { m_templateDir = dir; }

    // PR§3.3 for a scene name / hub path.
    static QString expand(const QString &clipName, const QString &sceneName, const QString &scenePath);

private:
    struct Job;
    void leavePostMode();
    void stopJob(bool wait);
    QString status() const;

    Outcome manager(const QString &verb, const QStringList &args, const QString &echo, quint64 client, int defaultEditor);
    Outcome plugin(const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo);
    Outcome record(const QStringList &args, const QString &echo, quint64 client, int defaultEditor);
    bool alphaPossible() const;
    Outcome templates(const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo);
    QString templateFile(const QString &name) const;
    QStringList templateNames() const;
    void fixCodecChoice();

    native::Interpreter &m_in;
    program::ProgramChannel &m_channel;
    GlSurfaceFactory m_glSurface;
    bool m_onAir = false;
    bool m_postMode = false;
    quint64 m_postClient = 0;
    bool m_updateBefore = true;

    // PR§3.1 / §3.2 settings.
    QString m_plugin = QStringLiteral("FFMPEG");
    bool m_rgba = false;
    QString m_frameFormat = QStringLiteral("FRAMES_FULLRATE");
    qint64 m_start = 0, m_end = 249;
    QSize m_resolution; // empty: the program format
    QString m_clipName = QStringLiteral("<clip_root>post/<base_scene_name>");
    int m_editor = 0;   // 0: the asking client's lowest editor
    QString m_container = QStringLiteral("mov"), m_codec, m_encoder;
    int m_quality = 90, m_jpgQuality = 95;
    double m_bitrate = 0;
    bool m_premultiplied = false;
    bool m_capsReady = false; // fixCodecChoice() ran (the encoder probe)

    std::shared_ptr<Job> m_job;
    QString m_templateDir;
    QString m_template; // the loaded / last saved template ("" none)
};

} // namespace obc::renderer
