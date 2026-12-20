// obc-renderer's configuration (specs/output/outputs.md OO§6.1, §6.2,
// acceptance A15): the file is read and validated (unknown keys warned, bad
// values refused with key, value and the allowed values), every key can be
// overridden, --print-config prints the effective configuration; the
// executable's command line (exit code 2 on a bad value, --print-config).
#include "renderer/RendererConfig.h"

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using obc::renderer::RendererConfig;

class TestRendererConfig : public QObject
{
    Q_OBJECT
private slots:
    void defaults()
    {
        RendererConfig c;
        QCOMPARE(c.value(QStringLiteral("program.format")), QStringLiteral("1080I_5000_SMPTE274"));
        QCOMPARE(c.number(QStringLiteral("communication.port")), 6100);
        QCOMPARE(c.number(QStringLiteral("communication.maxConnections")), 255);
        QVERIFY(!c.flag(QStringLiteral("communication.allowExit")));
        QCOMPARE(c.value(QStringLiteral("communication.log")), QStringLiteral("errors"));
        QVERIFY(c.outputIds().isEmpty());
    }

    // render.reflections (render/v4/rt-reflections.md RTR§1, an OBC extension): ssr unless raytraced is asked for.
    void reflections()
    {
        RendererConfig c;
        QCOMPARE(c.value(QStringLiteral("render.reflections")), QStringLiteral("ssr"));
        QString e;
        QVERIFY2(c.set(QStringLiteral("render.reflections"), QStringLiteral("raytraced"), &e), qPrintable(e));
        QCOMPARE(c.value(QStringLiteral("render.reflections")), QStringLiteral("raytraced"));
        QVERIFY(!c.set(QStringLiteral("render.reflections"), QStringLiteral("optix"), &e));
        QVERIFY(!e.isEmpty());
        QCOMPARE(c.value(QStringLiteral("render.reflections")), QStringLiteral("raytraced"));
        QVERIFY(RendererConfig::describeKeys().contains(QStringLiteral("render.reflections")));
    }

    void liveInputSections()
    {
        // [livein.<n>] (specs/render/live-sources.md LS§2).
        RendererConfig c;
        QString e;
        QCOMPARE(c.value(QStringLiteral("livein.inactiveMode")), QStringLiteral("testcard"));
        QVERIFY(c.liveInChannels().isEmpty());
        QVERIFY2(c.set(QStringLiteral("livein.3.source"), QStringLiteral("srt://127.0.0.1:9000?mode=caller&passphrase=secret1234"), &e), qPrintable(e));
        QVERIFY(c.set(QStringLiteral("livein.3.latency"), QStringLiteral("120"), &e));
        QVERIFY(c.set(QStringLiteral("livein.12.source"), QStringLiteral("/dev/video4"), &e));
        QCOMPARE(c.liveInChannels(), (QList<int>{3, 12}));
        QCOMPARE(c.liveInValue(3, QStringLiteral("latency")), QStringLiteral("120"));
        QCOMPARE(c.liveInValue(12, QStringLiteral("reconnect")), QStringLiteral("2"));
        QVERIFY(!c.set(QStringLiteral("livein.3.width"), QStringLiteral("big"), &e));
        QVERIFY(e.contains(QLatin1String("width")));
        QVERIFY(!c.set(QStringLiteral("livein.3.source"), QStringLiteral("gopher://x"), &e));
        QVERIFY(!c.set(QStringLiteral("livein.33.source"), QStringLiteral("/dev/video0"), &e));
        QVERIFY(!c.set(QStringLiteral("livein.inactiveMode"), QStringLiteral("grey"), &e));
        QVERIFY(c.set(QStringLiteral("livein.inactiveMode"), QStringLiteral("transparent"), &e));
        // --print-config masks the passphrase.
        const QString ini = c.toIni();
        QVERIFY(ini.contains(QLatin1String("[livein.3]")));
        QVERIFY(ini.contains(QLatin1String("passphrase=***")));
        QVERIFY(!ini.contains(QLatin1String("secret1234")));
        QVERIFY(RendererConfig::describeKeys().contains(QLatin1String("[livein.<n>]")));
        // A file with sections; saveLiveIn rewrites one section only.
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("r.conf"));
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[program]\nformat = 1080P_5000_SMPTE424M\n[livein.1]\nsource = lavfi:testsrc\nloop = false\n[livein]\ninactiveMode = transparent\n");
        }
        RendererConfig r;
        QVERIFY2(r.loadFile(path, &e), qPrintable(e));
        QCOMPARE(r.liveInValue(1, QStringLiteral("source")), QStringLiteral("lavfi:testsrc"));
        QCOMPARE(r.liveInValue(1, QStringLiteral("loop")), QStringLiteral("false"));
        QCOMPARE(r.value(QStringLiteral("livein.inactiveMode")), QStringLiteral("transparent"));
        QVERIFY(r.set(QStringLiteral("livein.2.source"), QStringLiteral("rtmp://127.0.0.1/live/key"), &e));
        QVERIFY(r.saveLiveIn(path, 2, &e));
        RendererConfig back;
        QVERIFY(back.loadFile(path, &e));
        QCOMPARE(back.liveInValue(2, QStringLiteral("source")), QStringLiteral("rtmp://127.0.0.1/live/key"));
        QCOMPARE(back.liveInValue(1, QStringLiteral("source")), QStringLiteral("lavfi:testsrc"));
        QCOMPARE(back.value(QStringLiteral("program.format")), QStringLiteral("1080P_5000_SMPTE424M"));
    }

    void fileAndValidation()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("r.conf"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[program]\nformat = 1080P_6000_SMPTE424M\nclock = internal\n"
                "[communication]\nport = 16100\nallow = 192.168.0.0/16, 10.0.0.0/8\nbogus = 1\n"
                "[output.win]\ntype = window\nmonitor = DP-3\nfullscreen = true\nscale = 1:1\ngeometry = 0,0,960,540\n");
        f.close();
        RendererConfig c;
        QString e;
        QVERIFY2(c.loadFile(path, &e), qPrintable(e));
        QCOMPARE(c.value(QStringLiteral("program.format")), QStringLiteral("1080P_6000_SMPTE424M"));
        QCOMPARE(c.number(QStringLiteral("communication.port")), 16100);
        QCOMPARE(c.value(QStringLiteral("communication.allow")), QStringLiteral("192.168.0.0/16,10.0.0.0/8"));
        QCOMPARE(c.outputIds(), QStringList{QStringLiteral("win")});
        QCOMPARE(c.outputValue(QStringLiteral("win"), QStringLiteral("geometry")), QStringLiteral("0,0,960,540"));
        QVERIFY(c.flag(QStringLiteral("output.win.fullscreen")));
        QCOMPARE(c.outputValue(QStringLiteral("win"), QStringLiteral("vsync")), QStringLiteral("true")); // default
        QVERIFY(c.warnings().join(u'\n').contains(QLatin1String("communication.bogus")));
        // Command-line overrides (OO§6.2: --set for any key).
        QVERIFY(c.set(QStringLiteral("program.format"), QStringLiteral("1080I_5000_SMPTE274"), &e));
        QVERIFY(c.toIni().contains(QLatin1String("[output.win]\ntype = window")));
        QVERIFY(c.toIni().contains(QLatin1String("format = 1080I_5000_SMPTE274")));
        // Bad values: key, value and what is allowed.
        QVERIFY(!c.set(QStringLiteral("program.format"), QStringLiteral("1080P_6100"), &e));
        QVERIFY(e.contains(QLatin1String("program.format")) && e.contains(QLatin1String("1080P_6000_SMPTE424M")));
        QVERIFY(!c.set(QStringLiteral("communication.port"), QStringLiteral("70000"), &e));
        QVERIFY(e.contains(QLatin1String("0 to 65535")));
        QVERIFY(!c.set(QStringLiteral("output.win.scale"), QStringLiteral("big"), &e));
        QVERIFY(e.contains(QLatin1String("fit, 1:1, stretch")));
        QVERIFY(!c.set(QStringLiteral("communication.allow"), QStringLiteral("nonsense"), &e));
        QVERIFY(!c.set(QStringLiteral("program.clock"), QStringLiteral("window:"), &e));
        QVERIFY(c.set(QStringLiteral("program.clock"), QStringLiteral("window:win"), &e));
    }

    void executable()
    {
        QTemporaryDir dir;
        const QString exe = QStringLiteral(OBC_RENDERER_EXE);
        QProcess p;
        p.setProcessEnvironment([&] {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert(QStringLiteral("XDG_CONFIG_HOME"), dir.path());
            env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
            return env;
        }());
        p.start(exe, {QStringLiteral("--headless"), QStringLiteral("--port"), QStringLiteral("16100"), QStringLiteral("--window=DP-3"),
                      QStringLiteral("--print-config")});
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(p.exitCode(), 0);
        const QString out = QString::fromUtf8(p.readAllStandardOutput()).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        QVERIFY(out.contains(QLatin1String("port = 16100")));
        QVERIFY(out.contains(QLatin1String("[output.window1]\ntype = window\nenabled = true\nmonitor = DP-3")));
        p.start(exe, {QStringLiteral("--headless"), QStringLiteral("--format"), QStringLiteral("nope"), QStringLiteral("--print-config")});
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(p.exitCode(), 2);
        QVERIFY(QString::fromUtf8(p.readAllStandardError()).contains(QLatin1String("program.format = \"nope\"")));
        p.start(exe, {QStringLiteral("--config"), dir.filePath(QStringLiteral("missing.conf")), QStringLiteral("--print-config")});
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(p.exitCode(), 2);
        p.start(exe, {QStringLiteral("--version")});
        QVERIFY(p.waitForFinished(20000));
        QVERIFY(p.readAllStandardOutput().startsWith("obc-renderer "));
    }

    // Every key of --help-config has a meaning, and the manual's chapter lists every key
    // (docs/manual/renderer.md, made again by tools/manual/renderer-config-keys.py).
    void manualListsEveryKey()
    {
        QFile f(QStringLiteral(OBC_TESTS_DIR "/../docs/manual/renderer.md"));
        QVERIFY2(f.open(QIODevice::ReadOnly), "docs/manual/renderer.md");
        const QString manual = QString::fromUtf8(f.readAll());
        int keys = 0;
        for (const QString &line : RendererConfig::describeKeys().split(u'\n', Qt::SkipEmptyParts)) {
            if (line.trimmed().startsWith(u'['))
                continue; // a section line
            const QString key = line.trimmed().section(u' ', 0, 0);
            QVERIFY2(line.contains(QLatin1String("    ; ")) && !line.section(QLatin1String("    ; "), 1).trimmed().isEmpty(),
                     qPrintable(QStringLiteral("no meaning: ") + line));
            // Top-level keys appear in their section's table without the section's name.
            const QString inTable = line.startsWith(QLatin1String("    ")) ? key : key.section(u'.', 1);
            QVERIFY2(manual.contains(QStringLiteral("| `%1` |").arg(inTable)),
                     qPrintable(QStringLiteral("%1 is not in docs/manual/renderer.md (run tools/manual/renderer-config-keys.py)").arg(key)));
            ++keys;
        }
        QVERIFY(keys > 100);
    }
};

QTEST_GUILESS_MAIN(TestRendererConfig)
#include "tst_renderer_config.moc"
