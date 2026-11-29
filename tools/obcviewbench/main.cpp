// obc-view-latency: the Scene Editor view measurements of
// specs/native/split/view-transport.md SV§7 (gate SA15), for both views:
//
//   --mode inproc   the in-process view (the editor's path before S5; test support since): the native
//                   backend and its SceneView in this process — the baseline
//                   (bench/view-inproc.json, SM§6 S3 step 1);
//   --mode split    obc-renderer spawned on free ports, its view presented by a
//                   SurfaceView over the view channel (SV§3, §4).
//
//   obc-view-latency --mode inproc|split --scene <scene.vdb> [--assets <closure dir>]
//                    [--size 1920x1080] [--seconds 60] [--warmup 3] [--input-hz 10]
//                    [--transport auto|vk-opaque-fd|dmabuf|shm] [--renderer <obc-renderer>]
//                    [--baseline <view-inproc.json>] [--out <file.json>]
//
// While every director of the scene plays, it measures the presented-frame
// interval (p50/p99/max, missed vblanks = intervals > 1.5 refresh periods),
// the input-to-present latency of wheel inputs (INPUT.timestampNs → present
// of the first frame whose lastInputSeq covers it; in process: the input
// call → present of the frame containing its feed transaction), the
// editor's present cost (CPU on its present thread, GPU) and the renderer's
// view frame cost (FRAME_READY). With --baseline it adds the SA15 verdicts.
// Run it on a display (or a private virtual KWin, tests/run-in-virtual-kwin.sh):
// it shows one window of --size device pixels.
#include "native/AssetStore.h"
#include "native/Interpreter.h"
#include "native/testing/NativeBackend.h"
#include "nativeview/SceneView.h"
#include "viewclient/SurfaceView.h"
#include "viewclient/ViewChannelClient.h"
#include "viewchannel/ViewProtocol.h"
#include "viewservice/ViewController.h"

#include "codec/VdbFile.h"
#include "engine/CommandBackend.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QEventLoop>
#include <QTcpSocket>
#include <QTimer>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>
#include <sys/resource.h>
#include <unistd.h>

using namespace obc;
namespace vc = obc::viewchannel;

namespace {

// CPU seconds (user + system) of a process: ourselves, or a child by pid (/proc).
double processCpuSeconds(qint64 pid)
{
    if (pid <= 0) {
        rusage u{};
        getrusage(RUSAGE_SELF, &u);
        return double(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + double(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
    }
    QFile f(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray stat = f.readAll();
    const QList<QByteArray> fields = stat.mid(stat.lastIndexOf(')') + 2).split(' ');
    // after the command: state(0) … utime(11) stime(12)
    return (fields.value(11).toDouble() + fields.value(12).toDouble()) / double(sysconf(_SC_CLK_TCK));
}

void spin(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
}

double pct(QList<double> v, double p)
{
    if (v.isEmpty())
        return 0;
    std::sort(v.begin(), v.end());
    return v[qsizetype(std::min<double>(double(v.size() - 1), p * double(v.size())))];
}

QJsonObject stats(const QList<double> &v)
{
    return {{QStringLiteral("n"), int(v.size())},
            {QStringLiteral("p50"), pct(v, 0.5)},
            {QStringLiteral("p99"), pct(v, 0.99)},
            {QStringLiteral("max"), v.isEmpty() ? 0.0 : *std::max_element(v.begin(), v.end())}};
}

struct Samples {
    QMutex mutex;
    bool recording = false;
    QList<double> intervalMs, latencyMs, editorCpuMs, editorGpuMs, rendererCpuMs, rendererGpuMs;
    qint64 lastPresentNs = 0;
    QHash<quint64, qint64> inputs; // seq → timestamp (split); feed transaction → timestamp (in process)
};

// A blocking 6999 command client (the editor's commands, without the editor).
class Wire
{
public:
    bool connect(quint16 port)
    {
        m_sock.connectToHost(QStringLiteral("127.0.0.1"), port);
        return m_sock.waitForConnected(5000);
    }
    QString cmd(const QString &command, int timeoutMs = 120000)
    {
        const QByteArray id = QByteArray::number(++m_id);
        m_sock.write(id + ' ' + command.toUtf8() + '\0');
        m_sock.flush();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < timeoutMs) {
            qsizetype z;
            while ((z = m_buf.indexOf('\0')) >= 0) {
                const QByteArray msg = m_buf.left(z);
                m_buf.remove(0, z + 1);
                if (msg.startsWith(id + ' '))
                    return QString::fromUtf8(msg.mid(id.size() + 1));
            }
            if (m_sock.waitForReadyRead(20))
                m_buf += m_sock.readAll();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
        }
        return QStringLiteral("<timeout>");
    }

private:
    QTcpSocket m_sock;
    QByteArray m_buf;
    int m_id = 0;
};

} // namespace

int main(int argc, char **argv)
{
    native::NativeBackend::preferLocalMemory();
    QApplication app(argc, argv);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addOption({QStringLiteral("mode"), QStringLiteral("inproc or split"), QStringLiteral("mode"), QStringLiteral("split")});
    cli.addOption({QStringLiteral("scene"), QStringLiteral("the scene .vdb"), QStringLiteral("file")});
    cli.addOption({QStringLiteral("assets"), QStringLiteral("directory of the scene's referenced .vdb files"), QStringLiteral("dir")});
    cli.addOption({QStringLiteral("size"), QStringLiteral("view size in device pixels"), QStringLiteral("WxH"), QStringLiteral("1920x1080")});
    cli.addOption({QStringLiteral("seconds"), QStringLiteral("measured seconds"), QStringLiteral("n"), QStringLiteral("60")});
    cli.addOption({QStringLiteral("warmup"), QStringLiteral("seconds before measuring"), QStringLiteral("n"), QStringLiteral("3")});
    cli.addOption({QStringLiteral("input-hz"), QStringLiteral("wheel inputs per second"), QStringLiteral("n"), QStringLiteral("10")});
    cli.addOption({QStringLiteral("transport"), QStringLiteral("view.transport of the editor (split)"), QStringLiteral("name"), QStringLiteral("auto")});
    cli.addOption({QStringLiteral("renderer"), QStringLiteral("obc-renderer binary (split)"), QStringLiteral("path")});
    cli.addOption({QStringLiteral("baseline"), QStringLiteral("in-process JSON for the SA15 verdicts"), QStringLiteral("file")});
    cli.addOption({QStringLiteral("out"), QStringLiteral("JSON file"), QStringLiteral("file")});
    cli.addOption({QStringLiteral("renderer-log"), QStringLiteral("write the renderer's output here (split)"), QStringLiteral("file")});
    cli.process(app);

    const QString mode = cli.value(QStringLiteral("mode"));
    const QString scenePath = cli.value(QStringLiteral("scene"));
    QFile sf(scenePath);
    auto vdb = sf.open(QIODevice::ReadOnly) ? codec::VdbFile::parse(sf.readAll()) : std::nullopt;
    if (!vdb) {
        std::fprintf(stderr, "obc-view-latency: cannot read the scene %s\n", qPrintable(scenePath));
        return 2;
    }
    const QString uuid = vdb->id().toEngineString(true);
    const QStringList sz = cli.value(QStringLiteral("size")).split(u'x');
    const QSize px(sz.value(0).toInt(), sz.value(1).toInt());
    const int seconds = cli.value(QStringLiteral("seconds")).toInt();
    const int warmup = cli.value(QStringLiteral("warmup")).toInt();
    const int inputHz = std::max(1, cli.value(QStringLiteral("input-hz")).toInt());
    QScreen *screen = app.primaryScreen();
    const double refreshHz = screen ? screen->refreshRate() : 60.0;
    const double refreshMs = 1000.0 / refreshHz;
    const qreal dpr = screen ? screen->devicePixelRatio() : 1.0;

    QWidget window;
    window.setWindowTitle(QStringLiteral("obc-view-latency (%1)").arg(mode));
    auto *layout = new QVBoxLayout(&window);
    layout->setContentsMargins(0, 0, 0, 0);
    window.resize(QSize(int(px.width() / dpr), int(px.height() / dpr)));
    auto samples = std::make_shared<Samples>();
    std::function<void(int)> injectWheel; // one wheel step (±120)
    QString transport = QStringLiteral("in-process");
    QString gpu;

    // --- in process: the native backend and its SceneView -------------------------------
    std::unique_ptr<native::NativeBackend> backend;
    nativeview::SceneView *sceneView = nullptr;
    // --- split: obc-renderer and a SurfaceView -------------------------------------------
    QTemporaryDir tmp;
    QProcess renderer;
    Wire wire;
    std::unique_ptr<viewclient::ViewChannelClient> channel;
    viewclient::SurfaceView *surfaceView = nullptr;
    QString sceneHandle;

    if (mode == QLatin1String("inproc")) {
        auto store = std::make_shared<native::MemoryAssetStore>();
        store->addFolder(QStringLiteral("/bench"));
        store->putFile(scenePath, QStringLiteral("/bench"));
        for (const QFileInfo &f : QDir(cli.value(QStringLiteral("assets"))).entryInfoList({QStringLiteral("*.vdb")}, QDir::Files))
            store->putFile(f.absoluteFilePath(), QStringLiteral("/bench"));
        backend = std::make_unique<native::NativeBackend>();
        backend->setAssetStore(store);
        backend->start();
        auto sync = [&](const QString &command) {
            QString reply;
            bool done = false;
            backend->send(command, [&](const EngineReply &r) {
                reply = r.payload;
                done = true;
            });
            QElapsedTimer t;
            t.start();
            while (!done && t.elapsed() < 120000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            return reply;
        };
        sceneHandle = sync(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        native::Interpreter &in = backend->interpreter();
        nativeview::SceneView::Options opt;
        sceneView = new nativeview::SceneView(&window, in.viewHost(1), in.viewFeed(1), opt);
        layout->addWidget(sceneView);
        window.show();
        spin(500);
        sync(QStringLiteral("EDITOR*1*MAIN_LAYER SET_OBJECT \"%1\" USE_CONFIG_VALUE").arg(sceneHandle));
        sceneView->grabFrame(false, 120000);
        gpu = sceneView->backendName();
        std::shared_ptr<native::ViewFeed> feed = in.viewFeed(1);
        sceneView->setFrameObserver([samples](const nativeview::FrameStats &st, qint64 intervalNs, qint64 workNs, double gpuMs) {
            const qint64 now = native::steadyNowNs(); // CLOCK_MONOTONIC, right after the frame was queued for presenting
            QMutexLocker lock(&samples->mutex);
            if (!samples->recording)
                return;
            samples->intervalMs << intervalNs / 1e6;
            samples->rendererCpuMs << workNs / 1e6; // in process the view's own render thread does everything
            samples->rendererGpuMs << gpuMs;
            for (auto it = samples->inputs.begin(); it != samples->inputs.end();)
                if (it.key() <= st.transaction) {
                    samples->latencyMs << (now - it.value()) / 1e6;
                    it = samples->inputs.erase(it);
                } else {
                    ++it;
                }
        });
        nativeview::ViewController *ctl = sceneView->controller();
        injectWheel = [ctl, px, feed, samples](int delta) {
            const qint64 t0 = qint64(vc::monotonicNs());
            ctl->wheel(QPointF(px.width() / 2.0, px.height() / 2.0), QPoint(0, delta), {});
            const quint64 txn = feed->lastCommitted(); // the input's transaction (committed synchronously)
            QMutexLocker lock(&samples->mutex);
            if (samples->recording)
                samples->inputs.insert(txn, t0);
        };
        sync(sceneHandle + QStringLiteral("*STAGE START"));
    } else {
        const QString exe = cli.isSet(QStringLiteral("renderer")) ? cli.value(QStringLiteral("renderer"))
                                                                   : QCoreApplication::applicationDirPath() + QStringLiteral("/../../obc-renderer");
        const QString assets = tmp.filePath(QStringLiteral("assets/bench"));
        QDir().mkpath(assets);
        QFile::copy(scenePath, assets + u'/' + QFileInfo(scenePath).fileName());
        for (const QFileInfo &f : QDir(cli.value(QStringLiteral("assets"))).entryInfoList({QStringLiteral("*.vdb")}, QDir::Files))
            QFile::copy(f.absoluteFilePath(), assets + u'/' + f.fileName());
        const QString socket = tmp.filePath(QStringLiteral("view.sock"));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_STATE_HOME"), tmp.filePath(QStringLiteral("state")));
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), tmp.filePath(QStringLiteral("config")));
        renderer.setProcessEnvironment(env);
        renderer.setProcessChannelMode(QProcess::MergedChannels);
        renderer.start(exe, {QStringLiteral("--mode"), QStringLiteral("edit"), QStringLiteral("--no-console"), QStringLiteral("--no-console-stdin"),
                             QStringLiteral("--no-outputs"), QStringLiteral("--gui-port"), QStringLiteral("0"), QStringLiteral("--gui-binary-port"),
                             QStringLiteral("0"), QStringLiteral("--port"), QStringLiteral("0"), QStringLiteral("--asset-dir"), tmp.filePath(QStringLiteral("assets")),
                             QStringLiteral("--set"), QStringLiteral("view.socket=") + socket});
        quint16 port = 0;
        QElapsedTimer t;
        t.start();
        QString out;
        static const QRegularExpression ready(QStringLiteral("READY gui=(\\d+)"));
        while (!port && t.elapsed() < 60000 && renderer.state() != QProcess::NotRunning) {
            renderer.waitForReadyRead(50);
            out += QString::fromUtf8(renderer.readAll());
            const auto m = ready.match(out);
            if (m.hasMatch())
                port = quint16(m.captured(1).toUInt());
        }
        if (!port || !wire.connect(port)) {
            std::fprintf(stderr, "obc-view-latency: obc-renderer did not start:\n%s\n", qPrintable(out.right(3000)));
            return 3;
        }
        const QString token = wire.cmd(QStringLiteral("MAIN*OBC_SESSION GET")).section(u' ', 0, 0);
        channel = std::make_unique<viewclient::ViewChannelClient>();
        QString err;
        if (!channel->open(socket, token, &err, cli.value(QStringLiteral("transport")))) {
            std::fprintf(stderr, "obc-view-latency: view channel: %s\n", qPrintable(err));
            return 3;
        }
        transport = vc::transportName(channel->transport());
        gpu = viewclient::localGpu().name;
        const QString editor = wire.cmd(QStringLiteral("EDITOR CREATE SCENE OBC_VIEW_BENCH"));
        sceneHandle = wire.cmd(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid));
        surfaceView = new viewclient::SurfaceView(channel.get(), &window);
        layout->addWidget(surfaceView);
        window.show();
        spin(500);
        surfaceView->waitForToken(5000);
        const QSize vpx = surfaceView->devicePixels();
        wire.cmd(QStringLiteral("%1 WINDOW_OPEN_ON_PARENT %2 %3 %4 MAIN").arg(editor, surfaceView->token()).arg(vpx.width()).arg(vpx.height()));
        wire.cmd(QStringLiteral("%1*MAIN_LAYER SET_OBJECT \"%2\" USE_CONFIG_VALUE").arg(editor, sceneHandle));
        surfaceView->grabFrame(false, 120000);
        surfaceView->setPresentObserver([samples](const viewclient::SurfaceView::Presented &p) {
            QMutexLocker lock(&samples->mutex);
            if (p.frameNumber == 0)
                return;
            if (samples->recording) {
                if (samples->lastPresentNs)
                    samples->intervalMs << (qint64(p.presentNs) - samples->lastPresentNs) / 1e6;
                samples->editorCpuMs << p.cpuMs;
                samples->editorGpuMs << p.gpuMs;
                samples->rendererCpuMs << p.renderCpuUs / 1000.0;
                samples->rendererGpuMs << p.renderGpuUs / 1000.0;
                for (auto it = samples->inputs.begin(); it != samples->inputs.end();)
                    if (it.key() <= p.lastInputSeq) {
                        samples->latencyMs << (qint64(p.presentNs) - it.value()) / 1e6;
                        it = samples->inputs.erase(it);
                    } else {
                        ++it;
                    }
            }
            samples->lastPresentNs = qint64(p.presentNs);
        });
        viewclient::SurfaceView *sv = surfaceView;
        injectWheel = [sv, samples, px](int delta) {
            vc::Input in;
            in.kind = vc::Input::Wheel;
            in.x = float(px.width() / 2.0);
            in.y = float(px.height() / 2.0);
            in.angleDeltaY = delta;
            const quint64 t0 = vc::monotonicNs();
            const quint64 seq = sv->sendInput(in);
            QMutexLocker lock(&samples->mutex);
            if (samples->recording)
                samples->inputs.insert(seq, qint64(t0));
        };
        wire.cmd(sceneHandle + QStringLiteral("*STAGE START"));
    }

    std::printf("obc-view-latency: %s, %s, %dx%d at %.2f Hz, transport %s, GPU %s\n", qPrintable(mode), qPrintable(QFileInfo(scenePath).fileName()),
                px.width(), px.height(), refreshHz, qPrintable(transport), qPrintable(gpu));
    // Warm-up, with two inputs: the first interaction after a load builds the interpreter's
    // CPU-side camera / picking state (NF§2.4; ≈ 1 s on NB-2 on both paths).
    injectWheel(120);
    injectWheel(-120);
    spin(warmup * 1000);
    {
        QMutexLocker lock(&samples->mutex);
        samples->recording = true;
        samples->lastPresentNs = 0;
    }
    // Wheel inputs at --input-hz, alternating, while every director plays.
    const qint64 rendererPid = renderer.state() == QProcess::Running ? renderer.processId() : 0;
    const double cpuSelf0 = processCpuSeconds(0), cpuRenderer0 = rendererPid ? processCpuSeconds(rendererPid) : 0;
    QElapsedTimer run;
    run.start();
    // The event loop idles between inputs (the editor process's CPU is then its real cost).
    int step = 0;
    QEventLoop loop;
    QTimer inputs;
    inputs.setTimerType(Qt::PreciseTimer);
    QObject::connect(&inputs, &QTimer::timeout, &loop, [&] { injectWheel(step++ % 2 ? -120 : 120); });
    inputs.start(1000 / inputHz);
    QTimer::singleShot(seconds * 1000, &loop, &QEventLoop::quit);
    loop.exec();
    inputs.stop();
    const double wall = run.elapsed() / 1000.0;
    const double cpuSelf = (processCpuSeconds(0) - cpuSelf0) / wall * 100.0;
    const double cpuRenderer = rendererPid ? (processCpuSeconds(rendererPid) - cpuRenderer0) / wall * 100.0 : 0.0;
    {
        QMutexLocker lock(&samples->mutex);
        samples->recording = false;
    }
    QJsonObject report;
    {
        QMutexLocker lock(&samples->mutex);
        int missed = 0;
        for (double i : std::as_const(samples->intervalMs))
            missed += i > 1.5 * refreshMs ? 1 : 0;
        report = QJsonObject{{QStringLiteral("mode"), mode},
                             {QStringLiteral("scene"), QFileInfo(scenePath).fileName()},
                             {QStringLiteral("size"), cli.value(QStringLiteral("size"))},
                             {QStringLiteral("platform"), QGuiApplication::platformName()},
                             {QStringLiteral("refreshHz"), refreshHz},
                             {QStringLiteral("transport"), transport},
                             {QStringLiteral("gpu"), gpu},
                             {QStringLiteral("seconds"), seconds},
                             {QStringLiteral("frameIntervalMs"), stats(samples->intervalMs)},
                             {QStringLiteral("missedVblanks"), missed},
                             {QStringLiteral("missedPct"), samples->intervalMs.isEmpty() ? 0.0 : 100.0 * missed / samples->intervalMs.size()},
                             {QStringLiteral("inputToPresentMs"), stats(samples->latencyMs)},
                             {QStringLiteral("editorPresentCpuMs"), stats(samples->editorCpuMs)},
                             {QStringLiteral("editorPresentGpuMs"), stats(samples->editorGpuMs)},
                             {QStringLiteral("viewFrameCpuMs"), stats(samples->rendererCpuMs)},
                             {QStringLiteral("viewFrameGpuMs"), stats(samples->rendererGpuMs)},
                             // Whole-process CPU in % of one core over the measured seconds (SA16: the shm cost is
                             // the difference to vk-opaque-fd); in process the editor does everything.
                             {QStringLiteral("editorProcessCpuPct"), cpuSelf},
                             {QStringLiteral("rendererProcessCpuPct"), cpuRenderer}};
    }
    if (cli.isSet(QStringLiteral("baseline"))) {
        QFile bf(cli.value(QStringLiteral("baseline")));
        const QJsonObject base = bf.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(bf.readAll()).object() : QJsonObject();
        // The baseline file may hold several runs keyed "<scene> <size>".
        const QJsonObject b = base.value(QStringLiteral("%1 %2").arg(report.value(QStringLiteral("scene")).toString(), report.value(QStringLiteral("size")).toString())).toObject();
        auto num = [](const QJsonObject &o, const char *k, const char *p) { return o.value(QLatin1String(k)).toObject().value(QLatin1String(p)).toDouble(); };
        const double p99Interval = num(report, "frameIntervalMs", "p99");
        QJsonObject gate{
            {QStringLiteral("intervalP99"), p99Interval <= 1.1 * refreshMs},
            {QStringLiteral("missedPct"), report.value(QStringLiteral("missedPct")).toDouble() <= 0.5},
            {QStringLiteral("editorCpu"), num(report, "editorPresentCpuMs", "p50") <= 0.5},
            {QStringLiteral("editorGpu"), num(report, "editorPresentGpuMs", "p50") <= 0.3},
        };
        if (!b.isEmpty()) {
            gate.insert(QStringLiteral("latencyP50"), num(report, "inputToPresentMs", "p50") <= num(b, "inputToPresentMs", "p50") + 2.0);
            gate.insert(QStringLiteral("latencyP99"), num(report, "inputToPresentMs", "p99") <= num(b, "inputToPresentMs", "p99") + refreshMs);
        }
        report.insert(QStringLiteral("sa15"), gate);
    }
    const QByteArray json = QJsonDocument(report).toJson();
    std::printf("%s\n", json.constData());
    if (cli.isSet(QStringLiteral("out"))) {
        QFile o(cli.value(QStringLiteral("out")));
        if (o.open(QIODevice::WriteOnly))
            o.write(json);
    }
    if (surfaceView) {
        delete surfaceView;
        channel.reset();
        renderer.terminate();
        if (!renderer.waitForFinished(10000))
            renderer.kill();
        renderer.waitForFinished(2000);
        if (cli.isSet(QStringLiteral("renderer-log"))) {
            QFile log(cli.value(QStringLiteral("renderer-log")));
            if (log.open(QIODevice::WriteOnly))
                log.write(renderer.readAll());
        }
    }
    delete sceneView;
    backend.reset();
    return 0;
}
