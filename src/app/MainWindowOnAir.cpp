// MainWindow: On Air over the wire (specs/native/split/lifecycle.md SL§5.2, §7;
// specs/output/onair-mode.md OA§2): the mode switch with the commands the
// original GUI sends (OA§1.5), the On Air page in place of the workspace, the
// way back, an editor attaching to a renderer that is already on air, the
// quit dialog while on air, and the S4 self-test (SA21 / SA22).
#include "MainWindow.h"

#include "EngineBackend.h"
#include "OnAirPage.h"
#include "PostPage.h"
#include <QScopeGuard>
#include "m6/M6Dialogs.h"
#include "TopBar.h"
#include "viewclient/SurfaceView.h"

#include <DockManager.h>
#include <FloatingDockContainer.h>

#include <QCloseEvent>
#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>
#include <QSettings>
#include <QTimer>
#include <QToolButton>

#include <memory>

namespace obc {

namespace {

constexpr int kOnAirStateVersion = 1;

// Calls `then(true)` once `cond()` holds (checked every 100 ms), `then(false)` after `timeoutMs`.
void pollUntil(QObject *ctx, int timeoutMs, std::function<bool()> cond, std::function<void(bool)> then)
{
    auto timer = std::make_shared<QElapsedTimer>();
    timer->start();
    auto step = std::make_shared<std::function<void()>>();
    *step = [ctx, timeoutMs, cond, then, timer, step] {
        if (cond()) {
            then(true);
            *step = nullptr;
            return;
        }
        if (timer->elapsed() > timeoutMs) {
            then(false);
            *step = nullptr;
            return;
        }
        QTimer::singleShot(100, ctx, [step] {
            if (*step)
                (*step)();
        });
    };
    (*step)();
}

int countLines(const QString &payload, const QString &channel)
{
    int n = 0;
    for (const QString &l : payload.split(u'\n', Qt::SkipEmptyParts))
        if (l.section(u' ', 1, 1) == channel)
            ++n;
    return n;
}

} // namespace

void MainWindow::onAirRequested()
{
    // SL§7.1: the On Air mode needs an engine that reports `onair-switch`; toward Viz.exe the
    // page stays the read-only information page and nothing is ever switched (SM§2.3).
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb || !eb->isConnected() || !eb->canSwitchOnAir()) {
        // No information page toward other engines (OBC: removed, user decision 2026-11-20).
        statusBar()->showMessage(tr("On Air is not available with this renderer"), 4000);
        return;
    }
    if (m_onAirUi || m_onAirSwitching)
        return; // OA§1.1: the On Air button and F11 do not toggle back
    if (m_postUi) { // PR§2: post mode ends before On Air
        if (m_postPage && m_postPage->isRecording()) {
            statusBar()->showMessage(tr("Post: stop the recording first"), 4000);
            return;
        }
        exitPostUi();
    }
    if (!eb->mayModeSwitch()) {
        showError(tr("This renderer's mode is controlled by its configuration (gui.allowModeSwitch): this editor cannot put it on air."));
        return;
    }
    goOnAir();
}

void MainWindow::goOnAir()
{
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb)
        return;
    m_onAirSwitching = true;
    qInfo().noquote() << "on air: switching";
    // SL§7.2 step 2: pending editor work first (a MAIN VERSION barrier), then step 3: what the
    // original GUI sends from its On Air button (OA§1.5). No SWITCH_EXTERNAL, no backup save.
    eb->send(QStringLiteral("MAIN VERSION"), this, [this, eb](const EngineReply &) {
        eb->post(QStringLiteral("RENDERER*POST_MODE SET 0"));
        eb->post(QStringLiteral("MAIN ON_AIR ON"));
        eb->send(QStringLiteral("@UNDOREDO*INSTANCE PUSH OnAir"), this, [](const EngineReply &) {});
        eb->send(QStringLiteral("@UNDOREDO*STACK GET"), this, [](const EngineReply &) {});
        eb->send(QStringLiteral("MAIN IS_ON_AIR"), this, [this, eb](const EngineReply &r) {
            m_onAirSwitching = false;
            if (r.trimmed() != QLatin1String("1")) {
                eb->send(QStringLiteral("@UNDOREDO*INSTANCE POP OnAir"), this, [](const EngineReply &) {});
                showError(tr("The renderer did not go on air: %1").arg(r.ok() ? r.trimmed() : r.errorReason));
                return;
            }
            // SL§7.2 step 4: the renderer keeps the scene editor's scene on its main layer;
            // the editor takes it only when the main layer reads empty.
            const QString scene = m_engine.sceneHandle();
            eb->send(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT"), this, [eb, scene](const EngineReply &g) {
                if (g.ok() && g.trimmed().isEmpty() && !scene.isEmpty())
                    eb->post(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT %1").arg(scene));
            });
            enterOnAirUi();
        });
    });
}

void MainWindow::enterOnAirUi()
{
    if (m_onAirUi)
        return;
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb)
        return;
    m_onAirUi = true;
    // OA§2.2 step 6: the workspace is kept as it is (the dock manager is only taken out of the
    // window) and its state recorded, so the way back restores it exactly.
    m_preOnAirState = m_dm->saveState(kOnAirStateVersion);
    m_preOnAirTitle = windowTitle();
    m_preOnAirSize = size();
    for (ads::CFloatingDockContainer *f : m_dm->floatingWidgets())
        if (f->isVisible())
            f->hide();
    if (!m_onAirPage) {
        m_onAirPage = new OnAirPage(eb, this);
        // The page never grows the window (its toolbar is wider than a small window).
        m_onAirPage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        connect(m_onAirPage, &OnAirPage::leaveRequested, this, [this] { leaveOnAir(true); });
        connect(m_onAirPage, &OnAirPage::showCommandsRequested, this, [this] { m_engine.toggleShowCommands(); });
    }
    takeCentralWidget(); // the dock manager (kept, not deleted)
    m_dm->hide();
    setCentralWidget(m_onAirPage);
    m_onAirPage->show();
    m_onAirPage->activate();
    m_topBar->setOnAir(true);
    // OA§1.1 / §1.5: the top-left workspace button returns to the workspace.
    if (!m_onAirWorkspaceClick)
        m_onAirWorkspaceClick = connect(m_topBar->workspaceButton(), &QToolButton::clicked, this, [this] { leaveOnAir(true); });
    setWindowTitle(m_preOnAirTitle + QStringLiteral(" — ON AIR"));
    statusBar()->showMessage(tr("On air"), 3000);
    qInfo().noquote() << "on air: the On Air page replaces the workspace";
}

void MainWindow::leaveOnAir(bool confirm)
{
    if (!m_onAirUi)
        return;
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb)
        return;
    if (!eb->mayModeSwitch()) {
        // SL§7.5: not ours to switch: only Detach (quit without touching the renderer).
        if (m_auto.active())
            return;
        QMessageBox box(QMessageBox::Information, tr("On Air"), tr("On air — controlled by the renderer's configuration."), QMessageBox::NoButton, this);
        QPushButton *detach = box.addButton(tr("Detach"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == detach) {
            eb->setKeepRendererOnQuit(true);
            m_onAirQuitDecided = true;
            close();
        }
        return;
    }
    if (!confirm || m_auto.active()) {
        sendOffAir();
        return;
    }
    // OA§2.5 step 1 / SL§7.4: an OBC addition — confirm when control clients are connected.
    eb->send(QStringLiteral("MAIN*OBC_CLIENTS GET"), this, [this](const EngineReply &r) {
        const int external = r.ok() ? countLines(r.payload, QStringLiteral("6100")) : 0;
        if (external > 0) {
            const auto answer = QMessageBox::question(this, tr("Go off air?"),
                                                      tr("Go off air? %n control client(s) are connected; the outputs will stop.", nullptr, external),
                                                      QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Yes)
                return;
        }
        sendOffAir();
    });
}

void MainWindow::sendOffAir()
{
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb)
        return;
    qInfo().noquote() << "on air: going off air";
    // SL§7.4: what the original GUI sends from its workspace button (OA§1.5).
    eb->post(QStringLiteral("MAIN*DEBUG_CONTROL*RENDERINFO*PERFORMANCE_GUI_ACTIVE SET 0"));
    eb->post(QStringLiteral("RENDERER*POST_MODE SET 0"));
    eb->post(QStringLiteral("MAIN ON_AIR OFF"));
    eb->send(QStringLiteral("@UNDOREDO*INSTANCE POP OnAir"), this, [](const EngineReply &) {});
    eb->send(QStringLiteral("@UNDOREDO*STACK GET"), this, [](const EngineReply &) {});
    eb->post(QStringLiteral("RENDERER*VGA_PREVIEW SET 0"));
    exitOnAirUi();
}

// A workspace chosen while on air (the docks are out of the window): leaving goes back to it.
void MainWindow::workspaceChangedOnAir()
{
    if (m_onAirUi)
        m_onAirWorkspaceChanged = true;
}

void MainWindow::exitOnAirUi()
{
    if (!m_onAirUi)
        return;
    m_onAirUi = false;
    if (m_onAirPage) {
        m_onAirPage->deactivate();
        takeCentralWidget();
        m_onAirPage->hide();
    }
    setCentralWidget(m_dm);
    m_dm->show();
    if (!isMaximized() && !isFullScreen() && size() != m_preOnAirSize)
        resize(m_preOnAirSize);
    if (m_onAirWorkspaceChanged) {
        // The docks were laid out while they were out of the window: once more, now in it.
        m_onAirWorkspaceChanged = false;
        applyWorkspaceDocks(m_workspaceName);
    } else if (m_dm->saveState(kOnAirStateVersion) != m_preOnAirState) {
        m_dm->restoreState(m_preOnAirState, kOnAirStateVersion);
    }
    for (ads::CFloatingDockContainer *f : m_dm->floatingWidgets())
        if (!f->isVisible() && f->hasTopLevelDockWidget())
            f->show();
    disconnect(m_onAirWorkspaceClick);
    m_onAirWorkspaceClick = {};
    m_topBar->setOnAir(false);
    // Back in the workspace the editor shows what is on the renderer's main layer (a scene a
    // control client loaded on air stays there), so it can be inspected and debugged.
    if (auto *eb = qobject_cast<EngineBackend *>(m_engine.backend()); eb && eb->isConnected())
        eb->send(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT"), this, [this](const EngineReply &r) {
            if (const auto h = reply::toHandle(r); h && !m_onAirUi)
                m_engine.showRendererScene(*h);
        });
    if (windowTitle().endsWith(QStringLiteral(" — ON AIR")))
        setWindowTitle(windowTitle().chopped(9));
    statusBar()->showMessage(tr("Back to the workspace"), 3000);
    qInfo().noquote() << "on air: the workspace is back";
}

void MainWindow::checkAttachOnAir()
{
    // SL§7.5: a renderer that is already on air opens the editor in the On Air page.
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb || !eb->canSwitchOnAir() || m_onAirUi || m_onAirSwitching)
        return;
    eb->send(QStringLiteral("MAIN IS_ON_AIR"), this, [this](const EngineReply &r) {
        if (r.trimmed() == QLatin1String("1") && !m_onAirUi && !m_closing) {
            qInfo().noquote() << "on air: the renderer is already on air";
            enterOnAirUi();
        }
    });
}

void MainWindow::askQuitOnAir(std::function<void()> proceed)
{
    // SL§5.2: "The renderer is on air (<outputs>, <n> control clients). [Quit and keep on air]
    // (default) [Go off air and quit] [Cancel]". Scripted runs take the default unless
    // OBC_ONAIR_QUIT=off asks for the other choice.
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb) {
        proceed();
        return;
    }
    auto keep = [this, eb, proceed] {
        // Scenes on a program layer stay open and locked; the rest close (SL§5.2).
        auto handles = std::make_shared<QStringList>();
        auto left = std::make_shared<int>(3);
        for (const char *layer : {"BACK_LAYER", "MAIN_LAYER", "FRONT_LAYER"})
            eb->send(QStringLiteral("RENDERER*%1 GET_OBJECT").arg(QLatin1String(layer)), this, [this, eb, proceed, handles, left](const EngineReply &r) {
                if (const auto h = reply::toHandle(r))
                    handles->append(*h);
                if (--*left > 0)
                    return;
                m_keepOpen = *handles;
                eb->setKeepRendererOnQuit(true);
                qInfo().noquote() << "quit: keeping the renderer on air; leaving open:" << m_keepOpen.join(u' ');
                proceed();
            });
    };
    auto off = [this, proceed] {
        sendOffAir();
        proceed();
    };
    if (m_auto.active()) {
        if (qEnvironmentVariable("OBC_ONAIR_QUIT") == QLatin1String("off"))
            off();
        else
            keep();
        return;
    }
    eb->send(QStringLiteral("MAIN*OBC_OUTPUTS LIST"), this, [this, eb, keep, off](const EngineReply &outs) {
        QStringList running;
        static const QRegularExpression re(QStringLiteral("\\{(\\S+) (\\S+) [01] (\\S+) "));
        for (auto it = re.globalMatch(outs.payload); it.hasNext();) {
            const auto m = it.next();
            if (m.captured(3) == QLatin1String("Running") || m.captured(3) == QLatin1String("running"))
                running << m.captured(1);
        }
        eb->send(QStringLiteral("MAIN*OBC_CLIENTS GET"), this, [this, running, keep, off](const EngineReply &cl) {
            const int clients = cl.ok() ? countLines(cl.payload, QStringLiteral("6100")) : 0;
            QMessageBox box(QMessageBox::Question, tr("Quit"),
                            tr("The renderer is on air (%1, %2 control clients).").arg(running.isEmpty() ? tr("no outputs running") : running.join(QStringLiteral(", "))).arg(clients),
                            QMessageBox::NoButton, this);
            QPushButton *keepButton = box.addButton(tr("Quit and keep on air"), QMessageBox::AcceptRole);
            QPushButton *offButton = box.addButton(tr("Go off air and quit"), QMessageBox::DestructiveRole);
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(keepButton);
            box.exec();
            if (box.clickedButton() == keepButton)
                keep();
            else if (box.clickedButton() == offButton)
                off();
        });
    });
}

// --- the S4 self-test (SA21, SA22) ------------------------------------------------------------

void MainWindow::runOnAirSelfTest(std::function<void()> done)
{
    const QString mode = m_auto.onAirSelfTest;
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    auto report = [done](bool ok, const QString &summary) {
        qInfo().noquote() << "automation: onair self-test" << (ok ? "PASSED" : "FAILED") << summary;
        done();
    };
    if (!eb || !eb->canSwitchOnAir()) {
        report(false, QStringLiteral("the engine does not report onair-switch"));
        return;
    }
    auto results = std::make_shared<QStringList>();
    auto failed = std::make_shared<bool>(false);
    auto note = [results, failed](bool ok, const QString &what) {
        *results << QStringLiteral("%1 %2").arg(ok ? QStringLiteral("ok") : QStringLiteral("FAIL"), what);
        qInfo().noquote() << "automation: onair" << (ok ? "ok" : "FAIL") << what;
        if (!ok)
            *failed = true;
    };
    const QByteArray workspace = m_dm->saveState(kOnAirStateVersion);
    const bool monitorPossible = eb->surfaceView() != nullptr;
    auto finish = [this, report, results, failed, mode] {
        if (mode == QLatin1String("keep")) {
            qInfo().noquote() << "automation: onair self-test" << (*failed ? "FAILED" : "PASSED") << results->join(QStringLiteral("; "));
            qInfo().noquote() << "automation: onair quitting with \"Quit and keep on air\"";
            QTimer::singleShot(0, this, &QWidget::close);
            return;
        }
        report(!*failed, results->join(QStringLiteral("; ")));
    };
    // 1. On air with the original GUI's commands; the page appears.
    onAirRequested();
    pollUntil(this, 10000, [this] { return m_onAirUi && m_onAirPage && m_onAirPage->seen().statistics && m_onAirPage->seen().outputs; }, [=, this](bool ok) {
        note(ok, QStringLiteral("on air page with statistics and outputs"));
        if (!ok)
            return finish();
        // 2. Every panel fed by commands; the program monitor presents frames.
        for (const char *p : {"directors", "info", "outputs", "performance"})
            m_onAirPage->showPanel(QLatin1String(p), true);
        pollUntil(this, 15000, [this, monitorPossible] {
            const OnAirPage::Seen s = m_onAirPage->seen();
            return s.info && s.clients && s.format && (!monitorPossible || s.monitorFrames >= 3);
        }, [=, this](bool ok2) {
            const OnAirPage::Seen s = m_onAirPage->seen();
            note(ok2, QStringLiteral("panels: info %1 clients %2 directors %3 format %4 monitor frames %5 (header %6, fps %7)")
                          .arg(s.info).arg(s.clients).arg(s.directors).arg(s.format).arg(s.monitorFrames)
                          .arg(m_onAirPage->headerText(), m_onAirPage->statistics().value(QStringLiteral("fps"))));
            // 2b. The preview selector: key and fill + key keep presenting, none closes the
            // monitor, fill opens it again.
            if (ok2 && monitorPossible) {
                bool previews = true;
                for (const char *what : {"key", "both"}) {
                    m_onAirPage->setPreview(QLatin1String(what), true);
                    const quint64 before = m_onAirPage->seen().monitorFrames;
                    QElapsedTimer t;
                    t.start();
                    while (m_onAirPage->seen().monitorFrames < before + 2 && t.elapsed() < 5000)
                        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                    previews = previews && m_onAirPage->seen().monitorFrames >= before + 2;
                }
                m_onAirPage->setPreview(QStringLiteral("none"), false);
                previews = previews && m_onAirPage->seen().monitorFrames == 0;
                m_onAirPage->setPreview(QStringLiteral("fill"), false);
                QElapsedTimer t;
                t.start();
                while (m_onAirPage->seen().monitorFrames < 2 && t.elapsed() < 5000)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                previews = previews && m_onAirPage->seen().monitorFrames >= 2;
                note(previews, QStringLiteral("preview key, fill + key, none, fill"));
            }
            {
                // OA§2.6: the page's layout goes with a user workspace and comes back with it.
                const QString name = QStringLiteral("obc_selftest"), was = m_workspaceName;
                m_onAirPage->showPanel(QStringLiteral("outputs"), true);
                m_onAirPage->setPreview(QStringLiteral("key"), true);
                const QVariantMap saved = m_onAirPage->layoutState();
                m_dm->addPerspective(name);
                QSettings().setValue(onAirLayoutKey(name), saved);
                switchWorkspace(QStringLiteral("Default"));
                const QVariantMap def = m_onAirPage->layoutState();
                bool layouts = !def.value(QStringLiteral("outputs")).toBool() && def.value(QStringLiteral("preview")).toString() == QLatin1String("fill")
                               && !def.value(QStringLiteral("unshaped")).toBool();
                switchWorkspace(name);
                layouts = layouts && m_onAirPage->layoutState() == saved && OnAirPage::storedLayout() == saved;
                m_dm->removePerspective(name);
                QSettings().remove(onAirLayoutKey(name));
                setOnAirLayout({});
                m_workspaceName = was;
                m_topBar->setWorkspaceName(was);
                m_onAirWorkspaceChanged = false; // the test's workspace is gone: back to the one before
                note(layouts, QStringLiteral("page layout with a user workspace"));
            }
            eb->send(QStringLiteral("MAIN IS_ON_AIR"), this, [=, this](const EngineReply &r) {
                note(r.trimmed() == QLatin1String("1"), QStringLiteral("MAIN IS_ON_AIR = %1").arg(r.trimmed()));
                if (mode == QLatin1String("hold")) {
                    qInfo().noquote() << "automation: onair self-test HOLDING ON AIR" << results->join(QStringLiteral("; "));
                    return; // the test kills the editor (SA22, editor crash on air)
                }
                // 2c. A control client's scene on the main layer while on air (here a new one,
                // put there by this connection as a 6100 client would).
                auto onAirScene = std::make_shared<QString>();
                auto layerBefore = std::make_shared<QString>();
                eb->send(QStringLiteral("RENDERER*MAIN_LAYER GET_OBJECT"), this, [=](const EngineReply &g) {
                    *layerBefore = reply::toHandle(g).value_or(QString());
                });
                eb->send(QStringLiteral("SCENE NEW \"\" \"\""), this, [=, this](const EngineReply &n) {
                    *onAirScene = reply::toHandle(n).value_or(QString());
                    if (!onAirScene->isEmpty())
                        eb->send(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT %1").arg(*onAirScene), this, [](const EngineReply &) {});
                });
                eb->send(QStringLiteral("MAIN VERSION"), this, [=, this](const EngineReply &) {
                // 3. Back (the Workspace button, as a user clicks it): IS_ON_AIR 0 and the
                // workspace exactly as before.
                m_topBar->workspaceButton()->click();
                pollUntil(this, 5000, [this] { return !m_onAirUi; }, [=, this](bool ok3) {
                    note(ok3, QStringLiteral("workspace page back"));
                    pollUntil(this, 5000, [this, onAirScene] { return !onAirScene->isEmpty() && m_engine.sceneHandle() == *onAirScene; }, [=, this](bool shown) {
                        note(shown, QStringLiteral("the main layer's scene %1 shown after off air (editor scene %2)").arg(*onAirScene, m_engine.sceneHandle()));
                    // The renderer's main layer as it was (later tests check it).
                    if (!layerBefore->isEmpty())
                        eb->post(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT %1").arg(*layerBefore));
                    QTimer::singleShot(500, this, [=, this] {
                        const QByteArray now = m_dm->saveState(kOnAirStateVersion);
                        note(now == workspace && m_dm->isVisible(), QStringLiteral("workspace restored exactly"));
                        if (now != workspace && qEnvironmentVariableIsSet("OBC_ONAIR_DEBUG_STATE"))
                            qInfo().noquote() << "before:" << QString::fromUtf8(qUncompress(workspace)) << "\nafter:" << QString::fromUtf8(qUncompress(now));
                        eb->send(QStringLiteral("MAIN IS_ON_AIR"), this, [=, this](const EngineReply &r2) {
                            note(r2.trimmed() == QLatin1String("0"), QStringLiteral("off air: MAIN IS_ON_AIR = %1").arg(r2.trimmed()));
                            // 4. On air again (directors keep their state, the page polls again).
                            onAirRequested();
                            pollUntil(this, 10000, [this] { return m_onAirUi && m_onAirPage->seen().statistics; }, [=, this](bool ok4) {
                                note(ok4, QStringLiteral("on air again"));
                                if (!ok4)
                                    return finish();
                                if (mode == QLatin1String("keep")) {
                                    // Steady on air for 2 s first: a test then attributes what happens to the exit alone.
                                    QTimer::singleShot(2000, this, finish);
                                    return;
                                }
                                leaveOnAir(true);
                                pollUntil(this, 5000, [this] { return !m_onAirUi; }, [=](bool ok5) {
                                    note(ok5, QStringLiteral("off air at the end"));
                                    finish();
                                });
                            });
                        });
                    });
                    });
                });
                });
            });
        });
    });
}

} // namespace obc

namespace obc {

// --- Post (PR§6) ------------------------------------------------------------------------------

void MainWindow::updateModeButtons()
{
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    m_topBar->setModesAvailable(eb && eb->canPost(), eb && eb->canSwitchOnAir());
}

void MainWindow::postRequested()
{
    // The button shows the mode, whatever the click did to its checked state.
    const auto sync = qScopeGuard([this] { m_topBar->setPost(m_postUi); });
    if (m_postUi) {
        if (m_postPage && m_postPage->isRecording()) {
            statusBar()->showMessage(tr("Post: stop the recording first"), 4000);
            return;
        }
        exitPostUi();
        return;
    }
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (!eb || !eb->canPost()) {
        // Viz.exe and renderers without `post`: no information page (OBC: removed, user
        // decision 2026-11-20; the button is hidden, F10 lands here).
        statusBar()->showMessage(tr("Post is not available with this renderer"), 4000);
        return;
    }
    if (m_onAirUi) {
        statusBar()->showMessage(tr("Post is not available on air"), 4000);
        return;
    }
    enterPostUi();
}

void MainWindow::enterPostUi()
{
    auto *eb = qobject_cast<EngineBackend *>(m_engine.backend());
    if (m_postUi || !eb)
        return;
    m_postUi = true;
    m_prePostState = m_dm->saveState(kOnAirStateVersion);
    for (ads::CFloatingDockContainer *f : m_dm->floatingWidgets())
        if (f->isVisible())
            f->hide();
    if (!m_postPage) {
        m_postPage = new PostPage(eb, this);
        m_postPage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        connect(m_postPage, &PostPage::leaveRequested, this, [this] { postRequested(); });
    }
    takeCentralWidget();
    m_dm->hide();
    setCentralWidget(m_postPage);
    m_postPage->show();
    m_postPage->activate();
    m_topBar->setPost(true);
    if (!m_postWorkspaceClick)
        m_postWorkspaceClick = connect(m_topBar->workspaceButton(), &QToolButton::clicked, this, [this] { postRequested(); });
    statusBar()->showMessage(tr("Post: the program output is frozen while post mode lasts"), 5000);
    qInfo().noquote() << "post: the Post page replaces the workspace";
}

void MainWindow::exitPostUi()
{
    if (!m_postUi)
        return;
    m_postUi = false;
    if (m_postPage) {
        m_postPage->deactivate();
        takeCentralWidget();
        m_postPage->hide();
    }
    setCentralWidget(m_dm);
    m_dm->show();
    if (m_dm->saveState(kOnAirStateVersion) != m_prePostState)
        m_dm->restoreState(m_prePostState, kOnAirStateVersion);
    for (ads::CFloatingDockContainer *f : m_dm->floatingWidgets())
        if (!f->isVisible() && f->hasTopLevelDockWidget())
            f->show();
    disconnect(m_postWorkspaceClick);
    m_postWorkspaceClick = {};
    m_topBar->setPost(false);
    statusBar()->showMessage(tr("Back to the workspace"), 3000);
    qInfo().noquote() << "post: the workspace is back";
}

} // namespace obc
