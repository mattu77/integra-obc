// obcnativegen — writes the benchmark scenes of specs/native/performance.md
// NF§5.1 through the native backend's command language:
//   obcnativegen nb2|nb3|ns1|nbp|nbp3 <out dir> [--seed N] [--scale F] [--small-images]
//   obcnativegen traffic <scene.vdb> [<closure dir>] [--seconds S] [--phase editing|storm]
// The scene goes to <out>/<kind>.vdb, its images to <out>/<kind>/<id>.vdb.
// `traffic` loads a scene into a headless native backend and replays the
// editor traffic of NF§5.2 P3/P4, printing the interpreter's GET latencies.
#include "native/AssetStore.h"
#include "native/BenchScenes.h"
#include "native/BenchTraffic.h"
#include "native/Interpreter.h"
#include "native/testing/NativeBackend.h"

#include "codec/AssetPackage.h"
#include "codec/VdbFile.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTimer>

#include <QGuiApplication>

#include <cstdio>

static int traffic(const QStringList &args)
{
    using namespace obc;
    auto store = std::make_shared<native::MemoryAssetStore>();
    store->addFolder(QStringLiteral("/bench"));
    QString err;
    if (!store->putFile(args[2], QStringLiteral("/bench"), &err)) {
        std::fprintf(stderr, "obcnativegen: %s\n", qPrintable(err));
        return 1;
    }
    int seconds = 10;
    QString phase = QStringLiteral("editing");
    for (int i = 3; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--seconds") && i + 1 < args.size())
            seconds = args[++i].toInt();
        else if (args[i] == QLatin1String("--phase") && i + 1 < args.size())
            phase = args[++i];
        else
            for (const QFileInfo &f : QDir(args[i]).entryInfoList({QStringLiteral("*.vdb")}, QDir::Files))
                store->putFile(f.absoluteFilePath(), QStringLiteral("/bench"));
    }
    QFile f(args[2]);
    auto vdb = f.open(QIODevice::ReadOnly) ? codec::VdbFile::parse(f.readAll()) : std::nullopt;
    if (!vdb)
        return 1;
    native::NativeBackend b;
    b.setAssetStore(store);
    b.start();
    QElapsedTimer t;
    t.start();
    QString scene;
    b.send(QStringLiteral("SCENE LOAD \"%1\" -1").arg(vdb->id().toEngineString(true)), [&](const EngineReply &r) { scene = r.payload; });
    while (scene.isEmpty() && t.elapsed() < 60000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    std::printf("load: %s in %lld ms\n", qPrintable(scene), static_cast<long long>(t.elapsed()));
    if (qEnvironmentVariableIntValue("OBC_GEN_VIEW")) {
        // A headless view showing the scene: publishing (NF§2.2) is part of the cost.
        b.createSceneView(nullptr);
        b.send(QStringLiteral("EDITOR*1*MAIN_LAYER SET_OBJECT \"%1\" USE_CONFIG_VALUE").arg(scene));
        b.flush(5000);
    }
    {
        // Idle latency: one GET every 10 ms from a timer, in the real event loop.
        QList<qint64> idle;
        QEventLoop loop;
        QElapsedTimer clk;
        clk.start();
        QTimer timer;
        timer.setInterval(10);
        QObject::connect(&timer, &QTimer::timeout, [&] {
            const qint64 t0 = clk.nsecsElapsed();
            b.send(QStringLiteral("SCENE IS_CHANGED ") + scene, [&, t0](const EngineReply &) {
                idle << clk.nsecsElapsed() - t0;
                if (idle.size() >= 100)
                    loop.quit();
            });
        });
        timer.start();
        loop.exec();
        std::sort(idle.begin(), idle.end());
        std::printf("idle GET latency: p50 %.3f ms p99 %.3f ms\n", idle[50] / 1e6, idle[99] / 1e6);
    }
    native::BenchTraffic tr(&b, scene);
    if (!tr.prepare(&err)) {
        std::fprintf(stderr, "obcnativegen: %s\n", qPrintable(err));
        return 1;
    }
    tr.playAll(true);
    tr.start(phase == QLatin1String("storm") ? native::BenchTraffic::Phase::Storm
             : phase == QLatin1String("playback") ? native::BenchTraffic::Phase::Playback : native::BenchTraffic::Phase::Editing);
    {
        // The real event loop, as in the editor.
        QEventLoop loop;
        QTimer::singleShot(seconds * 1000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    tr.stop();
    QList<qint64> l = tr.takeGetLatencies();
    std::sort(l.begin(), l.end());
    auto pct = [&](double p) { return l.isEmpty() ? 0.0 : l[qsizetype(std::min<double>(double(l.size()) - 1, p * double(l.size())))] / 1e6; };
    std::printf("%s %d s: %d commands, %lld GETs, GET latency p50 %.3f ms p99 %.3f ms max %.3f ms, %d errors\n", qPrintable(phase), seconds,
                tr.commandsSent(), static_cast<long long>(l.size()), pct(0.5), pct(0.99), l.isEmpty() ? 0.0 : l.last() / 1e6, tr.errors());
    // Single-command costs on the interpreter thread (NF§1: GET ≤ 5 µs median, SET ≤ 10 µs).
    b.flush(10000);
    {
        // The transport overhead: 1000 pipelined GETs through the backend.
        QElapsedTimer bt;
        bt.start();
        int replies = 0;
        for (int i = 0; i < 1000; ++i)
            b.send(QStringLiteral("SCENE IS_CHANGED ") + scene, [&replies](const EngineReply &) { ++replies; });
        while (replies < 1000 && bt.elapsed() < 10000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        std::printf("  1000 pipelined GETs through the backend: %.3f ms\n", bt.nsecsElapsed() / 1e6);
    }
    native::ClientContext client;
    for (const QString &cmd : tr.probeCommands()) {
        if (!qEnvironmentVariable("OBC_GEN_PROBE_FILTER").isEmpty() && !cmd.contains(qEnvironmentVariable("OBC_GEN_PROBE_FILTER")))
            continue;
        QList<qint64> ns;
        for (int i = 0; i < qEnvironmentVariableIntValue("OBC_GEN_PROBES") + 50; ++i) {
            QElapsedTimer c;
            c.start();
            b.interpreter().run(cmd, client);
            ns << c.nsecsElapsed();
        }
        std::sort(ns.begin(), ns.end());
        std::printf("  %-70s median %8.1f us  max %8.1f us\n", qPrintable(cmd.left(70)), ns[25] / 1e3, ns.last() / 1e3);
    }
    return 0;
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", qgetenv("QT_QPA_PLATFORM").isEmpty() ? QByteArray("offscreen") : qgetenv("QT_QPA_PLATFORM"));
    QGuiApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 3) {
        std::fprintf(stderr, "usage: obcnativegen nb2|nb3|ns1|nbp|nbp3 <out dir> [--seed N] [--scale F] [--small-images]\n");
        return 2;
    }
    if (args[1] == QLatin1String("traffic"))
        return traffic(args);
    obc::native::BenchSceneOptions o;
    o.kind = args[1];
    for (int i = 3; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--seed") && i + 1 < args.size())
            o.seed = args[++i].toUInt();
        else if (args[i] == QLatin1String("--scale") && i + 1 < args.size())
            o.scale = args[++i].toDouble();
        else if (args[i] == QLatin1String("--small-images"))
            o.fullSizeImages = false;
    }
    const obc::native::BenchSceneResult r = obc::native::generateBenchScene(o, args[2]);
    if (!r.ok) {
        std::fprintf(stderr, "obcnativegen: %s\n", qPrintable(r.error));
        return 1;
    }
    std::printf("%s: %d containers, %d commands, %lld files, %.1f s -> %s\n", qPrintable(o.kind), r.containers, r.commands,
                static_cast<long long>(r.files.size()), r.seconds, qPrintable(r.sceneFile));
    if (!r.error.isEmpty())
        std::printf("note: %s\n", qPrintable(r.error));
    return 0;
}
