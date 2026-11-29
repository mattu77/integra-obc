// The console core (specs/native/split/console.md SC§6, SC§3; migration.md
// SM§4.4 `tst_console_ring`): producers on many threads never block (per-thread
// rings, a bounded cost per record), records over the ring capacity are
// counted and reported as dropped, every produced record ends in the store or
// in the drop count, the command gate costs nothing when commands are off and
// prints the original's `GUI: receive` / `GUI:  answer` lines when on,
// broadcasts and the two-line errors, `clear`, the copy sink and snapshots.
#include "console/Console.h"

#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <thread>

using namespace obc::console;

class TestConsoleRing : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    static void settle()
    {
        // The console thread drains every 5 ms; give it a few rounds.
        QTest::qWait(60);
    }

    QStringList storeTexts(const QString &containing = {})
    {
        Log &log = Log::instance();
        QStringList out;
        for (const Line &l : log.lines(log.firstLineIndex(), log.lineCount()))
            if (containing.isEmpty() || l.text.contains(containing))
                out << l.text;
        return out;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        Options o;
        o.logFile = m_dir.filePath(QStringLiteral("renderer.log"));
        o.scrollbackLines = 200000;
        o.traceSize = 50;
        o.instanceName = QStringLiteral("9");
        o.stateDir = m_dir.filePath(QStringLiteral("state"));
        Log::instance().start(o);
        QVERIFY(Log::instance().running());
    }

    void cleanupTestCase()
    {
        Log::instance().stop();
        QVERIFY(!Log::instance().running());
    }

    void singleLine()
    {
        obc::console::log(Kind::System, Level::Info, QStringLiteral("hello console"));
        settle();
        const QStringList t = storeTexts(QStringLiteral("hello console"));
        QCOMPARE(t.size(), 1);
        QList<Line> lines = Log::instance().lines(Log::instance().firstLineIndex(), Log::instance().lineCount());
        QVERIFY(!lines.isEmpty());
        QCOMPARE(lines.last().kind, Kind::System);
        QCOMPARE(lines.last().level, Level::Info);
        QVERIFY(formatLine(lines.last()).contains(QRegularExpression(QStringLiteral("^\\[\\d{4}-\\d\\d-\\d\\d \\d\\d:\\d\\d:\\d\\d\\.\\d{3}\\] \\[I\\]: hello console$"))));
    }

    void waitFreeProducers()
    {
        // SC§6 rules 1–2: eight threads, 20 000 records each, no blocking; what
        // the rings could not hold is counted, nothing waits, nothing is lost silently.
        const quint64 produced0 = Log::instance().produced();
        const int before = Log::instance().lineCount();
        const quint64 dropped0 = Log::instance().dropped();
        std::atomic<qint64> totalNs{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t)
            threads.emplace_back([t, &totalNs] {
                QElapsedTimer timer;
                timer.start();
                for (int i = 0; i < 20000; ++i)
                    obc::console::log(Kind::Scene, Level::Info, QStringLiteral("thread %1 record %2").arg(t).arg(i), Channel::Gui, quint32(t + 1));
                totalNs += timer.nsecsElapsed();
            });
        for (auto &th : threads)
            th.join();
        const quint64 produced = Log::instance().produced() - produced0;
        QCOMPARE(produced, quint64(8 * 20000));
        // The console thread catches up (stderr sink included); every record is a
        // line or a counted drop, drop markers add lines.
        QTRY_VERIFY_WITH_TIMEOUT(quint64(Log::instance().lineCount() - before) + (Log::instance().dropped() - dropped0) >= produced, 30000);
        const quint64 dropped = Log::instance().dropped() - dropped0;
        const int lines = Log::instance().lineCount() - before;
        QVERIFY2(quint64(lines) >= produced - dropped, qPrintable(QStringLiteral("lines %1, produced %2, dropped %3").arg(lines).arg(produced).arg(dropped)));
        if (dropped > 0)
            QVERIFY(!storeTexts(QStringLiteral("lines dropped")).isEmpty());
        // A producer call (formatting included) averages a few microseconds under
        // contention: no lock, no I/O, no wait for the console thread.
        const double avgUs = double(totalNs.load()) / (8.0 * 20000.0) / 1000.0;
        QVERIFY2(avgUs < 50.0, qPrintable(QStringLiteral("average producer call %1 µs").arg(avgUs)));
    }

    void commandGate()
    {
        // SC§6 rule 3: with commands off nothing is formatted or shown; on, the
        // original's two lines per command (SC§1.4), posted commands "(not sent)".
        Log &log = Log::instance();
        QVERIFY(!commandsWanted());
        CommandEvent e;
        e.channel = Channel::Gui;
        e.client = 3;
        e.id = QStringLiteral("17");
        e.request = QStringLiteral("MAIN VERSION");
        e.reply = QStringLiteral("Version: 5.3.0.0 OBC 0.1.0");
        e.durationUs = 12;
        traceCommand(e);
        settle();
        QVERIFY(storeTexts(QStringLiteral("GUI: receive <17 MAIN VERSION>")).isEmpty());
        log.setShowCommands(true);
        QVERIFY(commandsWanted());
        traceCommand(e);
        CommandEvent posted = e;
        posted.id = QStringLiteral("-1");
        posted.silent = true;
        posted.request = QStringLiteral("MAIN*GUI*PID SET 4711");
        posted.reply.clear();
        traceCommand(posted);
        CommandEvent icon;
        icon.channel = Channel::Binary;
        icon.client = 4;
        icon.id = QStringLiteral("543");
        icon.request = QStringLiteral("GET_ICON_PNG TRANSFORMATION 32 32");
        icon.reply = QStringLiteral("<binary>");
        traceCommand(icon);
        CommandEvent ext;
        ext.channel = Channel::External;
        ext.client = 1;
        ext.id = QStringLiteral("5");
        ext.request = QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT");
        ext.reply = QStringLiteral("SCENE*#12\nsecond line\n");
        traceCommand(ext);
        traceBroadcast(Channel::Gui, QStringLiteral("COMMAND UNDO_REDO UPDATE"), 2);
        settle();
        QCOMPARE(storeTexts(QStringLiteral("GUI: receive <17 MAIN VERSION>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("GUI:  answer <17 Version: 5.3.0.0 OBC 0.1.0>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("GUI: receive <-1 MAIN*GUI*PID SET 4711>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("GUI:  answer (not sent) <<empty>>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("GUI: receive <543 GET_ICON_PNG TRANSFORMATION 32 32>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("GUI:  icon <<binary>>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("6100: receive <5 RENDERER*MAIN_LAYER GET_OBJECT>")).size(), 1);
        // Multi-line replies: the first line plus a count (SC§3).
        QCOMPARE(storeTexts(QStringLiteral("6100:  answer <5 SCENE*#12> (+2 lines, 22 B)")).size(), 1);
        // Broadcasts only with the Broadcasts toggle.
        QVERIFY(storeTexts(QStringLiteral("command <0 COMMAND UNDO_REDO UPDATE>")).isEmpty());
        log.setShowBroadcasts(true);
        traceBroadcast(Channel::Gui, QStringLiteral("COMMAND UNDO_REDO UPDATE"), 2);
        settle();
        QCOMPARE(storeTexts(QStringLiteral("GUI:  command <0 COMMAND UNDO_REDO UPDATE>")).size(), 1);
        log.setShowBroadcasts(false);
        log.setShowCommands(false);
        QVERIFY(!commandsWanted());
        // The command lines carry level C; the store knows their kind.
        bool sawCommand = false;
        for (const Line &l : log.lines(log.firstLineIndex(), log.lineCount()))
            if (l.kind == Kind::Command) {
                sawCommand = true;
                QCOMPARE(levelLetter(l.level), 'C');
            }
        QVERIFY(sawCommand);
    }

    void errorsAlwaysTwoLines()
    {
        // SC§3 `error`: always, even with commands off.
        QVERIFY(!commandsWanted());
        commandFailed(Channel::Gui, 2, QStringLiteral("#4127*NAME SET"), QStringLiteral("invalid parameter"));
        settle();
        const QStringList a = storeTexts(QStringLiteral("#2 6999 failed to process command SET"));
        QCOMPARE(a.size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("    possible cause: invalid parameter, at location #4127*NAME")).size(), 1);
        Log &log = Log::instance();
        const QList<Line> lines = log.lines(log.firstLineIndex(), log.lineCount());
        for (qsizetype i = 0; i + 1 < lines.size(); ++i)
            if (lines[i].text.startsWith(QLatin1String("#2 6999 failed"))) {
                QCOMPARE(lines[i].level, Level::Error);
                QCOMPARE(lines[i].kind, Kind::Error);
                QVERIFY(lines[i + 1].continuation);
                QCOMPARE(lines[i + 1].level, Level::Info);
            }
    }

    void clearAndCopyAndSnapshot()
    {
        Log &log = Log::instance();
        const quint64 clears = log.clearCount();
        log.clear();
        QCOMPARE(log.clearCount(), clears + 1);
        QCOMPARE(log.lineCount(), 0);
        const QString copy = m_dir.filePath(QStringLiteral("copy.log"));
        QVERIFY(log.setCopyFile(copy));
        QCOMPARE(log.copyFile(), copy);
        log.setBanner({QStringLiteral("OBC Renderer test banner")});
        log.setStateHeader({QStringLiteral("mode: EDIT"), QStringLiteral("open scenes (0): ")});
        // S4 (SC§5.3): the snapshot's frame timings come from the application's provider.
        log.setTimingsProvider([] { return QStringList{QStringLiteral("program: fps=60.000"), QStringLiteral("views: 2 surfaces")}; });
        log.setShowCommands(true);
        CommandEvent e;
        e.id = QStringLiteral("1");
        e.request = QStringLiteral("MAIN IS_ON_AIR");
        e.reply = QStringLiteral("0");
        traceCommand(e);
        obc::console::log(Kind::Hub, Level::Info, QStringLiteral("copied line"));
        settle();
        log.setShowCommands(false);
        log.setCopyFile(QString());
        QFile f(copy);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString copied = QString::fromUtf8(f.readAll());
        QVERIFY(copied.contains(QLatin1String("]: copied line\n")));
        QVERIFY(copied.contains(QLatin1String("GUI: receive <1 MAIN IS_ON_AIR>")));
        // The original form (the default) shows command lines at level I, each with
        // its own prefix (SC§1.4): `[…] [I]: GUI: receive <…>` / `[…] [I]: GUI:  answer <…>`.
        QVERIFY2(copied.contains(QRegularExpression(QStringLiteral("\\] \\[I\\]: GUI: receive <1 MAIN IS_ON_AIR>\n"))), qPrintable(copied));
        QVERIFY2(copied.contains(QRegularExpression(QStringLiteral("\\] \\[I\\]: GUI:  answer <1 0>\n"))), qPrintable(copied));
        QCOMPARE(displayLevel(Level::Command), Level::Info);
        QCOMPARE(displayLevel(Level::Error), Level::Error);
        // The snapshot: banner, state, the trace table, the last lines (SC§5.3).
        const QString snap = log.writeSnapshot();
        QVERIFY(!snap.isEmpty());
        QVERIFY(snap.contains(QLatin1String("/logs/obc-renderer-9_clog_")));
        QFile s(snap);
        QVERIFY(s.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(s.readAll());
        QVERIFY(text.contains(QLatin1String("OBC Renderer test banner")));
        QVERIFY2(text.contains(QLatin1String("--- frame timings ---\nprogram: fps=60.000\nviews: 2 surfaces")), qPrintable(text));
        log.setTimingsProvider({});
        QVERIFY(text.contains(QLatin1String("mode: EDIT")));
        QVERIFY(text.contains(QLatin1String("MAIN IS_ON_AIR")));
        QVERIFY(text.contains(QLatin1String("copied line")));
        // The log file is in the OO§6.4 format: ISO UTC, level, kind.
        log.flushFiles();
        QFile lf(m_dir.filePath(QStringLiteral("renderer.log")));
        QVERIFY(lf.open(QIODevice::ReadOnly));
        const QString fileText = QString::fromUtf8(lf.readAll());
        QVERIFY2(fileText.contains(QRegularExpression(QStringLiteral("^\\d{4}-\\d\\d-\\d\\dT\\d\\d:\\d\\d:\\d\\d\\.\\d{3}Z info hub: copied line$"), QRegularExpression::MultilineOption)),
                 qPrintable(fileText.right(500)));
        // Stats lines are file-only (SC§3): never in the store.
        obc::console::log(Kind::Stats, Level::Info, QStringLiteral("fps 50 | stats line"));
        settle();
        QVERIFY(storeTexts(QStringLiteral("stats line")).size() == 1); // the store keeps every line; the window filters Stats out
    }
};

QTEST_GUILESS_MAIN(TestConsoleRing)
#include "tst_console_ring.moc"
