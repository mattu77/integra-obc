// The console's text and look (specs/native/split/console.md SC§1.3, §2.3,
// §3, §5; migration.md SM§4.4 `tst_console_format`): the line format
// `[YYYY-MM-DD HH:MM:SS.mmm] [L]: message` and the level letters, truncation
// with the byte count, the extended command format, secrets (session tokens
// show four hex digits, a password never appears), the two theme tables with
// the measured values of SC§1.4 and the dark values of SC§2.3, the completion
// candidates and case correction of SC§5.2, the console commands, and the
// window (offscreen): title, filters, the rows it paints.
#include "console/Console.h"
#include "console/ConsoleCommands.h"
#include "console/ConsoleWindow.h"
#include "console/Theme.h"

#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

using namespace obc::console;

class TestConsoleFormat : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    static void settle() { QTest::qWait(80); }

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
        o.originalCommandFormat = false; // the extended form here; the original one in tst_console_ring
        o.maxLineBytes = 300;
        o.instanceName = QStringLiteral("1");
        o.stateDir = m_dir.filePath(QStringLiteral("state"));
        Log::instance().start(o);
    }

    void cleanupTestCase() { Log::instance().stop(); }

    void lineFormat()
    {
        // SC§1.3: local time with milliseconds and the one-letter level.
        Line l;
        l.timeMs = QDateTime(QDate(2026, 10, 20), QTime(12, 0, 1, 4)).toMSecsSinceEpoch();
        l.level = Level::Info;
        l.text = QStringLiteral("OBC Renderer 0.5.0 (instance 1), mode EDIT");
        QCOMPARE(formatLine(l), QStringLiteral("[2026-10-20 12:00:01.004] [I]: OBC Renderer 0.5.0 (instance 1), mode EDIT"));
        QCOMPARE(prefix(l.timeMs, Level::Error), QStringLiteral("[2026-10-20 12:00:01.004] [E]: "));
        QCOMPARE(levelLetter(Level::Trace), 'T');
        QCOMPARE(levelLetter(Level::Debug), 'D');
        QCOMPARE(levelLetter(Level::Warning), 'W');
        QCOMPARE(levelLetter(Level::Critical), 'F');
        QCOMPARE(levelLetter(Level::Command), 'C');
        QCOMPARE(QLatin1String(channelName(Channel::Gui)), QLatin1String("6999"));
        QCOMPARE(QLatin1String(channelName(Channel::Binary)), QLatin1String("6998"));
        QCOMPARE(QLatin1String(channelPrefix(Channel::Binary, Kind::Command)), QLatin1String("GUI"));
        QCOMPARE(QLatin1String(channelPrefix(Channel::External, Kind::Command)), QLatin1String("6100"));
        QCOMPARE(QLatin1String(channelPrefix(Channel::Gui, Kind::Internal)), QLatin1String("int"));
    }

    void truncation()
    {
        // SC§3: over console.maxLineBytes → cut with ` …(+<n> B)`, on a character boundary.
        const QString s(5000, u'x');
        const QString t = truncated(s, 4096);
        QVERIFY(t.startsWith(QString(4096, u'x')));
        QVERIFY(t.endsWith(QStringLiteral(" …(+904 B)")));
        QCOMPARE(truncated(QStringLiteral("short"), 4096), QStringLiteral("short"));
        // A multi-byte character is never split.
        const QString u = QString(10, u'é'); // 2 bytes each
        const QString tu = truncated(u, 5);
        QVERIFY(tu.startsWith(QStringLiteral("éé")) && !tu.startsWith(QStringLiteral("ééé")));
        QVERIFY(tu.endsWith(QStringLiteral(" …(+16 B)")));
    }

    void extendedCommandFormat()
    {
        Log &log = Log::instance();
        log.setShowCommands(true);
        CommandEvent e;
        e.channel = Channel::Gui;
        e.client = 3;
        e.id = QStringLiteral("17");
        e.request = QStringLiteral("MAIN VERSION");
        e.reply = QStringLiteral("Version: 5.3.0.0 OBC 0.1.0");
        e.durationUs = 12;
        e.frame = 1042;
        traceCommand(e);
        CommandEvent in;
        in.channel = Channel::Script;
        in.internal = true;
        in.origin = QStringLiteral("script #42");
        in.id = QStringLiteral("int");
        in.request = QStringLiteral("#42*ALPHA SET 50");
        in.reply = QString();
        traceCommand(in);
        log.setShowBroadcasts(true);
        traceBroadcast(Channel::Gui, QStringLiteral("COMMAND UNDO_REDO UPDATE"), 3);
        // A very long request is cut and its byte count shown (maxLineBytes 300).
        CommandEvent longer = e;
        longer.id = QStringLiteral("18");
        longer.request = QStringLiteral("MAIN*LONG SET ") + QString(2000, u'a');
        traceCommand(longer);
        settle();
        QCOMPARE(storeTexts(QStringLiteral("#3 6999 ---> 17 MAIN VERSION")).size(), 1);
        // The extended form keeps the `[C]` level of SC§3 on command lines.
        QCOMPARE(displayLevel(Level::Command), Level::Command);
        QCOMPARE(storeTexts(QStringLiteral("#3 6999 <--- 17 Version: 5.3.0.0 OBC 0.1.0  12 µs f1042")).size(), 1);
        QVERIFY(storeTexts(QStringLiteral("<~~ 0 COMMAND UNDO_REDO UPDATE  (3 recipients)")).size() == 1);
        // Internal commands only with the Internal toggle.
        QVERIFY(storeTexts(QStringLiteral("script #42 script ---> int #42*ALPHA SET 50")).isEmpty());
        log.setShowInternal(true);
        traceCommand(in);
        settle();
        QCOMPARE(storeTexts(QStringLiteral("script #42 script ---> int #42*ALPHA SET 50")).size(), 1);
        const QStringList cut = storeTexts(QStringLiteral("---> 18 MAIN*LONG SET"));
        QCOMPARE(cut.size(), 1);
        QVERIFY2(cut.first().contains(QRegularExpression(QStringLiteral(" …\\(\\+\\d+ B\\)"))), qPrintable(cut.first()));
        QVERIFY(cut.first().size() < 400);
        log.setShowInternal(false);
        log.setShowBroadcasts(false);
        log.setShowCommands(false);
    }

    void secrets()
    {
        // SC§3: the hub password never appears; tokens show their first 4 hex digits.
        // The renderer's own lines do this; the console offers truncation only, so
        // this test pins the forms the renderer uses (GuiController: token.left(4)).
        const QString token = QStringLiteral("0123456789abcdef0123456789abcdef");
        obc::console::log(Kind::Connection, Level::Info, QStringLiteral("Client #2 adopted session %1… (1 scenes, owner)").arg(token.left(4)));
        settle();
        QCOMPARE(storeTexts(QStringLiteral("adopted session 0123…")).size(), 1);
        QVERIFY(storeTexts(token).isEmpty());
        QVERIFY(storeTexts(QStringLiteral("password")).isEmpty());
    }

    void themes()
    {
        // SC§2.3 dark (default) and SC§1.4 original, byte for byte; `light` = original.
        const Theme d = theme(QStringLiteral("dark"));
        QCOMPARE(d.background, QColor(12, 12, 12));
        QCOMPARE(d.text, QColor(204, 204, 204));
        QCOMPARE(d.inputText, QColor(242, 242, 242));
        QCOMPARE(d.prefix[size_t(Level::Info)], QColor(22, 198, 12));
        QCOMPARE(d.prefix[size_t(Level::Warning)], QColor(249, 241, 165));
        QCOMPARE(d.prefix[size_t(Level::Error)], QColor(231, 72, 86));
        QCOMPARE(d.prefix[size_t(Level::Debug)], QColor(118, 118, 118));
        QCOMPARE(d.prefix[size_t(Level::Critical)], QColor(255, 255, 255));
        QCOMPARE(d.criticalBackground, QColor(197, 15, 31));
        QCOMPARE(d.request, QColor(58, 150, 221));
        QCOMPARE(d.replyError, QColor(231, 72, 86));
        QCOMPARE(d.broadcast, QColor(118, 118, 118));
        QCOMPARE(d.clientTags[0], QColor(97, 214, 214));
        QCOMPARE(d.clientTags[5], QColor(214, 214, 214));
        QCOMPARE(d.palette[1], QColor(0, 55, 218));
        QCOMPARE(d.palette[2], QColor(19, 161, 14));
        QCOMPARE(d.palette[4], QColor(197, 15, 31));
        QCOMPARE(d.palette[9], QColor(59, 120, 255));
        QCOMPARE(d.palette[10], QColor(22, 198, 12));
        QCOMPARE(d.palette[12], QColor(231, 72, 86));
        QCOMPARE(d.completionSub, QColor(59, 120, 255));
        QCOMPARE(d.completionCommand, QColor(231, 72, 86));
        QCOMPARE(d.completionEnum, QColor(180, 0, 158));
        QCOMPARE(d.completionHelp, QColor(118, 118, 118));
        QCOMPARE(d.completionSelectedText, QColor(242, 242, 242));
        QCOMPARE(d.completionSelectedBackground, QColor(0, 55, 218));
        QVERIFY(!d.writtenCell.isValid());
        QCOMPARE(theme(QStringLiteral("nonsense")).name, QStringLiteral("dark"));
        QCOMPARE(theme(QString()).name, QStringLiteral("dark"));
        const Theme o = theme(QStringLiteral("original"));
        QCOMPARE(o.writtenCell, QColor(192, 192, 192));
        QCOMPARE(o.background, QColor(0, 0, 0));
        QCOMPARE(o.text, QColor(0, 0, 0));
        QCOMPARE(o.prefix[size_t(Level::Info)], QColor(0, 128, 0));
        QCOMPARE(o.prefix[size_t(Level::Error)], QColor(255, 0, 0));
        QCOMPARE(o.prefix[size_t(Level::Warning)], QColor(128, 128, 0));
        QCOMPARE(o.request, QColor(0, 0, 128));
        QCOMPARE(theme(QStringLiteral("light")).writtenCell, QColor(192, 192, 192));
        // console.textBackground may darken the grey, not below 150.
        QCOMPARE(withTextBackground(o, QColor(170, 170, 170)).writtenCell, QColor(170, 170, 170));
        QCOMPARE(withTextBackground(o, QColor(100, 100, 100)).writtenCell, QColor(150, 150, 150));
        QVERIFY(!withTextBackground(d, QColor(170, 170, 170)).writtenCell.isValid());
    }

    void completion()
    {
        int s = 0, e = 0;
        auto words = [](const QList<Commands::Candidate> &c, Commands::Candidate::Kind k) {
            QStringList out;
            for (const auto &x : c)
                if (x.kind == k)
                    out << x.word;
            return out;
        };
        // Console commands first.
        auto c = Commands::complete(QStringLiteral("se"), 2, &s, &e);
        QCOMPARE(words(c, Commands::Candidate::Kind::Command), QStringList{QStringLiteral("send")});
        QCOMPARE(s, 0);
        QCOMPARE(e, 2);
        // Locations after `send` (sub-locations, blue), case-insensitively.
        c = Commands::complete(QStringLiteral("send ma"), 7, &s, &e);
        QVERIFY(words(c, Commands::Candidate::Kind::Sub).contains(QStringLiteral("MAIN")));
        QVERIFY(words(c, Commands::Candidate::Kind::Sub).contains(QStringLiteral("MAIN_SCENE")));
        QCOMPARE(s, 5);
        c = Commands::complete(QStringLiteral("send MAIN*OBC_"), 14, &s, &e);
        QVERIFY(words(c, Commands::Candidate::Kind::Sub).contains(QStringLiteral("MAIN*OBC_PUSH")));
        // Verbs of a location (red), enum values of the first argument (purple), a help line.
        c = Commands::complete(QStringLiteral("send MAIN SHOW_"), 15, &s, &e);
        QCOMPARE(words(c, Commands::Candidate::Kind::Command), QStringList{QStringLiteral("SHOW_COMMANDS")});
        c = Commands::complete(QStringLiteral("send MAIN SHOW_COMMANDS "), 24, &s, &e);
        QCOMPARE(words(c, Commands::Candidate::Kind::Enum), (QStringList{QStringLiteral("0"), QStringLiteral("1")}));
        QCOMPARE(words(c, Commands::Candidate::Kind::Help), QStringList{QStringLiteral("SHOW_COMMANDS <0|1>")});
        c = Commands::complete(QStringLiteral("send EDITOR*3 WINDOW_"), 21, &s, &e);
        QVERIFY(words(c, Commands::Candidate::Kind::Command).contains(QStringLiteral("WINDOW_RESIZE")));
        c = Commands::complete(QStringLiteral("show "), 5, &s, &e);
        QCOMPARE(words(c, Commands::Candidate::Kind::Enum).size(), 4);
        c = Commands::complete(QStringLiteral("show commands "), 14, &s, &e);
        QCOMPARE(words(c, Commands::Candidate::Kind::Enum), (QStringList{QStringLiteral("on"), QStringLiteral("off")}));
        // Case correction of known names (SC§5.2).
        QCOMPARE(Commands::caseCorrected(QStringLiteral("send main*obc_push set 31")), QStringLiteral("send MAIN*OBC_PUSH SET 31"));
        QCOMPARE(Commands::caseCorrected(QStringLiteral("send -1 main version")), QStringLiteral("send -1 MAIN VERSION"));
        QCOMPARE(Commands::caseCorrected(QStringLiteral("send #123*NAME get")), QStringLiteral("send #123*NAME get")); // unknown stays
        QCOMPARE(Commands::caseCorrected(QStringLiteral("clear")), QStringLiteral("clear"));
    }

    void consoleCommands()
    {
        // SC§5.1: `send` prints `answer <…>`, errors in red; `?` lists the commands;
        // `quit` asks on air; `show`/`level` call their hooks.
        QStringList sent;
        bool quit = false, onAir = true;
        Level level = Level::Info;
        bool showCommands = false;
        Hooks h;
        h.send = [&sent](const QString &command, bool silent, std::function<void(const QString &, bool)> done) {
            sent << (silent ? QStringLiteral("-1 ") : QString()) + command;
            if (command == QLatin1String("MAIN VERSION"))
                done(QStringLiteral("Version: 5.3.0.0 OBC 0.1.0"), false);
            else if (command == QLatin1String("MAIN*OBC_CLIENTS GET"))
                done(QStringLiteral("1 6999 127.0.0.1:5 2026-10-20T12:00:00 3 1\n"), false);
            else
                done(QStringLiteral("ERROR <%1 > : invalid command").arg(command), true);
        };
        h.quit = [&quit] { quit = true; };
        h.onAir = [&onAir] { return onAir; };
        h.setLevel = [&level](Level l) { level = l; };
        h.showCommands = [&showCommands](bool on) { showCommands = on; };
        h.stats = [] { return QStringLiteral("fps 50 | the stats"); };
        Commands cmds(h);
        cmds.execute(QStringLiteral("send MAIN VERSION"));
        cmds.execute(QStringLiteral("send -1 MAIN SHOW_COMMANDS 1"));
        cmds.execute(QStringLiteral("send NOPE GET"));
        cmds.execute(QStringLiteral("clients"));
        cmds.execute(QStringLiteral("?"));
        cmds.execute(QStringLiteral("level warning"));
        cmds.execute(QStringLiteral("show commands on"));
        cmds.execute(QStringLiteral("stats"));
        cmds.execute(QStringLiteral("bogus"));
        cmds.execute(QStringLiteral("quit"));
        QVERIFY(cmds.awaitingConfirmation());
        QVERIFY(!quit);
        cmds.execute(QStringLiteral("n"));
        QVERIFY(!quit && !cmds.awaitingConfirmation());
        onAir = false;
        cmds.execute(QStringLiteral("quit"));
        QVERIFY(quit);
        settle();
        QCOMPARE(sent, (QStringList{QStringLiteral("MAIN VERSION"), QStringLiteral("-1 MAIN SHOW_COMMANDS 1"), QStringLiteral("NOPE GET"), QStringLiteral("MAIN*OBC_CLIENTS GET")}));
        QCOMPARE(storeTexts(QStringLiteral("answer <Version: 5.3.0.0 OBC 0.1.0>")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("# send MAIN VERSION")).size(), 1);
        QCOMPARE(storeTexts(QStringLiteral("answer ERROR <NOPE GET > : invalid command")).size(), 1);
        QVERIFY(!storeTexts(QStringLiteral("send <command>")).isEmpty());
        QVERIFY(!storeTexts(QStringLiteral("  1 6999 127.0.0.1:5")).isEmpty());
        QVERIFY(!storeTexts(QStringLiteral("unknown console command \"bogus\"")).isEmpty());
        QVERIFY(!storeTexts(QStringLiteral("The renderer is on air. Quit? (y/N)")).isEmpty());
        QVERIFY(!storeTexts(QStringLiteral("fps 50 | the stats")).isEmpty());
        QCOMPARE(level, Level::Warning);
        QVERIFY(showCommands);
        Log &log = Log::instance();
        bool errorLevel = false;
        for (const Line &l : log.lines(log.firstLineIndex(), log.lineCount()))
            if (l.text.startsWith(QLatin1String("answer ERROR")))
                errorLevel = l.level == Level::Error && l.kind == Kind::Console;
        QVERIFY(errorLevel);
    }

    void window()
    {
        // SC§2: title `OBC Renderer [<n>] — EDIT`, 8 x 16 cells, the rows painted
        // from the store, the Commands toggle, the client filter, Show Commands raising.
        Log &log = Log::instance();
        log.clear();
        WindowSettings ws;
        ws.instance = 1;
        ws.historyFile = m_dir.filePath(QStringLiteral("history"));
        Hooks h;
        ConsoleWindow w(ws, h);
        w.setMode(QStringLiteral("EDIT"));
        QCOMPARE(w.windowTitle(), QStringLiteral("OBC Renderer [1] — EDIT"));
        QCOMPARE(w.view()->cellSize(), QSize(8, 16));
        QVERIFY(w.width() >= 8 * 120);
        w.show();
        obc::console::log(Kind::System, Level::Info, QStringLiteral("window line one"));
        obc::console::log(Kind::Connection, Level::Info, QStringLiteral("Client #7 (gui 6999) connected from 127.0.0.1:1"), Channel::Gui, 7);
        obc::console::log(Kind::System, Level::Debug, QStringLiteral("a debug line"));
        settle();
        QTest::qWait(100);
        QStringList rows = w.visibleRows();
        QVERIFY2(rows.join(u'\n').contains(QLatin1String("]: window line one")), qPrintable(rows.join(u'\n')));
        QVERIFY(rows.join(u'\n').contains(QLatin1String("Client #7 (gui 6999)")));
        {
            // SC§2.3 theme dark (the default): a near-black terminal, the info prefix
            // in the light green of the console palette, light text.
            const QImage img = w.view()->grab().toImage().convertToFormat(QImage::Format_RGB32);
            if (const QByteArray out = qgetenv("OBC_CONSOLE_GRAB"); !out.isEmpty())
                img.save(QString::fromLocal8Bit(out));
            QCOMPARE(QColor(img.pixel(img.width() / 2, img.height() - 3)), QColor(12, 12, 12));
            int green = 0, light = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c(img.pixel(x, y));
                    green += c == QColor(22, 198, 12);
                    light += c == QColor(204, 204, 204);
                }
            QVERIFY2(green > 20 && light > 20, qPrintable(QStringLiteral("green %1 light %2").arg(green).arg(light)));
        }
        QVERIFY(!rows.join(u'\n').contains(QLatin1String("a debug line"))); // level threshold info
        QVERIFY(!log.showCommands());
        w.showCommands(true); // MAIN SHOW_COMMANDS 1: the log formats command lines, the window shows them
        CommandEvent e;
        e.client = 7;
        e.id = QStringLiteral("1");
        e.request = QStringLiteral("MAIN VERSION");
        e.reply = QStringLiteral("Version: x");
        traceCommand(e);
        settle();
        QTest::qWait(100);
        rows = w.visibleRows();
        QVERIFY2(rows.join(u'\n').contains(QLatin1String("---> 1 MAIN VERSION")), qPrintable(rows.join(u'\n')));
        QVERIFY(w.windowFlags() & Qt::WindowStaysOnTopHint);
        QVERIFY(log.showCommands());
        w.setLevelThreshold(Level::Debug);
        QTest::qWait(100);
        QVERIFY(w.visibleRows().join(u'\n').contains(QLatin1String("a debug line")));
        // S4 console v2 (SC§3, §5.3): a multi-line reply shows its first line plus a count;
        // Enter / double click on it shows the whole reply under it, again hides it.
        CommandEvent multi;
        multi.client = 7;
        multi.id = QStringLiteral("2");
        multi.request = QStringLiteral("MAIN*ONAIR*STATISTICS GET");
        multi.reply = QStringLiteral("format=1080P_6000_SMPTE424M\nclock=internal\nfps=60.000\n");
        traceCommand(multi);
        settle();
        QTest::qWait(100);
        rows = w.visibleRows();
        QVERIFY2(rows.join(u'\n').contains(QLatin1String("2 format=1080P_6000_SMPTE424M")) && rows.join(u'\n').contains(QLatin1String("(+3 lines")), qPrintable(rows.join(u'\n')));
        QVERIFY(!rows.join(u'\n').contains(QLatin1String("        fps=60.000")));
        QCOMPARE(w.view()->expandLastReply(), 1);
        QTest::qWait(50);
        rows = w.visibleRows();
        QVERIFY2(rows.join(u'\n').contains(QLatin1String("        clock=internal")) && rows.join(u'\n').contains(QLatin1String("        fps=60.000")),
                 qPrintable(rows.join(u'\n')));
        QCOMPARE(w.view()->toggleExpanded(), 1);
        QTest::qWait(50);
        QVERIFY(!w.visibleRows().join(u'\n').contains(QLatin1String("        fps=60.000")));
        w.showCommands(false);
        QVERIFY(!log.showCommands());
        QTest::qWait(100);
        QVERIFY(!w.visibleRows().join(u'\n').contains(QLatin1String("MAIN VERSION")));
        // Closing hides, the renderer keeps running (SC§2.1).
        w.close();
        QVERIFY(!w.isVisible());
    }
};

QTEST_MAIN(TestConsoleFormat)
#include "tst_console_format.moc"
