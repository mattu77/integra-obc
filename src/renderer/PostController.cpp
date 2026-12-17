#include "PostController.h"

#include "native/Interpreter.h"
#include "native/Runtime.h"
#include "native/SceneMirror.h"
#include "native/ScriptBridge.h"
#include "native/Stage.h"
#include "program/ProgramChannel.h"
#include "render/LiveScene.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"
#include "videocodec/PostWriter.h"

#include <QCoreApplication>
#include <QBuffer>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHostInfo>
#include <QLoggingCategory>
#include <QNetworkInterface>
#include <QPointer>
#include <QStandardPaths>

#include <cmath>
#include <cstring>
#include <deque>

namespace obc::renderer {

Q_LOGGING_CATEGORY(lcPost, "obc.post")

using server::Answer;

namespace {

using Outcome = server::CommandExecutor::Outcome;

Answer okAnswer(const QString &payload = {})
{
    return Answer{payload, false};
}

Answer errorAnswer(const QString &echo, const QString &reason)
{
    return Answer{server::errorPayload(echo, reason), true};
}

Outcome okNow(const QString &payload = {})
{
    return Outcome{okAnswer(payload), {}};
}

Outcome errorNow(const QString &echo, const QString &reason)
{
    return Outcome{errorAnswer(echo, reason), {}};
}

QString notInObc()
{
    return QStringLiteral("not available in OBC");
}

const QStringList kPlugins{QStringLiteral("FFMPEG"), QStringLiteral("PNG"), QStringLiteral("JPG"), QStringLiteral("TGA")};

const videocodec::PostCodec *findCodec(const QString &id)
{
    for (const videocodec::PostCodec &c : videocodec::postCaps().codecs)
        if (c.id == id)
            return &c;
    return nullptr;
}

const videocodec::PostContainer *findContainer(const QString &id)
{
    for (const videocodec::PostContainer &c : videocodec::postCaps().containers)
        if (c.id == id)
            return &c;
    return nullptr;
}

QString clipRoot()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (dir.isEmpty())
        dir = QDir::homePath() + QStringLiteral("/Videos");
    return dir + QStringLiteral("/OBC/");
}

// PR§4.1: weave two field renders into one frame. `firstEven`: the first field gives the even lines.
QImage weave(const QImage &first, const QImage &second, bool firstEven)
{
    QImage out = first.copy();
    const int bpl = int(qMin(out.bytesPerLine(), second.bytesPerLine()));
    for (int y = firstEven ? 1 : 0; y < out.height() && y < second.height(); y += 2)
        std::memcpy(out.scanLine(y), second.constScanLine(y), size_t(bpl));
    return out;
}

} // namespace

// --- the job (PR§4) ---------------------------------------------------------------------------

struct PostController::Job {
    // Inputs (fixed at RECORD).
    std::shared_ptr<const native::SceneSource> source;
    int camera = 1;
    QStringList directors; // paths of every director (depth > 0)
    QList<double> offsets; // per director: its offset and those of the directors above it (PO§4.1)
    videocodec::PostSettings ws;
    qint64 start = 0, end = 0;
    bool interlaced = false, firstEven = true;
    qint64 rateNum = 50, rateDen = 1; // the program clock (ticks per second)
    int samples = -1;
    bool openGL = false;
    GlSurfaceFactory gl;
    QString warning;

    // State (mutex).
    mutable QMutex mutex;
    QString state = QStringLiteral("RECORDING"); // RECORDING DONE STOPPED ERROR
    qint64 frame = 0;   // the last clip frame written (start − 1 before the first)
    double fps = 0;
    QString error, path;
    qint64 written = 0;
    double seconds = 0;
    QImage latest;          // the last written frame (PR§4.4)
    qint64 latestFrame = -1;
    std::atomic<bool> stop{false};
    std::thread thread;

    void run(std::function<void(QString error)> opened);
    void finish(const QString &newState, const QString &why = {})
    {
        QMutexLocker l(&mutex);
        state = newState;
        error = why;
    }
};

void PostController::Job::run(std::function<void(QString)> opened)
{
    QElapsedTimer total;
    total.start();
    // The renderer: the program's backend, like the preview thread (O5§4.2).
    QString why;
    const auto backend = !qEnvironmentVariableIsEmpty("OBC_RHI") ? render::OffscreenRenderer::Backend::Auto
                       : openGL                                ? render::OffscreenRenderer::Backend::OpenGL
                                                               : render::OffscreenRenderer::Backend::Vulkan;
    std::unique_ptr<render::OffscreenRenderer> renderer = render::OffscreenRenderer::create(backend, &why, gl);
    if (!renderer && backend != render::OffscreenRenderer::Backend::Auto)
        renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &why, gl);
    if (!renderer) {
        finish(QStringLiteral("ERROR"), QStringLiteral("no renderer: ") + why);
        opened(QStringLiteral("no renderer: ") + why);
        return;
    }
    native::SceneMirror mirror(source);
    if (!mirror.isValid()) {
        const QString e = QStringLiteral("cannot build the scene copy: ") + mirror.error();
        finish(QStringLiteral("ERROR"), e);
        opened(e);
        return;
    }
    videocodec::PostWriter writer;
    if (!writer.open(ws, &why)) {
        finish(QStringLiteral("ERROR"), why);
        opened(why);
        return;
    }
    {
        QMutexLocker l(&mutex);
        path = writer.path();
        frame = start - 1;
    }
    qCInfo(lcPost).noquote() << "post:" << writer.path() << "frames" << start << "…" << end << (interlaced ? "interlaced" : "full frame")
                             << ws.size.width() << "x" << ws.size.height() << "on" << renderer->backendName();
    opened(QString());

    render::LiveScene &live = mirror.live();
    bool first = true;
    auto renderAt = [&](qint64 tick, QString *err) -> QImage {
        const double t = double(tick) * double(rateDen) / double(rateNum);
        QHash<QString, double> times;
        for (qsizetype i = 0; i < directors.size(); ++i)
            times.insert(directors.at(i), t - offsets.value(i));
        live.applyAnimation(times);
        live.settle();
        render::EvalOptions eo;
        eo.v4 = mirror.v4Settings();
        eo.waitForEnvironment = true;
        eo.camera = camera;
        eo.directorTimes = &times;
        eo.outputSize = ws.size; // Window Mask pixels (PWM§3)
        const render::EvaluatedScene evaluated = render::SceneEvaluator::evaluate(live, eo);
        render::RenderOptions ro;
        ro.size = ws.size;
        ro.samples = samples;
        ro.classicSamples = 8;
        ro.keepAlpha = true; // a V3 frame's alpha is its key, as on air
        render::RenderResult res = renderer->render(evaluated, ro);
        // The first frame: textures resident and the history (SSR) settled.
        for (int i = 0; first && res.ok && i < renderer->sceneRenderer().settleFrames(); ++i)
            res = renderer->render(evaluated, ro);
        first = false;
        if (!res.ok) {
            *err = res.error.isEmpty() ? QStringLiteral("render failed") : res.error;
            return {};
        }
        return res.image.convertToFormat(QImage::Format_RGBA8888);
    };

    std::deque<qint64> stamps;
    for (qint64 f = start; f <= end; ++f) {
        if (stop.load()) {
            QString e;
            writer.close(&e);
            QMutexLocker l(&mutex);
            state = QStringLiteral("STOPPED");
            seconds = total.elapsed() / 1000.0;
            qCInfo(lcPost).noquote() << "post: stopped after" << written << "frames";
            return;
        }
        QString err;
        QImage img;
        if (!interlaced) {
            img = renderAt(f, &err);
        } else {
            const QImage a = renderAt(2 * f, &err);
            const QImage b = a.isNull() ? QImage() : renderAt(2 * f + 1, &err);
            if (!b.isNull())
                img = weave(a, b, firstEven);
        }
        if (img.isNull() || !writer.write(img, &err)) {
            QString e2;
            writer.close(&e2);
            qCWarning(lcPost).noquote() << "post: frame" << f << ":" << err;
            finish(QStringLiteral("ERROR"), QStringLiteral("frame %1: %2").arg(f).arg(err));
            return;
        }
        const qint64 now = total.elapsed();
        stamps.push_back(now);
        while (!stamps.empty() && stamps.front() < now - 1000)
            stamps.pop_front();
        QMutexLocker l(&mutex);
        frame = f;
        ++written;
        latest = img;
        latestFrame = f;
        const double span = stamps.size() > 1 ? (stamps.back() - stamps.front()) / 1000.0 : 0;
        fps = span > 0 ? (stamps.size() - 1) / span : 0;
    }
    if (!writer.close(&why)) {
        finish(QStringLiteral("ERROR"), why);
        return;
    }
    QMutexLocker l(&mutex);
    state = QStringLiteral("DONE");
    seconds = total.elapsed() / 1000.0;
    qCInfo(lcPost).noquote() << "post: done," << written << "frames in" << seconds << "s";
}

// --- the controller ----------------------------------------------------------------------------

PostController::PostController(native::Interpreter &interpreter, program::ProgramChannel &channel, GlSurfaceFactory glSurface, bool onAir,
                               QObject *parent)
    : QObject(parent), m_in(interpreter), m_channel(channel), m_glSurface(std::move(glSurface)), m_onAir(onAir)
{
    // The codec defaults need the encoder probe (~1 s): taken on the first RENDER_TO_DISK command.
}

PostController::~PostController()
{
    stopJob(true);
}

void PostController::stopJob(bool wait)
{
    if (!m_job)
        return;
    m_job->stop = true;
    if (wait && m_job->thread.joinable())
        m_job->thread.join();
}

QString PostController::expand(const QString &clipName, const QString &sceneName, const QString &scenePath)
{
    QString s = clipName;
    s.replace(QLatin1String("<clip_root>"), clipRoot());
    s.replace(QLatin1String("<base_scene_name>"), sceneName.isEmpty() ? QStringLiteral("untitled") : sceneName);
    QString abs = scenePath;
    while (abs.startsWith(u'/'))
        abs.remove(0, 1);
    s.replace(QLatin1String("<absolute_scene_name>"), abs.isEmpty() ? (sceneName.isEmpty() ? QStringLiteral("untitled") : sceneName) : abs);
    s.replace(QLatin1String("<hostname>"), QHostInfo::localHostName());
    QStringList ifs;
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        if (!(i.flags() & QNetworkInterface::IsUp) || (i.flags() & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                ifs << e.ip().toString();
                break;
            }
    }
    for (int k = 0; k < 3; ++k)
        s.replace(QStringLiteral("<if%1>").arg(k), ifs.value(k));
    if (s.startsWith(QLatin1String("~/")))
        s = QDir::homePath() + s.mid(1);
    return s;
}

bool PostController::alphaPossible() const
{
    if (m_plugin == QLatin1String("PNG") || m_plugin == QLatin1String("TGA"))
        return true;
    if (m_plugin == QLatin1String("JPG"))
        return false;
    const videocodec::PostCodec *c = findCodec(m_codec);
    if (c && c->id == QLatin1String("vp9") && m_container != QLatin1String("mkv") && m_container != QLatin1String("webm"))
        return false; // other containers drop VP9's alpha (PostWriter refuses it)
    return c && c->alpha;
}

void PostController::fixCodecChoice()
{
    const videocodec::PostContainer *ct = findContainer(m_container);
    if (!ct && !videocodec::postCaps().containers.isEmpty()) {
        m_container = videocodec::postCaps().containers.first().id;
        ct = findContainer(m_container);
    }
    if (ct && !ct->codecs.contains(m_codec))
        m_codec = ct->codecs.contains(QLatin1String("prores")) ? QStringLiteral("prores") : ct->codecs.value(0);
    const videocodec::PostCodec *c = findCodec(m_codec);
    bool known = false;
    if (c)
        for (const videocodec::PostEncoder &e : c->encoders)
            known = known || e.name == m_encoder;
    if (!known)
        m_encoder = c && !c->encoders.isEmpty() ? c->encoders.first().name : QString();
    if (!alphaPossible())
        m_rgba = false;
}

void PostController::leavePostMode()
{
    if (!m_postMode)
        return;
    stopJob(true);
    m_postMode = false;
    m_postClient = 0;
    m_channel.setUpdateEnabled(m_updateBefore);
    qCInfo(lcPost) << "post mode off";
}

void PostController::clientGone(quint64 client)
{
    if (m_postMode && client == m_postClient)
        leavePostMode();
}

Outcome PostController::postModeCommand(quint64 client, const QString &verb, const QStringList &args, const QString &echo)
{
    if (verb == QLatin1String("GET"))
        return okNow(m_postMode ? QStringLiteral("1") : QStringLiteral("0"));
    if (verb != QLatin1String("SET") || args.isEmpty())
        return errorNow(echo, QStringLiteral("invalid command"));
    const bool on = args.first() != QLatin1String("0");
    if (!on) {
        leavePostMode();
        return okNow();
    }
    if (m_onAir)
        return errorNow(echo, QStringLiteral("not available in On Air mode"));
    if (!m_postMode) {
        // PR§2: the program freezes (RENDERER*UPDATE 0) while post mode lasts.
        m_updateBefore = m_channel.updateEnabled();
        m_channel.setUpdateEnabled(false);
        m_postMode = true;
        qCInfo(lcPost) << "post mode on";
    }
    m_postClient = client;
    return okNow();
}

QString PostController::status() const
{
    if (!m_job)
        return QStringLiteral("IDLE");
    const Job &j = *m_job;
    QMutexLocker l(&j.mutex);
    QString s;
    if (j.state == QLatin1String("RECORDING"))
        s = QStringLiteral("RECORDING %1 %2 %3 %4 %5").arg(j.frame).arg(j.start).arg(j.end).arg(j.fps, 0, 'f', 1).arg(j.path);
    else if (j.state == QLatin1String("DONE"))
        s = QStringLiteral("DONE %1 %2 %3").arg(j.written).arg(j.seconds, 0, 'f', 1).arg(j.path);
    else if (j.state == QLatin1String("STOPPED"))
        s = QStringLiteral("STOPPED %1 %2").arg(j.written).arg(j.path);
    else
        s = QStringLiteral("ERROR ") + j.error;
    if (!j.warning.isEmpty())
        s += QStringLiteral(" | ") + j.warning;
    return s;
}

Outcome PostController::command(quint64 client, const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo,
                                int defaultEditor)
{
    if (!m_capsReady) {
        m_capsReady = true;
        fixCodecChoice();
    }
    if (steps.isEmpty())
        return manager(verb, args, echo, client, defaultEditor);
    if (steps.first() == QLatin1String("PLUGIN_INSTANCE") && steps.size() == 2)
        return plugin(steps.mid(1), verb, args, echo);
    if (steps.first() == QLatin1String("TEMPLATE"))
        return templates(steps.mid(1), verb, args, echo);
    const QString prop = steps.join(u'*');
    const bool get = verb == QLatin1String("GET"), set = verb == QLatin1String("SET");
    const bool running = m_job && m_job->state == QLatin1String("RECORDING");
    if (set && running)
        return errorNow(echo, QStringLiteral("recording"));
    if (prop == QLatin1String("PLUGIN")) {
        if (get)
            return okNow(m_plugin);
        if (set) {
            const QString p = args.value(0).toUpper();
            if (!kPlugins.contains(p))
                return errorNow(echo, QStringLiteral("invalid parameter"));
            m_plugin = p;
            if (!alphaPossible())
                m_rgba = false;
            return okNow();
        }
    }
    if (prop == QLatin1String("PIXEL_FORMAT")) {
        if (get)
            return okNow(m_rgba ? QStringLiteral("RGBA") : QStringLiteral("RGB"));
        if (verb == QLatin1String("GET_CAPS"))
            return okNow(alphaPossible() ? QStringLiteral("RGB RGBA") : QStringLiteral("RGB"));
        if (set) {
            const QString v = args.value(0).toUpper();
            if (v == QLatin1String("RGB_AAA"))
                return errorNow(echo, notInObc());
            if (v != QLatin1String("RGB") && v != QLatin1String("RGBA"))
                return errorNow(echo, QStringLiteral("invalid parameter"));
            if (v == QLatin1String("RGBA") && !alphaPossible())
                return errorNow(echo, QStringLiteral("not supported by the codec"));
            m_rgba = v == QLatin1String("RGBA");
            return okNow();
        }
    }
    if (prop == QLatin1String("FRAME_FORMAT")) {
        static const QStringList ours{QStringLiteral("FRAMES_FULLRATE"), QStringLiteral("INTERLACED_TOP"), QStringLiteral("INTERLACED_BOTTOM")};
        static const QStringList others{QStringLiteral("FIELDS_TOP"), QStringLiteral("FIELDS_BOTTOM"), QStringLiteral("FULL_INTERLACED_TOP"),
                                        QStringLiteral("FULL_INTERLACED_BOTTOM"), QStringLiteral("FRAMES_DOUBLERATE")};
        if (get)
            return okNow(m_frameFormat);
        if (verb == QLatin1String("GET_CAPS"))
            return okNow(ours.join(u' '));
        if (set) {
            const QString v = args.value(0).toUpper();
            if (others.contains(v))
                return errorNow(echo, notInObc());
            if (!ours.contains(v))
                return errorNow(echo, QStringLiteral("invalid parameter"));
            m_frameFormat = v;
            return okNow();
        }
    }
    auto frameArg = [&](bool *ok) { return qint64(std::llround(args.value(0).toDouble(ok))); };
    if (prop == QLatin1String("START") || prop == QLatin1String("END") || prop == QLatin1String("DURATION")) {
        qint64 &slot = prop == QLatin1String("START") ? m_start : m_end;
        if (get)
            return okNow(QString::number(prop == QLatin1String("DURATION") ? m_end - m_start + 1 : slot));
        if (set) {
            bool ok = false;
            const qint64 v = frameArg(&ok);
            if (!ok || v < 0)
                return errorNow(echo, QStringLiteral("invalid parameter"));
            if (prop == QLatin1String("DURATION")) {
                if (v < 1)
                    return errorNow(echo, QStringLiteral("invalid parameter"));
                m_end = m_start + v - 1;
            } else if (prop == QLatin1String("START")) {
                if (v > m_end)
                    return errorNow(echo, QStringLiteral("END before START"));
                m_start = v;
            } else {
                if (v < m_start)
                    return errorNow(echo, QStringLiteral("END before START"));
                m_end = v;
            }
            return okNow();
        }
    }
    if (prop == QLatin1String("RESOLUTION")) {
        const QSize fmt = m_channel.format().size;
        if (get) {
            const QSize r = m_resolution.isEmpty() ? fmt : m_resolution;
            return okNow(QStringLiteral("%1 %2").arg(r.width()).arg(r.height()));
        }
        if (set) {
            const int w = args.value(0).toInt(), h = args.value(1).toInt();
            if (w <= 0 || h <= 0)
                return errorNow(echo, QStringLiteral("invalid parameter"));
            if (w > fmt.width() || h > fmt.height())
                return errorNow(echo, QStringLiteral("larger than the output format"));
            m_resolution = QSize(w, h) == fmt ? QSize() : QSize(w, h);
            return okNow();
        }
    }
    if (prop == QLatin1String("CLIP_NAME")) {
        if (get)
            return okNow(m_clipName);
        if (set) {
            m_clipName = args.join(u' ');
            if (m_clipName.size() >= 2 && m_clipName.startsWith(u'"') && m_clipName.endsWith(u'"'))
                m_clipName = m_clipName.mid(1, m_clipName.size() - 2);
            return okNow();
        }
        if (verb == QLatin1String("EXPAND")) {
            const int ed = m_editor > 0 ? m_editor : defaultEditor;
            native::Runtime &rt = m_in.runtime();
            const native::Runtime::View *v = ed > 0 ? rt.view(ed) : nullptr;
            const native::Scene *s = v && v->scene ? rt.scene(v->scene) : nullptr;
            const QString name = args.isEmpty() ? m_clipName : args.join(u' ');
            return okNow(expand(name, s ? s->name : QString(), s ? s->folder + u'/' + s->name : QString()));
        }
    }
    if (prop == QLatin1String("EDITOR")) {
        if (get)
            return okNow(m_editor > 0 ? QStringLiteral("EDITOR*%1").arg(m_editor) : QString());
        if (set) {
            QString a = args.value(0);
            if (a.isEmpty() || a == QLatin1String("NULL")) {
                m_editor = 0;
                return okNow();
            }
            a.remove(QStringLiteral("EDITOR*"));
            bool ok = false;
            const int n = a.toInt(&ok);
            if (!ok || n < 1 || !m_in.runtime().view(n))
                return errorNow(echo, QStringLiteral("invalid parameter"));
            m_editor = n;
            return okNow();
        }
    }
    static const QStringList known{QStringLiteral("PLUGIN"),     QStringLiteral("PIXEL_FORMAT"), QStringLiteral("FRAME_FORMAT"),
                                   QStringLiteral("START"),      QStringLiteral("END"),          QStringLiteral("DURATION"),
                                   QStringLiteral("RESOLUTION"), QStringLiteral("CLIP_NAME"),    QStringLiteral("EDITOR")};
    if (known.contains(prop))
        return errorNow(echo, QStringLiteral("invalid command"));
    return errorNow(echo, notInObc());
}

Outcome PostController::manager(const QString &verb, const QStringList &args, const QString &echo, quint64 client, int defaultEditor)
{
    if (verb == QLatin1String("GET_BUILT_IN"))
        return okNow(kPlugins.join(u' '));
    if (verb == QLatin1String("GET_STATUS"))
        return okNow(status());
    if (verb == QLatin1String("STOP")) {
        if (m_job)
            m_job->stop = true;
        return okNow();
    }
    if (verb == QLatin1String("RECORD"))
        return record(args, echo, client, defaultEditor);
    return errorNow(echo, notInObc());
}

Outcome PostController::plugin(const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo)
{
    const QString p = steps.first();
    const bool get = verb == QLatin1String("GET"), set = verb == QLatin1String("SET");
    const bool ff = m_plugin == QLatin1String("FFMPEG"), jpg = m_plugin == QLatin1String("JPG");
    const bool running = m_job && m_job->state == QLatin1String("RECORDING");
    if (set && running)
        return errorNow(echo, QStringLiteral("recording"));
    const videocodec::PostCaps &caps = videocodec::postCaps();
    if (p == QLatin1String("ALPHA") && !jpg) {
        if (get)
            return okNow(m_premultiplied ? QStringLiteral("PREMULTIPLIED") : QStringLiteral("STRAIGHT"));
        if (set) {
            const QString v = args.value(0).toUpper();
            if (v != QLatin1String("STRAIGHT") && v != QLatin1String("PREMULTIPLIED"))
                return errorNow(echo, QStringLiteral("invalid parameter"));
            m_premultiplied = v == QLatin1String("PREMULTIPLIED");
            return okNow();
        }
    }
    if (p == QLatin1String("QUALITY") && (ff || jpg)) {
        int &q = jpg ? m_jpgQuality : m_quality;
        if (get)
            return okNow(QString::number(q));
        if (set) {
            bool ok = false;
            const int v = args.value(0).toInt(&ok);
            if (!ok || v < 1 || v > 100)
                return errorNow(echo, QStringLiteral("invalid parameter"));
            q = v;
            return okNow();
        }
    }
    if (ff) {
        if (p == QLatin1String("BITRATE")) {
            if (get)
                return okNow(QString::number(m_bitrate));
            if (set) {
                bool ok = false;
                const double v = args.value(0).toDouble(&ok);
                if (!ok || v < 0)
                    return errorNow(echo, QStringLiteral("invalid parameter"));
                m_bitrate = v;
                return okNow();
            }
        }
        if (p == QLatin1String("CONTAINER")) {
            if (get)
                return okNow(m_container);
            if (set) {
                if (!findContainer(args.value(0)))
                    return errorNow(echo, QStringLiteral("invalid parameter"));
                m_container = args.value(0);
                fixCodecChoice();
                return okNow();
            }
        }
        if (p == QLatin1String("CODEC")) {
            if (get)
                return okNow(m_codec);
            if (set) {
                const videocodec::PostContainer *ct = findContainer(m_container);
                if (!ct || !ct->codecs.contains(args.value(0)))
                    return errorNow(echo, QStringLiteral("invalid parameter"));
                m_codec = args.value(0);
                fixCodecChoice();
                return okNow();
            }
        }
        if (p == QLatin1String("ENCODER")) {
            if (get)
                return okNow(m_encoder);
            if (set) {
                const videocodec::PostCodec *c = findCodec(m_codec);
                bool known = false;
                if (c)
                    for (const videocodec::PostEncoder &e : c->encoders)
                        known = known || e.name == args.value(0);
                if (!known)
                    return errorNow(echo, QStringLiteral("invalid parameter"));
                m_encoder = args.value(0);
                return okNow();
            }
        }
        if (get && p == QLatin1String("CONTAINERS")) {
            QStringList out;
            for (const videocodec::PostContainer &c : caps.containers)
                out << QStringLiteral("%1|%2|%3").arg(c.id, c.label, c.extension);
            return okNow(out.join(u'\n'));
        }
        if (get && p == QLatin1String("CODECS")) {
            QStringList out;
            if (const videocodec::PostContainer *ct = findContainer(m_container))
                for (const QString &id : ct->codecs)
                    if (const videocodec::PostCodec *c = findCodec(id))
                        out << QStringLiteral("%1|%2|%3").arg(c->id, c->label, c->alpha ? QStringLiteral("1") : QStringLiteral("0"));
            return okNow(out.join(u'\n'));
        }
        if (get && p == QLatin1String("ENCODERS")) {
            QStringList out;
            if (const videocodec::PostCodec *c = findCodec(m_codec))
                for (const videocodec::PostEncoder &e : c->encoders)
                    out << QStringLiteral("%1|%2|%3").arg(e.name, e.kind, e.label);
            return okNow(out.join(u'\n'));
        }
    }
    return errorNow(echo, QStringLiteral("invalid location"));
}

Outcome PostController::record(const QStringList &args, const QString &echo, quint64 client, int defaultEditor)
{
    Q_UNUSED(client);
    if (!m_postMode)
        return errorNow(echo, QStringLiteral("not in post mode"));
    if (m_job && m_job->state == QLatin1String("RECORDING"))
        return errorNow(echo, QStringLiteral("recording"));
    QString mode = QStringLiteral("INTERACTIVE");
    QStringList rest = args;
    if (!rest.isEmpty() && !rest.first().isEmpty() && rest.first().at(0).isLetter())
        mode = rest.takeFirst().toUpper();
    const bool overwrite = mode == QLatin1String("OVERWRITE") || mode == QLatin1String("INTERACTIVE_OVERWRITE");
    const QSize fmt = m_channel.format().size;
    QSize size = m_resolution.isEmpty() ? fmt : m_resolution;
    if (rest.size() >= 2 && rest[0].toInt() > 0 && rest[1].toInt() > 0)
        size = QSize(std::min(rest[0].toInt(), fmt.width()), std::min(rest[1].toInt(), fmt.height()));

    const int ed = m_editor > 0 ? m_editor : defaultEditor;
    native::Runtime &rt = m_in.runtime();
    const native::Runtime::View *v = ed > 0 ? rt.view(ed) : nullptr;
    native::Scene *s = v && v->scene ? rt.scene(v->scene) : nullptr;
    if (!s)
        return errorNow(echo, QStringLiteral("no scene in the editor"));

    auto job = std::make_shared<Job>();
    job->source = rt.sceneSource(*s);
    job->camera = s->currentCamera;
    const QList<native::stage::DirNode> tree = native::stage::directors(*s);
    for (const native::stage::DirNode &d : tree) {
        if (d.depth > 0) {
            job->directors << d.path;
            job->offsets << native::stage::offsetChain(tree, d);
        }
    }
    const program::VideoFormat f = m_channel.format();
    job->rateNum = f.clockRate.num;
    job->rateDen = f.clockRate.den;
    job->interlaced = m_frameFormat != QLatin1String("FRAMES_FULLRATE");
    job->firstEven = m_frameFormat == QLatin1String("INTERLACED_TOP");
    job->start = m_start;
    job->end = m_end;
    job->samples = m_channel.settings().samples;
    job->openGL = m_channel.isOpenGL();
    job->gl = m_glSurface;
    if (m_in.scripts().wantsTicks())
        job->warning = QStringLiteral("scripts are not run in post");

    videocodec::PostSettings &w = job->ws;
    w.kind = m_plugin == QLatin1String("PNG")   ? videocodec::PostSettings::Kind::Png
           : m_plugin == QLatin1String("JPG") ? videocodec::PostSettings::Kind::Jpg
           : m_plugin == QLatin1String("TGA") ? videocodec::PostSettings::Kind::Tga
                                              : videocodec::PostSettings::Kind::Clip;
    w.container = m_container;
    w.codec = m_codec;
    w.encoder = m_encoder;
    w.quality = w.kind == videocodec::PostSettings::Kind::Jpg ? m_jpgQuality : m_quality;
    w.bitrateMbps = m_bitrate;
    w.alpha = m_rgba && alphaPossible();
    w.premultiplied = m_premultiplied;
    w.fields = !job->interlaced ? videocodec::PostSettings::Fields::Progressive
             : job->firstEven   ? videocodec::PostSettings::Fields::TopFirst
                                : videocodec::PostSettings::Fields::BottomFirst;
    w.size = size;
    // PR§4.1: full frames at the clock rate, interlaced frames at half of it.
    w.rateNum = int(f.clockRate.num);
    w.rateDen = int(job->interlaced ? f.clockRate.den * 2 : f.clockRate.den);
    w.firstFrame = int(m_start);
    if (w.kind == videocodec::PostSettings::Kind::Clip && m_encoder.isEmpty())
        return errorNow(echo, QStringLiteral("no encoder for %1").arg(m_codec.isEmpty() ? QStringLiteral("the codec") : m_codec));

    const QString base = expand(m_clipName, s->name, s->folder + u'/' + s->name);
    if (base.isEmpty() || base.endsWith(u'/'))
        return errorNow(echo, QStringLiteral("no file name"));
    if (w.kind == videocodec::PostSettings::Kind::Clip)
        w.path = base + u'.' + videocodec::PostWriter::extension(w);
    else
        w.path = base;
    const QString firstFile = w.kind == videocodec::PostSettings::Kind::Clip
                                ? w.path
                                : QStringLiteral("%1_%2.%3").arg(base).arg(m_start, 5, 10, QLatin1Char('0')).arg(videocodec::PostWriter::extension(w));
    if (QFileInfo::exists(firstFile) && !overwrite)
        return errorNow(echo, QStringLiteral("file exists"));
    if (!QDir().mkpath(QFileInfo(firstFile).absolutePath()))
        return errorNow(echo, QStringLiteral("cannot create %1").arg(QFileInfo(firstFile).absolutePath()));

    if (m_job && m_job->thread.joinable())
        m_job->thread.join();
    m_job = job;
    QPointer<PostController> self = this;
    Outcome o;
    o.async = [self, job](std::function<void(Answer)> done) {
        job->thread = std::thread([job, self, done] {
            job->run([self, done](QString error) {
                QMetaObject::invokeMethod(
                    self ? static_cast<QObject *>(self.data()) : QCoreApplication::instance(),
                    [done, error] { done(error.isEmpty() ? okAnswer() : Answer{error, true}); }, Qt::QueuedConnection);
            });
        });
    };
    // The error answer needs the echo: wrap it.
    auto inner = o.async;
    o.async = [inner, echo](std::function<void(Answer)> done) {
        inner([done, echo](Answer a) {
            if (a.error)
                a = errorAnswer(echo, a.payload);
            done(a);
        });
    };
    return o;
}

QByteArray PostController::preview(int maxW, int maxH, qint64 since) const
{
    if (!m_job)
        return QByteArrayLiteral("-1\n");
    QImage img;
    qint64 frame = -1;
    {
        QMutexLocker l(&m_job->mutex);
        frame = m_job->latestFrame;
        if (frame != since)
            img = m_job->latest; // shared, copied on write only
    }
    if (img.isNull())
        return QByteArray::number(frame) + '\n';
    maxW = std::clamp(maxW, 16, 3840);
    maxH = std::clamp(maxH, 16, 2160);
    if (img.width() > maxW || img.height() > maxH)
        img = img.scaled(maxW, maxH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    // PR§6: the preview shows what is written. An RGB file keeps the premultiplied colour
    // without its alpha (the fill over black), so the preview is opaque, not keyed.
    if (!m_job->ws.alpha) {
        img.detach();
        for (int y = 0; y < img.height(); ++y) {
            uchar *o = img.scanLine(y);
            for (int x = 0; x < img.width(); ++x)
                o[4 * x + 3] = 255;
        }
    }
    // The 6998 frame holds at most 65535 bytes (BinaryServer::framePayload): PNG when it
    // fits (exact, with alpha), else a JPEG pair (fill over black, alpha as grey),
    // smaller until it fits. "<frame> png\n<png>" / "<frame> jpg <fill bytes>\n<fill><alpha>".
    constexpr qsizetype kLimit = 65000;
    auto encode = [](const QImage &i, const char *fmt, int q) {
        QByteArray b;
        QBuffer buf(&b);
        buf.open(QIODevice::WriteOnly);
        i.save(&buf, fmt, q);
        return b;
    };
    const QByteArray head = QByteArray::number(frame);
    // `img` holds premultiplied bytes as RGBA8888: tagged premultiplied, the PNG gets straight colour.
    QImage pm = img;
    pm.reinterpretAsFormat(QImage::Format_RGBA8888_Premultiplied);
    const QByteArray png = encode(pm, "PNG", 10);
    if (head.size() + 5 + png.size() <= kLimit)
        return head + " png\n" + png;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const int q = attempt < 3 ? 85 - 15 * attempt : 50;
        const QImage fill = img.convertToFormat(QImage::Format_RGB888); // the premultiplied bytes: the fill over black
        QImage alpha = img.convertToFormat(QImage::Format_Alpha8);
        alpha.reinterpretAsFormat(QImage::Format_Grayscale8);
        const QByteArray f = encode(fill, "JPG", q), al = encode(alpha, "JPG", q);
        const QByteArray out = head + " jpg " + QByteArray::number(f.size()) + '\n' + f + al;
        if (out.size() <= kLimit)
            return out;
        if (attempt >= 2) {
            img = img.scaled(img.size() * 0.75, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }
    return head + '\n';
}

QString PostController::templateFile(const QString &name) const
{
    return m_templateDir + u'/' + QString::fromLatin1(name.toUtf8().toPercentEncoding(" -_()")) + QStringLiteral(".json");
}

QStringList PostController::templateNames() const
{
    QStringList names;
    for (const QFileInfo &f : QDir(m_templateDir).entryInfoList({QStringLiteral("*.json")}, QDir::Files)) {
        QFile file(f.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString n = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("name")).toString();
        if (!n.isEmpty())
            names << n;
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

Outcome PostController::templates(const QStringList &steps, const QString &verb, const QStringList &args, const QString &echo)
{
    if (m_templateDir.isEmpty())
        return errorNow(echo, QStringLiteral("no template folder"));
    if (steps.value(0) == QLatin1String("LIST")) {
        if (verb == QLatin1String("GET"))
            return okNow(templateNames().join(u'\n'));
        return errorNow(echo, QStringLiteral("invalid command"));
    }
    if (!steps.isEmpty())
        return errorNow(echo, QStringLiteral("invalid location"));
    if (verb == QLatin1String("GET"))
        return okNow(m_template);
    const QStringList &a = args; // quoted names arrive unquoted (fmt::arguments)
    // SAVE without a name: the loaded template (the original's Save, PR§3.4).
    const QString name = a.value(0).trimmed().isEmpty() && verb == QLatin1String("SAVE") ? m_template : a.value(0).trimmed();
    const bool running = m_job && m_job->state == QLatin1String("RECORDING");
    auto exists = [&](const QString &n) { return templateNames().contains(n); };
    if (verb == QLatin1String("SAVE")) {
        if (name.isEmpty() || name.size() > 120)
            return errorNow(echo, QStringLiteral("invalid name"));
        QJsonObject o;
        o[QStringLiteral("name")] = name;
        o[QStringLiteral("plugin")] = m_plugin;
        o[QStringLiteral("pixelFormat")] = m_rgba ? QStringLiteral("RGBA") : QStringLiteral("RGB");
        o[QStringLiteral("frameFormat")] = m_frameFormat;
        o[QStringLiteral("start")] = double(m_start);
        o[QStringLiteral("end")] = double(m_end);
        o[QStringLiteral("width")] = m_resolution.isEmpty() ? 0 : m_resolution.width();
        o[QStringLiteral("height")] = m_resolution.isEmpty() ? 0 : m_resolution.height();
        o[QStringLiteral("clipName")] = m_clipName;
        o[QStringLiteral("container")] = m_container;
        o[QStringLiteral("codec")] = m_codec;
        o[QStringLiteral("encoder")] = m_encoder;
        o[QStringLiteral("quality")] = m_quality;
        o[QStringLiteral("jpgQuality")] = m_jpgQuality;
        o[QStringLiteral("bitrate")] = m_bitrate;
        o[QStringLiteral("alpha")] = m_premultiplied ? QStringLiteral("PREMULTIPLIED") : QStringLiteral("STRAIGHT");
        if (!QDir().mkpath(m_templateDir))
            return errorNow(echo, QStringLiteral("cannot create %1").arg(m_templateDir));
        QSaveFile f(templateFile(name));
        if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit())
            return errorNow(echo, QStringLiteral("cannot write the template"));
        m_template = name;
        return okNow();
    }
    if (verb == QLatin1String("LOAD")) {
        if (running)
            return errorNow(echo, QStringLiteral("recording"));
        QFile f(templateFile(name));
        if (name.isEmpty() || !f.open(QIODevice::ReadOnly))
            return errorNow(echo, QStringLiteral("no template %1").arg(name));
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (kPlugins.contains(o.value(QStringLiteral("plugin")).toString()))
            m_plugin = o.value(QStringLiteral("plugin")).toString();
        m_frameFormat = o.value(QStringLiteral("frameFormat")).toString(m_frameFormat);
        m_start = qint64(o.value(QStringLiteral("start")).toDouble(double(m_start)));
        m_end = std::max(m_start, qint64(o.value(QStringLiteral("end")).toDouble(double(m_end))));
        const int w = o.value(QStringLiteral("width")).toInt(), h = o.value(QStringLiteral("height")).toInt();
        const QSize fmt = m_channel.format().size;
        m_resolution = w > 0 && h > 0 && w <= fmt.width() && h <= fmt.height() && QSize(w, h) != fmt ? QSize(w, h) : QSize();
        m_clipName = o.value(QStringLiteral("clipName")).toString(m_clipName);
        m_container = o.value(QStringLiteral("container")).toString(m_container);
        m_codec = o.value(QStringLiteral("codec")).toString(m_codec);
        m_encoder = o.value(QStringLiteral("encoder")).toString(m_encoder);
        m_quality = std::clamp(o.value(QStringLiteral("quality")).toInt(m_quality), 1, 100);
        m_jpgQuality = std::clamp(o.value(QStringLiteral("jpgQuality")).toInt(m_jpgQuality), 1, 100);
        m_bitrate = std::max(0.0, o.value(QStringLiteral("bitrate")).toDouble(m_bitrate));
        m_premultiplied = o.value(QStringLiteral("alpha")).toString() == QLatin1String("PREMULTIPLIED");
        m_rgba = o.value(QStringLiteral("pixelFormat")).toString() == QLatin1String("RGBA");
        // An encoder this machine does not have falls back to the codec's first (PR§3.4).
        fixCodecChoice();
        m_template = name;
        return okNow();
    }
    if (verb == QLatin1String("RENAME")) {
        const QString to = a.value(1).trimmed();
        if (!exists(name))
            return errorNow(echo, QStringLiteral("no template %1").arg(name));
        if (to.isEmpty() || to.size() > 120)
            return errorNow(echo, QStringLiteral("invalid name"));
        if (exists(to) && to != name)
            return errorNow(echo, QStringLiteral("template %1 exists").arg(to));
        QFile f(templateFile(name));
        if (!f.open(QIODevice::ReadOnly))
            return errorNow(echo, QStringLiteral("cannot read the template"));
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        o[QStringLiteral("name")] = to;
        QSaveFile out(templateFile(to));
        if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(o).toJson()) < 0 || !out.commit())
            return errorNow(echo, QStringLiteral("cannot write the template"));
        if (templateFile(to) != templateFile(name))
            QFile::remove(templateFile(name));
        if (m_template == name)
            m_template = to;
        return okNow();
    }
    if (verb == QLatin1String("DELETE")) {
        if (!exists(name))
            return errorNow(echo, QStringLiteral("no template %1").arg(name));
        QFile::remove(templateFile(name));
        if (m_template == name)
            m_template.clear();
        return okNow();
    }
    return errorNow(echo, QStringLiteral("invalid command"));
}

} // namespace obc::renderer
