// OBC Control's window with fake engines (specs/control/README.md CT§3, §6): the
// tile clicks (Execute, Ctrl+click Preview, the Continue / Out buttons, right-click
// Continue), the keyboard (Enter, Space, Shift+Esc, F9, an action's own shortcut,
// Delete only in Builder mode), the Action editor writing into the project and the
// project round trip through the window. Settings in a private XDG_CONFIG_HOME.
// Groups: Add (menu), reorder (drag in the list, up / down), remove, Add existing
// (move and copy), a tile dragged onto a group tile, execution order and delays.
// The free grid (notes C1.2): blocks moved to any cell and resized by mouse, the
// drop refused on overlap, a group drawing its children at their cells, children
// dragged out of a group and into another, "Move out of group", a child executed
// alone vs the whole group, keyboard selection in reading order, the layout saved.
// Notes C1.3: a group resized below its children (1 × 1 by the handle; children kept,
// hidden, still executed with the group), blocks following the mouse in pixels and
// gliding to the nearest cell on release, a refused drop gliding back.
// Notes C1.4: On Air = execution only (the editing menu items, menu entries, shortcuts,
// double-click, drag, resize and the editor's writes are refused; the Action editor
// is hidden and shown again as it was; the On Air button is red) and a group member
// clicked or keyed On Air runs its whole group (off air: the member alone).
// The Director editor: the scene from a Scene Loader, the directors and stops
// read from the Preview engine. C2: every type in the New action menus; the
// container editor (a typed path, Pick… filled from a fake tree read through the
// Preview engine, the type's value rows, the image field with the database button);
// Camera; the Template editor (Read fields → the generated form per field type,
// values and a renamed label written into the project, Pick… of the ControlObject,
// Execute sending the values); Update in the menus. Notes C2.1: template fields on
// the tile (the editor's Tile boxes, editable On Air while dragging stays blocked,
// Enter = Update while on air), no Continue / Out on tiles, keys or the block menu,
// the Director's op icon, the large title and the stripe gap, Scene Out / Cleanup in
// the menus, live edits to the Preview engine with Reset, Clean Up All Channels. Notes
// C3a: the REST API settings, its status-bar indicator (running, port taken, off) and a
// fields PUT reaching the project, the tile and the log. Notes C3b: linked copies (Duplicate
// as linked, editor and tile edits reaching every copy on other tabs and in groups, the
// editor's link row and Unlink, deletes leaving one copy unlinked). Notes C4: the Remote
// Access dialog's web panel settings (password hash, mismatch), the web panel's address in
// the status bar, Open Web Panel in Browser, a panel click running a whole group, a field
// value from the panel in the window, the window's reload and mode reaching the panel. The database indicator (offline: no server is
// contacted — the picker itself is tested against an OBC Database elsewhere).
// Notes C5: OBC Editor lists OBC Control projects with the OBC Control icon (badge CT, type
// "OBC Control Project"); the handoff protocol (one JSON line, no password, the instance
// server's "open" / "state", one listener per user and settings) and "No" doing nothing.
#include "AboutDialog.h"
#include "ControlHandoff.h"
#include "assets/AssetItemsModel.h"
#include "ActionCanvas.h"
#include "ActionForm.h"
#include "ControlLayout.h"
#include "ActionCommands.h"
#include "ContainerPick.h"
#include "ControlWindow.h"
#include "FakeEngine.h"
#include "LivePreview.h"
#include "Playlist.h"
#include "PlaylistView.h"
#include "TlTemplate.h"
#include "RestDialog.h"
#include "WebPanel.h"
#include "TileFields.h"
#include "ScenePathEdit.h"
#include "TemplateFieldsForm.h"
#include "Theme.h"
#include "DatabaseSession.h"
#include "dialogs/AssetServerDialogs.h"
#include "help/HelpMenu.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QKeySequenceEdit>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QComboBox>
#include <QDockWidget>
#include <QInputDialog>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QHeaderView>
#include <QTreeWidget>
#include <QMenuBar>
#include <QTimer>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QJsonObject>
#include <QPainter>
#include <QStyleOptionViewItem>
#include <QToolButton>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTest>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTcpServer>

using namespace obc::control;

namespace obc::control {
char *toString(const GridRect &r)
{
    return QTest::toString(QStringLiteral("{%1, %2, %3 x %4}").arg(r.col).arg(r.row).arg(r.cols).arg(r.rows));
}
} // namespace obc::control

class TstControlGui : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    FakeEngine *m_pgm = nullptr;
    FakeEngine *m_pvw = nullptr;
    ControlWindow *m_window = nullptr;
    QString m_take, m_dir1, m_group;

    ActionCanvas *canvas() const
    {
        for (ActionCanvas *c : m_window->findChildren<ActionCanvas *>())
            if (c->isVisible())
                return c;
        return nullptr;
    }
    QRect tile(const QString &id) const { return canvas()->tileRect(id); }
    QRect head(const QString &id) const { return canvas()->headRect(id); }
    QPoint cellCenter(int col, int row) const { return canvas()->cellRect(QPoint(col, row)).center(); }
    // A mouse drag on the canvas: press, moves (with the button held), release.
    void drag(const QPoint &from, const QPoint &to, bool release = true)
    {
        QWidget *vp = canvas()->viewport();
        QTest::mousePress(vp, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 4; ++i) {
            const QPoint p = from + (to - from) * i / 4;
            QMouseEvent me(QEvent::MouseMove, p, vp->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(vp, &me);
        }
        if (release)
            QTest::mouseRelease(vp, Qt::LeftButton, {}, to);
    }
    QAction *menuAction(const QString &text) const
    {
        for (QAction *a : m_window->findChildren<QAction *>())
            if (a->text() == text)
                return a;
        return nullptr;
    }
    GridRect cells(const QString &id) const { return m_window->project().find(id)->layout; }
    bool waitFor(FakeEngine *e, int n) { return QTest::qWaitFor([e, n] { return e->received().size() >= n; }, 5000); }

private slots:
    void initTestCase()
    {
        Q_INIT_RESOURCE(control);
        QVERIFY(m_dir.isValid());
        qputenv("XDG_CONFIG_HOME", m_dir.filePath(QStringLiteral("config")).toUtf8());
        qunsetenv("OBC_GH_PASSWORD"); // no database login from the test's environment
        m_pgm = new FakeEngine(this);
        m_pvw = new FakeEngine(this);
        QVERIFY(m_pgm->listen());
        QVERIFY(m_pvw->listen());
        m_pgm->setAnswerUnknownWithEmpty(true);
        m_pvw->setAnswerUnknownWithEmpty(true);
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("p"), QStringLiteral("PGM engine"), QStringLiteral("127.0.0.1"), m_pgm->port(), true}
                  << EngineDef{QStringLiteral("v"), QStringLiteral("PVW engine"), QStringLiteral("127.0.0.1"), m_pvw->port(), true};
        s.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {QStringLiteral("p")}}
                   << ChannelDef{QStringLiteral("Preview"), ChannelRole::Preview, {QStringLiteral("v")}};
        s.save(*openSettings());

        Project p = Project::createDefault();
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Lower third"));
        take.setStr("scene", QStringLiteral("show/lower"));
        take.shortcut = QStringLiteral("Ctrl+1");
        Action dir = Action::create(ActionType::Director, QStringLiteral("Logo in"));
        dir.setStr("director", QStringLiteral("Logo"));
        Action group = Action::create(ActionType::Group, QStringLiteral("Open"));
        Action cmd = Action::create(ActionType::Command);
        cmd.setStr("commands", QStringLiteral("MAIN VERSION"));
        group.children << cmd;
        p.tabs[0].actions << take << dir << group;
        m_take = take.id;
        m_dir1 = dir.id;
        m_group = group.id;
        QVERIFY(p.save(m_dir.filePath(QStringLiteral("show.obcctl"))));

        m_window = new ControlWindow;
        m_window->resize(1100, 700);
        QVERIFY(m_window->openProject(m_dir.filePath(QStringLiteral("show.obcctl"))));
        m_window->setOnAir(false);
        m_window->setLiveEdits(false); // the live-edit test turns it on (notes C2.1)
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));
        m_window->activateWindow();
        QVERIFY(QTest::qWaitFor([this] {
            for (EngineConnection *c : m_window->pool()->connections())
                if (c->state() != EngineConnection::State::Connected)
                    return false;
            return true;
        }, 5000));
        QVERIFY(canvas());
        QCOMPARE(canvas()->count(), 3);
    }

    void cleanupTestCase()
    {
        if (const QByteArray shot = qgetenv("OBC_TEST_SCREENSHOT"); !shot.isEmpty()) {
            m_window->selectAction(m_group);
            QTest::qWait(100);
            m_window->grab().save(QString::fromLocal8Bit(shot));
        }
        m_window->setOnAir(false);
        // No "save changes?" question at the end.
        m_window->openProject(m_dir.filePath(QStringLiteral("show.obcctl")));
        // Settings → Reopen Last Project at Start: on by default, stored.
        auto *reopen = m_window->findChild<QAction *>(QStringLiteral("reopenLastAction"));
        QVERIFY(reopen && reopen->isCheckable());
        QCOMPARE(reopen->isChecked(), ControlWindow::reopenLastProject());
        reopen->setChecked(false);
        QVERIFY(!ControlWindow::reopenLastProject());
        reopen->setChecked(true);
        QVERIFY(ControlWindow::reopenLastProject());
        // File → Open Recent: the opened files, the latest first; a missing file is dropped.
        {
            const QString a = m_dir.filePath(QStringLiteral("recent_a.obcctl")), b = m_dir.filePath(QStringLiteral("recent_b.obcctl"));
            QVERIFY(Project::createDefault().save(a));
            QVERIFY(Project::createDefault().save(b));
            QVERIFY(m_window->openProject(a));
            QVERIFY(m_window->openProject(b));
            QVERIFY(m_window->openProject(a));
            const auto recent = ControlWindow::recentProjects();
            QVERIFY(recent.size() >= 2);
            QCOMPARE(recent[0].value(QStringLiteral("path")).toString(), QFileInfo(a).absoluteFilePath());
            QCOMPARE(recent[1].value(QStringLiteral("path")).toString(), QFileInfo(b).absoluteFilePath());
            auto *menu = m_window->findChild<QMenu *>(QStringLiteral("recentMenu"));
            QVERIFY(menu && menu->isEnabled());
            QVERIFY(menu->actions().value(0)->text().contains(QStringLiteral("recent_a")));
            m_window->openRecent(recent[1]);
            QCOMPARE(m_window->projectPath(), QFileInfo(b).absoluteFilePath());
            QVERIFY(QFile::remove(a));
            int warned = 0;
            QTimer::singleShot(200, [&warned] {
                for (QWidget *w : QApplication::topLevelWidgets())
                    if (auto *box = qobject_cast<QMessageBox *>(w)) {
                        ++warned;
                        box->accept();
                    }
            });
            m_window->openRecent(ControlWindow::recentProjects()[1]); // a, now missing
            QCOMPARE(warned, 1);
            for (const QJsonObject &o : ControlWindow::recentProjects())
                QVERIFY(o.value(QStringLiteral("path")).toString() != QFileInfo(a).absoluteFilePath());
            m_window->openProject(m_dir.filePath(QStringLiteral("show.obcctl")));
        }
        // Closed with the server running (REST and the web panel): no crash on the way out.
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        RestSettings rs;
        rs.enabled = true;
        rs.port = probe.serverPort();
        probe.close();
        m_window->applyRestSettings(rs);
        QVERIFY(m_window->restServer()->isRunning());
        delete m_window;
    }

    void init()
    {
        m_pgm->clearReceived();
        m_pvw->clearReceived();
    }

    void clicks()
    {
        const QRect r = tile(m_take);
        QVERIFY(r.isValid());
        // The play area = Execute.
        QTest::mouseClick(canvas()->viewport(), Qt::LeftButton, {}, r.center());
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"),
                                                           QStringLiteral("N RENDERER*MAIN_LAYER*STAGE START")}));
        QTRY_COMPARE(m_window->executor()->state(m_take).kind, StateKind::OnAir);
        // The name strip only selects.
        m_pgm->clearReceived();
        QTest::mouseClick(canvas()->viewport(), Qt::LeftButton, {}, QPoint(r.center().x(), r.top() + 8));
        QTest::qWait(200);
        QVERIFY(m_pgm->received().isEmpty());
        QCOMPARE(m_window->selectedId(), m_take);
        // Notes C2.1: no Continue / Out buttons on the tile (a click there executes);
        // Continue and Out are in the Actions menu, for the selected action.
        QTest::mouseClick(canvas()->viewport(), Qt::LeftButton, {}, QPoint(r.right() - 20, r.bottom() - 15));
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized().first(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"));
        QTest::qWait(100);
        m_pgm->clearReceived();
        m_window->findChild<QAction *>(QStringLiteral("verb:Continue"))->trigger();
        QVERIFY(waitFor(m_pgm, 1));
        QCOMPARE(m_pgm->receivedNormalized().last(), QStringLiteral("N RENDERER*MAIN_LAYER*STAGE CONTINUE"));
        QVERIFY(m_window->findChild<QAction *>(QStringLiteral("verb:Continue"))->shortcut().isEmpty());
        QVERIFY(!m_window->findChild<QAction *>(QStringLiteral("verb:Out"))->text().contains(u'\t'));
        m_window->findChild<QAction *>(QStringLiteral("verb:Out"))->trigger();
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized().last(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT \"NULL\""));
        QTRY_COMPARE(m_window->executor()->state(m_take).kind, StateKind::Idle);
        // Ctrl+click = Preview on the Preview channel's engine only.
        m_pgm->clearReceived();
        QTest::mouseClick(canvas()->viewport(), Qt::LeftButton, Qt::ControlModifier, r.center());
        QVERIFY(waitFor(m_pvw, 2));
        QCOMPARE(m_pvw->receivedNormalized().first(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"));
        QVERIFY(m_pgm->received().isEmpty());
    }

    void keyboard()
    {
        m_window->selectAction(m_dir1);
        canvas()->setFocus();
        QTest::keyClick(canvas(), Qt::Key_Return);
        QVERIFY(waitFor(m_pgm, 1));
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Logo START")});
        // Notes C2.1: Space is no Continue any more.
        QTest::keyClick(canvas(), Qt::Key_Space);
        QTest::qWait(200);
        QCOMPARE(m_pgm->received().size(), 1);
        QTest::keyClick(canvas(), Qt::Key_F9);
        QVERIFY(waitFor(m_pvw, 1));
        QCOMPARE(m_pvw->receivedNormalized(), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Logo START")});
        // Shift+Esc is no Out any more.
        m_window->selectAction(m_take);
        QTest::keyClick(canvas(), Qt::Key_Escape, Qt::ShiftModifier);
        QTest::qWait(200);
        QCOMPARE(m_pgm->received().size(), 1);
        // The action's own shortcut, with another action selected and the focus elsewhere.
        m_window->selectAction(m_group);
        m_pgm->clearReceived();
        QTest::keyClick(m_window, Qt::Key_1, Qt::ControlModifier);
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized().first(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"));
    }

    void groupAndRightClick()
    {
        const QRect g = head(m_group);
        QTest::mouseClick(canvas()->viewport(), Qt::LeftButton, {}, g.center());
        QVERIFY(waitFor(m_pgm, 1));
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N MAIN VERSION")});
        // Notes C2.1: a right-click on the play area opens the block menu (Builder), no
        // Continue; the menu has neither Continue nor Out.
        m_pgm->clearReceived();
        const QRect d = tile(m_dir1);
        QStringList items;
        QTimer::singleShot(100, this, [&items] {
            if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (QAction *a : m->actions())
                    if (!a->isSeparator())
                        items << a->text();
                m->close();
            }
        });
        QContextMenuEvent e(QContextMenuEvent::Mouse, d.center(), canvas()->viewport()->mapToGlobal(d.center()));
        QApplication::sendEvent(canvas()->viewport(), &e);
        QTest::qWait(200);
        QVERIFY(m_pgm->received().isEmpty());
        QVERIFY2(items.contains(QStringLiteral("Execute")), qPrintable(items.join(u',')));
        QVERIFY(!items.contains(QStringLiteral("Continue")) && !items.contains(QStringLiteral("Out")));
    }

    void editorWritesProject()
    {
        m_window->selectAction(m_dir1);
        auto *form = m_window->form();
        QVERIFY(form);
        QCOMPARE(form->action().id, m_dir1);
        QLineEdit *name = form->findChild<QLineEdit *>();
        QVERIFY(name);
        name->selectAll();
        QTest::keyClicks(name, QStringLiteral("Logo out"));
        QCOMPARE(m_window->project().find(m_dir1)->name, QStringLiteral("Logo out"));
        QVERIFY(m_window->isWindowModified());
    }

    void onAirMode()
    {
        m_window->setOnAir(true);
        m_window->selectAction(m_dir1);
        canvas()->setFocus();
        QTest::keyClick(canvas(), Qt::Key_Delete);
        QCOMPARE(canvas()->count(), 3);
        QVERIFY(!canvas()->isEditable());
        // Tiles still run.
        QTest::keyClick(canvas(), Qt::Key_Return);
        QVERIFY(waitFor(m_pgm, 1));
        m_window->setOnAir(false);
        QVERIFY(canvas()->isEditable());
        QTest::keyClick(canvas(), Qt::Key_Delete);
        QCOMPARE(canvas()->count(), 2);
        QVERIFY(!m_window->project().find(m_dir1));
    }

    // CT§2 Action Group: building a group in the editor and on the canvas.
    void groupEditing()
    {
        Project p = Project::createDefault();
        Action g = Action::create(ActionType::Group, QStringLiteral("Open"));
        Action a = Action::create(ActionType::Command, QStringLiteral("A"));
        a.setStr("commands", QStringLiteral("A"));
        g.children << a;
        Action b = Action::create(ActionType::Command, QStringLiteral("B"));
        b.setStr("commands", QStringLiteral("B"));
        b.shortcut = QStringLiteral("Ctrl+7");
        Action c = Action::create(ActionType::Command, QStringLiteral("C"));
        c.setStr("commands", QStringLiteral("C"));
        c.delayMs = 150;
        Action d = Action::create(ActionType::Director, QStringLiteral("Logo in"));
        d.setStr("director", QStringLiteral("Logo"));
        p.tabs[0].actions << g << b << c << d;
        const QString path = m_dir.filePath(QStringLiteral("groups.obcctl"));
        QVERIFY(p.save(path));
        m_window->resize(1700, 1100);
        QVERIFY(m_window->openProject(path));
        QCOMPARE(canvas()->count(), 4);
        const auto group = [this, &g] { return m_window->project().find(g.id); };

        m_window->selectAction(g.id);
        ActionForm *form = m_window->form();
        QCOMPARE(form->action().id, g.id);
        // Add → a new Command (the button's menu).
        QPushButton *add = nullptr, *existing = nullptr;
        for (QPushButton *pb : form->findChildren<QPushButton *>()) {
            if (pb->text() == QLatin1String("Add") && pb->isVisible())
                add = pb;
            if (pb->text() == QStringLiteral("Add existing…") && pb->isVisible())
                existing = pb;
        }
        QVERIFY(add && add->menu() && add->isEnabled());
        QVERIFY(existing && existing->isEnabled());
        QAction *newCommand = nullptr;
        for (QAction *act : add->menu()->actions())
            if (act->text() == QLatin1String("Command"))
                newCommand = act;
        QVERIFY(newCommand);
        newCommand->trigger();
        QCOMPARE(group()->children.size(), 2);
        const QString added = group()->children[1].id;
        QCOMPARE(form->childList()->count(), 2);
        // Reorder by dragging in the list (the model move a drop makes).
        QVERIFY(form->childList()->model()->moveRow(QModelIndex(), 1, QModelIndex(), 0));
        QTRY_COMPARE(group()->children[0].id, added);
        // Up / down buttons.
        QToolButton *up = nullptr, *remove = nullptr;
        for (QToolButton *tb : form->findChildren<QToolButton *>()) {
            if (tb->toolTip() == QLatin1String("Move up") && tb->isVisible())
                up = tb;
            if (tb->toolTip().startsWith(QLatin1String("Remove the action")) && tb->isVisible())
                remove = tb;
        }
        QVERIFY(up && remove);
        form->childList()->setCurrentRow(1);
        QTest::mouseClick(up, Qt::LeftButton);
        QCOMPARE(group()->children[0].id, a.id);
        QCOMPARE(group()->children[1].id, added);
        // Remove: deletes after asking.
        form->childList()->setCurrentRow(1);
        QString asked;
        form->confirmRemove = [&asked](const QString &name) { asked = name; return false; };
        QTest::mouseClick(remove, Qt::LeftButton);
        QCOMPARE(asked, QStringLiteral("Command"));
        QCOMPARE(group()->children.size(), 2);
        form->confirmRemove = [](const QString &) { return true; };
        QTest::mouseClick(remove, Qt::LeftButton);
        QCOMPARE(group()->children.size(), 1);
        form->confirmRemove = {};

        // Add existing… — moved: the tile leaves the tab; its key goes (children have none).
        m_window->chooser = [&](const QList<const Action *> &cands, ControlWindow::ExistingChoice *choice) {
            for (const Action *x : cands)
                if (x->id == g.id)
                    return false; // never the group itself
            choice->ids = {b.id};
            return true;
        };
        QTest::mouseClick(existing, Qt::LeftButton);
        QCOMPARE(group()->children.size(), 2);
        QCOMPARE(group()->children[1].id, b.id);
        QVERIFY(group()->children[1].shortcut.isEmpty());
        QCOMPARE(m_window->project().tabs[0].actions.size(), 3);
        QCOMPARE(canvas()->count(), 3);
        QCOMPARE(form->childList()->count(), 2);
        // … copied: the action stays, the group gets a copy with a new id.
        m_window->chooser = [&](const QList<const Action *> &, ControlWindow::ExistingChoice *choice) {
            choice->ids = {c.id};
            choice->copy = true;
            return true;
        };
        QTest::mouseClick(existing, Qt::LeftButton);
        QCOMPARE(group()->children.size(), 3);
        QCOMPARE(group()->children[2].name, QStringLiteral("C"));
        QVERIFY(group()->children[2].id != c.id);
        QCOMPARE(group()->children[2].delayMs, 150);
        QVERIFY(m_window->project().find(c.id));
        QCOMPARE(canvas()->count(), 3);
        m_window->chooser = {};

        // The group (one column: its children below each other) is widened with its handle,
        // then a tile dragged onto a free cell of its inner grid moves into the group.
        QCOMPARE(cells(g.id), (GridRect{0, 0, 1, 4}));
        const QRect gt = tile(g.id);
        drag(ActionCanvas::resizeRect(gt).center(), QPoint(cellCenter(1, 0).x(), gt.bottom() - 4));
        QCOMPARE(cells(g.id), (GridRect{0, 0, 2, 4}));
        QVERIFY(canvas()->checkMove(d.id, QPoint(1, 1)).ok);
        QCOMPARE(canvas()->checkMove(d.id, QPoint(1, 1)).parentId, g.id);
        QVERIFY(canvas()->checkMove(g.id, QPoint(1, 1)).parentId.isEmpty()); // never into itself
        drag(QPoint(tile(d.id).center().x(), tile(d.id).top() + 8), cellCenter(1, 1));
        QCOMPARE(group()->children.size(), 4);
        QCOMPARE(group()->children[3].id, d.id);
        QCOMPARE(group()->children[3].layout.col, 1);
        QCOMPARE(group()->children[3].layout.row, 0);
        QCOMPARE(canvas()->count(), 2);
        m_window->selectAction(g.id);
        QCOMPARE(form->action().children.size(), 4); // the editor shows the new child
        QVERIFY(!m_window->moveIntoGroup(g.id, g.id));
        // The canvas menu has "Move into group" for the other tiles.
        QVERIFY(m_window->moveIntoGroup(c.id, g.id));
        QCOMPARE(group()->children.size(), 5);
        QCOMPARE(canvas()->count(), 1);

        // Execution: in order, the delays add up (C copy waits 150 ms after B, C 150 after the director).
        m_pgm->clearReceived();
        QHash<QString, qint64> at;
        QElapsedTimer t;
        auto conn = connect(m_pgm, &FakeEngine::requestReceived, this, [&](const QString &line) { at.insert(line.mid(line.indexOf(u' ') + 1), t.elapsed()); });
        t.start();
        m_window->trigger(g.id, Verb::Execute);
        QVERIFY(waitFor(m_pgm, 5));
        disconnect(conn);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N A"), QStringLiteral("N B"), QStringLiteral("N C"),
                                                          QStringLiteral("N RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Logo START"), QStringLiteral("N C")}));
        QVERIFY2(at.value(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Logo START")) >= 145,
                 qPrintable(QString::number(at.value(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*Logo START")))));
        QVERIFY(at.value(QStringLiteral("C")) >= 295); // the last C
        // Saved and read back.
        QVERIFY(m_window->project().save(path));
        Project back;
        QVERIFY(back.load(path));
        QCOMPARE(back.find(g.id)->children.size(), 5);
    }

    // CT§6 canvas, notes C1.2: the free grid.
    void freeLayout()
    {
        const auto command = [](const QString &name, GridRect at) {
            Action a = Action::create(ActionType::Command, name);
            a.setStr("commands", name);
            a.placed = true;
            a.layout = at;
            return a;
        };
        Project p = Project::createDefault();
        Action x = command(QStringLiteral("X"), {0, 0, 1, 1});
        Action y = command(QStringLiteral("Y"), {2, 0, 1, 1});
        Action g1 = Action::create(ActionType::Group, QStringLiteral("G1"));
        g1.placed = true;
        g1.layout = {0, 1, 2, 2};
        Action k = command(QStringLiteral("K"), {0, 0, 1, 1});
        Action k2 = command(QStringLiteral("K2"), {1, 0, 1, 1});
        g1.children << k << k2;
        Action g2 = Action::create(ActionType::Group, QStringLiteral("G2"));
        g2.placed = true;
        g2.layout = {5, 0, 1, 1};
        p.tabs[0].actions << x << y << g1 << g2;
        const QString path = m_dir.filePath(QStringLiteral("layout.obcctl"));
        QVERIFY(p.save(path));
        m_window->resize(1700, 1100);
        QVERIFY(m_window->openProject(path));
        QTest::qWait(50);
        ActionCanvas *c = canvas();
        QCOMPARE(c->count(), 4);
        QVERIFY(c->isEditable());

        // Blocks at their cells; the group draws its children on its inner grid.
        QCOMPARE(c->cellAt(tile(y.id).center()), QPoint(2, 0));
        QVERIFY(tile(g1.id).contains(tile(k.id)));
        QVERIFY(tile(g1.id).contains(tile(k2.id)));
        QCOMPARE(c->cellAt(tile(k.id).center()), QPoint(0, 2));
        QCOMPARE(c->cellAt(tile(k2.id).center()), QPoint(1, 2));
        QVERIFY(!head(g1.id).intersects(tile(k.id)));

        // A child alone vs the whole group.
        m_pgm->clearReceived();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, tile(k2.id).center());
        QVERIFY(waitFor(m_pgm, 1));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N K2")});
        QCOMPARE(m_window->selectedId(), k2.id);
        m_pgm->clearReceived();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, head(g1.id).center());
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N K"), QStringLiteral("N K2")}));
        // Enter on a selected child runs the child; the editor shows it, without a shortcut field.
        m_window->selectAction(k.id);
        QCOMPARE(m_window->form()->action().id, k.id);
        m_pgm->clearReceived();
        c->setFocus();
        QTest::keyClick(c, Qt::Key_Return);
        QVERIFY(waitFor(m_pgm, 1));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N K")});

        // Resize with the handle: Y becomes 2 × 2.
        drag(ActionCanvas::resizeRect(tile(y.id)).center(), cellCenter(3, 1));
        QCOMPARE(cells(y.id), (GridRect{2, 0, 2, 2}));
        // Overlap: the outline is red and the drop is refused (nothing else moves).
        const QRect xt = tile(x.id);
        drag(QPoint(xt.center().x(), xt.top() + 8), cellCenter(3, 1), false);
        QVERIFY(c->isDragging());
        QVERIFY(!c->ghostValid());
        QCOMPARE(c->ghost(), (GridRect{3, 1, 1, 1}));
        QTest::mouseRelease(c->viewport(), Qt::LeftButton, {}, cellCenter(3, 1));
        QVERIFY(!c->isDragging());
        QCOMPARE(cells(x.id), (GridRect{0, 0, 1, 1}));
        QCOMPARE(cells(y.id), (GridRect{2, 0, 2, 2}));
        // The group's own row is no drop target either.
        QVERIFY(!c->checkMove(x.id, QPoint(0, 1)).ok);
        QVERIFY(!c->checkMove(x.id, QPoint(1, 1)).ok);
        // Any free cell: X goes to (4, 3), leaving empty cells; the canvas grows.
        drag(QPoint(tile(x.id).center().x(), tile(x.id).top() + 8), cellCenter(4, 3));
        QCOMPARE(cells(x.id), (GridRect{4, 3, 1, 1}));
        QCOMPARE(c->cellAt(tile(x.id).center()), QPoint(4, 3));
        QVERIFY(m_window->isWindowModified());
        // A size that would cover G2 is refused.
        QVERIFY(!m_window->resizeAction(y.id, QSize(4, 1)));
        QCOMPARE(cells(y.id), (GridRect{2, 0, 2, 2}));

        // Drag a child out of its group onto a free canvas cell.
        drag(QPoint(tile(k.id).center().x(), tile(k.id).top() + 8), cellCenter(4, 1));
        QCOMPARE(m_window->project().find(g1.id)->children.size(), 1);
        QVERIFY(layout::find(m_window->project().tabs[0].actions, k.id));
        QCOMPARE(c->count(), 5);
        QCOMPARE(cells(k.id), (GridRect{4, 1, 1, 1}));
        // G2 gets a second row in the editor's size fields, then K is dragged into it.
        m_window->selectAction(g2.id);
        QSpinBox *rowsBox = nullptr;
        for (QSpinBox *sb : m_window->form()->findChildren<QSpinBox *>())
            if (sb->suffix().startsWith(QLatin1String(" row")) && sb->isVisible())
                rowsBox = sb;
        QVERIFY(rowsBox);
        rowsBox->setValue(2);
        QCOMPARE(cells(g2.id), (GridRect{5, 0, 1, 2}));
        drag(QPoint(tile(k.id).center().x(), tile(k.id).top() + 8), cellCenter(5, 1));
        const Action *g2now = m_window->project().find(g2.id);
        QCOMPARE(g2now->children.size(), 1);
        QCOMPARE(g2now->children[0].id, k.id);
        QCOMPARE(g2now->children[0].layout.col, 0);
        QCOMPARE(g2now->children[0].layout.row, 0);
        QCOMPARE(c->count(), 4);
        QVERIFY(tile(g2.id).contains(tile(k.id)));
        // A size the editor asks for where there is no room is refused and shown back.
        m_window->selectAction(y.id);
        QSpinBox *colsBox = nullptr;
        for (QSpinBox *sb : m_window->form()->findChildren<QSpinBox *>())
            if (sb->suffix().startsWith(QLatin1String(" column")) && sb->isVisible())
                colsBox = sb;
        QVERIFY(colsBox);
        colsBox->setValue(4);
        QCOMPARE(cells(y.id).cols, 2);
        QCOMPARE(colsBox->value(), 2);

        // "Move out of group": the first free cell of the tab (reading order).
        QVERIFY(m_window->moveOutOfGroup(k2.id));
        QCOMPARE(cells(k2.id), (GridRect{0, 0, 1, 1})); // X left (0, 0)
        QVERIFY(m_window->project().find(g1.id)->children.isEmpty());
        QVERIFY(!m_window->moveOutOfGroup(y.id)); // not in a group
        QVERIFY(layout::valid(m_window->project().tabs[0].actions));

        // Keyboard selection follows reading order (row, then column; a group before its children).
        QStringList expected;
        {
            QList<layout::Placed> all = layout::flatten(m_window->project().tabs[0].actions);
            std::stable_sort(all.begin(), all.end(), [](const layout::Placed &a, const layout::Placed &b) {
                return a.abs.row != b.abs.row ? a.abs.row < b.abs.row : a.abs.col != b.abs.col ? a.abs.col < b.abs.col : a.depth < b.depth;
            });
            for (const layout::Placed &pl : all)
                expected << pl.action->id;
        }
        QCOMPARE(expected.first(), k2.id); // (0, 0)
        c->setFocus();
        QStringList seen;
        QTest::keyClick(c, Qt::Key_Home);
        seen << c->selectedId();
        for (int i = 1; i < expected.size(); ++i) {
            QTest::keyClick(c, Qt::Key_Right);
            seen << c->selectedId();
        }
        QCOMPARE(seen, expected);
        QTest::keyClick(c, Qt::Key_Home);
        QTest::keyClick(c, Qt::Key_Down); // from K2 (0, 0) to the nearest block of a lower row
        QCOMPARE(c->selectedId(), g1.id);

        // Saved and read back with the cells.
        QVERIFY(m_window->project().save(path));
        Project back;
        QVERIFY(back.load(path));
        QCOMPARE(back.find(x.id)->layout, (GridRect{4, 3, 1, 1}));
        QCOMPARE(back.find(y.id)->layout, (GridRect{2, 0, 2, 2}));
        QCOMPARE(back.find(k.id)->layout, (GridRect{0, 0, 1, 1}));
        QCOMPARE(back.find(g2.id)->children.size(), 1);

        // On Air: no moving or resizing.
        m_window->setOnAir(true);
        QVERIFY(!c->isEditable());
        drag(QPoint(tile(x.id).center().x(), tile(x.id).top() + 8), cellCenter(3, 3));
        QCOMPARE(cells(x.id), (GridRect{4, 3, 1, 1}));
        QCOMPARE(c->regionAt(ActionCanvas::resizeRect(tile(x.id)).center()), ActionCanvas::Region::Body);
        QVERIFY(!m_window->moveAction(x.id, QString(), QPoint(3, 3)));
        QVERIFY(!m_window->moveOutOfGroup(k.id));
        m_window->setOnAir(false);
        m_window->resize(1100, 700);
    }

    // CT§4 Director: the scene from a Scene Loader, the lists from the Preview engine.
    // Notes C1.3: group size independent of its children; smooth moves snapping on release.
    void groupShrinkAndGlide()
    {
        const auto command = [](const QString &name, GridRect at) {
            Action a = Action::create(ActionType::Command, name);
            a.setStr("commands", name);
            a.placed = true;
            a.layout = at;
            return a;
        };
        Project p = Project::createDefault();
        Action g = Action::create(ActionType::Group, QStringLiteral("G"));
        g.placed = true;
        g.layout = {0, 0, 3, 3};
        Action k = command(QStringLiteral("K"), {0, 0, 1, 1});
        Action k2 = command(QStringLiteral("K2"), {2, 1, 1, 1});
        g.children << k << k2;
        Action x = command(QStringLiteral("X"), {4, 0, 1, 1});
        Action y = command(QStringLiteral("Y"), {4, 2, 1, 1});
        p.tabs[0].actions << g << x << y;
        const QString path = m_dir.filePath(QStringLiteral("shrink.obcctl"));
        QVERIFY(p.save(path));
        m_window->resize(1700, 1100);
        QVERIFY(m_window->openProject(path));
        QTest::qWait(50);
        ActionCanvas *c = canvas();
        QCOMPARE(c->animationDuration(), int(ActionCanvas::kDefaultAnimationMs));
        QVERIFY(tile(g.id).contains(tile(k2.id)));

        // The handle takes the group down to 1 × 1 (smaller than its children need).
        const QRect gt = tile(g.id);
        drag(ActionCanvas::resizeRect(gt).center(), cellCenter(0, 0), false);
        QVERIFY(c->isDragging());
        QVERIFY(c->ghostValid());
        QCOMPARE(c->ghost(), (GridRect{0, 0, 1, 1}));
        // While resizing, the tile follows the mouse in pixels (not in cells).
        QVERIFY(c->drawnRect(g.id).width() < gt.width());
        QVERIFY(c->drawnRect(g.id).width() != tile(g.id).width());
        QTest::mouseRelease(c->viewport(), Qt::LeftButton, {}, cellCenter(0, 0));
        QCOMPARE(cells(g.id), (GridRect{0, 0, 1, 1}));
        const Action *gnow = m_window->project().find(g.id);
        QCOMPARE(gnow->children.size(), 2);
        QCOMPARE(gnow->children[0].layout, (GridRect{0, 0, 1, 1}));
        QCOMPARE(gnow->children[1].layout, (GridRect{2, 1, 1, 1}));
        QCOMPARE(layout::hiddenCount(*gnow), 2);
        QTRY_VERIFY(!c->isAnimating());
        QCOMPARE(c->drawnRect(g.id), tile(g.id));
        // Only the header is left: the children are not hit, the inner cells take no drop.
        QCOMPARE(c->regionAt(cellCenter(0, 1)), ActionCanvas::Region::None);
        QCOMPARE(c->regionAt(cellCenter(2, 2)), ActionCanvas::Region::None);
        QVERIFY(c->checkMove(x.id, QPoint(0, 1)).parentId.isEmpty());
        QVERIFY(!c->viewport()->grab().isNull()); // paints the "+2" badge
        // The 1 × 1 group still runs the whole group; the editor still lists both children.
        m_pgm->clearReceived();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, head(g.id).center());
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N K"), QStringLiteral("N K2")}));
        m_window->selectAction(g.id);
        QListWidget *kids = nullptr;
        for (QListWidget *lw : m_window->form()->findChildren<QListWidget *>())
            if (lw->isVisible())
                kids = lw;
        QVERIFY(kids);
        QCOMPARE(kids->count(), 2);
        // The editor's size fields go down to 1 too.
        for (QSpinBox *sb : m_window->form()->findChildren<QSpinBox *>())
            if (sb->isVisible() && (sb->suffix().startsWith(QLatin1String(" row")) || sb->suffix().startsWith(QLatin1String(" column"))))
                QCOMPARE(sb->minimum(), 1);

        // A drag follows the mouse in pixels; let go mid-cell, X glides to the nearest cell.
        const QRect xt = tile(x.id);
        const QPoint from(xt.center().x(), xt.top() + 8);
        const QPoint delta(-ActionCanvas::kCellW * 16 / 10, ActionCanvas::kCellH / 5); // 1.6 cells left, 0.2 down
        drag(from, from + delta, false);
        QVERIFY(c->isDragging());
        QCOMPARE(c->drawnRect(x.id), xt.translated(delta));
        QCOMPARE(c->ghost(), (GridRect{2, 0, 1, 1}));
        QVERIFY(c->ghostValid());
        QCOMPARE(cells(x.id), (GridRect{4, 0, 1, 1})); // the model changes on release only
        QTest::mouseRelease(c->viewport(), Qt::LeftButton, {}, from + delta);
        QCOMPARE(cells(x.id), (GridRect{2, 0, 1, 1}));
        QVERIFY(c->isAnimating());
        QVERIFY(c->drawnRect(x.id) != tile(x.id));
        QTRY_VERIFY(!c->isAnimating());
        QCOMPARE(c->drawnRect(x.id), tile(x.id));
        QCOMPARE(c->cellAt(tile(x.id).center()), QPoint(2, 0));

        // A refused drop (onto Y) glides back to where the block was.
        const QRect xt2 = tile(x.id);
        const QPoint from2(xt2.center().x(), xt2.top() + 8);
        const QPoint delta2(2 * ActionCanvas::kCellW + 20, 2 * ActionCanvas::kCellH - 10);
        drag(from2, from2 + delta2, false);
        QCOMPARE(c->ghost(), (GridRect{4, 2, 1, 1}));
        QVERIFY(!c->ghostValid());
        QTest::mouseRelease(c->viewport(), Qt::LeftButton, {}, from2 + delta2);
        QCOMPARE(cells(x.id), (GridRect{2, 0, 1, 1}));
        QVERIFY(c->isAnimating());
        QVERIFY(c->drawnRect(x.id) != xt2);
        QTRY_VERIFY(!c->isAnimating());
        QCOMPARE(c->drawnRect(x.id), xt2);

        // Without animation (duration 0) the block is at its cell at once.
        c->setAnimationDuration(0);
        drag(from2, from2 + QPoint(ActionCanvas::kCellW * 4 / 10, ActionCanvas::kCellH * 6 / 10));
        QCOMPARE(cells(x.id), (GridRect{2, 1, 1, 1}));
        QVERIFY(!c->isAnimating());
        QCOMPARE(c->drawnRect(x.id), tile(x.id));
        c->setAnimationDuration(ActionCanvas::kDefaultAnimationMs);

        // Size... back to 3 × 3 would cover X now; 2 × 2 shows K again (K2 stays hidden).
        QVERIFY(!m_window->resizeAction(g.id, QSize(3, 3)));
        QVERIFY(m_window->resizeAction(g.id, QSize(2, 2)));
        QVERIFY(c->isAnimating()); // the group glides to its new size
        QTRY_VERIFY(!c->isAnimating());
        QCOMPARE(layout::hiddenCount(*m_window->project().find(g.id)), 1);
        QVERIFY(tile(g.id).contains(tile(k.id)));
        QCOMPARE(c->regionAt(tile(k.id).center()), ActionCanvas::Region::Body);
        // A drop into the group targets its visible inner cells only.
        QCOMPARE(c->checkMove(y.id, QPoint(1, 1)).parentId, g.id);
        QVERIFY(c->checkMove(y.id, QPoint(1, 1)).ok);
        QVERIFY(c->checkMove(y.id, QPoint(0, 2)).parentId.isEmpty());
        // Adding to a group that hides children keeps its size.
        QVERIFY(m_window->moveIntoGroup(y.id, g.id));
        QCOMPARE(cells(g.id), (GridRect{0, 0, 2, 2}));
        QCOMPARE(layout::hiddenCount(*m_window->project().find(g.id)), 1); // Y took the free visible cell (1, 0)
        QCOMPARE(cells(y.id), (GridRect{1, 0, 1, 1}));
        QTRY_VERIFY(!c->isAnimating());
        QVERIFY(layout::valid(m_window->project().tabs[0].actions));

        // On Air: no resizing by the handle.
        m_window->setOnAir(true);
        drag(ActionCanvas::resizeRect(tile(g.id)).center(), cellCenter(0, 0));
        QCOMPARE(cells(g.id), (GridRect{0, 0, 2, 2}));
        m_window->setOnAir(false);
        m_window->resize(1100, 700);
    }

    void directorLists()
    {
        Project p = Project::createDefault();
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Lower third"));
        take.setStr("scene", QStringLiteral("show/lower"));
        Action d = Action::create(ActionType::Director, QStringLiteral("Logo"));
        p.tabs[0].actions << take << d;
        const QString path = m_dir.filePath(QStringLiteral("directors.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_pvw->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("#5"));
        m_pvw->setReply(QStringLiteral("#5*STAGE GET_ALL_DIRECTORS"), QStringLiteral("{#20 0 Logo} {#21 1 Ticker} {#22 1/0 Ticker$Crawl} "));
        m_pvw->setReply(QStringLiteral("#20*EVENT GET"), QStringLiteral("{1 0.50000000000000 0 2 1.00000000000000 1 }"));
        m_pvw->setReply(QStringLiteral("#20*EVENT_CHANNEL*KEYN*0*DATA GET"), QStringLiteral("KEYFRAME CKeyframeEvent {in} 0.5  STOP   NORMAL   0"));
        m_pvw->setReply(QStringLiteral("#20*EVENT_CHANNEL*KEYN*1*DATA GET"), QStringLiteral("KEYFRAME CKeyframeEvent {out} 1  TAG   NORMAL   0"));
        m_pgm->clearReceived();
        m_pvw->clearReceived();

        m_window->selectAction(d.id);
        ActionForm *form = m_window->form();
        QCOMPARE(form->action().id, d.id);
        // The scene's button offers the Scene Loaders' scenes (and the database).
        QToolButton *button = form->directorSceneEdit()->browseButton();
        QVERIFY(button->isVisible() && button->menu());
        QAction *fromLoader = nullptr;
        for (QAction *act : button->menu()->actions())
            if (act->text().startsWith(QLatin1String("show/lower")))
                fromLoader = act;
        QVERIFY(fromLoader);
        fromLoader->trigger();
        QCOMPARE(m_window->project().find(d.id)->str("scene"), QStringLiteral("show/lower"));
        // Refresh reads through the Preview engine; Program is not touched.
        QPushButton *refresh = nullptr;
        for (QPushButton *pb : form->findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Refresh") && pb->isVisible())
                refresh = pb;
        QVERIFY(refresh);
        QTest::mouseClick(refresh, Qt::LeftButton);
        QTRY_COMPARE(form->directorCombo()->count(), 4);
        QVERIFY(form->directorList().ok);
        QCOMPARE(form->directorCombo()->itemText(3), QStringLiteral("$Ticker$Crawl"));
        QVERIFY(m_pgm->received().isEmpty());
        for (const QString &c : m_pvw->receivedNormalized())
            QVERIFY2(!c.contains(QLatin1String("SET_OBJECT")), qPrintable(c));
        // Choosing a director writes the action; GOTO offers its stops and tags.
        form->directorCombo()->setCurrentIndex(2);
        QCOMPARE(m_window->project().find(d.id)->str("director"), QStringLiteral("Ticker"));
        form->directorCombo()->setCurrentIndex(1);
        QCOMPARE(m_window->project().find(d.id)->str("director"), QStringLiteral("Logo"));
        QCOMPARE(form->gotoFromCombo()->count(), 2);
        QCOMPARE(form->gotoFromCombo()->itemText(0), QStringLiteral("in"));
        QCOMPARE(form->gotoFromCombo()->itemText(1), QStringLiteral("out"));
        // The whole stage again; typing still works.
        form->directorCombo()->setCurrentIndex(0);
        QCOMPARE(m_window->project().find(d.id)->str("director"), QString());
        form->directorCombo()->setEditText(QStringLiteral("Typed"));
        QCOMPARE(m_window->project().find(d.id)->str("director"), QStringLiteral("Typed"));
        // Another action and back: the list is kept for the scene.
        m_window->selectAction(take.id);
        m_window->selectAction(d.id);
        QCOMPARE(form->directorCombo()->count(), 4);
        QCOMPARE(form->directorCombo()->currentText(), QStringLiteral("Typed"));
        // The Scene Loader's scene field has the database button (no suggestions there).
        m_window->selectAction(take.id);
        QVERIFY(form->sceneEdit()->browseButton()->isVisible());
        QVERIFY(!form->sceneEdit()->browseButton()->menu());
    }

    // C2: the New action menus offer every type; the block menu / Actions menu have Update.
    void c2TypesInMenus()
    {
        QStringList titles;
        for (ActionType t : actionTypes())
            titles << typeTitle(t);
        QMenu *actions = nullptr;
        for (QAction *m : m_window->menuBar()->actions())
            if (m->text() == QLatin1String("&Actions"))
                actions = m->menu();
        QVERIFY(actions);
        QMenu *add = nullptr;
        bool update = false;
        for (QAction *a : actions->actions()) {
            if (a->menu() && a->text().contains(QLatin1String("New action")))
                add = a->menu();
            update |= a->text().startsWith(QLatin1String("&Update"));
        }
        QVERIFY(add);
        QVERIFY(update);
        QStringList offered;
        for (QAction *a : add->actions())
            offered << a->text();
        QCOMPARE(offered, titles);
        // The editor's type list too.
        Project p = Project::createDefault();
        p.tabs[0].actions << Action::create(ActionType::Command);
        const QString path = m_dir.filePath(QStringLiteral("types.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_window->selectAction(p.tabs[0].actions[0].id);
        QComboBox *type = nullptr;
        for (QComboBox *c : m_window->form()->findChildren<QComboBox *>())
            if (c->findData(QStringLiteral("template")) >= 0 && c->isVisible())
                type = c;
        QVERIFY(type);
        QCOMPARE(type->count(), int(titles.size()));
        // Switching Command → Visibility → Text keeps the layer and the container.
        type->setCurrentIndex(type->findData(QStringLiteral("visibility")));
        const QString id = p.tabs[0].actions[0].id;
        QCOMPARE(m_window->project().find(id)->kind(), ActionType::Visibility);
        QTest::keyClicks(m_window->form()->containerEdit()->lineEdit(), QStringLiteral("$A$B"));
        type->setCurrentIndex(type->findData(QStringLiteral("text")));
        QCOMPARE(containerNames(*m_window->project().find(id)), (QStringList{QStringLiteral("A"), QStringLiteral("B")}));
        QCOMPARE(m_window->form()->containerEdit()->lineEdit()->text(), QStringLiteral("$A$B"));
    }

    // C2 container editor: typed path, Pick… from a fake tree, the value rows.
    void c2ContainerEditor()
    {
        Project p = Project::createDefault();
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Lower third"));
        take.setStr("scene", QStringLiteral("show/lower"));
        Action text = Action::create(ActionType::Text, QStringLiteral("Name"));
        Action img = Action::create(ActionType::Image, QStringLiteral("Flag"));
        Action tr = Action::create(ActionType::Transformation, QStringLiteral("Move"));
        Action cam = Action::create(ActionType::Camera, QStringLiteral("Cam"));
        p.tabs[0].actions << take << text << img << tr << cam;
        const QString path = m_dir.filePath(QStringLiteral("containers.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_pvw->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("#5"));
        m_pvw->setReply(QStringLiteral("#5*TREE GET_EX 1 1 0 1"),
                        QStringLiteral(" {1 6 Lower 1 0 {1 0 #6*TRANSFORMATION #6*FUNCTION*ControlObject}} {1/1 7 Name -1 0 {1 0 #7*TRANSFORMATION GEOM*#8}}"
                                       " {1/2 9 Flags 1 0 {1 0 #9*TRANSFORMATION #9*FUNCTION*Omo}} {1/2/1 10 Name -1 0 {1 0 #10*TRANSFORMATION}}"));
        m_pvw->setReply(QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1"), QStringLiteral(" {1 20 OnAir -1 0 {1 0 #20*TRANSFORMATION}}"));
        m_pgm->clearReceived();
        m_pvw->clearReceived();

        ActionForm *form = m_window->form();
        m_window->selectAction(text.id);
        ContainerPathEdit *path1 = form->containerEdit();
        QVERIFY(path1->isVisible());
        QTest::keyClicks(path1->lineEdit(), QStringLiteral("Lower/Name"));
        QCOMPARE(containerNames(*m_window->project().find(text.id)), (QStringList{QStringLiteral("Lower"), QStringLiteral("Name")}));
        const auto textEdit = form->findChildren<QPlainTextEdit *>();
        QPlainTextEdit *value = nullptr;
        for (QPlainTextEdit *t : textEdit)
            if (t->isVisible())
                value = t;
        QVERIFY(value);
        QTest::keyClicks(value, QStringLiteral("Anna"));
        QCOMPARE(m_window->project().find(text.id)->str("text"), QStringLiteral("Anna"));
        QVERIFY(!form->imageEdit()->isVisible());

        // Pick… without a scene: the scene on the layer, read through the Preview engine.
        QTest::mouseClick(path1->pickButton(), Qt::LeftButton);
        QTRY_VERIFY(form->pickDialog());
        ContainerPickDialog *d = form->pickDialog();
        QCOMPARE(d->tree()->topLevelItemCount(), 1);
        QCOMPARE(d->tree()->topLevelItem(0)->text(0), QStringLiteral("OnAir"));
        d->reject();
        QTRY_VERIFY(!form->pickDialog());
        QCOMPARE(m_pvw->receivedNormalized(), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1")});
        QVERIFY(m_pgm->received().isEmpty());
        // With the scene of the Scene Loader: loaded into memory; the current path preselected.
        QToolButton *sceneButton = nullptr;
        for (ScenePathEdit *e : form->findChildren<ScenePathEdit *>())
            if (e->isVisible() && e != form->imageEdit())
                sceneButton = e->browseButton();
        QVERIFY(sceneButton && sceneButton->menu());
        for (QAction *act : sceneButton->menu()->actions())
            if (act->text().startsWith(QLatin1String("show/lower")))
                act->trigger();
        QCOMPARE(m_window->project().find(text.id)->str("scene"), QStringLiteral("show/lower"));
        QTest::mouseClick(path1->pickButton(), Qt::LeftButton);
        QTRY_VERIFY(form->pickDialog());
        d = form->pickDialog();
        QCOMPARE(d->tree()->topLevelItemCount(), 1);
        QTreeWidgetItem *lower = d->tree()->topLevelItem(0);
        QCOMPARE(lower->childCount(), 2);
        QCOMPARE(lower->text(1), QStringLiteral("ControlObject"));
        QCOMPARE(d->pickedNames(), (QStringList{QStringLiteral("Lower"), QStringLiteral("Name")}));
        // Choose the nested Name (filter keeps the parents of a match).
        QVERIFY(d->selectNames({QStringLiteral("Lower"), QStringLiteral("Flags"), QStringLiteral("Name")}));
        d->accept();
        QCOMPARE(containerNames(*m_window->project().find(text.id)), (QStringList{QStringLiteral("Lower"), QStringLiteral("Flags"), QStringLiteral("Name")}));
        QCOMPARE(path1->lineEdit()->text(), QStringLiteral("$Lower$Flags$Name"));
        for (const QString &c : m_pvw->receivedNormalized())
            QVERIFY2(!c.contains(QLatin1String("SET_OBJECT")), qPrintable(c));
        // Nothing on the layer: a message instead of a dialog.
        m_pvw->setReply(QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1"), QStringLiteral("ERROR <RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1 > :  at location <MAIN_LAYER>"));
        m_window->selectAction(tr.id);
        QTest::mouseClick(form->containerEdit()->pickButton(), Qt::LeftButton);
        QTRY_VERIFY(form->pickStatus()->text().contains(QLatin1String("Nothing is on the main layer")));
        QVERIFY(!form->pickDialog());
        // Transformation: the enable box turns the vector on.
        QList<QCheckBox *> boxes;
        for (QCheckBox *b : form->findChildren<QCheckBox *>())
            if (b->isVisible() && b != form->liveCheck() && b != form->valueTileBox())
                boxes << b;
        QCOMPARE(boxes.size(), 3);
        boxes[1]->setChecked(true);
        QVERIFY(m_window->project().find(tr.id)->flag("useRotation"));
        // Image: the database field of the image type.
        m_window->selectAction(img.id);
        QVERIFY(form->imageEdit()->isVisible());
        QCOMPARE(form->imageEdit()->assetType(), 49); // gh::ObjectType::Image
        QVERIFY(form->imageEdit()->browseButton()->isVisible());
        QTest::keyClicks(form->imageEdit()->lineEdit(), QStringLiteral("show/flags/pl"));
        QCOMPARE(m_window->project().find(img.id)->str("image"), QStringLiteral("show/flags/pl"));
        // Camera: its own page; executing sends the camera.
        m_window->selectAction(cam.id);
        QSpinBox *camSpin = nullptr;
        for (QSpinBox *sb : form->findChildren<QSpinBox *>())
            if (sb->isVisible() && sb->maximum() == 16)
                camSpin = sb;
        QVERIFY(camSpin);
        camSpin->setValue(5);
        m_pgm->clearReceived();
        m_window->trigger(cam.id, Verb::Execute);
        QVERIFY(waitFor(m_pgm, 1));
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*CURRENT_CAMERA SET 5")});
        // Update reaches a Text action (Ctrl+U), not a Camera.
        m_pgm->setReply(QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Lower$Flags$Name*GEOM*OBJECT_TYPE GET"), QStringLiteral("FusionText"));
        m_pgm->clearReceived();
        m_window->activateWindow(); // after the Pick dialogs
        QVERIFY(QTest::qWaitForWindowActive(m_window));
        m_window->selectAction(text.id);
        canvas()->setFocus();
        QTest::keyClick(canvas(), Qt::Key_U, Qt::ControlModifier);
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized().last(), QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Lower$Flags$Name*GEOM*UTF8_TEXT SET Anna"));
    }

    // C2 Template editor: Read fields → the generated form; values, labels, Execute.
    void c2TemplateEditor()
    {
        Project p = Project::createDefault();
        Action t = Action::create(ActionType::Template, QStringLiteral("Lower"));
        p.tabs[0].actions << t;
        const QString path = m_dir.filePath(QStringLiteral("template.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        const QString C = QStringLiteral("#5*TREE*$Lower*FUNCTION*ControlObject");
        m_pvw->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("#5"));
        m_pvw->setReply(QStringLiteral("#5*TREE GET_EX 1 1 0 1"),
                        QStringLiteral(" {1 4 Back -1 0 {1 0 #4*TRANSFORMATION}} {2 6 Lower 1 0 {1 0 #6*TRANSFORMATION #6*FUNCTION*ControlObject}}"
                                       " {2/1 7 Name -1 0 {1 0 #7*TRANSFORMATION GEOM*#8 #7*FUNCTION*ControlText}}"));
        m_pvw->setReply(C + QStringLiteral("*result GET"),
                        QStringLiteral("body:#9*FUNCTION*ControlText*input:richtext:::-1:Body:location=2/2\n"
                                       "count:#10*FUNCTION*ControlParameter*input:integer:0:10::Count\n"
                                       "flag:#11*FUNCTION*ControlImage*input:image::::Flag:location=2/3\n"
                                       "flag.image_position:#11*FUNCTION*ControlImage*input_texture_position:duplet:-1000.0 -1000.0:1000.0 1000.0::Flag (Texture Position)\n"
                                       "name:#7*GEOM*FUSION_TEXT*UTF8_TEXT:text:::5:Name:upper, single_line, location_id=#7, location=2/1\n"
                                       "size:#12*FUNCTION*ControlParameter*input:float:::::Size"));
        for (const char *v : {"Rich", "3", "IMAGE*show/flags/pl", "0.5 0.25", "ANNA", "1.5"})
            m_pvw->addReply(C + QStringLiteral("*result GET"), QString::fromUtf8(v));
        m_pvw->clearReceived();
        m_pgm->clearReceived();

        ActionForm *form = m_window->form();
        m_window->selectAction(t.id);
        QVERIFY(form->templateSceneEdit()->isVisible());
        QTest::keyClicks(form->templateSceneEdit()->lineEdit(), QStringLiteral("show/lower"));
        QCOMPARE(m_window->project().find(t.id)->str("scene"), QStringLiteral("show/lower"));
        QPushButton *read = nullptr;
        for (QPushButton *pb : form->findChildren<QPushButton *>())
            if (pb->text() == QLatin1String("Read fields") && pb->isVisible())
                read = pb;
        QVERIFY(read);
        QTest::mouseClick(read, Qt::LeftButton);
        TemplateFieldsForm *fields = form->fieldsForm();
        QTRY_COMPARE(fields->rowCount(), 6);
        QVERIFY2(form->templateStatus()->text().contains(QLatin1String("6 fields of $Lower")), qPrintable(form->templateStatus()->text()));
        QVERIFY(m_pgm->received().isEmpty());
        // The project: the ControlObject found, the fields, the scene's values.
        const Action *a = m_window->project().find(t.id);
        QCOMPARE(containerNames(*a, "controlObject"), QStringList{QStringLiteral("Lower")});
        QCOMPARE(form->controlObjectEdit()->lineEdit()->text(), QStringLiteral("$Lower"));
        QCOMPARE(templateFields(*a).size(), 6);
        QCOMPARE(templateValues(*a).value(QStringLiteral("name")), QStringLiteral("ANNA"));
        // One editor per type.
        QVERIFY(qobject_cast<QPlainTextEdit *>(fields->editor(QStringLiteral("body"))));
        auto *count = qobject_cast<QSpinBox *>(fields->editor(QStringLiteral("count")));
        QVERIFY(count);
        QCOMPARE(count->maximum(), 10);
        QCOMPARE(count->value(), 3);
        auto *flag = qobject_cast<ScenePathEdit *>(fields->editor(QStringLiteral("flag")));
        QVERIFY(flag);
        QCOMPARE(flag->assetType(), 49);
        QCOMPARE(flag->text(), QStringLiteral("IMAGE*show/flags/pl"));
        QCOMPARE(fields->editor(QStringLiteral("flag.image_position"))->findChildren<QDoubleSpinBox *>().size(), 2);
        QCOMPARE(fields->value(QStringLiteral("flag.image_position")), QStringLiteral("0.5 0.25"));
        auto *name = qobject_cast<QLineEdit *>(fields->editor(QStringLiteral("name")));
        QVERIFY(name);
        QCOMPARE(name->maxLength(), 5);
        QVERIFY(qobject_cast<QDoubleSpinBox *>(fields->editor(QStringLiteral("size"))));
        QCOMPARE(fields->label(QStringLiteral("flag.image_position"))->text(), QStringLiteral("Flag (Texture Position)"));
        // Editing writes the values (upper honoured); a renamed label is kept.
        name->clear();
        QTest::keyClicks(name, QStringLiteral("ewa"));
        QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("name")), QStringLiteral("EWA"));
        count->setValue(7);
        QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("count")), QStringLiteral("7"));
        fields->renameLabel(QStringLiteral("count"), QStringLiteral("Goals"));
        QCOMPARE(m_window->project().find(t.id)->data.value(QStringLiteral("labels")).toObject().value(QStringLiteral("count")).toString(), QStringLiteral("Goals"));
        // Another action and back: the form is rebuilt from the project.
        m_window->selectAction(QString());
        m_window->selectAction(t.id);
        QCOMPARE(fields->label(QStringLiteral("count"))->text(), QStringLiteral("Goals"));
        QCOMPARE(qobject_cast<QSpinBox *>(fields->editor(QStringLiteral("count")))->value(), 7);
        // Pick… of the ControlObject: the template's scene, the ControlObject in bold.
        QTest::mouseClick(form->controlObjectEdit()->pickButton(), Qt::LeftButton);
        QTRY_VERIFY(form->pickDialog());
        ContainerPickDialog *d = form->pickDialog();
        QCOMPARE(d->pickedNames(), QStringList{QStringLiteral("Lower")});
        QVERIFY(d->tree()->currentItem()->font(0).bold());
        QVERIFY(!d->tree()->topLevelItem(0)->font(0).bold());
        d->reject();
        // Execute: load, every field with its error check, START.
        m_pgm->clearReceived();
        m_window->trigger(t.id, Verb::Execute);
        QVERIFY(waitFor(m_pgm, 14));
        const QString P = QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$Lower*FUNCTION*ControlObject");
        const QStringList sent = m_pgm->receivedNormalized();
        QCOMPARE(sent.first(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"));
        QVERIFY(sent.contains(P + QStringLiteral("*in SET ON name SET EWA")));
        QVERIFY(sent.contains(P + QStringLiteral("*in SET ON count SET 7")));
        QVERIFY(sent.contains(P + QStringLiteral("*in SET ON flag.image_position SET 0.5 0.25")));
        QCOMPARE(sent.count(P + QStringLiteral("*error GET")), 6);
        QCOMPARE(sent.last(), QStringLiteral("N RENDERER*MAIN_LAYER*STAGE START"));
        QTRY_COMPARE(m_window->executor()->state(t.id).kind, StateKind::OnAir);
        m_window->trigger(t.id, Verb::Out);
        QTRY_COMPARE(m_window->executor()->state(t.id).kind, StateKind::Idle);
        // Read fields with no engine answer for the scene: the message, the fields kept.
        m_pvw->setReply(QStringLiteral("SCENE LOAD SCENE*show/lower"), QStringLiteral("ERROR <SCENE LOAD SCENE*show/lower > : could not load scene"));
        QTest::mouseClick(read, Qt::LeftButton);
        QTRY_VERIFY(form->templateStatus()->text().contains(QLatin1String("could not load scene")));
        QCOMPARE(fields->rowCount(), 6);
        m_window->activateWindow(); // after the Pick dialog
        QVERIFY(QTest::qWaitForWindowActive(m_window));
    }

    // Notes C5: OBC Editor's Asset View lists OBC Control's projects (by hub type name,
    // whatever id the database gave the type) with OBC Control's icon as the thumbnail,
    // the badge CT and the type name "OBC Control Project"; nothing is hidden.
    void editorShowsControlProjects()
    {
        obc::registerHubTypes({{48, QStringLiteral("SCENE")}, {30000, QStringLiteral("CONTROL_PROJECT")}});
        QVERIFY(obc::isControlProjectType(30000));
        QVERIFY(!obc::isControlProjectType(48));
        QVERIFY(obc::controlhandoff::isControlProject(30000));
        QCOMPARE(obc::assetTypeName(30000), QStringLiteral("OBC Control Project"));
        QCOMPARE(obc::typeBadge(30000), QStringLiteral("CT"));
        QCOMPARE(obc::typeIconName(30000), QStringLiteral("obc-control"));
        obc::gh::AssetServerClient offline; // never connected: no thumbnails are fetched
        obc::AssetItemsModel items(&offline);
        obc::gh::SearchHit scene, show;
        scene.id = obc::gh::GhUuid::createRandom();
        scene.name = QStringLiteral("scene");
        scene.type = 48;
        show.id = obc::gh::GhUuid::createRandom();
        show.name = QStringLiteral("show");
        show.type = 30000;
        items.setSearchResults({scene, show});
        obc::AssetFilterProxy editor;
        editor.setSourceModel(&items);
        QCOMPARE(editor.rowCount(), 2);
        const QModelIndex ctl = items.index(1);
        const QPixmap thumb = ctl.data(obc::AssetItemsModel::ThumbRole).value<QPixmap>();
        QVERIFY(!thumb.isNull());
        const QImage expected = obc::theme::icon(QStringLiteral("obc-control")).pixmap(thumb.size()).toImage();
        QVERIFY(!expected.isNull());
        QCOMPARE(thumb.toImage().convertToFormat(QImage::Format_ARGB32), expected.convertToFormat(QImage::Format_ARGB32));
        QCOMPARE(ctl.data(obc::AssetItemsModel::BadgeRole).toString(), QStringLiteral("CT"));
        QVERIFY(ctl.data(Qt::ToolTipRole).toString().contains(QStringLiteral("(OBC Control Project)")));
        // The scene has no thumbnail yet (not logged in): the delegate draws its type icon.
        QVERIFY(items.index(0).data(obc::AssetItemsModel::ThumbRole).value<QPixmap>().isNull());
        // The large thumbnails (IconLarge) get a larger icon.
        items.setThumbnailUnit(QStringLiteral("IconLarge"));
        QVERIFY(ctl.data(obc::AssetItemsModel::ThumbRole).value<QPixmap>().width() > thumb.width());
        // The tile delegate paints it in both views without asking the (offline) client.
        obc::AssetTileDelegate delegate;
        for (bool list : {false, true}) {
            delegate.setListMode(list);
            QImage canvas(240, 140, QImage::Format_ARGB32);
            canvas.fill(Qt::black);
            QPainter p(&canvas);
            QStyleOptionViewItem opt;
            opt.rect = QRect(QPoint(0, 0), delegate.sizeHint(opt, editor.index(1, 0)));
            opt.font = QApplication::font();
            opt.fontMetrics = QFontMetrics(opt.font);
            delegate.paint(&p, opt, editor.index(1, 0));
        }
        obc::registerHubTypes({});
    }

    // Notes C5, the protocol between OBC Editor and a running OBC Control: one JSON line
    // with the path and the database (never a password); the command line of a start;
    // the instance server answering "open" (and emitting the request) and "state";
    // nothing listening → no answer.
    void handoffProtocol()
    {
        obc::controlhandoff::OpenRequest r;
        r.path = QStringLiteral("/shows/evening");
        r.server.namingHost = QStringLiteral("127.0.0.1");
        r.server.namingPort = 12345;
        r.server.serverName = QStringLiteral("TestDb");
        r.user = QStringLiteral("Operator");
        const QByteArray line = obc::controlhandoff::encodeOpen(r);
        QVERIFY(line.endsWith('\n'));
        QVERIFY(!line.contains("password"));
        QJsonObject msg;
        QVERIFY(obc::controlhandoff::decodeLine(line, &msg));
        const obc::controlhandoff::OpenRequest back = obc::controlhandoff::requestFrom(msg);
        QCOMPARE(back.path, r.path);
        QCOMPARE(back.server.namingHost, r.server.namingHost);
        QCOMPARE(back.server.namingPort, r.server.namingPort);
        QCOMPARE(back.server.serverName, r.server.serverName);
        QCOMPARE(back.user, r.user);
        QVERIFY(!obc::controlhandoff::decodeLine("not json\n", &msg));
        QCOMPARE(obc::controlhandoff::commandLine(r),
                 (QStringList{"--open-db", "/shows/evening", "--db-host", "127.0.0.1", "--db-port", "12345", "--db-name", "TestDb",
                              "--db-user", "Operator"}));
        // Per user and settings folder (this test's private XDG_CONFIG_HOME).
        const QString name = obc::controlhandoff::instanceName();
        QVERIFY(name.startsWith(QStringLiteral("obc-control-")));
        QCOMPARE(obc::controlhandoff::instanceName(), name);

        // Nothing listening: no answer.
        bool answered = true, called = false;
        obc::controlhandoff::send(line, this, [&](bool ok, const QJsonObject &) { answered = ok; called = true; });
        QTRY_VERIFY(called);
        QVERIFY(!answered);

        obc::controlhandoff::InstanceServer server;
        QVERIFY(server.listen());
        QVERIFY(server.isListening());
        server.stateProvider = [] { return QJsonObject{{QStringLiteral("project"), QStringLiteral("x")}}; };
        QList<obc::controlhandoff::OpenRequest> got;
        connect(&server, &obc::controlhandoff::InstanceServer::openRequested, this,
                [&](const obc::controlhandoff::OpenRequest &req) { got << req; });
        QJsonObject reply;
        called = false;
        obc::controlhandoff::send(line, this, [&](bool ok, const QJsonObject &o) { answered = ok; reply = o; called = true; });
        QTRY_VERIFY(called);
        QVERIFY(answered);
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), true);
        QTRY_COMPARE(got.size(), 1);
        QCOMPARE(got.first().path, r.path);
        QCOMPARE(got.first().server.namingPort, quint16(12345));
        called = false;
        obc::controlhandoff::send("{\"cmd\":\"state\"}\n", this, [&](bool ok, const QJsonObject &o) { answered = ok; reply = o; called = true; });
        QTRY_VERIFY(called);
        QVERIFY(answered);
        QCOMPARE(reply.value(QStringLiteral("project")).toString(), QStringLiteral("x"));
        // An open without a path is refused, nothing emitted.
        called = false;
        obc::controlhandoff::send("{\"cmd\":\"open\"}\n", this, [&](bool ok, const QJsonObject &o) { answered = ok; reply = o; called = true; });
        QTRY_VERIFY(called);
        QCOMPARE(reply.value(QStringLiteral("ok")).toBool(), false);
        QTest::qWait(50);
        QCOMPARE(got.size(), 1);
        // A second server for the same user and settings does not take the name over.
        obc::controlhandoff::InstanceServer second;
        QString why;
        QVERIFY(!second.listen(&why));
        QVERIFY(!why.isEmpty());
        server.close();
        QVERIFY(!server.isListening());
    }

    // Notes C5: "No" to "Open “show” in OBC Control?" does nothing (no handoff, no start,
    // no warning); "Yes" while not logged in to the database warns, starts nothing.
    void handoffDeclined()
    {
        obc::gh::AssetServerClient offline;
        QWidget parent;
        obc::controlhandoff::Opener opener(&offline, &parent);
        QStringList asked, warned;
        int starts = 0;
        opener.confirm = [&](const QString &q) {
            asked << q;
            return false;
        };
        opener.starter = [&](const QString &, const QStringList &) {
            ++starts;
            return true;
        };
        opener.warn = [&](const QString &w) { warned << w; };
        QList<obc::controlhandoff::Opener::Result> results;
        connect(&opener, &obc::controlhandoff::Opener::finished, this,
                [&](obc::controlhandoff::Opener::Result res, const QString &) { results << res; });
        obc::DraggedAsset show;
        show.name = QStringLiteral("show");
        show.type = 30000;
        opener.open(show);
        QCOMPARE(asked, QStringList{QStringLiteral("Open “show” in OBC Control?")});
        QCOMPARE(results, QList<obc::controlhandoff::Opener::Result>{obc::controlhandoff::Opener::Result::Declined});
        QTest::qWait(50);
        QCOMPARE(starts, 0);
        QVERIFY(warned.isEmpty());
        opener.confirm = [](const QString &) { return true; };
        opener.open(show);
        QTRY_COMPARE(results.size(), 2);
        QCOMPARE(results.last(), obc::controlhandoff::Opener::Result::Failed);
        QCOMPARE(starts, 0);
        QCOMPARE(warned.size(), 1);
    }

    // Help → About OBC Control: the shared About box with the package version.
    // Notes C2.1: template fields on the tile, editable On Air; no Continue / Out on
    // tiles; the Director's op icon; the title size; the stripe gap.
    void c21Tiles()
    {
        Project p = Project::createDefault();
        Action t = Action::create(ActionType::Template, QStringLiteral("Lower"));
        t.setStr("scene", QStringLiteral("show/lower"));
        setContainerNames(t, {QStringLiteral("G")}, "controlObject");
        QList<TemplateField> fields;
        for (const char *id : {"name", "role", "score", "extra"}) {
            TemplateField f;
            f.id = QLatin1String(id);
            f.type = QLatin1String(id) == QLatin1String("score") ? QStringLiteral("integer") : QStringLiteral("text");
            f.description = QString::fromLatin1(id).toUpper();
            fields << f;
            setTemplateValue(t, f.id, QStringLiteral("v-") + QLatin1String(id));
        }
        setTemplateFields(t, fields);
        setTemplateValue(t, QStringLiteral("score"), QStringLiteral("3"));
        t.layout = GridRect{0, 0, 2, 3};
        t.placed = true;
        Action d = Action::create(ActionType::Director, QStringLiteral("Stop it"));
        d.setStr("op", QStringLiteral("STOP"));
        d.layout = GridRect{2, 0, 1, 1};
        d.placed = true;
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Take"));
        take.setStr("scene", QStringLiteral("show/lower"));
        take.layout = GridRect{3, 0, 1, 1};
        take.placed = true;
        p.tabs[0].actions << t << d << take;
        const QString path = m_dir.filePath(QStringLiteral("tiles.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_pgm->clearReceived();
        ActionCanvas *c = canvas();
        // The default: the first three fields, editors inside the tile.
        TemplateFieldsForm *tf = c->tileForm(t.id);
        QVERIFY(tf);
        QCOMPARE(tf->fieldIds(), (QStringList{QStringLiteral("name"), QStringLiteral("role"), QStringLiteral("score")}));
        auto *name = qobject_cast<QLineEdit *>(tf->editor(QStringLiteral("name")));
        QVERIFY(name);
        QTRY_VERIFY(name->isVisible());
        QCOMPARE(name->text(), QStringLiteral("v-name"));
        QVERIFY(c->fieldRect(t.id).contains(name->mapTo(c->viewport(), name->rect().center())));
        QVERIFY(!c->tileForm(d.id) && !c->tileForm(take.id));
        // A template's number field on the tile: drag to change (whole steps).
        {
            auto *score = qobject_cast<QSpinBox *>(tf->editor(QStringLiteral("score")));
            QVERIFY(score);
            QLineEdit *le = score->findChild<QLineEdit *>();
            QVERIFY(le);
            const int before = score->value();
            const QPoint p0 = le->rect().center();
            QMouseEvent press(QEvent::MouseButtonPress, p0, le->mapToGlobal(p0), Qt::LeftButton, Qt::LeftButton, {});
            QApplication::sendEvent(le, &press);
            for (int y = 2; y <= 12; y += 2) { // up raises
                const QPoint p = p0 - QPoint(0, y);
                QMouseEvent move(QEvent::MouseMove, p, le->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(le, &move);
            }
            QMouseEvent release(QEvent::MouseButtonRelease, p0, le->mapToGlobal(p0), Qt::LeftButton, Qt::NoButton, {});
            QApplication::sendEvent(le, &release);
            QCOMPARE(score->value(), before + 3);
            QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("score")), QString::number(before + 3));
            score->setValue(before);
        }
        // The stripe gap: the state line starts kStripeGap below the name strip.
        QVERIFY(c->fieldRect(t.id).top() >= tile(t.id).top() + ActionCanvas::kHeader + ActionCanvas::kStripeGap);
        // The editor chooses the tile's fields.
        m_window->selectAction(t.id);
        ActionForm *form = m_window->form();
        QCheckBox *extraBox = form->fieldsForm()->tileBox(QStringLiteral("extra"));
        QVERIFY(extraBox && !extraBox->isChecked());
        QVERIFY(form->fieldsForm()->tileBox(QStringLiteral("name"))->isChecked());
        extraBox->setChecked(true);
        form->fieldsForm()->tileBox(QStringLiteral("role"))->setChecked(false);
        QVERIFY(showsOnTile(*m_window->project().find(t.id), QStringLiteral("extra")));
        tf = c->tileForm(t.id);
        QCOMPARE(tf->fieldIds(), (QStringList{QStringLiteral("name"), QStringLiteral("score"), QStringLiteral("extra")}));
        name = qobject_cast<QLineEdit *>(tf->editor(QStringLiteral("name")));
        QTRY_VERIFY(name->isVisible());
        // A click in the field area selects only; Builder: a tile with fields still drags.
        m_window->selectAction(take.id);
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, QPoint(c->fieldRect(t.id).right() - 2, c->fieldRect(t.id).bottom() - 2));
        QTest::qWait(150);
        QCOMPARE(m_window->selectedId(), t.id);
        QVERIFY(m_pgm->received().isEmpty());
        const QPoint grip(tile(t.id).center().x(), tile(t.id).top() + 8);
        drag(grip, grip + QPoint(0, 3 * ActionCanvas::kCellH));
        QTRY_COMPARE(cells(t.id), (GridRect{0, 3, 2, 3}));
        QTRY_VERIFY(!c->isAnimating());
        c->verticalScrollBar()->setValue(c->verticalScrollBar()->value() + tile(t.id).top() - 4); // the editors follow the scroll
        QTRY_VERIFY(name->isVisible());
        QVERIFY(c->fieldRect(t.id).contains(name->mapTo(c->viewport(), name->rect().center())));

        // On Air: the fields can be edited (stored, the editor's form follows), nothing else.
        m_window->setOnAir(true);
        QVERIFY(name->isVisible() && name->isEnabled());
        name->setFocus();
        name->selectAll();
        QTest::keyClicks(name, QStringLiteral("Anna"));
        QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("name")), QStringLiteral("Anna"));
        QCOMPARE(m_window->selectedId(), t.id);
        QVERIFY(m_window->isWindowModified());
        // Enter while not on air: stored only, nothing sent (no Execute either).
        QTest::keyClick(name, Qt::Key_Return);
        QTest::qWait(200);
        QVERIFY2(m_pgm->received().isEmpty(), qPrintable(m_pgm->receivedNormalized().join(u',')));
        // Space typed into a field is text, not a verb.
        QTest::keyClick(name, Qt::Key_Space);
        QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("name")), QStringLiteral("Anna "));
        QTest::keyClick(name, Qt::Key_Backspace);
        // Execute sends the tile's value; Enter on air sends Update.
        m_window->trigger(t.id, Verb::Execute);
        QTRY_COMPARE(m_window->executor()->state(t.id).kind, StateKind::OnAir);
        const QString P = QStringLiteral("N RENDERER*MAIN_LAYER*TREE*$G*FUNCTION*ControlObject");
        QVERIFY(m_pgm->receivedNormalized().contains(P + QStringLiteral("*in SET ON name SET Anna")));
        m_pgm->clearReceived();
        QTest::keyClicks(name, QStringLiteral("!"));
        QTest::keyClick(name, Qt::Key_Return);
        QVERIFY(waitFor(m_pgm, 2));
        QTest::qWait(150);
        QVERIFY(!m_pgm->receivedNormalized().contains(QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower")));
        QVERIFY(m_pgm->receivedNormalized().contains(P + QStringLiteral("*in SET ON name SET Anna!")));
        QVERIFY(!m_pgm->receivedNormalized().last().contains(QLatin1String("STAGE")));
        // The integer editor too.
        auto *score = qobject_cast<QSpinBox *>(tf->editor(QStringLiteral("score")));
        QVERIFY(score);
        score->setValue(9);
        QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("score")), QStringLiteral("9"));
        // Dragging and resizing stay blocked On Air.
        drag(QPoint(tile(t.id).center().x(), tile(t.id).top() + 8), cellCenter(4, 4));
        QCOMPARE(cells(t.id), (GridRect{0, 3, 2, 3}));
        m_window->trigger(t.id, Verb::Out);
        QTRY_COMPARE(m_window->executor()->state(t.id).kind, StateKind::Idle);
        m_window->setOnAir(false);
        // The editor shows the values typed on the tile.
        m_window->selectAction(t.id);
        QCOMPARE(qobject_cast<QLineEdit *>(form->fieldsForm()->editor(QStringLiteral("name")))->text(), QStringLiteral("Anna!"));
        // A field typed in the editor reaches the tile.
        auto *formName = qobject_cast<QLineEdit *>(form->fieldsForm()->editor(QStringLiteral("name")));
        formName->selectAll();
        QTest::keyClicks(formName, QStringLiteral("Ewa"));
        QCOMPARE(qobject_cast<QLineEdit *>(c->tileForm(t.id)->editor(QStringLiteral("name")))->text(), QStringLiteral("Ewa"));

        // No Continue / Out buttons: the bottom-right of a Scene Loader executes it.
        m_pgm->clearReceived();
        const QRect tr = tile(take.id);
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, QPoint(tr.right() - 30, tr.bottom() - 14));
        QVERIFY(waitFor(m_pgm, 2));
        QCOMPARE(m_pgm->receivedNormalized().first(), QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower"));
        QTest::qWait(100);
        // The Director: its op's icon; a click on it is the tile's Execute (STOP).
        QCOMPARE(directorOpIconName(QStringLiteral("START")), QStringLiteral("play"));
        QCOMPARE(directorOpIconName(QStringLiteral("STOP")), QStringLiteral("stop"));
        QCOMPARE(directorOpIconName(QStringLiteral("CONTINUE")), QStringLiteral("continue"));
        QCOMPARE(directorOpIconName(QStringLiteral("START REVERSE")), QStringLiteral("play-reverse"));
        QCOMPARE(directorOpIconName(QStringLiteral("CONTINUE REVERSE")), QStringLiteral("reverse"));
        for (const QString &op : directorOps())
            QVERIFY2(!obc::theme::icon(directorOpIconName(op)).pixmap(16).isNull(), qPrintable(op));
        m_pgm->clearReceived();
        QVERIFY(tile(d.id).contains(c->opIconRect(d.id)));
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, c->opIconRect(d.id).center());
        QVERIFY(waitFor(m_pgm, 1));
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N RENDERER*MAIN_LAYER*STAGE STOP")});
        // The large title: chosen in the editor, a taller name strip.
        m_window->selectAction(d.id);
        const QPoint below(tile(d.id).center().x(), tile(d.id).top() + ActionCanvas::kHeader + 4);
        QCOMPARE(c->regionAt(below), ActionCanvas::Region::Body);
        form->titleSizeCombo()->setCurrentIndex(form->titleSizeCombo()->findData(QStringLiteral("large")));
        QCOMPARE(m_window->project().find(d.id)->titleSize, QStringLiteral("large"));
        QCOMPARE(headerHeight(*m_window->project().find(d.id)), 34);
        QCOMPARE(c->regionAt(below), ActionCanvas::Region::Header);
        form->titleSizeCombo()->setCurrentIndex(form->titleSizeCombo()->findData(QStringLiteral("xlarge")));
        QCOMPARE(headerHeight(*m_window->project().find(d.id)), 42);
        // A 1 x 1 tile with an extra large title still draws (the grab does not crash) and
        // a template tile of 1 x 1 shows only what fits.
        QVERIFY(!c->viewport()->grab().isNull());
        QVERIFY(m_window->resizeAction(t.id, QSize(1, 1)));
        QTRY_VERIFY(!c->isAnimating());
        tf = c->tileForm(t.id);
        QVERIFY(tf);
        QVERIFY(c->fieldRect(t.id).height() < 40);
        int shownRows = 0;
        for (const QString &id : tf->fieldIds())
            shownRows += tf->editor(id)->isVisible() ? 1 : 0;
        QVERIFY2(shownRows >= 1 && shownRows < 3, qPrintable(QString::number(shownRows)));
        QCOMPARE(cells(t.id), (GridRect{0, 3, 1, 1})); // the user's layout is not resized
    }

    // Notes C2.1: the editor's changes on the Preview renderer, Reset, the toggle, the
    // new types' pages and Clean Up All Channels.
    void c21LiveEditsAndCleanup()
    {
        Project p = Project::createDefault();
        Action al = Action::create(ActionType::Alpha, QStringLiteral("Fade"));
        setContainerNames(al, {QStringLiteral("Logo")});
        Action out = Action::create(ActionType::SceneOut);
        Action clean = Action::create(ActionType::Cleanup);
        p.tabs[0].actions << al << out << clean;
        const QString path = m_dir.filePath(QStringLiteral("live.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        const QString C = QStringLiteral("RENDERER*MAIN_LAYER*TREE*$Logo*ALPHA*ALPHA");
        m_pvw->setReply(C + QStringLiteral(" GET"), QStringLiteral("75"));
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        ActionForm *form = m_window->form();
        m_window->selectAction(al.id);
        QVERIFY(form->liveCheck()->isVisible());
        QVERIFY(!form->liveCheck()->isChecked()); // off for the other tests
        QVERIFY(!form->resetButton()->isEnabled());
        auto *liveAction = m_window->findChild<QAction *>(QStringLiteral("liveEditsAction"));
        QVERIFY(liveAction && !liveAction->isChecked());
        form->liveCheck()->setChecked(true);
        QVERIFY(liveAction->isChecked());
        QVERIFY(m_window->livePreview()->isEnabled());
        QDoubleSpinBox *alpha = nullptr;
        for (QDoubleSpinBox *sp : form->findChildren<QDoubleSpinBox *>())
            if (sp->isVisible() && sp->maximum() == 100)
                alpha = sp;
        QVERIFY(alpha);
        alpha->setValue(40);
        alpha->setValue(30);
        QVERIFY(waitFor(m_pvw, 2));
        QTest::qWait(300);
        QCOMPARE(m_pvw->receivedNormalized(), (QStringList{QStringLiteral("N ") + C + QStringLiteral(" GET"), QStringLiteral("N ") + C + QStringLiteral(" SET 30")}));
        QVERIFY(m_pgm->received().isEmpty());
        // The read values are kept in the project; Reset puts them back and shows them.
        QTRY_VERIFY(hasSceneDefaults(*m_window->project().find(al.id)));
        QVERIFY(form->resetButton()->isEnabled());
        m_pvw->clearReceived();
        QTest::mouseClick(form->resetButton(), Qt::LeftButton);
        QCOMPARE(m_window->project().find(al.id)->number("alpha"), 75.0);
        QCOMPARE(alpha->value(), 75.0);
        QVERIFY(waitFor(m_pvw, 1));
        QCOMPARE(m_pvw->receivedNormalized(), QStringList{QStringLiteral("N ") + C + QStringLiteral(" SET 75")});
        // Nothing on the layer: the hint.
        m_pvw->setReply(C + QStringLiteral(" SET 20"), QStringLiteral("ERROR <") + C + QStringLiteral(" SET 20 > :  at location <MAIN_LAYER>"));
        alpha->setValue(20);
        QTRY_VERIFY(form->liveStatus()->text().contains(QLatin1String("load the scene")));
        QVERIFY(form->liveStatus()->isVisible());
        QCOMPARE(m_window->executor()->state(al.id).kind, StateKind::Idle);
        // Off: nothing is sent.
        liveAction->setChecked(false);
        QVERIFY(!form->liveCheck()->isChecked());
        m_pvw->clearReceived();
        alpha->setValue(10);
        QTest::qWait(400);
        QVERIFY(m_pvw->received().isEmpty());
        // Drag to change, like the editor's fields: right raises one step per 4 px,
        // Ctrl 0.1; a plain click keeps the value.
        {
            QLineEdit *le = alpha->findChild<QLineEdit *>();
            QVERIFY(le);
            const auto drag = [le](int dx, Qt::KeyboardModifiers mods) {
                const QPoint p0 = le->rect().center();
                QMouseEvent press(QEvent::MouseButtonPress, p0, le->mapToGlobal(p0), Qt::LeftButton, Qt::LeftButton, mods);
                QApplication::sendEvent(le, &press);
                for (int x = 2; x <= dx; x += 2) {
                    const QPoint p = p0 + QPoint(x, 0);
                    QMouseEvent move(QEvent::MouseMove, p, le->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, mods);
                    QApplication::sendEvent(le, &move);
                }
                const QPoint p1 = p0 + QPoint(dx, 0);
                QMouseEvent release(QEvent::MouseButtonRelease, p1, le->mapToGlobal(p1), Qt::LeftButton, Qt::NoButton, mods);
                QApplication::sendEvent(le, &release);
            };
            alpha->setValue(30);
            drag(40, {});
            QCOMPARE(alpha->value(), 40.0);
            QCOMPARE(m_window->project().find(al.id)->number("alpha"), 40.0);
            drag(20, Qt::ControlModifier);
            QVERIFY(qAbs(alpha->value() - 40.5) < 1e-9);
            drag(0, {});
            QVERIFY(qAbs(alpha->value() - 40.5) < 1e-9);
            alpha->setValue(30);
        }
        // The value on the tile (opt-in for the value types).
        QVERIFY(!canvas()->tileForm(al.id));
        form->valueTileBox()->setChecked(true);
        QVERIFY(canvas()->tileForm(al.id));
        QCOMPARE(canvas()->tileForm(al.id)->fieldIds(), QStringList{QStringLiteral("alpha")});
        // A value changed on the tile reaches the renderer like the editor's (live on).
        liveAction->setChecked(true);
        m_pvw->clearReceived();
        {
            QWidget *ed = canvas()->tileForm(al.id)->editor(QStringLiteral("alpha"));
            QVERIFY(ed);
            if (auto *sp = qobject_cast<QDoubleSpinBox *>(ed)) {
                sp->setValue(55);
            } else if (auto *sp = qobject_cast<QSpinBox *>(ed)) {
                sp->setValue(55);
            } else {
                auto *le = qobject_cast<QLineEdit *>(ed);
                QVERIFY(le);
                le->setText(QStringLiteral("55"));
                emit le->textEdited(le->text());
            }
        }
        QCOMPARE(m_window->project().find(al.id)->number("alpha"), 55.0);
        QVERIFY(waitFor(m_pvw, 1));
        QTRY_VERIFY(m_pvw->receivedNormalized().contains(QStringLiteral("N ") + C + QStringLiteral(" SET 55")));
        liveAction->setChecked(false);

        // Scene Out and Cleanup Renderer: their pages, the warning, Execute only.
        m_window->selectAction(out.id);
        QVERIFY(form->allLayersBox()->isVisible());
        QVERIFY(!form->liveCheck()->isVisible());
        form->allLayersBox()->setChecked(true);
        QVERIFY(m_window->project().find(out.id)->flag("allLayers"));
        m_window->selectAction(clean.id);
        bool warned = false;
        for (QLabel *l : form->findChildren<QLabel *>())
            warned |= l->isVisible() && l->text().contains(QLatin1String("Warning")) && l->text().contains(QLatin1String("no question asked"));
        QVERIFY(warned);
        m_pgm->clearReceived();
        m_window->trigger(clean.id, Verb::Execute);
        QVERIFY(waitFor(m_pgm, 9));
        QCOMPARE(m_pgm->receivedNormalized().at(3), QStringLiteral("N SCENE CLEANUP"));

        // Clean Up All Channels: asks; both channels' renderers; On Air too.
        auto *all = m_window->findChild<QAction *>(QStringLiteral("cleanUpAllChannels"));
        QVERIFY(all);
        int asked = 0;
        m_window->confirmCleanup = [&asked] {
            ++asked;
            return false;
        };
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        all->trigger();
        QTest::qWait(200);
        QCOMPARE(asked, 1);
        QVERIFY(m_pgm->received().isEmpty() && m_pvw->received().isEmpty());
        m_window->setOnAir(true);
        QVERIFY(all->isEnabled());
        m_window->confirmCleanup = [&asked] {
            ++asked;
            return true;
        };
        all->trigger();
        QVERIFY(waitFor(m_pgm, 9));
        QVERIFY(waitFor(m_pvw, 9));
        QCOMPARE(m_pgm->receivedNormalized(), m_pvw->receivedNormalized());
        QCOMPARE(m_pgm->receivedNormalized(), QStringList(cleanupCommands().replaceInStrings(QRegularExpression(QStringLiteral("^")), QStringLiteral("N "))));
        m_window->setOnAir(false);
        m_window->confirmCleanup = {};
        m_window->setLiveEdits(false);
    }

    void aboutBox()
    {
        QAction *about = m_window->findChild<QAction *>(QStringLiteral("aboutAction"));
        QVERIFY(about);
        QVERIFY(about->text().contains(QLatin1String("About OBC Control")));
        const QString text = obc::aboutText(QStringLiteral("OBC Control"));
        QVERIFY(text.contains(QLatin1String("Integra OBC Control " OBC_VERSION)));
        QVERIFY(text.contains(QLatin1String("GNU General Public License")));
    }

    // Notes C1.4: On Air = execution only; a member runs its whole group.
    void onAirExecutionOnly()
    {
        const auto command = [](const QString &name, GridRect at) {
            Action a = Action::create(ActionType::Command, name);
            a.setStr("commands", name);
            a.placed = true;
            a.layout = at;
            return a;
        };
        Project p = Project::createDefault();
        Action x = command(QStringLiteral("X"), {0, 0, 1, 1});
        Action g = Action::create(ActionType::Group, QStringLiteral("G"));
        g.placed = true;
        g.layout = {0, 1, 2, 2};
        Action k = command(QStringLiteral("K"), {0, 0, 1, 1});
        Action k2 = command(QStringLiteral("K2"), {1, 0, 1, 1});
        g.children << k << k2;
        p.tabs[0].actions << x << g;
        const QString path = m_dir.filePath(QStringLiteral("onair.obcctl"));
        QVERIFY(p.save(path));
        m_window->resize(1300, 800);
        QVERIFY(m_window->openProject(path));
        QTest::qWait(50);
        ActionCanvas *c = canvas();
        QDockWidget *dock = m_window->formDock();
        QToolButton *button = m_window->onAirButton();
        QVERIFY(button);
        QVERIFY(dock->isVisible());
        QVERIFY(button->styleSheet().isEmpty());
        const int dockWidth = dock->width();

        // Off air: a member click runs the member alone.
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, tile(k2.id).center());
        QVERIFY(waitFor(m_pgm, 1));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N K2")});

        m_window->setOnAir(true);
        // The editor is hidden and cannot be brought back; the button is red like the editor's.
        QVERIFY(!dock->isVisible());
        QVERIFY(!dock->toggleViewAction()->isEnabled());
        QVERIFY(button->styleSheet().contains(QStringLiteral("#c50f1f")));
        // Every editing entry of the menus is off; execution and opening stay.
        QStringList off, on;
        for (QAction *a : m_window->findChildren<QAction *>()) {
            const QString t = a->text().section(u'\t', 0, 0);
            if (t.isEmpty())
                continue;
            (a->isEnabled() ? on : off) << t;
        }
        for (const char *t : {"&New project", "&New action", "D&uplicate", "&Delete", "&New tab", "&Rename tab…", "&Delete tab", "Sort by &name", "Sort by &type"})
            QVERIFY2(off.contains(QString::fromUtf8(t)) && !on.contains(QString::fromUtf8(t)), t);
        for (const char *t : {"E&xecute", "&Preview", "&Open…", "&Save", "&Renderers && Channels…"})
            QVERIFY2(on.contains(QString::fromUtf8(t)), t);
        // The verbs follow the selected action (its whole group On Air): commands have no
        // Continue, Update or Out.
        for (const char *t : {"&Continue", "&Update", "&Out"})
            QVERIFY2(off.contains(QString::fromUtf8(t)) && !on.contains(QString::fromUtf8(t)), t);
        // The block menu offers execution only.
        QStringList menuItems;
        QTimer::singleShot(100, this, [&menuItems] {
            if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                for (QAction *a : m->actions())
                    if (!a->isSeparator())
                        menuItems << a->text();
                m->close();
            }
        });
        {
            const QPoint at(head(k.id).center().x(), head(k.id).top() + 6);
            QContextMenuEvent e(QContextMenuEvent::Mouse, at, c->viewport()->mapToGlobal(at));
            QApplication::sendEvent(c->viewport(), &e);
        }
        // Notes C2.1: no menu at all On Air.
        QTest::qWait(250);
        QVERIFY2(menuItems.isEmpty(), qPrintable(menuItems.join(u',')));
        // Double-click does not open the editor; Delete, drag and resize change nothing.
        QTest::mouseDClick(c->viewport(), Qt::LeftButton, {}, QPoint(tile(x.id).center().x(), tile(x.id).top() + 8));
        QVERIFY(!dock->isVisible());
        m_window->selectAction(x.id);
        QTest::keyClick(c, Qt::Key_Delete);
        QCOMPARE(c->count(), 2);
        drag(QPoint(tile(x.id).center().x(), tile(x.id).top() + 8), cellCenter(3, 0));
        QCOMPARE(cells(x.id), (GridRect{0, 0, 1, 1}));
        drag(QPoint(tile(k.id).center().x(), tile(k.id).top() + 8), cellCenter(4, 0));
        QCOMPARE(m_window->project().find(g.id)->children.size(), 2);
        QVERIFY(!c->isDragging());
        QVERIFY(!m_window->resizeAction(x.id, QSize(2, 1)));
        QVERIFY(!m_window->moveIntoGroup(x.id, g.id));
        // The editor's writes are refused too (it is hidden; this guards the path).
        Action renamed = *m_window->project().find(x.id);
        renamed.name = QStringLiteral("Renamed");
        m_window->form()->setAction(renamed);
        emit m_window->form()->edited();
        QCOMPARE(m_window->project().find(x.id)->name, QStringLiteral("X"));
        QVERIFY(!m_window->isWindowModified());

        // On Air: a member click, Enter on a member and a member's verb run the whole group.
        m_pgm->clearReceived();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, tile(k2.id).center());
        QVERIFY(waitFor(m_pgm, 2));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N K"), QStringLiteral("N K2")}));
        m_pgm->clearReceived();
        m_window->selectAction(k.id);
        QTest::keyClick(c, Qt::Key_Return);
        QVERIFY(waitFor(m_pgm, 2));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N K"), QStringLiteral("N K2")}));
        m_pgm->clearReceived();
        m_window->trigger(k2.id, Verb::Execute);
        QVERIFY(waitFor(m_pgm, 2));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N K"), QStringLiteral("N K2")}));
        // A top-level action still runs alone.
        m_pgm->clearReceived();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, tile(x.id).center());
        QVERIFY(waitFor(m_pgm, 1));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N X")});

        // Leaving On Air: the editor comes back at its size, the button loses its red.
        m_window->setOnAir(false);
        QTRY_VERIFY(dock->isVisible());
        QVERIFY(dock->toggleViewAction()->isEnabled());
        QVERIFY(button->styleSheet().isEmpty());
        QTRY_COMPARE(dock->width(), dockWidth);
        m_pgm->clearReceived();
        QTest::mouseClick(c->viewport(), Qt::LeftButton, {}, tile(k2.id).center());
        QVERIFY(waitFor(m_pgm, 1));
        QTest::qWait(100);
        QCOMPARE(m_pgm->receivedNormalized(), QStringList{QStringLiteral("N K2")});
        // An editor closed before On Air stays closed after it.
        dock->hide();
        m_window->setOnAir(true);
        m_window->setOnAir(false);
        QVERIFY(!dock->isVisible());
        dock->show();
        m_window->resize(1100, 700);
    }

    void restApi()
    {
        // Notes C3a: Settings → REST API… in the window; the status bar shows it; a PUT of
        // field values reaches the project, the tile and the editor like a tile edit.
        Project p = Project::createDefault();
        Action t = Action::create(ActionType::Template, QStringLiteral("Rest lower"));
        setContainerNames(t, {QStringLiteral("G")}, "controlObject");
        TemplateField f;
        f.id = QStringLiteral("name");
        f.type = QStringLiteral("text");
        setTemplateFields(t, {f});
        setTemplateValue(t, f.id, QStringLiteral("old"));
        p.tabs[0].actions << t;
        const QString path = m_dir.filePath(QStringLiteral("rest.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_window->selectAction(t.id);
        QAction *menuItem = m_window->findChild<QAction *>(QStringLiteral("restApiAction"));
        QVERIFY(menuItem);
        QVERIFY(!m_window->restIndicator()->isVisible()); // off by default
        QVERIFY(!m_window->restServer()->isRunning());

        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 port = probe.serverPort();
        probe.close();
        RestSettings rs;
        rs.enabled = true;
        rs.port = port;
        m_window->applyRestSettings(rs);
        QVERIFY(m_window->restServer()->isRunning());
        QVERIFY(m_window->restIndicator()->isVisible());
        QVERIFY(m_window->restIndicator()->text().contains(QStringLiteral(":%1").arg(port)));
        QVERIFY(RestSettings::load(*openSettings()) == rs); // stored in the settings

        QNetworkAccessManager net;
        QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1/api/actions/Rest%20lower/fields").arg(port)));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
        QNetworkReply *r = net.put(req, QByteArray(R"({"name":"from REST"})"));
        QVERIFY(QTest::qWaitFor([r] { return r->isFinished(); }, 5000));
        QCOMPARE(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        r->deleteLater();
        QCOMPARE(templateValues(*m_window->project().find(t.id)).value(QStringLiteral("name")), QStringLiteral("from REST"));
        QVERIFY(m_window->isWindowModified());
        TemplateFieldsForm *tf = canvas()->tileForm(t.id);
        QVERIFY(tf);
        QCOMPARE(tf->value(QStringLiteral("name")), QStringLiteral("from REST"));
        // The log names the source.
        auto *dock = m_window->findChild<QDockWidget *>(QStringLiteral("logDock"));
        QVERIFY(dock);
        auto *log = qobject_cast<QTreeWidget *>(dock->widget());
        QVERIFY(log);
        bool restRow = false;
        for (int i = 0; i < log->topLevelItemCount(); ++i)
            restRow |= log->topLevelItem(i)->text(2) == QLatin1String("REST") && log->topLevelItem(i)->text(1) == QLatin1String("Rest lower");
        QVERIFY(restRow);

        // A port already taken: the indicator says so.
        QTcpServer busy;
        QVERIFY(busy.listen(QHostAddress::LocalHost, 0));
        rs.port = busy.serverPort();
        m_window->applyRestSettings(rs);
        QVERIFY(!m_window->restServer()->isRunning());
        QVERIFY(m_window->restIndicator()->isVisible());
        QVERIFY(m_window->restIndicator()->text().contains(QLatin1String("failed")));
        QVERIFY(!m_window->restIndicator()->toolTip().isEmpty());
        // Off: hidden.
        rs.enabled = false;
        m_window->applyRestSettings(rs);
        QVERIFY(!m_window->restIndicator()->isVisible());
        QVERIFY(!m_window->restServer()->isRunning());
    }

    void webPanel()
    {
        // Notes C4: Settings → Remote Access… with the web panel (enabled, password as a
        // salted hash, mismatch refused), the status bar's address, Open Web Panel in
        // Browser (the opener replaced: no browser starts), a click through the panel running
        // the whole group as On Air, a field value from the panel reaching the window, the
        // window's changes reaching the panel, and the panel off again.
        Project p = Project::createDefault();
        Action tplA = Action::create(ActionType::Template, QStringLiteral("Web lower"));
        setContainerNames(tplA, {QStringLiteral("G")}, "controlObject");
        TemplateField tf0;
        tf0.id = QStringLiteral("name");
        tf0.type = QStringLiteral("text");
        setTemplateFields(tplA, {tf0});
        setTemplateValue(tplA, tf0.id, QStringLiteral("old"));
        Action g = Action::create(ActionType::Group, QStringLiteral("Web group"));
        Action a1 = Action::create(ActionType::Command, QStringLiteral("W1"));
        a1.setStr("commands", QStringLiteral("WEB ONE"));
        Action a2 = Action::create(ActionType::Command, QStringLiteral("W2"));
        a2.setStr("commands", QStringLiteral("WEB TWO"));
        g.children << a1 << a2;
        p.tabs[0].actions << tplA << g;
        const QString path = m_dir.filePath(QStringLiteral("web.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_window->setOnAir(false);
        QAction *menuItem = m_window->findChild<QAction *>(QStringLiteral("restApiAction"));
        QVERIFY(menuItem);
        QVERIFY(menuItem->text().contains(QStringLiteral("Remote")));
        QAction *openWeb = m_window->findChild<QAction *>(QStringLiteral("openWebPanel"));
        QVERIFY(openWeb);
        QVERIFY(!openWeb->isEnabled());
        QVERIFY(!m_window->webIndicator()->isVisible());

        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 port = probe.serverPort();
        probe.close();
        RestSettings start;
        start.port = port;
        const QString password = QStringLiteral("throwaway-gui-%1").arg(QRandomGenerator::global()->generate());
        {
            RestDialog d(start, QStringLiteral("Not running."));
            auto *web = d.findChild<QCheckBox *>(QStringLiteral("webEnabled"));
            auto *protect = d.findChild<QCheckBox *>(QStringLiteral("webProtect"));
            auto *pw = d.findChild<QLineEdit *>(QStringLiteral("webPassword"));
            auto *again = d.findChild<QLineEdit *>(QStringLiteral("webPasswordConfirm"));
            auto *buttons = d.findChild<QDialogButtonBox *>();
            QVERIFY(web && protect && pw && again && buttons);
            QVERIFY(!web->isChecked()); // off by default
            QVERIFY(!protect->isEnabled());
            web->setChecked(true);
            QVERIFY(protect->isEnabled());
            QVERIFY(!pw->isEnabled());
            protect->setChecked(true);
            QVERIFY(pw->isEnabled());
            QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled()); // no password yet
            pw->setText(password);
            again->setText(password + u'x');
            QVERIFY(!buttons->button(QDialogButtonBox::Ok)->isEnabled());
            QVERIFY(d.problem().contains(QStringLiteral("differ")));
            again->setText(password);
            QVERIFY(buttons->button(QDialogButtonBox::Ok)->isEnabled());
            QCOMPARE(pw->echoMode(), QLineEdit::Password);
            const RestSettings chosen = d.settings();
            QVERIFY(chosen.webEnabled);
            QVERIFY(!chosen.enabled); // REST stays off
            QVERIFY(chosen.webPasswordProtected);
            QVERIFY(!chosen.webPasswordHash.contains(password));
            QVERIFY(webauth::verifyPassword(password, chosen.webPasswordHash));
            start = chosen;
        }
        {
            // Reopened: the password is kept unless a new one is typed.
            RestDialog d(start, QString());
            QVERIFY(d.problem().isEmpty());
            QCOMPARE(d.settings().webPasswordHash, start.webPasswordHash);
            QVERIFY(d.findChild<QLabel *>(QStringLiteral("webPasswordState"))->text().contains(QStringLiteral("hash")));
        }
        m_window->applyRestSettings(start);
        QVERIFY(m_window->restServer()->webRunning());
        QVERIFY(!m_window->restServer()->restRunning());
        QVERIFY(!m_window->restIndicator()->isVisible());
        QVERIFY(m_window->webIndicator()->isVisible());
        const QString url = QStringLiteral("http://127.0.0.1:%1/panel/").arg(port);
        QVERIFY(m_window->webIndicator()->text().contains(url));
        QVERIFY(m_window->webIndicator()->toolTip().contains(QStringLiteral("password")));
        QVERIFY(openWeb->isEnabled());
        QUrl opened;
        m_window->urlOpener = [&opened](const QUrl &u) { opened = u; };
        openWeb->trigger();
        QCOMPARE(opened, QUrl(url));
        // Stored: the hash, never the password.
        QVERIFY(RestSettings::load(*openSettings()) == start);
        {
            auto s = openSettings();
            s->sync();
            QFile f(s->fileName());
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray text = f.readAll();
            QVERIFY(text.contains("pbkdf2-sha256"));
            QVERIFY(!text.contains(password.toUtf8()));
        }

        // Through the panel: login, the project as the window has it, a click on a group member.
        QNetworkAccessManager net;
        const auto call = [&](const QByteArray &method, const QString &path, const QByteArray &body, const QByteArray &cookie,
                              QByteArray *setCookie = nullptr) {
            QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(port).arg(path)));
            req.setRawHeader("X-OBC-Panel", "1");
            req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
            req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
            if (!cookie.isEmpty())
                req.setRawHeader("Cookie", cookie);
            if (!body.isEmpty())
                req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
            QNetworkReply *r = net.sendCustomRequest(req, method, body);
            if (!QTest::qWaitFor([r] { return r->isFinished(); }, 10000))
                return QPair<int, QByteArray>{0, {}};
            if (setCookie)
                *setCookie = r->rawHeader("Set-Cookie");
            r->deleteLater();
            return QPair<int, QByteArray>{r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll()};
        };
        QCOMPARE(call("GET", QStringLiteral("/panel/api/project"), {}, {}).first, 401);
        QByteArray set;
        QCOMPARE(call("POST", QStringLiteral("/panel/api/login"), QJsonDocument(QJsonObject{{QStringLiteral("password"), password}}).toJson(), {}, &set).first, 200);
        const QByteArray cookie = set.left(set.indexOf(';'));
        auto project = call("GET", QStringLiteral("/panel/api/project"), {}, cookie);
        QCOMPARE(project.first, 200);
        const QJsonObject model = QJsonDocument::fromJson(project.second).object();
        QCOMPARE(model.value(QStringLiteral("title")).toString(), QStringLiteral("web"));
        QVERIFY(project.second.contains("Web lower"));

        // A group with two members: the panel's click on the second runs both.
        const quint64 rev = m_window->restServer()->webPanel()->revision();
        QVERIFY(m_window->openProject(path));
        QVERIFY(QTest::qWaitFor([&] { return m_window->restServer()->webPanel()->revision() > rev; }, 3000)); // a reload reaches the panel
        m_window->setOnAir(false); // the panel runs groups whole whatever the window's mode
        m_pgm->clearReceived();
        QCOMPARE(call("POST", QStringLiteral("/panel/api/actions/%1/execute").arg(a2.id), {}, cookie).first, 200);
        QCOMPARE(m_pgm->receivedNormalized(), (QStringList{QStringLiteral("N WEB ONE"), QStringLiteral("N WEB TWO")}));
        auto *dock = m_window->findChild<QDockWidget *>(QStringLiteral("logDock"));
        auto *log = qobject_cast<QTreeWidget *>(dock->widget());
        bool webRow = false;
        for (int i = 0; i < log->topLevelItemCount(); ++i)
            webRow |= log->topLevelItem(i)->text(2) == QLatin1String("Web") && log->topLevelItem(i)->text(1) == QLatin1String("Web group");
        QVERIFY(webRow);

        // A tile field from the panel reaches the window's project and tile.
        const Action *tpl = m_window->project().findByName(QStringLiteral("Web lower"));
        QVERIFY(tpl);
        const QString tid = tpl->id;
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/actions/%1/fields").arg(tid), R"({"name":"from the web"})", cookie).first, 200);
        QCOMPARE(templateValues(*m_window->project().find(tid)).value(QStringLiteral("name")), QStringLiteral("from the web"));
        QVERIFY(m_window->isWindowModified());
        TemplateFieldsForm *tf = canvas()->tileForm(tid);
        QVERIFY(tf);
        QCOMPARE(tf->value(QStringLiteral("name")), QStringLiteral("from the web"));
        // With the edits shown on the renderer, the panel's value is sent like a tile edit.
        m_window->setLiveEdits(true);
        QCOMPARE(m_window->livePreview()->pendingCount(), 0);
        QCOMPARE(call("PUT", QStringLiteral("/panel/api/actions/%1/fields").arg(tid), R"({"name":"live from the web"})", cookie).first, 200);
        QCOMPARE(m_window->livePreview()->pendingCount(), 1);
        m_window->setLiveEdits(false);
        // The window's mode change reaches the panel.
        const quint64 rev2 = m_window->restServer()->webPanel()->revision();
        m_window->setOnAir(true);
        QVERIFY(QTest::qWaitFor([&] { return m_window->restServer()->webPanel()->revision() > rev2; }, 3000));
        QCOMPARE(QJsonDocument::fromJson(call("GET", QStringLiteral("/panel/api/project"), {}, cookie).second).object()
                     .value(QStringLiteral("windowMode")).toString(), QStringLiteral("onair"));
        m_window->setOnAir(false);

        // Off: hidden, the menu item disabled, the server stopped.
        RestSettings off = start;
        off.webEnabled = false;
        m_window->applyRestSettings(off);
        QVERIFY(!m_window->webIndicator()->isVisible());
        QVERIFY(!openWeb->isEnabled());
        QVERIFY(!m_window->restServer()->isRunning());
    }

    void linkedActions()
    {
        // Notes C3b: Duplicate as linked, edits through the editor and a tile reaching every
        // copy (also on another tab and inside a group), the editor's link row and Unlink,
        // the block menu, a delete leaving one copy unlinked, groups not linkable.
        Project p = Project::createDefault();
        Action t = Action::create(ActionType::Template, QStringLiteral("Linked lower"));
        setContainerNames(t, {QStringLiteral("G")}, "controlObject");
        TemplateField f;
        f.id = QStringLiteral("name");
        f.type = QStringLiteral("text");
        setTemplateFields(t, {f});
        setTemplateValue(t, f.id, QStringLiteral("one"));
        t.shortcut = QStringLiteral("Ctrl+7");
        Action g = Action::create(ActionType::Group, QStringLiteral("Box"));
        g.layout = GridRect{0, 2, 3, 3};
        g.placed = true;
        p.tabs[0].actions << t << g;
        Tab two;
        two.name = QStringLiteral("Two");
        p.tabs << two;
        const QString path = m_dir.filePath(QStringLiteral("linked.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_window->selectAction(t.id);

        const QString b = m_window->duplicateLinked(t.id);
        QVERIFY(!b.isEmpty());
        const Action *pb = m_window->project().find(b);
        QCOMPARE(pb->name, QStringLiteral("Linked lower")); // no " copy": it is the same action
        QVERIFY(pb->shortcut.isEmpty());
        QCOMPARE(pb->link, m_window->project().find(t.id)->link);
        QVERIFY(!(pb->layout == m_window->project().find(t.id)->layout));
        QCOMPARE(m_window->selectedId(), b);
        QVERIFY(m_window->isWindowModified());
        // A third copy moved into the group, a fourth on the second tab.
        const QString c = m_window->duplicateLinked(t.id);
        QVERIFY(m_window->moveIntoGroup(c, g.id));
        const QString d = m_window->duplicateLinked(t.id);
        {
            // To the second tab: taken out and put there as the user would drag it (tab
            // moves are not a window feature; the project is edited and reopened).
            Project q = m_window->project();
            Action moved;
            for (int i = 0; i < q.tabs[0].actions.size(); ++i)
                if (q.tabs[0].actions[i].id == d)
                    moved = q.tabs[0].actions.takeAt(i);
            q.tabs[1].actions << moved;
            QVERIFY(q.save(path));
            QVERIFY(m_window->openProject(path));
        }
        QCOMPARE(links::otherCount(m_window->project(), t.id), 3);

        // The editor shows the link and edits every copy.
        m_window->selectAction(b);
        ActionForm *form = m_window->form();
        QVERIFY(form->linkLabel()->isVisibleTo(form));
        QCOMPARE(form->linkLabel()->text(), QStringLiteral("Linked with 3 others"));
        QLineEdit *name = form->findChild<QLineEdit *>();
        name->selectAll();
        QTest::keyClicks(name, QStringLiteral("Shared"));
        for (const QString &id : {t.id, b, c, d})
            QCOMPARE(m_window->project().find(id)->name, QStringLiteral("Shared"));
        QCOMPARE(m_window->canvas(0)->action(c)->name, QStringLiteral("Shared")); // the tiles too (inside the group)
        QCOMPARE(m_window->canvas(1)->action(d)->name, QStringLiteral("Shared")); // and on the other tab
        QCOMPARE(m_window->project().find(t.id)->shortcut, QStringLiteral("Ctrl+7")); // its own

        // A tile edit on one copy reaches the others' tiles.
        m_window->selectAction(t.id);
        ActionCanvas *cv = canvas();
        TemplateFieldsForm *tf = cv->tileForm(t.id);
        QVERIFY(tf);
        auto *edit = qobject_cast<QLineEdit *>(tf->editor(QStringLiteral("name")));
        QVERIFY(edit);
        edit->setFocus();
        edit->selectAll();
        QTest::keyClicks(edit, QStringLiteral("two"));
        for (const QString &id : {t.id, b, c, d})
            QCOMPARE(templateValues(*m_window->project().find(id)).value(QStringLiteral("name")), QStringLiteral("two"));
        QCOMPARE(cv->tileForm(b)->value(QStringLiteral("name")), QStringLiteral("two"));
        QCOMPARE(edit->text(), QStringLiteral("two")); // the edited field is left alone

        // Unlink in the editor.
        m_window->selectAction(c);
        QVERIFY(form->unlinkButton()->isEnabled());
        form->unlinkButton()->click();
        QVERIFY(m_window->project().find(c)->link.isEmpty());
        QCOMPARE(links::otherCount(m_window->project(), t.id), 2);
        QVERIFY(!form->linkLabel()->isVisibleTo(form));
        name = form->findChild<QLineEdit *>();
        name->selectAll();
        QTest::keyClicks(name, QStringLiteral("Alone"));
        QCOMPARE(m_window->project().find(t.id)->name, QStringLiteral("Shared"));

        // Delete two of the three linked: the last one is no longer linked.
        m_window->selectAction(b);
        QTest::keyClick(canvas(), Qt::Key_Delete);
        QVERIFY(!m_window->project().find(b));
        QCOMPARE(links::otherCount(m_window->project(), t.id), 1);
        m_window->selectAction(t.id);
        QCOMPARE(form->linkLabel()->text(), QStringLiteral("Linked with 1 other"));
        m_window->selectAction(d);
        QTest::keyClick(canvas(), Qt::Key_Delete);
        QVERIFY(!m_window->project().find(d));
        QVERIFY(m_window->project().find(t.id)->link.isEmpty());
        m_window->selectAction(t.id);
        QVERIFY(!form->linkLabel()->isVisibleTo(form));
        // A group is not linked: the window refuses, the block menu does not offer it.
        QVERIFY(m_window->duplicateLinked(g.id).isEmpty());
        QAction *menuItem = m_window->findChild<QAction *>(QStringLiteral("duplicateLinked"));
        QVERIFY(menuItem);
        // On Air: nothing is linked or unlinked.
        m_window->setOnAir(true);
        QVERIFY(!menuItem->isEnabled());
        QVERIFY(m_window->duplicateLinked(t.id).isEmpty());
        m_window->setOnAir(false);
        QVERIFY(menuItem->isEnabled());
    }

    // The Actions menu's verbs: enabled only for a selected action that has them.
    void verbMenuFollowsSelection()
    {
        Project p = Project::createDefault();
        Action take = Action::create(ActionType::SceneLoader, QStringLiteral("Take"));
        take.setStr("scene", QStringLiteral("show/lower"));
        Action text = Action::create(ActionType::Text, QStringLiteral("Name"));
        Action tpl = Action::create(ActionType::Template, QStringLiteral("Lower"));
        tpl.setStr("contOp", QString());
        p.tabs[0].actions << take << text << tpl;
        const QString path = m_dir.filePath(QStringLiteral("verbs.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        const auto enabled = [this] {
            QStringList out;
            for (const char *v : {"Execute", "Continue", "Update", "Out", "Preview"}) {
                QAction *a = m_window->findChild<QAction *>(QStringLiteral("verb:") + QString::fromLatin1(v));
                if (a && a->isEnabled())
                    out << QString::fromLatin1(v);
            }
            return out;
        };
        canvas()->selectId(QString());
        m_window->updateVerbActions();
        QCOMPARE(m_window->selectedId(), QString());
        QCOMPARE(enabled(), QStringList());
        m_window->selectAction(take.id);
        QCOMPARE(enabled(), (QStringList{QStringLiteral("Execute"), QStringLiteral("Continue"), QStringLiteral("Out"), QStringLiteral("Preview")}));
        m_window->selectAction(text.id);
        QCOMPARE(enabled(), (QStringList{QStringLiteral("Execute"), QStringLiteral("Update"), QStringLiteral("Preview")}));
        // A template without an On Continue operation has no Continue.
        m_window->selectAction(tpl.id);
        QCOMPARE(enabled(), (QStringList{QStringLiteral("Execute"), QStringLiteral("Update"), QStringLiteral("Out"), QStringLiteral("Preview")}));
        // A disabled entry does nothing (no command is sent).
        m_pgm->clearReceived();
        m_window->findChild<QAction *>(QStringLiteral("verb:Continue"))->trigger();
        QTest::qWait(100);
        QVERIFY(m_pgm->received().isEmpty());
    }

    // The Template's Director is the Director action's picker: Refresh reads the template
    // scene's directors through the Preview renderer; a typed name still works.
    void templateDirectorPicker()
    {
        Project p = Project::createDefault();
        Action t = Action::create(ActionType::Template, QStringLiteral("Lower"));
        t.setStr("scene", QStringLiteral("show/tpl"));
        p.tabs[0].actions << t;
        const QString path = m_dir.filePath(QStringLiteral("tpldirector.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        m_pvw->setReply(QStringLiteral("SCENE LOAD SCENE*show/tpl"), QStringLiteral("#15"));
        m_pvw->setReply(QStringLiteral("#15*STAGE GET_ALL_DIRECTORS"), QStringLiteral("{#30 0 In} {#31 1 Out} "));
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        m_window->selectAction(t.id);
        ActionForm *form = m_window->form();
        QComboBox *combo = form->templateDirectorCombo();
        QVERIFY(combo->isVisible() && combo->isEditable());
        QPushButton *refresh = nullptr;
        for (QPushButton *pb : form->findChildren<QPushButton *>(QStringLiteral("templateDirectorsRefresh")))
            if (pb->isVisible())
                refresh = pb;
        QVERIFY(refresh);
        QTest::mouseClick(refresh, Qt::LeftButton);
        QTRY_COMPARE(combo->count(), 3);
        QCOMPARE(combo->itemText(1), QStringLiteral("In"));
        QVERIFY2(form->templateStatus()->text().contains(QLatin1String("2 directors")), qPrintable(form->templateStatus()->text()));
        QVERIFY(m_pgm->received().isEmpty());
        for (const QString &c : m_pvw->receivedNormalized())
            QVERIFY2(!c.contains(QLatin1String("SET_OBJECT")), qPrintable(c));
        combo->setCurrentIndex(2);
        QCOMPARE(m_window->project().find(t.id)->str("director"), QStringLiteral("Out"));
        combo->setCurrentIndex(0);
        QCOMPARE(m_window->project().find(t.id)->str("director"), QString());
        combo->setEditText(QStringLiteral("Typed"));
        QCOMPARE(m_window->project().find(t.id)->str("director"), QStringLiteral("Typed"));
        // Another action and back: the list is kept, the typed name shown.
        m_window->selectAction(QString());
        m_window->selectAction(t.id);
        QCOMPARE(combo->count(), 3);
        QCOMPARE(combo->currentText(), QStringLiteral("Typed"));
    }

    void databaseIndicator()
    {
        QToolButton *db = m_window->databaseIndicator();
        QVERIFY(db->isVisible());
        QCOMPARE(db->text(), QStringLiteral("Database: offline"));
    }

    // F1 in OBC Control's own dialogs: the database login, the tab name, the field label.
    // CT§13: the Playlists tab next to Actions: playlists, pages (add, edit, duplicate, move,
    // delete), the operations by button and key, Advance after Take, the TL layers bar, On Air,
    // the keys dialog.
    void playlistsTab()
    {
        QTabWidget *main = m_window->mainTabs();
        QVERIFY(main);
        QCOMPARE(main->count(), 2);
        QCOMPARE(main->tabText(0), QStringLiteral("Actions"));
        QCOMPARE(main->tabText(1), QStringLiteral("Playlists"));
        QVERIFY(!main->tabIcon(0).isNull() && !main->tabIcon(1).isNull());
        PlaylistView *view = m_window->playlistView();
        const bool dockShown = !m_window->formDock()->isHidden();
        m_window->showPlaylists(true);
        QVERIFY(view->isVisible());
        // The page editor replaces the Action editor on this tab.
        QVERIFY(m_window->formDock()->isHidden());
        m_window->showPlaylists(false);
        QCOMPARE(!m_window->formDock()->isHidden(), dockShown);
        m_window->showPlaylists(true);
        QCOMPARE(obc::help::helpIdAt(view), QString::fromLatin1(obc::help::id::ControlPlaylists));
        // No playlist yet: the operations are off.
        QVERIFY(!view->opButton(PlaylistRunner::Op::Take)->isEnabled());
        QVERIFY(!view->addPageButton()->isEnabled());

        // A playlist (the name asked through the hook).
        view->askName = [](const QString &, QString *name) {
            *name = QStringLiteral("Evening show");
            return true;
        };
        view->findChild<QToolButton *>(QStringLiteral("newPlaylist"))->click();
        QCOMPARE(m_window->project().playlists.size(), 1);
        QCOMPARE(view->playlistCombo()->currentText(), QStringLiteral("Evening show"));
        QVERIFY(m_window->isWindowModified());

        // An empty page, its template typed in the page editor.
        const QString p1 = view->addPage();
        QVERIFY(!p1.isEmpty());
        QCOMPARE(view->selectedPageId(), p1);
        QCOMPARE(view->numberEdit()->text(), QStringLiteral("1000"));
        QVERIFY(view->pageForm()->hasAction());
        ScenePathEdit *scene = view->pageForm()->templateSceneEdit();
        QVERIFY(scene->isVisible());
        scene->lineEdit()->setFocus();
        QTest::keyClicks(scene->lineEdit(), QStringLiteral("show/lower"));
        QTRY_COMPARE(m_window->project().playlists[0].pages[0].data.value(QStringLiteral("scene")).toString(), QStringLiteral("show/lower"));
        // Page mode: the Action editor's Type combo stays hidden (it was once shown unlaid out, 640x480, over the page).
        for (QComboBox *c : view->pageForm()->findChildren<QComboBox *>())
            if (c->count() && c->itemText(0) == QLatin1String("Scene Loader"))
                QVERIFY(!c->isVisible());
        view->numberEdit()->selectAll();
        QTest::keyClicks(view->numberEdit(), QStringLiteral("101"));
        QTest::keyClicks(view->descriptionEdit(), QStringLiteral("Anna Smith"));
        QCOMPARE(m_window->project().playlists[0].pages[0].number, QStringLiteral("101"));
        QCOMPARE(m_window->project().playlists[0].pages[0].description, QStringLiteral("Anna Smith"));
        QCOMPARE(view->pageTree()->topLevelItem(0)->text(1), QStringLiteral("101"));
        QCOMPARE(view->pageTree()->topLevelItem(0)->text(4), QStringLiteral("lower"));
        // Duplicate (after it, the next number), an empty page, move, delete.
        const QString p2 = view->duplicatePage();
        QCOMPARE(m_window->project().playlists[0].pages[1].id, p2);
        QCOMPARE(m_window->project().playlists[0].pages[1].number, QStringLiteral("102"));
        const QString p3 = view->addPage();
        QCOMPARE(m_window->project().playlists[0].pages.size(), 3);
        QVERIFY(view->movePage(-1));
        QCOMPARE(m_window->project().playlists[0].pages[1].id, p3);
        QCOMPARE(view->selectedPageId(), p3);
        view->confirm = [](const QString &) { return true; };
        QVERIFY(view->deletePage());
        QCOMPARE(m_window->project().playlists[0].pages.size(), 2);
        QCOMPARE(view->selectedPageId(), p2); // the next page
        // New page: "Empty page" and the scenes already on the playlist (once each), never the
        // project's Template actions; a scene entry copies its first page's template.
        {
            Project &proj = const_cast<Project &>(m_window->project());
            Action tpl = Action::create(ActionType::Template, QStringLiteral("Logo template"));
            tpl.setStr("scene", QStringLiteral("show/logo"));
            proj.tabs[0].actions << tpl;
            QMenu *menu = view->addPageButton()->menu();
            emit menu->aboutToShow();
            QStringList texts;
            QAction *entry = nullptr;
            for (QAction *a : menu->actions())
                if (!a->isSeparator()) {
                    texts << a->text();
                    if (a->text() == QStringLiteral("show/lower"))
                        entry = a;
                }
            QCOMPARE(texts, (QStringList{QStringLiteral("Empty page"), QStringLiteral("show/lower")}));
            QVERIFY(entry);
            entry->trigger();
            QCOMPARE(m_window->project().playlists[0].pages.size(), 3);
            QCOMPARE(m_window->project().playlists[0].pages[2].description, QStringLiteral("lower"));
            QCOMPARE(m_window->project().playlists[0].pages[2].data.value(QStringLiteral("scene")).toString(), QStringLiteral("show/lower"));
            proj.tabs[0].actions.removeLast();
        }

        // Take by key on page 101: Program loads the scene; the cursor advances to 102, read on Preview.
        view->selectPage(p1);
        view->pageTree()->setFocus();
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        QTest::keyClick(view->pageTree(), Qt::Key_F10);
        QVERIFY(waitFor(m_pgm, 1));
        QVERIFY(m_pgm->receivedNormalized().contains(QStringLiteral("N RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower")));
        QTRY_COMPARE(view->pageTree()->topLevelItem(0)->text(6), QStringLiteral("ON AIR"));
        QTRY_COMPARE(view->selectedPageId(), p2);
        QTRY_COMPARE(view->pageTree()->topLevelItem(1)->text(7), QStringLiteral("PVW"));
        // Up = previous page (in the list), F12 = Take Out.
        QTest::keyClick(view->pageTree(), Qt::Key_Up);
        QCOMPARE(view->selectedPageId(), p1);
        QTest::keyClick(view->pageTree(), Qt::Key_F12);
        QTRY_COMPARE(view->pageTree()->topLevelItem(0)->text(6), QString());
        // Advance after Take off: the cursor stays.
        view->advanceCheck()->setChecked(false);
        QVERIFY(!m_window->project().playlists[0].advance);
        view->opButton(PlaylistRunner::Op::Take)->click();
        QTRY_COMPARE(view->pageTree()->topLevelItem(0)->text(6), QStringLiteral("ON AIR"));
        QCOMPARE(view->selectedPageId(), p1);
        // Take Out All.
        QVERIFY(view->opButton(PlaylistRunner::Op::OutAll)->isEnabled());
        view->opButton(PlaylistRunner::Op::OutAll)->click();
        QTRY_COMPARE(view->pageTree()->topLevelItem(0)->text(6), QString());
        // No Transition Logic page: Initialize is off, the bar says so.
        QVERIFY(!view->opButton(PlaylistRunner::Op::Initialize)->isEnabled());
        QVERIFY(view->layersBar()->text().contains(QStringLiteral("No Transition Logic layer")));

        // A Transition Logic page: the bar shows the layer on air.
        {
            const QString tree = QStringLiteral(" {1 200 lower 1 0 {1 0 #200*FUNCTION*Toggle}} {1/1 201 h 1} {1/1/1 202 current 1} {1/1/2 203 other 1}");
            m_pgm->setReply(QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1"), tree);
            Project &proj = const_cast<Project &>(m_window->project());
            Action tl = Action::create(ActionType::Template, QStringLiteral("Name TL"));
            tl.setStr("scene", QStringLiteral("show/name"));
            obc::control::tl::Info i;
            i.on = true;
            i.layer = QStringLiteral("lower");
            i.state = QStringLiteral("A");
            i.master = QStringLiteral("show/master");
            obc::control::tl::setInfo(tl, i);
            Page pg = playlist::fromTemplate(tl, QStringLiteral("200"));
            const QString tlId = playlist::add(proj.playlists[0], pg);
            view->reload();
            view->selectPage(tlId);
            QVERIFY(view->opButton(PlaylistRunner::Op::Initialize)->isEnabled());
            QVERIFY(view->opButton(PlaylistRunner::Op::Continue)->isEnabled());
            QVERIFY(view->pageTree()->currentItem()->text(5).contains(QStringLiteral("lower · A")));
            // The page editor hides the renderer layer rows of a TL template and shows its line.
            QVERIFY(view->pageForm()->tlInfoLabel()->isVisible());
            QVERIFY(view->runOp(PlaylistRunner::Op::Take));
            QTRY_VERIFY(view->layersBar()->text().contains(QStringLiteral("<b>lower</b>: A")));
            QVERIFY(view->layersBar()->text().contains(QStringLiteral("200 Name TL")));
            QVERIFY(view->runOp(PlaylistRunner::Op::Out));
            QTRY_VERIFY(view->layersBar()->text().contains(QStringLiteral("No Transition Logic layer")));
        }

        // On Air: no structure changes, values stay editable, ops run.
        m_window->setOnAir(true);
        QVERIFY(view->addPage().isEmpty());
        QVERIFY(!view->addPageButton()->isEnabled());
        QVERIFY(view->numberEdit()->isReadOnly());
        QVERIFY(!view->movePage(1));
        QVERIFY(view->opButton(PlaylistRunner::Op::Take)->isEnabled());
        m_window->setOnAir(false);
        QVERIFY(view->addPageButton()->isEnabled());

        // Settings → Playlist Keys…: Take on F5, then the defaults again.
        QCOMPARE(PlaylistView::key(PlaylistRunner::Op::Take), QKeySequence(Qt::Key_F10));
        {
            PlaylistKeysDialog d(m_window);
            QCOMPARE(obc::help::helpIdAt(&d), QString::fromLatin1(obc::help::id::ControlPlaylists));
            d.edit(PlaylistRunner::Op::Take)->setKeySequence(QKeySequence(Qt::Key_F5));
            d.store();
        }
        view->applyKeys();
        QCOMPARE(PlaylistView::key(PlaylistRunner::Op::Take), QKeySequence(Qt::Key_F5));
        QVERIFY(view->opButton(PlaylistRunner::Op::Take)->toolTip().contains(QStringLiteral("F5")));
        {
            PlaylistKeysDialog d(m_window);
            d.restoreDefaults();
            d.store();
        }
        view->applyKeys();
        QCOMPARE(PlaylistView::key(PlaylistRunner::Op::Take), QKeySequence(Qt::Key_F10));
        QVERIFY(menuAction(QStringLiteral("&Playlist Keys…")));

        // Saved with the project and read back.
        const QString path = m_dir.filePath(QStringLiteral("playlists.obcctl"));
        QVERIFY(m_window->project().save(path));
        Project back;
        QVERIFY(back.load(path));
        QCOMPARE(back.playlists.size(), 1);
        QCOMPARE(back.playlists[0].pages.size(), 4);
        QCOMPARE(back.playlists[0].name, QStringLiteral("Evening show"));

        // CT§13.1a groups: the selected pages into a group (Ctrl+G), a group row with its pages.
        Project &proj = const_cast<Project &>(m_window->project());
        {
            Playlist &pl0 = proj.playlists[0];
            const QString a = pl0.pages[0].id, b = pl0.pages[1].id;
            view->selectPage(a);
            view->pageItem(b)->setSelected(true);
            QCOMPARE(view->selectedPageIds(), (QStringList{a, b}));
            view->askName = [](const QString &, QString *name) {
                *name = QStringLiteral("Names");
                return true;
            };
            view->pageTree()->setFocus();
            QTest::keyClick(view->pageTree(), Qt::Key_G, Qt::ControlModifier);
            QCOMPARE(pl0.groups.size(), 1);
            const QString gid = pl0.groups[0].id;
            QTreeWidgetItem *gi = view->groupItem(gid);
            QVERIFY(gi);
            QCOMPARE(gi->childCount(), 2);
            QCOMPARE(gi->text(2), QStringLiteral("Names"));
            QCOMPARE(view->pageTree()->topLevelItemCount(), 3);
            QCOMPARE(view->selectedPageId(), a);
            // Collapsed with the project; the cursor moving into it opens it again.
            gi->setExpanded(false);
            QVERIFY(pl0.groups[0].collapsed);
            view->selectGroup(gid);
            QVERIFY(view->selectedPageId().isEmpty());
            QVERIFY(!view->opButton(PlaylistRunner::Op::Take)->isEnabled()); // a group row is no page
            view->selectPage(b);
            QVERIFY(view->groupItem(gid)->isExpanded());
            // Out of the group and back by the menu functions; Ctrl+Up at the group's top leaves it.
            QVERIFY(view->moveToGroup({}));
            QCOMPARE(pl0.page(b)->group, QString());
            QVERIFY(view->moveToGroup(gid));
            view->selectPage(a);
            QVERIFY(view->movePage(-1));
            QCOMPARE(pl0.page(a)->group, QString());
            QVERIFY(view->movePage(1));
            QCOMPARE(pl0.page(a)->group, gid);
            // A new page after a grouped page joins the group.
            const QString np = view->addPage();
            QCOMPARE(pl0.page(np)->group, gid);
            view->confirm = [](const QString &) { return true; };
            QVERIFY(view->deletePage());
            // Rename; Delete on the group row removes the group, not its pages.
            view->selectGroup(gid);
            QVERIFY(view->renameGroup(QStringLiteral("Guests")));
            QCOMPARE(view->groupItem(gid)->text(2), QStringLiteral("Guests"));
            const int pages = int(pl0.pages.size());
            view->pageTree()->setFocus();
            QTest::keyClick(view->pageTree(), Qt::Key_Delete);
            QVERIFY(pl0.groups.isEmpty());
            QCOMPARE(pl0.pages.size(), pages);
            QCOMPARE(view->pageTree()->topLevelItemCount(), pages);
        }

        // CT§13.1b sorting: a header click sorts the shown list, not the stored one; no drag then.
        {
            Playlist &pl0 = proj.playlists[0];
            const QStringList stored = [&] {
                QStringList ids;
                for (const Page &pg : pl0.pages)
                    ids << pg.id;
                return ids;
            }();
            emit view->pageTree()->header()->sectionClicked(2); // Description
            QCOMPARE(pl0.sortColumn, QStringLiteral("description"));
            QVERIFY(view->pageTree()->header()->isSortIndicatorShown());
            QCOMPARE(view->pageTree()->dragDropMode(), QAbstractItemView::NoDragDrop);
            const QStringList shown = playlist::order(pl0);
            for (int i = 0; i < shown.size(); ++i)
                QCOMPARE(view->pageTree()->topLevelItem(i)->data(1, Qt::UserRole + 1).toString(), shown[i]);
            QStringList after;
            for (const Page &pg : pl0.pages)
                after << pg.id;
            QCOMPARE(after, stored);
            view->selectPage(shown[0]);
            QVERIFY(!view->movePage(1));
            emit view->pageTree()->header()->sectionClicked(2); // descending
            QVERIFY(pl0.sortDescending);
            QCOMPARE(view->pageTree()->header()->sortIndicatorOrder(), Qt::DescendingOrder);
            emit view->pageTree()->header()->sectionClicked(2); // the stored order
            QCOMPARE(pl0.sortColumn, QString());
            QCOMPARE(view->pageTree()->dragDropMode(), QAbstractItemView::InternalMove);
            // "Sort Playlist By" stores the order.
            QMenu *sm = view->sortButton()->menu();
            emit sm->aboutToShow();
            QAction *byNumberDesc = nullptr;
            for (QAction *x : sm->actions())
                if (x->menu())
                    for (QAction *y : x->menu()->actions())
                        if (y->text() == QStringLiteral("Page, Descending"))
                            byNumberDesc = y;
            QVERIFY(byNumberDesc);
            byNumberDesc->trigger();
            QCOMPARE(pl0.pages.first().number, QStringLiteral("200"));
            QCOMPARE(pl0.sortColumn, QString());
        }

        // CT§13.1d Ctrl+C / Ctrl+V: a copy after the selected page with a new id and the next number;
        // Ctrl+X, then Ctrl+V in another playlist.
        {
            Playlist &pl0 = proj.playlists[0];
            const int n = int(pl0.pages.size());
            const QString src = pl0.pages[0].id;
            view->selectPage(src);
            view->pageTree()->setFocus();
            QTest::keyClick(view->pageTree(), Qt::Key_C, Qt::ControlModifier);
            QTest::keyClick(view->pageTree(), Qt::Key_V, Qt::ControlModifier);
            QCOMPARE(pl0.pages.size(), n + 1);
            QCOMPARE(pl0.pages[1].number, QStringLiteral("201"));
            QCOMPARE(pl0.pages[1].data, pl0.pages[0].data);
            QCOMPARE(view->selectedPageId(), pl0.pages[1].id);
            const QString cut = pl0.pages[1].id;
            QTest::keyClick(view->pageTree(), Qt::Key_X, Qt::ControlModifier);
            QCOMPARE(pl0.pages.size(), n);
            QVERIFY(!pl0.page(cut));
            view->askName = [](const QString &, QString *name) {
                *name = QStringLiteral("Late show");
                return true;
            };
            view->findChild<QToolButton *>(QStringLiteral("newPlaylist"))->click();
            QCOMPARE(view->playlistCombo()->currentText(), QStringLiteral("Late show"));
            const QStringList pasted = view->pastePages();
            QCOMPARE(pasted.size(), 1);
            QCOMPARE(proj.playlists[1].pages[0].number, QStringLiteral("1000"));
            QVERIFY(proj.playlists[1].pages[0].id != cut);
            // On Air: copy works, paste and cut are refused.
            m_window->setOnAir(true);
            QVERIFY(view->copyPages());
            QVERIFY(view->pastePages().isEmpty());
            QVERIFY(!view->cutPages());
            m_window->setOnAir(false);
            QVERIFY(view->deletePlaylist());
            view->selectPlaylist(proj.playlists[0].id);
        }

        // CT§13.1c the carousel: durations in the editor and the column, Start, the indicator,
        // stopped by Take Out All.
        {
            Playlist &pl0 = proj.playlists[0];
            view->selectPage(pl0.pages[0].id);
            view->pageDurationSpin()->setValue(2.5);
            QCOMPARE(pl0.pages[0].duration, 2.5);
            QCOMPARE(view->pageItem(pl0.pages[0].id)->text(8), QStringLiteral("2.5 s"));
            view->carouselDurationSpin()->setValue(0.5);
            QCOMPARE(pl0.carouselDuration, 0.5);
            QCOMPARE(view->pageItem(pl0.pages[1].id)->text(8), QStringLiteral("0.5 s"));
            view->loopCheck()->setChecked(false);
            QVERIFY(!pl0.carouselLoop);
            view->loopCheck()->setChecked(true);
            view->pageDurationSpin()->setValue(0);
            QVERIFY(view->carouselButton()->isEnabled());
            view->carouselButton()->click();
            QVERIFY(view->carouselButton()->isChecked());
            QVERIFY(view->carouselLabel()->text().contains(QStringLiteral("CAROUSEL")));
            QTRY_VERIFY(m_pgm->receivedNormalized().size() > 0);
            view->opButton(PlaylistRunner::Op::OutAll)->click();
            QTRY_VERIFY(!view->carouselButton()->isChecked());
            QVERIFY(view->carouselLabel()->text().isEmpty());
        }

        // The editing keys are configurable with the playlist keys.
        {
            PlaylistKeysDialog d(m_window);
            QVERIFY(d.edit(PlaylistView::EditKey::Copy));
            QCOMPARE(d.edit(PlaylistView::EditKey::Copy)->keySequence(), QKeySequence(Qt::CTRL | Qt::Key_C));
            d.edit(PlaylistView::EditKey::Carousel)->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_F10));
            d.store();
            view->applyKeys();
            QCOMPARE(PlaylistView::editKey(PlaylistView::EditKey::Carousel), QKeySequence(Qt::CTRL | Qt::Key_F10));
            QVERIFY(view->carouselButton()->toolTip().contains(QKeySequence(Qt::CTRL | Qt::Key_F10).toString(QKeySequence::NativeText)));
            d.restoreDefaults();
            d.store();
            view->applyKeys();
            QVERIFY(PlaylistView::editKey(PlaylistView::EditKey::Carousel).isEmpty());
        }

        // Delete the playlist.
        QVERIFY(view->deletePlaylist());
        QCOMPARE(m_window->project().playlists.size(), 0);
        m_window->showPlaylists(false);
        m_window->openProject(m_dir.filePath(QStringLiteral("show.obcctl")));
    }

    // Page editor: a chosen scene reads its first ControlObject and fields at once, and the
    // ControlObject's description becomes the page's (user request 2026-12-25).
    void pageSceneAutoRead()
    {
        Project p = Project::createDefault();
        const QString path = m_dir.filePath(QStringLiteral("autoread.obcctl"));
        QVERIFY(p.save(path));
        QVERIFY(m_window->openProject(path));
        PlaylistView *view = m_window->playlistView();
        m_window->showPlaylists(true);
        view->askName = [](const QString &, QString *name) {
            *name = QStringLiteral("Auto");
            return true;
        };
        view->findChild<QToolButton *>(QStringLiteral("newPlaylist"))->click();
        QVERIFY(!view->addPage().isEmpty());
        const QString C = QStringLiteral("#5*TREE*$Lower*FUNCTION*ControlObject");
        m_pvw->setReply(QStringLiteral("SCENE LOAD SCENE*show/auto"), QStringLiteral("#5"));
        m_pvw->setReply(QStringLiteral("#5*TREE GET_EX 1 1 0 1"),
                        QStringLiteral(" {1 4 Back -1 0 {1 0 #4*TRANSFORMATION}} {2 6 Lower 1 0 {1 0 #6*TRANSFORMATION #6*FUNCTION*ControlObject}}"
                                       " {2/1 7 Name -1 0 {1 0 #7*TRANSFORMATION GEOM*#8 #7*FUNCTION*ControlText}}"));
        m_pvw->setReply(C + QStringLiteral("*result GET"), QStringLiteral("name:#7*GEOM*FUSION_TEXT*UTF8_TEXT:text:::5:Name:location=2/1"));
        m_pvw->addReply(C + QStringLiteral("*result GET"), QStringLiteral("ANNA"));
        m_pvw->setReply(C + QStringLiteral("*description GET"), QStringLiteral("Lower third, one line"));
        ScenePathEdit *scene = view->pageForm()->templateSceneEdit();
        QVERIFY(scene->isVisible());
        scene->lineEdit()->setFocus();
        QTest::keyClicks(scene->lineEdit(), QStringLiteral("show/auto"));
        QTest::keyClick(scene->lineEdit(), Qt::Key_Return); // confirmed: no Read fields click
        QTRY_COMPARE(view->pageForm()->fieldsForm()->rowCount(), 1);
        QCOMPARE(view->pageForm()->controlObjectEdit()->lineEdit()->text(), QStringLiteral("$Lower"));
        QTRY_COMPARE(view->descriptionEdit()->text(), QStringLiteral("Lower third, one line"));
        QCOMPARE(m_window->project().playlists[0].pages[0].description, QStringLiteral("Lower third, one line"));
        // The Fields column: the values joined by "|".
        QTRY_COMPARE(view->pageTree()->topLevelItem(0)->text(3), QStringLiteral("ANNA"));
        // On air the page editor column is hidden; back in Builder it returns.
        QWidget *editor = view->pageForm();
        QVERIFY(editor->isVisible());
        m_window->setOnAir(true);
        QVERIFY(!editor->isVisible());
        m_window->setOnAir(false);
        QVERIFY(editor->isVisible());
        m_window->showPlaylists(false);
    }

    void dialogHelpIds()
    {
        m_window->database()->showLoginDialog(m_window);
        auto *login = m_window->findChild<obc::LoginDialog *>();
        QVERIFY(login);
        QCOMPARE(obc::help::helpIdAt(login), QString::fromLatin1(obc::help::id::ControlDatabaseLogin));
        login->reject();
        QString seen;
        QTimer::singleShot(100, this, [&seen] {
            if (auto *d = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                seen = obc::help::helpIdAt(d) + u' ' + d->windowTitle();
                d->reject();
            }
        });
        menuAction(QStringLiteral("&New tab"))->trigger();
        QCOMPARE(seen, QString::fromLatin1(obc::help::id::ControlTabs) + QStringLiteral(" New tab"));
        seen.clear();
        QTimer::singleShot(100, this, [&seen] {
            if (auto *d = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                seen = obc::help::helpIdAt(d) + u' ' + d->windowTitle();
                d->reject();
            }
        });
        menuAction(QStringLiteral("&Rename tab…"))->trigger();
        QCOMPARE(seen, QString::fromLatin1(obc::help::id::ControlTabs) + QStringLiteral(" Rename tab"));
        // The template field's label: the templates' section.
        TemplateFieldsForm fields;
        TemplateField f;
        f.id = QStringLiteral("name");
        f.type = QStringLiteral("text");
        f.description = QStringLiteral("Name");
        fields.setFields({f}, {});
        QLabel *label = fields.label(QStringLiteral("name"));
        QVERIFY(label);
        seen.clear();
        QTimer::singleShot(100, this, [&seen] {
            if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                QTimer::singleShot(100, [&seen] {
                    if (auto *d = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                        seen = obc::help::helpIdAt(d) + u' ' + d->windowTitle();
                        d->reject();
                    }
                });
                m->actions().first()->trigger();
                m->close();
            }
        });
        emit label->customContextMenuRequested(QPoint(1, 1));
        QTRY_VERIFY(!seen.isEmpty());
        QCOMPARE(seen, QString::fromLatin1(obc::help::id::ControlTemplates) + QStringLiteral(" Field label"));
        m_window->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(m_window));
    }
};

QTEST_MAIN(TstControlGui)
#include "tst_control_gui.moc"
