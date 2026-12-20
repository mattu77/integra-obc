// The user manual in the programs (docs/manual, cmake/Manual.cmake, src/help):
//   locatesBuildTree        ManualLocator finds the build tree's manual (OBC_MANUAL_DIR)
//   indexReadsChapters      every chapter of docs/manual/chapters.txt is a page with sections;
//                           no anchor id is on two pages
//   contextIdsResolve       every context-help id of HelpIds.h is an anchor of the manual
//   editorDocksHaveIds      every dock MainWindow makes has an anchor
//   sourcesUseHelpIds       setHelpId / addHelpActions / installF1 / help::open get no literal ids
//   webPagesResolve         the web interface's HELP table (src/db/web/app.js) names anchors
//   linksAndImages          every link between the pages and every picture resolves
//   viewerOpensAnchors      the help viewer shows the page of each id, with the anchor in the
//                           document, and its search finds sections
//   f1OpensFocusedPanel     F1 on a widget with a help id opens the viewer at that id
//   pluginAnchorsResolve    every class of the build's plugin bundles has its entry in the
//                           plugin reference (help::pluginAnchor, the F1 of a plugin page);
//                           an unknown plugin falls back to the plugin editors' section
#include "help/HelpIds.h"
#include "help/HelpMenu.h"
#include "help/HelpViewer.h"
#include "help/ManualIndex.h"
#include "help/ManualLocator.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTest>
#include <QTextBlock>
#include <QTreeWidget>

using namespace obc;

namespace {

QString readText(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

// The anchors QTextDocument knows (a char format's anchor names, a block's too).
QStringList documentAnchors(const QTextDocument *doc)
{
    QStringList out;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        out << b.blockFormat().property(QTextFormat::AnchorName).toStringList();
        for (auto it = b.begin(); !it.atEnd(); ++it)
            out << it.fragment().charFormat().anchorNames();
    }
    return out;
}

} // namespace

class TestManual : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        if (!OBC_MANUAL_BUILT)
            QSKIP("the manual is not built here (pandoc not found, OBC_BUILD_MANUAL)");
        qputenv("OBC_MANUAL_DIR", OBC_MANUAL_BUILD_DIR);
        manual::resetCache();
        QVERIFY(m_index.load(QStringLiteral(OBC_MANUAL_BUILD_DIR)));
    }

    void locatesBuildTree()
    {
        QCOMPARE(QDir(manual::manualDir()).canonicalPath(), QDir(QStringLiteral(OBC_MANUAL_BUILD_DIR)).canonicalPath());
        QVERIFY(manual::candidateDirs().contains(QDir::cleanPath(QStringLiteral(OBC_MANUAL_BUILD_DIR))));
        QVERIFY(help::manualAvailable());
    }

    void indexReadsChapters()
    {
        QStringList expected;
        for (const QString &line : readText(QStringLiteral(OBC_SOURCE_DIR "/docs/manual/chapters.txt")).split(u'\n')) {
            const QString l = line.trimmed();
            if (!l.isEmpty() && !l.startsWith(u'#'))
                expected << QString(l).replace(QLatin1String(".md"), QLatin1String(".html"));
        }
        QCOMPARE(m_index.chapters(), expected);
        for (const QString &c : expected) {
            bool hasChapter = false;
            for (const manual::Section &s : m_index.sections())
                hasChapter |= s.file == c && s.level == 1;
            QVERIFY2(hasChapter, qPrintable(c + QStringLiteral(" has no level-1 heading with an id")));
        }
        QVERIFY2(m_index.duplicateIds().isEmpty(), qPrintable(m_index.duplicateIds().join(u' ')));
    }

    void contextIdsResolve()
    {
        const QStringList ids = help::allIds();
        QVERIFY(ids.size() > 20);
        QStringList missing;
        for (const QString &id : ids)
            if (!m_index.hasAnchor(id))
                missing << id;
        QVERIFY2(missing.isEmpty(), qPrintable(QStringLiteral("not in the manual: ") + missing.join(u' ')));
    }

    void editorDocksHaveIds()
    {
        const QString src = readText(QStringLiteral(OBC_SOURCE_DIR "/src/app/MainWindow.cpp"));
        QVERIFY(!src.isEmpty());
        static const QRegularExpression make(QStringLiteral("makeDock\\(QStringLiteral\\(\"([A-Za-z]+)\"\\)"));
        int n = 0;
        for (auto it = make.globalMatch(src); it.hasNext(); ++n) {
            const QString id = it.next().captured(1);
            QVERIFY2(!help::editorDockAnchor(id).isEmpty(), qPrintable(QStringLiteral("dock without an anchor: ") + id));
        }
        QVERIFY(n >= 14);
    }

    void sourcesUseHelpIds()
    {
        static const QRegularExpression literal(
            QStringLiteral("\\b(setHelpId|addHelpActions|installF1|help::open)\\s*\\([^;]*\"[a-z0-9-]+\""));
        QStringList bad;
        QDirIterator it(QStringLiteral(OBC_SOURCE_DIR "/src"), {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files,
                        QDirIterator::Subdirectories);
        int uses = 0;
        while (it.hasNext()) {
            const QString file = it.next();
            int lineNo = 0;
            for (const QString &line : readText(file).split(u'\n')) {
                ++lineNo;
                const QString t = line.trimmed();
                if (t.startsWith(QLatin1String("//")))
                    continue;
                if (t.contains(QLatin1String("setHelpId(")) || t.contains(QLatin1String("addHelpActions(")))
                    ++uses;
                if (literal.match(t).hasMatch())
                    bad << QStringLiteral("%1:%2").arg(QDir(QStringLiteral(OBC_SOURCE_DIR)).relativeFilePath(file)).arg(lineNo);
            }
        }
        QVERIFY2(bad.isEmpty(), qPrintable(QStringLiteral("literal help ids (use HelpIds.h): ") + bad.join(u' ')));
        QVERIFY(uses > 15);
    }

    void webPagesResolve()
    {
        const QString js = readText(QStringLiteral(OBC_SOURCE_DIR "/src/db/web/app.js"));
        const qsizetype start = js.indexOf(QLatin1String("const HELP = {"));
        QVERIFY(start >= 0);
        const QString table = js.mid(start, js.indexOf(u'}', start) - start);
        static const QRegularExpression entry(QStringLiteral("([a-z]+):\\s*'([a-z0-9-]+)'"));
        int n = 0;
        for (auto it = entry.globalMatch(table); it.hasNext(); ++n) {
            const auto m = it.next();
            QVERIFY2(m_index.hasAnchor(m.captured(2)), qPrintable(m.captured(2)));
            // Every page of the web interface's sidebar has its entry.
            QVERIFY2(js.contains(QStringLiteral("['%1', ").arg(m.captured(1))), qPrintable(m.captured(1)));
        }
        QCOMPARE(n, 13);
        QVERIFY(m_index.hasAnchor(QStringLiteral("database-web")));
    }

    void linksAndImages()
    {
        const QString dir = QStringLiteral(OBC_MANUAL_BUILD_DIR);
        static const QRegularExpression href(QStringLiteral("href=\"([^\"]+)\""));
        static const QRegularExpression src(QStringLiteral("<img[^>]*\\ssrc=\"([^\"]+)\""));
        QStringList pages = m_index.chapters();
        pages << QStringLiteral("index.html");
        QStringList bad;
        int images = 0;
        for (const QString &page : std::as_const(pages)) {
            const QString html = readText(dir + u'/' + page);
            for (auto it = href.globalMatch(html); it.hasNext();) {
                const QString target = it.next().captured(1);
                if (target.contains(QLatin1String("://")) || target.startsWith(QLatin1String("mailto:")))
                    continue;
                const QString file = target.section(u'#', 0, 0).isEmpty() ? page : target.section(u'#', 0, 0);
                const QString id = target.section(u'#', 1);
                if (!QFile::exists(dir + u'/' + file))
                    bad << page + QStringLiteral(" → ") + target;
                else if (!id.isEmpty() && m_index.fileOf(id) != file)
                    bad << page + QStringLiteral(" → ") + target;
            }
            for (auto it = src.globalMatch(html); it.hasNext(); ++images) {
                const QString img = it.next().captured(1);
                if (!QFile::exists(dir + u'/' + img))
                    bad << page + QStringLiteral(" → ") + img;
            }
        }
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(QStringLiteral(", "))));
        QVERIFY(images > 0);
    }

    void viewerOpensAnchors()
    {
        help::HelpViewer v;
        QVERIFY(v.load(QStringLiteral(OBC_MANUAL_BUILD_DIR)));
        QVERIFY(v.contentsTree()->topLevelItemCount() >= m_index.chapters().size());
        for (const QString &id : help::allIds()) {
            QVERIFY2(v.showAnchor(id), qPrintable(id));
            const QUrl src = v.browser()->source();
            QCOMPARE(src.fileName(), m_index.fileOf(id));
            if (id != QLatin1String(help::id::Contents))
                QVERIFY2(documentAnchors(v.browser()->document()).contains(id), qPrintable(id + QStringLiteral(" is not an anchor of the page")));
        }
        QVERIFY(!v.showAnchor(QStringLiteral("no-such-anchor")));
        QCOMPARE(v.browser()->source().fileName(), QStringLiteral("index.html"));
        QVERIFY(v.search(QStringLiteral("AppImage")) > 0);
        QVERIFY(v.search(QStringLiteral("Scene Tree")) > 0);
        QCOMPARE(v.search(QStringLiteral("zzqqxxnothing")), 0);
        // Back and forward.
        v.showAnchor(QString::fromLatin1(help::id::Installation));
        v.showAnchor(QString::fromLatin1(help::id::Editor));
        QVERIFY(v.browser()->isBackwardAvailable());
        v.browser()->backward();
        QCOMPARE(v.browser()->source().fileName(), m_index.fileOf(QString::fromLatin1(help::id::Installation)));
    }

    void f1OpensFocusedPanel()
    {
        QWidget window;
        help::setHelpId(&window, QString::fromLatin1(help::id::Editor));
        auto *panel = new QWidget(&window);
        help::setHelpId(panel, help::editorDockAnchor(QStringLiteral("AssetView")));
        auto *field = new QLineEdit(panel);
        auto *plain = new QLineEdit(&window);
        plain->move(0, 40);
        help::installF1(QString::fromLatin1(help::id::Contents));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        field->setFocus();
        QCOMPARE(help::currentHelpId(QString()), help::editorDockAnchor(QStringLiteral("AssetView")));
        QTest::keyClick(field, Qt::Key_F1);
        QVERIFY(help::viewer());
        QTRY_VERIFY(help::viewer()->isVisible());
        QCOMPARE(help::viewer()->browser()->source().fragment(), help::editorDockAnchor(QStringLiteral("AssetView")));
        // A widget without its own id: the window's.
        window.activateWindow();
        plain->setFocus();
        QCOMPARE(help::helpIdAt(plain), QString::fromLatin1(help::id::Editor));
        help::viewer()->close();
    }

    void pluginAnchorsResolve()
    {
        QCOMPARE(help::pluginAnchor(QStringLiteral("BUILT_IN*GEOM*Noggi")), QStringLiteral("plugin-noggi"));
        QCOMPARE(help::pluginAnchor(QStringLiteral("Fade_Rectangle")), QStringLiteral("plugin-fade-rectangle"));
        QDir dir(QStringLiteral(OBC_PLUGIN_BUILD_DIR));
        const QStringList bundles = dir.entryList({QStringLiteral("*.obcplugin")}, QDir::Dirs);
        if (bundles.isEmpty())
            QSKIP("no plugin bundles in this build");
        QStringList missing;
        int n = 0;
        for (const QString &b : bundles) {
            const QJsonObject m = QJsonDocument::fromJson(readText(dir.filePath(b + QStringLiteral("/manifest.json"))).toUtf8()).object();
            for (const QJsonValue &c : m.value(QLatin1String("classes")).toArray()) {
                ++n;
                const QString id = help::pluginAnchor(c.toObject().value(QLatin1String("name")).toString());
                if (!m_index.hasAnchor(id))
                    missing << id;
            }
        }
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join(QStringLiteral(", "))));
        QVERIFY(n >= 250);
        // A plugin the manual does not describe: the plugin editors' section.
        help::HelpViewer v;
        QVERIFY(v.load(QStringLiteral(OBC_MANUAL_BUILD_DIR)));
        QVERIFY(v.showAnchor(help::pluginAnchor(QStringLiteral("BUILT_IN*FUNCTION*NoSuchThirdPartyPlugin"))));
        QCOMPARE(v.browser()->source().fragment(), QString::fromLatin1(help::id::EditorPluginsEditors));
    }

    // The generated plugin reference (tools/manual/plugin-reference.py): every parameter row
    // has a meaning (docs/manual/plugin-descriptions.txt or the generator's common meanings).
    void pluginReferenceMeaningsFilled()
    {
        const QString text = readText(QStringLiteral(OBC_SOURCE_DIR "/docs/manual/plugin-reference.md"));
        const qsizetype begin = text.indexOf(QLatin1String("<!-- BEGIN GENERATED"));
        const qsizetype end = text.indexOf(QLatin1String("<!-- END GENERATED"));
        QVERIFY(begin >= 0 && end > begin);
        static const QRegularExpression cellSplit(QStringLiteral("(?<!\\\\)\\|"));
        QString plugin;
        QStringList empty;
        int rows = 0;
        for (const QString &line : text.mid(begin, end - begin).split(u'\n')) {
            if (line.startsWith(QLatin1String("#### ")))
                plugin = line.mid(5).section(QLatin1String(" {#"), 0, 0);
            if (!line.startsWith(QLatin1String("| ")) || line.startsWith(QLatin1String("| Parameter |")))
                continue;
            const QStringList cells = line.split(cellSplit);
            QCOMPARE(cells.size(), 7); // "", 5 cells, ""
            ++rows;
            if (cells.at(5).trimmed().isEmpty())
                empty << plugin + QStringLiteral(": ") + cells.at(1).trimmed();
        }
        QVERIFY(rows > 1000);
        QVERIFY2(empty.isEmpty(), qPrintable(QStringLiteral("%1 rows without a meaning: ").arg(empty.size())
                                             + empty.mid(0, 20).join(QStringLiteral("; "))));
    }

private:
    manual::ManualIndex m_index;
};

QTEST_MAIN(TestManual)
#include "tst_manual.moc"
