// Ray-traced reflections in a spawned obc-renderer (specs/render/v4/rt-reflections.md
// RTR§1, an OBC extension): the setting `render.reflections`, the override
// OBC_REFLECTIONS, and the capability tokens of MAIN*OBC_CAPABILITIES —
// `rt-reflections` only where the renderer's Vulkan device traces rays,
// `reflections=<engine in use>` always.
//  - headless (the offscreen platform has no Vulkan: OpenGL): `raytraced` falls back,
//    no `rt-reflections`, `reflections=ssr`;
//  - with a display (the renderer on xcb, no outputs, no console window): the tokens
//    follow the device; where it traces, `render.reflections=raytraced` gives
//    `reflections=raytraced`, the default and OBC_REFLECTIONS=ssr give `reflections=ssr`.
#include "RawClient.h"
#include "RendererProcess.h"

#include <QImage>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

using namespace obc;

class TstRtRenderer : public QObject
{
    Q_OBJECT

    // The capability tokens of a renderer started with the arguments (empty: it did not start).
    QStringList tokens(const QStringList &args, QString *log = nullptr)
    {
        RendererProcess r;
        if (!r.start(args)) {
            qWarning("%s", qPrintable(r.error()));
            return {};
        }
        RawClient c;
        if (!c.connectTo(r.guiPort()))
            return {};
        const QStringList t = QString::fromUtf8(c.command("MAIN*OBC_CAPABILITIES GET")).split(u' ');
        r.stop();
        if (log)
            *log = r.output();
        return t;
    }

private slots:
    void init()
    {
        qunsetenv("OBC_REFLECTIONS");
        qunsetenv("OBC_TEST_RENDERER_PLATFORM");
    }

    void headlessFallsBack()
    {
        for (const QStringList &args : {QStringList(), QStringList{QStringLiteral("--set"), QStringLiteral("render.reflections=raytraced")}}) {
            const QStringList t = tokens(args);
            QVERIFY(t.contains(QStringLiteral("config=obc")));
            QVERIFY(!t.contains(QStringLiteral("rt-reflections")));
            QVERIFY(t.contains(QStringLiteral("reflections=ssr")));
        }
        // OBC_REFLECTIONS=raytraced on OpenGL: the same.
        qputenv("OBC_REFLECTIONS", "raytraced");
        const QStringList t = tokens({});
        QVERIFY(!t.contains(QStringLiteral("rt-reflections")));
        QVERIFY(t.contains(QStringLiteral("reflections=ssr")));
    }

    // CONFIGURATION*OBC_REFLECTIONS (the editor's Render Options page): reads the configured
    // engine, a SET saves it in the configuration file for the next start.
    void configurationKey()
    {
        RendererProcess r;
        QVERIFY2(r.start(), qPrintable(r.error()));
        RawClient c;
        QVERIFY(c.connectTo(r.guiPort()));
        QCOMPARE(QString::fromUtf8(c.command("CONFIGURATION*OBC_REFLECTIONS GET")).trimmed(), QStringLiteral("ssr"));
        QVERIFY(QString::fromUtf8(c.command("CONFIGURATION*OBC_REFLECTIONS SET optix")).contains(QLatin1String("ERROR")));
        QVERIFY(!QString::fromUtf8(c.command("CONFIGURATION*OBC_REFLECTIONS SET raytraced")).contains(QLatin1String("ERROR")));
        QCOMPARE(QString::fromUtf8(c.command("CONFIGURATION*OBC_REFLECTIONS GET")).trimmed(), QStringLiteral("raytraced"));
        const QString path = QString::fromUtf8(c.command("CONFIGURATION*CFG_FILE_PATH GET")).trimmed();
        QVERIFY2(path.startsWith(r.configDir()), qPrintable(path));
        r.stop();
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("raytraced"));
    }

    void invalidValue()
    {
        RendererProcess r;
        QVERIFY(!r.start({QStringLiteral("--set"), QStringLiteral("render.reflections=optix")}, 10000));
    }

    void withVulkan()
    {
        if (qEnvironmentVariableIsEmpty("DISPLAY"))
            QSKIP("no display: the renderer has no Vulkan");
        qputenv("OBC_TEST_RENDERER_PLATFORM", "xcb");
        const QStringList plain = tokens({});
        if (plain.isEmpty())
            QSKIP("the renderer does not start on xcb");
        QVERIFY(plain.contains(QStringLiteral("reflections=ssr"))); // the default engine
        const bool capable = plain.contains(QStringLiteral("rt-reflections"));
        QString log;
        const QStringList rt = tokens({QStringLiteral("--set"), QStringLiteral("render.reflections=raytraced")}, &log);
        QVERIFY(!rt.isEmpty());
        QCOMPARE(rt.contains(QStringLiteral("rt-reflections")), capable);
        QVERIFY2(rt.contains(capable ? QStringLiteral("reflections=raytraced") : QStringLiteral("reflections=ssr")), qPrintable(rt.join(u' ')));
        if (!capable)
            QSKIP("the renderer's device has no ray tracing (the fallback tokens were checked)");
        // The environment overrides the setting, both ways.
        qputenv("OBC_REFLECTIONS", "ssr");
        QVERIFY(tokens({QStringLiteral("--set"), QStringLiteral("render.reflections=raytraced")}).contains(QStringLiteral("reflections=ssr")));
        qputenv("OBC_REFLECTIONS", "raytraced");
        const QStringList env = tokens({});
        QVERIFY(env.contains(QStringLiteral("reflections=raytraced")) && env.contains(QStringLiteral("rt-reflections")));
    }

    // The program of a spawned renderer (RENDERER SNAPSHOT): a panel above the frame appears in a
    // tilted mirror floor with render.reflections=raytraced, and not with ssr.
    void programSnapshot()
    {
        if (qEnvironmentVariableIsEmpty("DISPLAY"))
            QSKIP("no display: the renderer has no Vulkan");
        qputenv("OBC_TEST_RENDERER_PLATFORM", "xcb");
        QTemporaryDir snaps;
        // The mirror image of the panel's centre, seen from the default camera (0, 0, 500), 45° of
        // vertical field of view: the floor's plane through (0, −120, −300) with the normal (0, sin 60°, cos 60°).
        const double d = 0.8660254 * 620, my = 500 - 2 * d * 0.8660254, mz = -300 - 2 * d * 0.5;
        const double ndcY = my / (500 - mz) / std::tan(22.5 * M_PI / 180);
        QVERIFY(ndcY > -0.95 && ndcY < -0.3);
        auto red = [&](const QString &engine, bool *capable) -> int {
            RendererProcess r;
            if (!r.start({QStringLiteral("--set"), QStringLiteral("render.reflections=") + engine, QStringLiteral("--set"),
                          QStringLiteral("snapshot.directory=") + snaps.path()})) {
                qWarning("%s", qPrintable(r.error()));
                return -1;
            }
            RawClient c;
            if (!c.connectTo(r.guiPort()))
                return -1;
            c.setSkipBroadcasts(true);
            auto run = [&](const QString &cmd) { return QString::fromUtf8(c.command(cmd.toUtf8())); };
            *capable = run(QStringLiteral("MAIN*OBC_CAPABILITIES GET")).split(u' ').contains(QStringLiteral("reflections=raytraced"));
            const QString s = run(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
            run(s + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
            run(s + QStringLiteral("*GLOBALS*SSR SET 1"));
            run(s + QStringLiteral("*GLOBALS*SSR*STRENGTH SET 1"));
            auto rect = [&](const QString &name, double x, double y, double z, double w, double h) {
                const QString k = run(s + QStringLiteral("*TREE CREATE TOP"));
                run(k + QStringLiteral("*NAME SET ") + name);
                run(k + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
                run(QStringLiteral("%1*GEOM*width SET %2").arg(k).arg(w));
                run(QStringLiteral("%1*GEOM*height SET %2").arg(k).arg(h));
                run(QStringLiteral("%1*TRANSFORMATION*POSITION SET %2 %3 %4").arg(k).arg(x).arg(y).arg(z));
                run(k + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPBR"));
                run(k + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR SET 0 0 0 1"));
                return k;
            };
            const QString floor = rect(QStringLiteral("floor"), 0, -120, -300, 1600, 1600);
            run(floor + QStringLiteral("*TRANSFORMATION*ROTATION SET -60 0 0"));
            run(floor + QStringLiteral("*MATERIAL_DEFINITION*REFLECTIVE SET 1"));
            run(floor + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS_FACTOR SET 0"));
            const QString panel = rect(QStringLiteral("panel"), 0, 500, -300, 400, 240);
            run(panel + QStringLiteral("*TRANSFORMATION*ROTATION SET 90 0 0")); // facing down, towards the floor
            run(panel + QStringLiteral("*MATERIAL_DEFINITION*EMISSIVE SET 1"));
            run(panel + QStringLiteral("*MATERIAL_DEFINITION*EMISSIVE_COLOR SET 1 0 0 1"));
            const QString set = run(QStringLiteral("RENDERER SET_OBJECT SCENE*") + s);
            int value = -1;
            for (int attempt = 0; attempt < 3 && value < 0; ++attempt) {
                QTest::qWait(700); // a few program frames: the history and the accumulation
                const QString name = QStringLiteral("shot_%1_%2.png").arg(engine).arg(attempt);
                const QString reply = run(QStringLiteral("RENDERER SNAPSHOT %1 RGBA").arg(name));
                QImage img;
                for (int i = 0; i < 50 && img.isNull(); ++i) {
                    QTest::qWait(100);
                    img = QImage(snaps.filePath(name));
                }
                if (img.isNull()) {
                    qWarning("no snapshot (%s, SET_OBJECT: %s)", qPrintable(reply), qPrintable(set));
                    continue;
                }
                if (const QByteArray dir = qgetenv("OBC_TEST_DUMP"); !dir.isEmpty())
                    img.save(QString::fromLocal8Bit(dir) + QStringLiteral("/program_snapshot_") + engine + QStringLiteral(".png"));
                const int x = img.width() / 2, y = int((1 - ndcY) / 2 * img.height());
                int sum = 0;
                for (int dy = -4; dy <= 4; ++dy)
                    for (int dx = -4; dx <= 4; ++dx)
                        sum += img.pixelColor(x + dx, y + dy).red();
                value = sum / 81;
            }
            return value;
        };
        bool capable = false, unused = false;
        const int rt = red(QStringLiteral("raytraced"), &capable);
        QVERIFY(rt >= 0);
        if (!capable)
            QSKIP("the renderer's device has no ray tracing");
        const int ssr = red(QStringLiteral("ssr"), &unused);
        QVERIFY(ssr >= 0);
        QVERIFY2(rt > 150, qPrintable(QStringLiteral("ray traced %1").arg(rt)));
        QVERIFY2(ssr < 10, qPrintable(QStringLiteral("ssr %1").arg(ssr)));
    }

    void cleanup()
    {
        qunsetenv("OBC_REFLECTIONS");
        qunsetenv("OBC_TEST_RENDERER_PLATFORM");
    }
};

QTEST_MAIN(TstRtRenderer)
#include "tst_rt_renderer.moc"
