// The command-line reference of the user manual (docs/manual/command-line.md, the option
// tables made by tools/manual/command-line.py from the programs' --help):
//   everyOptionListed   every option each installed program prints with --help (and
//                       `obc-db import-hub --help`) is named in the chapter; a new option
//                       fails here until the script is run again
//   markersPresent      each program has its pair of marker comments, and the tables
//                       between them are not empty
// The programs run offscreen with private settings folders; OBC Editor with
// OBC_ENGINE=spawn, so that its --help asks no renderer for anything.
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

namespace {

struct Program {
    const char *marker;
    const char *path; // empty: not built here
    QStringList extra;
};

QList<Program> programs()
{
    return {
        {"obc-editor", OBC_EDITOR_EXE, {}},
        {"obc-renderer", OBC_RENDERER_EXE, {}},
        {"obc-db", OBC_DB_EXE, {}},
        {"obc-db-import-hub", OBC_DB_EXE, {QStringLiteral("import-hub")}},
        {"obc-db-tray", OBC_DB_TRAY_EXE, {}},
        {"obc-control", OBC_CONTROL_EXE, {}},
        {"obc-plugin-check", OBC_PLUGIN_CHECK_EXE, {}},
    };
}

QString chapter()
{
    QFile f(QStringLiteral(OBC_SOURCE_DIR "/docs/manual/command-line.md"));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

} // namespace

class TestManualCli : public QObject
{
    Q_OBJECT
    QTemporaryDir m_tmp;

    QString help(const Program &p)
    {
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        for (const char *v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"})
            env.insert(QString::fromLatin1(v), m_tmp.filePath(QString::fromLatin1(v)));
        env.insert(QStringLiteral("OBC_DB_DATA"), m_tmp.filePath(QStringLiteral("db")));
        env.insert(QStringLiteral("OBC_ENGINE"), QStringLiteral("spawn"));
        env.insert(QStringLiteral("OBC_NO_UPDATE_CHECK"), QStringLiteral("1"));
        proc.setProcessEnvironment(env);
        proc.start(QString::fromUtf8(p.path), p.extra + QStringList{QStringLiteral("--help")});
        if (!proc.waitForFinished(60000))
            return {};
        return QString::fromUtf8(proc.readAllStandardOutput());
    }

private slots:
    void initTestCase() { QVERIFY(m_tmp.isValid()); }

    void markersPresent()
    {
        const QString text = chapter();
        QVERIFY(!text.isEmpty());
        for (const Program &p : programs()) {
            const QString begin = QStringLiteral("<!-- BEGIN command-line %1: made by tools/manual/command-line.py -->").arg(QLatin1String(p.marker));
            const QString end = QStringLiteral("<!-- END command-line %1 -->").arg(QLatin1String(p.marker));
            const qsizetype i = text.indexOf(begin), j = text.indexOf(end);
            QVERIFY2(i >= 0 && j > i, p.marker);
            QVERIFY2(text.mid(i, j - i).contains(QLatin1String("| `--help")) || text.mid(i, j - i).contains(QLatin1String("`--help`")),
                     qPrintable(QStringLiteral("%1: no option table (run tools/manual/command-line.py)").arg(QLatin1String(p.marker))));
        }
    }

    void everyOptionListed()
    {
        const QString text = chapter();
        // An option line of --help: indented, starting with "-"; every option on it counts
        // ("--console, --no-console, -C", "--bench --bench-scene <scene> [--bench-phase …]").
        static const QRegularExpression optionLine(QStringLiteral("^\\s{1,4}(-.*?)(?:\\s{2,}\\S.*)?$"));
        static const QRegularExpression option(QStringLiteral("(?<![\\w-])(--?[a-zA-Z][a-zA-Z0-9-]*)"));
        int programsRun = 0, options = 0;
        QStringList missing;
        for (const Program &p : programs()) {
            if (!*p.path)
                continue;
            const QString out = help(p);
            QVERIFY2(out.contains(QLatin1String("--help")), qPrintable(QStringLiteral("%1 --help printed nothing useful").arg(QLatin1String(p.marker))));
            ++programsRun;
            for (const QString &line : out.split(u'\n')) {
                const auto m = optionLine.match(line);
                if (!m.hasMatch())
                    continue;
                for (auto it = option.globalMatch(m.captured(1)); it.hasNext();) {
                    const QString name = it.next().captured(1);
                    ++options;
                    const QRegularExpression inChapter(QStringLiteral("`[^`\\n]*(?<![\\w-])%1(?![\\w-])").arg(QRegularExpression::escape(name)));
                    if (!inChapter.match(text).hasMatch())
                        missing << QStringLiteral("%1 %2").arg(QLatin1String(p.marker), name);
                }
            }
        }
        QVERIFY(programsRun >= 5);
        QVERIFY(options > 100);
        QVERIFY2(missing.isEmpty(), qPrintable(QStringLiteral("not in docs/manual/command-line.md (run tools/manual/command-line.py): ")
                                               + missing.join(QStringLiteral(", "))));
    }
};

QTEST_GUILESS_MAIN(TestManualCli)
#include "tst_manual_cli.moc"
