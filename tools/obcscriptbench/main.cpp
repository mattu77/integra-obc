// obcscriptbench: the VizScript benchmarks of specs/script/testing.md VT§6.
//
//   obcscriptbench [--runs 10] [--only bNN] [--compile <file.vs> …]
//       VT§6.1 (gate A10): the nine 06_perf_baseline probe bodies run in the
//       native backend, the median of `runs` runs each against the VR§8.5
//       targets; compile times of a 7.8 kB and a 50 kB synthetic script (and
//       of the given files).
//   obcscriptbench --ns1 <ns1_scripts.vdb> [--seconds 20] [--rate 50|60]
//       VT§6.2 (gate A11): NS-1 shown on a headless view of the native backend
//       with its director playing; the logic tick (VR§6.1 steps 1–6) per field.
//   obcscriptbench --load <scene.vdb> [--assets <dir>]
//       VT§6.3 (gate A13): the script work of a scene load (VR§3.3).
// Exit status 0 when every measured gate holds, 1 otherwise.
#include "native/AssetStore.h"
#include "native/Commands.h"
#include "native/Interpreter.h"
#include "native/testing/NativeBackend.h"
#include "native/Runtime.h"
#include "native/ScriptBridge.h"
#include "native/ViewFeed.h"

#include "codec/VdbFile.h"
#include "script/Compiler.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <clocale>
#include <cstdio>

using namespace obc;

namespace {

QString send(native::NativeBackend &b, const QString &command)
{
    QString reply;
    bool done = false;
    b.send(command, [&](const EngineReply &r) {
        reply = r.payload;
        done = true;
    });
    QElapsedTimer t;
    t.start();
    while (!done && t.elapsed() < 120000)
        b.processPending(100);
    return reply;
}

double percentile(QList<double> v, double p)
{
    if (v.isEmpty())
        return 0;
    std::sort(v.begin(), v.end());
    return v[qsizetype(std::min<double>(double(v.size()) - 1, p * double(v.size())))];
}

// A synthetic script of about `bytes` bytes in the style of the users' scripts.
QByteArray synthetic(int bytes)
{
    QByteArray s = "dim counter as Integer\ndim names as Array[String]\ndim target as Container\n";
    for (int i = 0; s.size() < bytes; ++i) {
        s += QByteArrayLiteral("function Helper%1(a as Integer, b as Double) as String\n"
                               "\tdim r as String\n"
                               "\tdim i as Integer\n"
                               "\tfor i = 0 to a\n"
                               "\t\tif i Mod 2 = 0 then\n"
                               "\t\t\tr = r & CStr(i * b) & \";\"\n"
                               "\t\telse\n"
                               "\t\t\tr = r & \"-\" & CStr(i)\n"
                               "\t\tend if\n"
                               "\tnext\n"
                               "\tHelper%1 = r.Left(32)\n"
                               "end function\n"
                               "sub Update%1()\n"
                               "\tdim c as Container = Scene.FindContainer(\"item%1\")\n"
                               "\tif c <> null then\n"
                               "\t\tc.Position.x = counter * 0.5\n"
                               "\t\tc.Alpha.Value = 100.0 - (counter Mod 100)\n"
                               "\t\tnames.Push(Helper%1(counter, 1.5))\n"
                               "\tend if\n"
                               "\tselect case counter Mod 3\n"
                               "\tcase 0\n"
                               "\t\tScene.Map[\"k%1\"] = counter\n"
                               "\tcase else\n"
                               "\t\tcounter += 1\n"
                               "\tend select\n"
                               "end sub\n")
                 .replace("%1", QByteArray::number(i));
    }
    return s;
}

double compileMs(const QByteArray &source, bool sceneScript, QByteArray *error)
{
    vs::CompileOptions o;
    o.sceneScript = sceneScript;
    QList<double> runs;
    for (int i = 0; i < 20; ++i) {
        vs::CompileError e;
        QElapsedTimer t;
        t.start();
        auto p = vs::compileScript(source, o, &e);
        runs << t.nsecsElapsed() / 1e6;
        if (!p && error)
            *error = e.message;
    }
    return percentile(runs, 0.5);
}

int micro(int runs, const QStringList &files, const QString &only)
{
    QFile f(QStringLiteral(OBC_SPECS_DIR "/script/vectors/expected/06_perf_baseline.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "obcscriptbench: %s missing\n", qPrintable(f.fileName()));
        return 2;
    }
    // VR§8.5 native targets (seconds).
    const QHash<QString, double> target = {{QStringLiteral("b01"), 0.03},  {QStringLiteral("b02"), 0.02}, {QStringLiteral("b03"), 0.03},
                                           {QStringLiteral("b04"), 0.004}, {QStringLiteral("b05"), 0.04}, {QStringLiteral("b06"), 0.01},
                                           {QStringLiteral("b07"), 0.03},  {QStringLiteral("b08"), 0.01}, {QStringLiteral("b09"), 0.005}};
    native::NativeBackend b;
    b.start();
    const QString scene = send(b, QStringLiteral("SCENE NEW \"\" \"\"")).mid(6);
    bool ok = true;
    std::printf("A10 interpreter (median of %d runs; VR§8.5)\n", runs);
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("results")).toArray()) {
        const QJsonObject p = v.toObject();
        const QString name = p.value(QStringLiteral("name")).toString();
        if (!only.isEmpty() && name != only)
            continue;
        const QString engine = p.value(QStringLiteral("value")).toString();
        QList<double> t;
        for (int i = 0; i < runs; ++i) {
            const QString c = send(b, scene + QStringLiteral("*TREE CREATE TOP"));
            send(b, c + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT"));
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"") + p.value(QStringLiteral("src")).toString() + u'"');
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN COMPILE"));
            t << send(b, scene + QStringLiteral("*MAP GET_ELEMENT ") + name).toDouble();
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN STOP"));
            send(b, c + QStringLiteral(" DELETE"));
        }
        const double med = percentile(t, 0.5);
        const bool pass = med <= target.value(name);
        ok = ok && pass;
        std::printf("  %s  %9.5f s  (target <= %.3f s, engine %s s)  %s\n", qPrintable(name), med, target.value(name), qPrintable(engine),
                    pass ? "ok" : "FAIL");
    }
    if (only.isEmpty() || only == QLatin1String("x01")) {
        // Not a VR§8.5 row: the NS-1 burst shape (10^5 plugin parameter writes), for regressions.
        const QString src = QStringLiteral("sub OnInit()\n\tdim t0 = System.GetElapsedTime()\n\tdim i as Integer\n\tfor i = 1 to 100000\n"
                                           "\t\tGeometry.PluginInstance.SetParameterDouble(\"width\", 10.0 + (i Mod 7))\n\tnext\n"
                                           "\tScene.Map[\"x01\"] = System.GetElapsedTime() - t0\nend sub\n");
        QList<double> t;
        for (int i = 0; i < runs; ++i) {
            const QString c = send(b, scene + QStringLiteral("*TREE CREATE TOP"));
            send(b, c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            send(b, c + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT"));
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"") + src + u'"');
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN COMPILE"));
            t << send(b, scene + QStringLiteral("*MAP GET_ELEMENT x01")).toDouble();
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN STOP"));
            send(b, c + QStringLiteral(" DELETE"));
        }
        std::printf("  x01  %9.5f s  (10^5 Geometry.PluginInstance.SetParameterDouble; informative)\n", percentile(t, 0.5));
    }
    for (const auto &[name, body] : QList<QPair<QString, QString>>{
             {QStringLiteral("x02"), QStringLiteral("SendCommand(\"#\" & CStr(this.VizId) & \"*TRANSFORMATION*SCALING SET \" & CStr(1.5 + i))")},
             {QStringLiteral("x03"), QStringLiteral("SendCommand(\"#\" & CStr(this.VizId) & \"*TRANSFORMATION*SCALING SET \" & CStr(1.5 + i) & \" 1 1\")")},
             {QStringLiteral("x04"), QStringLiteral("dim s as String = \"#\" & CStr(this.VizId) & \"*TRANSFORMATION*SCALING SET \" & CStr(1.5 + i)")}}) {
        if (!only.isEmpty() && only != name)
            continue;
        // Not VR§8.5 rows: the NS-1 parameter callback's SendCommand (an argument error as in NS-1, a valid SET), and its string.
        const QString src = QStringLiteral("sub OnInit()\n\tdim t0 = System.GetElapsedTime()\n\tdim i as Integer\n\tfor i = 1 to 10000\n\t\t%1\n\tnext\n"
                                           "\tScene.Map[\"%2\"] = System.GetElapsedTime() - t0\nend sub\n").arg(body, name);
        QList<double> t;
        for (int i = 0; i < runs; ++i) {
            const QString c = send(b, scene + QStringLiteral("*TREE CREATE TOP"));
            send(b, c + QStringLiteral("*SCRIPT SET SCRIPT*SCRIPT"));
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN*SOURCE_CODE SET \"") + src + u'"');
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN COMPILE"));
            t << send(b, scene + QStringLiteral("*MAP GET_ELEMENT ") + name).toDouble();
            send(b, c + QStringLiteral("*SCRIPT*PLUGIN STOP"));
            send(b, c + QStringLiteral(" DELETE"));
        }
        std::printf("  %s  %9.5f s  (10^4: %s; informative)\n", qPrintable(name), percentile(t, 0.5), qPrintable(body.left(60)));
    }
    std::printf("compile (median of 20)\n");
    struct Item {
        QString name;
        QByteArray source;
        double limit;
    };
    QList<Item> items{{QStringLiteral("synthetic 7.8 kB"), synthetic(7800), 2.0}, {QStringLiteral("synthetic 50 kB"), synthetic(50000), 20.0}};
    for (const QString &path : files) {
        QFile s(path);
        if (s.open(QIODevice::ReadOnly))
            items.append({QFileInfo(path).fileName(), s.readAll(), 2.0});
    }
    for (const Item &it : items) {
        QByteArray err;
        const double ms = compileMs(it.source, true, &err);
        const bool pass = ms <= it.limit && err.isEmpty();
        ok = ok && pass;
        std::printf("  %-20s %6lld bytes  %7.3f ms  (target <= %.0f ms)  %s %s\n", qPrintable(it.name), qint64(it.source.size()), ms, it.limit,
                    pass ? "ok" : "FAIL", err.constData());
    }
    return ok ? 0 : 1;
}

QString loadScene(native::NativeBackend &b, const std::shared_ptr<native::MemoryAssetStore> &store, const QString &path, const QString &assets)
{
    QString err;
    if (!store->putFile(path, QStringLiteral("/bench"), &err)) {
        std::fprintf(stderr, "obcscriptbench: %s\n", qPrintable(err));
        return {};
    }
    if (!assets.isEmpty())
        for (const QFileInfo &f : QDir(assets).entryInfoList({QStringLiteral("*.vdb")}, QDir::Files))
            store->putFile(f.absoluteFilePath(), QStringLiteral("/bench"));
    QFile f(path);
    auto vdb = f.open(QIODevice::ReadOnly) ? codec::VdbFile::parse(f.readAll()) : std::nullopt;
    if (!vdb)
        return {};
    return send(b, QStringLiteral("SCENE LOAD \"%1\" -1").arg(vdb->id().toEngineString(true)));
}

int ns1(const QString &path, int seconds, double rate)
{
    auto store = std::make_shared<native::MemoryAssetStore>();
    store->addFolder(QStringLiteral("/bench"));
    native::NativeBackend b;
    b.setAssetStore(store);
    b.start();
    b.interpreter().runtime().fieldRate = rate;
    const QString scene = loadScene(b, store, path, {});
    if (!scene.startsWith(u'#')) {
        std::fprintf(stderr, "obcscriptbench: load failed: %s\n", qPrintable(scene));
        return 2;
    }
    native::ScriptBridge &sb = b.interpreter().scripts();
    int running = 0, holders = 0;
    for (vs::Holder *h : sb.host().holdersOf(native::Commands::handleOf(scene))) {
        ++holders;
        running += h->status == vs::Status::Running ? 1 : 0;
    }
    b.createSceneView(nullptr);
    send(b, QStringLiteral("EDITOR*1*MAIN_LAYER SET_OBJECT \"%1\" USE_CONFIG_VALUE").arg(scene));
    // The headless view's consumer: its deltas are taken at 60 Hz (released
    // on a worker, as the render thread does), so that nothing keeps the
    // model's data shared.
    std::shared_ptr<native::ViewFeed> feed = b.interpreter().viewFeed(1);
    QTimer drain;
    drain.setInterval(16);
    QObject::connect(&drain, &QTimer::timeout, [feed] {
        if (qEnvironmentVariableIsSet("OBC_SCRIPTBENCH_INLINE_DRAIN"))
            feed->take();
        else
            QThreadPool::globalInstance()->start([d = feed->take()] {});
    });
    drain.start();
    static const QRegularExpression dir(QStringLiteral("\\{(#\\d+) "));
    QStringList directors;
    for (auto it = dir.globalMatch(send(b, scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"))); it.hasNext();)
        directors << it.next().captured(1);
    for (const QString &d : directors)
        send(b, d + QStringLiteral(" START"));
    // Warm up (every script path once: the per-50-fields branch runs at 1 s),
    // then measure in the real event loop.
    auto spin = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    };
    spin(2500);
    if (qEnvironmentVariableIsSet("OBC_SCRIPTBENCH_BUSY")) {
        // Profiling aid: back-to-back ticks without the field timer.
        QElapsedTimer t;
        t.start();
        const bool show = qEnvironmentVariableIsSet("OBC_SCRIPTBENCH_SHOW");
        native::ClientContext client;
        double at = 0;
        while (t.elapsed() < seconds * 1000) {
            if (show && !directors.isEmpty()) // every iteration a new time: the animation path
                b.interpreter().run(QStringLiteral("%1 SHOW %2").arg(directors.first()).arg(at += 0.02), client);
            sb.tick();
            b.interpreter().runtime().publish();
            feed->take();
        }
        return 0;
    }
    sb.setRecordTicks(true);
    sb.takeTickTimes();
    spin(seconds * 1000);
    sb.setRecordTicks(false);
    QList<double> ms, anim, field, rest;
    const QList<native::ScriptBridge::TickTime> times = sb.takeTickTimes();
    const native::ScriptBridge::TickTime *worst = nullptr;
    for (const native::ScriptBridge::TickTime &x : times) {
        ms << x.total / 1e6;
        anim << x.animation / 1e6;
        field << x.perField / 1e6;
        rest << (x.total - x.animation - x.perField) / 1e6;
        if (!worst || x.total > worst->total)
            worst = &x;
    }
    const QString counter = send(b, scene + QStringLiteral("*MAP GET_ELEMENT c"));
    for (const QString &d : directors)
        send(b, d + QStringLiteral(" STOP"));
    const double p50 = percentile(ms, 0.5), p99 = percentile(ms, 0.99), mx = percentile(ms, 1.0);
    const bool pass = p99 <= 2.0 && mx <= 4.0 && !ms.isEmpty() && running == holders;
    std::printf("A11 NS-1 at %.0f fields/s, %d s: %d of %d scripts running, %lld ticks (expected ~%d), Scene.Map[\"c\"] = %s\n", rate, seconds,
                running, holders, qint64(ms.size()), int(seconds * rate), qPrintable(counter));
    std::printf("  logic tick p50 %.3f ms  p99 %.3f ms  max %.3f ms  (target p99 <= 2.0, max <= 4.0)  %s\n", p50, p99, mx, pass ? "ok" : "FAIL");
    std::printf("  animation + parameter callbacks p50 %.3f p99 %.3f | OnExecPerField p50 %.3f p99 %.3f | publish p50 %.3f p99 %.3f ms\n",
                percentile(anim, 0.5), percentile(anim, 0.99), percentile(field, 0.5), percentile(field, 0.99), percentile(rest, 0.5),
                percentile(rest, 0.99));
    if (qEnvironmentVariableIsSet("OBC_SCRIPTBENCH_WORST")) {
        // Profiling aid: the slowest ticks with their position in the run.
        QList<QPair<qint64, int>> order;
        for (int i = 0; i < times.size(); ++i)
            order.append({times[i].total, i});
        std::sort(order.begin(), order.end(), std::greater<>());
        for (int i = 0; i < order.size() && i < 15; ++i) {
            const auto &x = times[order[i].second];
            std::printf("    #%d %.3f ms (animation %.3f, OnExecPerField %.3f, thread CPU %.3f)\n", order[i].second, x.total / 1e6, x.animation / 1e6,
                        x.perField / 1e6, x.cpu / 1e6);
        }
    }
    if (worst)
        std::printf("  worst tick %.3f ms: animation %.3f, OnExecPerField %.3f, publish %.3f\n", worst->total / 1e6, worst->animation / 1e6,
                    worst->perField / 1e6, (worst->total - worst->animation - worst->perField) / 1e6);
    return pass ? 0 : 1;
}

int load(const QString &path, const QString &assets)
{
    auto store = std::make_shared<native::MemoryAssetStore>();
    store->addFolder(QStringLiteral("/bench"));
    native::NativeBackend b;
    b.setAssetStore(store);
    b.start();
    QElapsedTimer t;
    t.start();
    const QString scene = loadScene(b, store, path, assets);
    const double total = t.nsecsElapsed() / 1e6;
    if (!scene.startsWith(u'#')) {
        std::fprintf(stderr, "obcscriptbench: load failed: %s\n", qPrintable(scene));
        return 2;
    }
    native::ScriptBridge &sb = b.interpreter().scripts();
    const double scripts = sb.lastLoadNs() / 1e6;
    const int holders = int(sb.host().holdersOf(native::Commands::handleOf(scene)).size());
    const bool pass = scripts <= 20.0;
    std::printf("A13 load %s: %d script holders, load %.2f ms of which scripts %.3f ms (target <= 20 ms)  %s\n",
                qPrintable(QFileInfo(path).fileName()), holders, total, scripts, pass ? "ok" : "FAIL");
    return pass ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    obc::native::NativeBackend::preferLocalMemory(); // before any thread (A11)
    qputenv("QT_QPA_PLATFORM", qgetenv("QT_QPA_PLATFORM").isEmpty() ? QByteArray("offscreen") : qgetenv("QT_QPA_PLATFORM"));
    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    const QStringList a = app.arguments();
    int runs = 10, seconds = 20;
    double rate = 50;
    QString ns1Path, loadPath, assets, only;
    QStringList files;
    for (int i = 1; i < a.size(); ++i) {
        const bool more = i + 1 < a.size();
        if (a[i] == QLatin1String("--runs") && more)
            runs = a[++i].toInt();
        else if (a[i] == QLatin1String("--only") && more)
            only = a[++i];
        else if (a[i] == QLatin1String("--compile") && more)
            files << a[++i];
        else if (a[i] == QLatin1String("--ns1") && more)
            ns1Path = a[++i];
        else if (a[i] == QLatin1String("--seconds") && more)
            seconds = a[++i].toInt();
        else if (a[i] == QLatin1String("--rate") && more)
            rate = a[++i].toDouble();
        else if (a[i] == QLatin1String("--load") && more)
            loadPath = a[++i];
        else if (a[i] == QLatin1String("--assets") && more)
            assets = a[++i];
        else {
            std::fprintf(stderr, "usage: obcscriptbench [--runs N] [--compile file]… | --ns1 scene.vdb [--seconds S] [--rate 50|60] | "
                                 "--load scene.vdb [--assets dir]\n");
            return 2;
        }
    }
    if (!ns1Path.isEmpty())
        return ns1(ns1Path, seconds, rate);
    if (!loadPath.isEmpty())
        return load(loadPath, assets);
    return micro(runs, files, only);
}
