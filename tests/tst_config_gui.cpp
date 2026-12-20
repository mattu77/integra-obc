// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) INTEGRA Mateusz Ryczko
//
// The editor's Configuration pages and other GUI pieces against a scripted renderer
// (FakeEngine; nothing outside the published tree):
//   clipPlayersApplyShown   Video Input: Clip players — Apply shows the renderer's answer
//   liveInputsApplyShown    Video Input: Live Input — Apply shows the answer; the options
//                           dialog has the LOOP key
//   outputFormatsResetOne   Output Formats — a field's reset button resets that field only
//   videoOutputRemoveText   Video Output — Remove asks about a stream or a display output
//   compileMessage          the Script Editor's compile status: a syntax error, not the
//                           compiler's "internal compiler error", with its line and column
//   fontFacesDraggable      Font Management ▸ Browse Fonts: a face drags like an Asset View item
#include "FakeEngine.h"
#include "assets/ServerTreeModel.h"
#include "engine/EngineLink.h"
#include "gh/GhRecords.h"
#include "gh/GhUuid.h"
#include "m6/ClipPlayersPage.h"
#include "m6/FontManagementDock.h"
#include "m6/LiveInputsPage.h"
#include "m6/OutputFormatsPage.h"
#include "m6/VideoOutputPage.h"
#include "model/ScriptSession.h"

#include <QApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>

#include <memory>

using namespace obc;
using obc::script::CompileStatus;
using obc::script::parseCompileStatus;

namespace {

// A FakeEngine answering the handshake as an OBC Renderer with `tokens`; unknown commands
// get an empty (OK) reply.
struct Renderer {
    FakeEngine fake;
    EngineLink link;

    bool start(const QString &tokens)
    {
        fake.setAnswerUnknownWithEmpty(true);
        fake.setReply(QStringLiteral("MAIN*OBC_CAPABILITIES GET"), QStringLiteral("product=OBC_Renderer config=obc ") + tokens);
        fake.setReply(QStringLiteral("MAIN VERSION"), QStringLiteral("Version: OBC test"));
        if (!fake.listen())
            return false;
        QSignalSpy spy(&link, &EngineLink::connected);
        link.connectToEngine(QStringLiteral("127.0.0.1"), fake.port());
        if (!spy.wait(3000))
            return false;
        QSignalSpy done(&link, &EngineLink::handshakeFinished);
        link.startHandshake();
        return done.wait(3000) && link.capabilities().hasToken(tokens.section(u' ', 0, 0));
    }
    bool sent(const QString &normalized) const { return fake.receivedNormalized().contains(normalized); }
};

} // namespace

class TstConfigGui : public QObject
{
    Q_OBJECT
private slots:
    void clipPlayersApplyShown()
    {
        Renderer r;
        r.fake.setReply(QStringLiteral("CONFIGURATION*OBC_CLIPIN*ROOT GET"), QStringLiteral("/srv/clips"));
        r.fake.setReply(QStringLiteral("CONFIGURATION*OBC_CLIPIN*CHANNELS GET"), QStringLiteral("8"));
        r.fake.setReply(QStringLiteral("CONFIGURATION*OBC_CLIPIN*BUFFER GET"), QStringLiteral("10"));
        r.fake.setReply(QStringLiteral("CONFIGURATION*OBC_CLIPIN*LOAD_ON_SCENE_LOAD GET"), QStringLiteral("0"));
        QVERIFY(r.start(QStringLiteral("clip-channels")));
        ClipPlayersPage page(&r.link);
        QVERIFY(page.obcPlayers());
        QVERIFY(page.resultLabel());
        QTRY_COMPARE(page.rootEdit()->text(), QStringLiteral("/srv/clips"));
        QTRY_COMPARE(page.channelsSpin()->value(), 8);
        QTRY_VERIFY(r.sent(QStringLiteral("N CONFIGURATION*OBC_CLIPIN*LOAD_ON_SCENE_LOAD GET")));
        QTest::qWait(50);
        QSignalSpy applied(&page, &ClipPlayersPage::applied);
        page.apply();
        QTRY_COMPARE(applied.count(), 1);
        QCOMPARE(page.resultLabel()->text(), QStringLiteral("Nothing changed"));
        page.rootEdit()->setText(QStringLiteral("/mnt/clips"));
        page.apply();
        QTRY_COMPARE(applied.count(), 2);
        QVERIFY(applied.last().value(0).toBool());
        QCOMPARE(page.resultLabel()->text(), QStringLiteral("Applied"));
        QVERIFY(r.sent(QStringLiteral("N CONFIGURATION*OBC_CLIPIN*ROOT SET /mnt/clips")));
        // A refusal is shown with the reason.
        emit page.applied(false, QStringLiteral("ROOT: no such folder"));
        QCOMPARE(page.resultLabel()->text(), QStringLiteral("Not applied: ROOT: no such folder"));
    }

    void liveInputsApplyShown()
    {
        Renderer r;
        QVERIFY(r.start(QStringLiteral("live-inputs")));
        LiveInputsPage page(&r.link);
        QVERIFY(page.obcSources());
        QVERIFY(page.resultLabel());
        QTRY_VERIFY(page.sourceEdit(2));
        QSignalSpy applied(&page, &LiveInputsPage::applied);
        page.apply();
        QTRY_COMPARE(applied.count(), 1);
        QCOMPARE(page.resultLabel()->text(), QStringLiteral("Nothing changed"));
        page.sourceEdit(2)->setText(QStringLiteral("srt://127.0.0.1:39439?mode=caller"));
        page.apply();
        QTRY_COMPARE(applied.count(), 2);
        QCOMPARE(page.resultLabel()->text(), QStringLiteral("Live2: applied"));
        emit page.applied(3, false, QStringLiteral("unsupported scheme"));
        QCOMPARE(page.resultLabel()->text(), QStringLiteral("Live3: not applied: unsupported scheme"));

        // Options…: one field per key of the channel, LOOP among them.
        auto *opts = qobject_cast<QToolButton *>(page.table()->cellWidget(1, 3));
        QVERIFY(opts);
        opts->click();
        QDialog *dlg = nullptr;
        QTRY_VERIFY((dlg = page.findChild<QDialog *>()));
        QCOMPARE(dlg->findChildren<QLineEdit *>().size(), 9);
        QTRY_VERIFY(r.sent(QStringLiteral("N CONFIGURATION*OBC_LIVEIN*2*LOOP GET")));
        dlg->reject();
    }

    void outputFormatsResetOne()
    {
        Renderer r;
        r.fake.setReply(QStringLiteral("CONFIGURATION*VIDEO*SUPPORTED_FORMATS GET"), QStringLiteral("FULLSCREEN USER_DEFINED"));
        r.fake.setReply(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"), QStringLiteral("USER_DEFINED"));
        r.fake.setReply(QStringLiteral("CONFIGURATION*VIDEO*USER_DEFINED GET"), QStringLiteral("1000 500 50.0000 0 0"));
        r.fake.setReply(QStringLiteral("CONFIGURATION*VIDEO*ASPECT GET"), QStringLiteral("2.0000"));
        QVERIFY(r.start(QStringLiteral("output-format")));
        OutputFormatsPage page(&r.link);
        QVERIFY(page.writable());
        auto *width = page.findChild<QSpinBox *>(QStringLiteral("udWidth"));
        auto *height = page.findChild<QSpinBox *>(QStringLiteral("udHeight"));
        auto *freq = page.findChild<QDoubleSpinBox *>(QStringLiteral("udFrequency"));
        auto *widthReset = page.findChild<QToolButton *>(QStringLiteral("udWidthReset"));
        auto *freqReset = page.findChild<QToolButton *>(QStringLiteral("udFrequencyReset"));
        QVERIFY(width && height && freq && widthReset && freqReset);
        QTRY_COMPARE(width->value(), 1000);
        QCOMPARE(height->value(), 500);
        width->setValue(1200);
        height->setValue(600);
        freq->setValue(25.0);
        widthReset->click();
        QCOMPARE(width->value(), 1000); // reset
        QCOMPARE(height->value(), 600); // kept
        QCOMPARE(freq->value(), 25.0);  // kept
        freqReset->click();
        QCOMPARE(freq->value(), 50.0);
        QCOMPARE(height->value(), 600);
        for (const QString &c : r.fake.receivedNormalized())
            QVERIFY2(!c.contains(QLatin1String(" SET ")), qPrintable(c)); // a reset sends nothing
    }

    void videoOutputRemoveText()
    {
        Renderer r;
        r.fake.setReply(QStringLiteral("MAIN*OBC_OUTPUTS LIST"),
                        QStringLiteral("{fill srt 1 IDLE \"srt://0.0.0.0:9710?mode=listener\"} {wall display 1 IDLE \"DP-1\"}"));
        QVERIFY(r.start(QStringLiteral("video-output")));
        VideoOutputPage page(&r.link);
        QTRY_COMPARE(page.streams(), (QStringList{QStringLiteral("fill"), QStringLiteral("wall")}));
        page.select(QStringLiteral("fill"));
        QTRY_COMPARE(page.selected(), QStringLiteral("fill"));
        QCOMPARE(page.removeQuestion(), QStringLiteral("Remove the stream fill?"));
        page.select(QStringLiteral("wall"));
        QTRY_COMPARE(page.selected(), QStringLiteral("wall"));
        QVERIFY(page.removeQuestion().isEmpty()); // a display is removed without asking
    }

    void compileMessage()
    {
        // `dim x = 1 +` then `end sub`: the compiler's reply keeps its text; the editor shows a
        // syntax error at the reported line and column.
        const CompileStatus s = parseCompileStatus(QStringLiteral("2 0 {Error: internal compiler error (3/1)}"));
        QVERIFY(s.valid && !s.ok);
        QCOMPARE(s.line, 3);
        QCOMPARE(s.column, 1);
        QVERIFY(!s.message.contains(QLatin1String("internal")));
        QCOMPARE(s.message, QStringLiteral("Error: syntax error: incomplete expression or misplaced statement (3/1)"));
        // Other messages are unchanged.
        QCOMPARE(parseCompileStatus(QStringLiteral("2 12 {Error: operator expected (3/13)}")).message,
                 QStringLiteral("Error: operator expected (3/13)"));
    }

    void fontFacesDraggable()
    {
        Renderer r;
        const gh::GhUuid face = gh::GhUuid::createRandom();
        r.fake.setReply(QStringLiteral("FONT_LIBRARY*FONT_FACE SEARCH \"\" \"\""),
                        face.toEngineString() + QStringLiteral("\tDejaVu Sans\tBold\t<file>\tDejaVuSans-Bold.ttf\thash"));
        QVERIFY(r.start(QStringLiteral("console")));
        FontManagementDock dock(&r.link);
        auto *tabs = dock.findChild<QTabWidget *>(QStringLiteral("fontTabs"));
        auto *list = dock.findChild<QTreeWidget *>(QStringLiteral("fontLibraryList"));
        QVERIFY(tabs && list);
        dock.show();
        tabs->setCurrentIndex(1);
        QTRY_COMPARE(list->topLevelItemCount(), 1);
        QVERIFY(list->dragEnabled());
        const QModelIndex i = list->model()->index(0, 0);
        QVERIFY(list->model()->flags(i) & Qt::ItemIsDragEnabled);
        std::unique_ptr<QMimeData> md(list->model()->mimeData({i}));
        QVERIFY(md);
        const QList<DraggedAsset> items = decodeDraggedAssets(md->data(QString::fromLatin1(kAssetMimeType)));
        QCOMPARE(items.size(), 1);
        QCOMPARE(items[0].id, face);
        QCOMPARE(items[0].type, gh::ObjectType::FontFace);
        QCOMPARE(items[0].name, QStringLiteral("DejaVu Sans Bold"));
    }
};

QTEST_MAIN(TstConfigGui)
#include "tst_config_gui.moc"
