#include "M6SelfTest.h"

#include "EngineController.h"
#include "docks/PropertyPanels.h"
#include "model/PropertyModel.h"
#include "gh/AssetServerClient.h"
#include "m6/HistoryDock.h"
#include "m6/MediaAssetsPanel.h"
#include "m6/SceneOverviewDock.h"
#include "m6/ScriptEditorDock.h"
#include "m6/SubscenePage.h"
#include "props/EditorPages.h"
#include "model/ArchiveSession.h"
#include "model/EngineConfig.h"
#include "model/FileImport.h"
#include "model/AssetExport.h"
#include "model/ImageExport.h"
#include "model/SceneLifecycle.h"
#include "model/ScriptSession.h"
#include "model/SubsceneSession.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QTimer>

namespace obc {

using gh::GhError;
using gh::GhUuid;

M6SelfTest::M6SelfTest(EngineController *engine, gh::AssetServerClient *client, Panels panels, QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_gh(client)
    , m_p(std::move(panels))
{
    m_stamp = QDateTime::currentDateTime().toString(QStringLiteral("MMddhhmmss"));
}

void M6SelfTest::check(bool ok, const QString &what)
{
    ++m_checks;
    qInfo().noquote() << "m6selftest:" << (ok ? "OK  " : "FAIL") << what;
    m_results << QStringLiteral("%1 %2").arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"), what);
    if (!ok)
        m_failures << what;
}

void M6SelfTest::skip(const QString &what)
{
    // A deferrable item of the backend (NB§4): reported, not a failure.
    qInfo().noquote() << "m6selftest: SKIP" << what;
    m_results << QStringLiteral("SKIP %1").arg(what);
}

void M6SelfTest::info(const QString &what)
{
    qInfo().noquote() << "m6selftest: INFO" << what;
}

void M6SelfTest::waitIdle(Next next, int extraMs)
{
    auto busy = [this] {
        return m_engine->session()->busy() || m_engine->link()->pendingCount() > 0
               || (m_p.subscene && m_p.subscene->subscene()->busy()) || (m_p.script && m_p.script->session()->busy());
    };
    if (busy()) {
        QTimer::singleShot(30, this, [this, next, extraMs] { waitIdle(next, extraMs); });
        return;
    }
    QTimer::singleShot(extraMs, this, [this, next, busy] {
        if (busy()) {
            waitIdle(next, 120);
            return;
        }
        next();
    });
}

void M6SelfTest::waitFor(const QString &what, std::function<bool()> pred, Next next, int timeoutMs)
{
    if (pred()) {
        waitIdle(next);
        return;
    }
    if (timeoutMs <= 0) {
        check(false, QStringLiteral("timed out waiting for: %1").arg(what));
        next();
        return;
    }
    QTimer::singleShot(50, this, [this, what, pred, next, timeoutMs] { waitFor(what, pred, next, timeoutMs - 50); });
}

void M6SelfTest::get(const QString &command, std::function<void(bool, const QString &)> cb)
{
    m_engine->link()->send(command, this, [cb](const EngineReply &r) { cb(r.ok(), r.ok() ? r.payload : r.errorReason); });
}

int M6SelfTest::rowByName(const QString &name) const
{
    for (const SceneTreeRow &r : m_engine->sceneTree()->rows())
        if (r.name == name)
            return r.handle;
    return 0;
}

void M6SelfTest::makeSceneAsset(const QString &path, const QString &containerName, std::function<void(const QString &)> done)
{
    // As in V:archive-import.log 6278..6280: a scratch scene on no editor, one
    // container, SAVE_AS into the test folder, then SCENE CLOSE with an id.
    CommandBackend *link = m_engine->link();
    link->send(scmd::newScene(), this, [this, link, path, containerName, done](const EngineReply &r) {
        const auto h = reply::toHandle(r);
        if (!h) {
            check(false, QStringLiteral("SCENE NEW for %1: %2").arg(path, r.errorReason));
            done(QString());
            return;
        }
        const QString scene = *h;
        link->send(scene + QStringLiteral("*TREE CREATE TOP"), this, [this, link, scene, path, containerName, done](const EngineReply &c) {
            if (const auto ch = reply::toHandle(c)) {
                link->send(cmd::nameSet(ch->mid(1).toInt(), containerName));
                link->send(*ch + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Cube"));
            }
            link->send(scmd::saveAs(scene, path), this, [this, link, scene, path, done](const EngineReply &s) {
                const QString uuid = reply::toUuid(s).value_or(QString());
                link->send(scmd::close(scene), this, [this, uuid, path, done](const EngineReply &cl) {
                    check(!uuid.isEmpty() && cl.ok(), QStringLiteral("scratch asset %1 created (%2) and its scratch scene closed").arg(path, uuid));
                    done(uuid);
                });
            });
        });
    });
}

// ---------------------------------------------------------------------------------------

void M6SelfTest::run(int holdMs, std::function<void(bool, const QString &)> done)
{
    m_done = std::move(done);
    m_scene = m_engine->sceneHandle();
    SceneSession *s = m_engine->session();
    CommandBackend *link = m_engine->link();
    const QString root = m_p.restrictRoot;
    // Hub asset names: obc_m6_* by default; OBC_SELFTEST_ASSET_PREFIX renames
    // them for runs that may only write assets of another prefix.
    const QString prefix = qEnvironmentVariable("OBC_SELFTEST_ASSET_PREFIX", QStringLiteral("obc_m6_"));
    m_subPath = root + u'/' + prefix + QStringLiteral("sub_") + m_stamp;
    m_archPath = root + u'/' + prefix + QStringLiteral("arch_") + m_stamp;
    m_imgName = prefix + QStringLiteral("img_") + m_stamp;
    m_geoName = prefix + QStringLiteral("geo_") + m_stamp;
    m_archiveFile = QDir(m_p.scratchDir).filePath(QStringLiteral("obc_m6_selftest_%1.via").arg(m_stamp));
    m_importDir = QDir(m_p.scratchDir).filePath(QStringLiteral("importsrc_") + m_stamp);
    auto grab = [this](const QString &dock, const QString &name) {
        if (m_p.grab)
            m_p.grab(dock, name);
    };
    auto show = [this](const QString &dock) {
        if (m_p.showDock)
            m_p.showDock(dock);
    };
    auto *archive = new archive::ArchiveSession(link, this);
    archive->setExistsCheck([this](const archive::Item &it, std::function<void(bool, bool)> cb) {
        m_gh->resolveFolderPath(it.folder(), this, [this, it, cb](const GhError &e, GhUuid folder) {
            if (e) {
                cb(false, e.is("CantGetID"));
                return;
            }
            m_gh->fileId(folder, it.name(), it.ghType(), this, [cb](const GhError &e2, GhUuid) { cb(!e2, !e2 || e2.is("CantGetID")); });
        });
    });

    m_steps = {
        {QStringLiteral("environment"),
         [this, root](Next next) {
             check(!m_scene.isEmpty() && !m_engine->sceneIsShared(), QStringLiteral("a scene of our own is open (%1)").arg(m_scene));
             check(m_engine->hasEditor(), QStringLiteral("the scene is shown in OBC's view (%1)").arg(m_engine->editorLocation()));
             waitFor(QStringLiteral("scene path"), [this] { return m_engine->currentScene() && !m_engine->currentScene()->path.isEmpty(); },
                     [this, root, next] {
                         const QString path = m_engine->currentScene() ? m_engine->currentScene()->path : QString();
                         const bool under = path.startsWith(root + u'/');
                         check(under, QStringLiteral("the edited scene %1 lies under %2").arg(path, root));
                         if (!under) {
                             m_abort = true; // never edit anything outside the test folder
                             m_failures << QStringLiteral("refused: not a test copy");
                         }
                         next();
                     });
         }},
        {QStringLiteral("dirty flag of the fresh copy"),
         [this](Next next) {
             m_engine->queryDirty(m_scene, [this, next](bool dirty) {
                 check(!dirty, QStringLiteral("SCENE IS_CHANGED %1 = 0 after the load (E§3.3)").arg(m_scene));
                 next();
             });
         }},
        {QStringLiteral("undo history: three steps"),
         [this, s](Next next) {
             m_baseStack = s->undoState().position;
             s->createAtEnd();
             waitIdle([this, s, next] {
                 m_a = m_engine->sceneTree()->lastRootHandle();
                 s->rename({m_a}, QStringLiteral("obc_m6_a"));
                 s->createAtEnd();
                 waitIdle([this, s, next] {
                     const UndoStackState u = s->undoState();
                     check(u.position == m_baseStack + 3, QStringLiteral("three steps recorded (position %1 -> %2: %3)")
                                                              .arg(m_baseStack).arg(u.position).arg(u.labels.mid(m_baseStack).join(QStringLiteral(", "))));
                     check(m_p.history->rowCount() == u.labels.size() + 1,
                           QStringLiteral("History dock lists Start + %1 steps (%2 rows)").arg(u.labels.size()).arg(m_p.history->rowCount()));
                     next();
                 });
             });
         }},
        {QStringLiteral("undo history: jump back"),
         [this, s, show, grab](Next next) {
             show(QStringLiteral("History"));
             const int b = m_engine->sceneTree()->lastRootHandle();
             m_p.history->jumpTo(m_baseStack + 1);
             waitFor(QStringLiteral("GOTO back"), [this, s] { return s->undoState().position == m_baseStack + 1; },
                     [this, b, grab, next] {
                         const SceneTreeRow *a = m_engine->sceneTree()->row(m_a);
                         check(a && a->name == QLatin1String("group") && !m_engine->sceneTree()->contains(b),
                               QStringLiteral("STACK GOTO %1: A is unrenamed, B is gone (E§1.2)").arg(m_baseStack + 1));
                         check(m_p.history->currentRow() == m_baseStack + 1, QStringLiteral("History dock highlights row %1").arg(m_baseStack + 1));
                         grab(QStringLiteral("History"), QStringLiteral("history"));
                         next();
                     });
         }},
        {QStringLiteral("undo history: jump forward"),
         [this, s](Next next) {
             m_p.history->jumpTo(m_baseStack + 3);
             waitFor(QStringLiteral("GOTO forward"), [this, s] { return s->undoState().position == m_baseStack + 3; }, [this, next] {
                 const SceneTreeRow *a = m_engine->sceneTree()->row(m_a);
                 check(a && a->name == QLatin1String("obc_m6_a") && m_engine->sceneTree()->rootHandles().size() >= 2,
                       QStringLiteral("STACK GOTO %1 replays the rename and the second create").arg(m_baseStack + 3));
                 next();
             });
         }},
        {QStringLiteral("dirty flag and save"),
         [this](Next next) {
             m_engine->queryDirty(m_scene, [this, next](bool dirty) {
                 check(dirty, QStringLiteral("IS_CHANGED = 1 after the edits"));
                 m_engine->saveScene([this, next](bool ok) {
                     check(ok, QStringLiteral("SCENE SAVE of the copy"));
                     m_engine->queryDirty(m_scene, [this, next](bool d2) {
                         check(!d2, QStringLiteral("IS_CHANGED = 0 after SCENE SAVE"));
                         next();
                     });
                 });
             });
         }},
        {QStringLiteral("second scene (Ignore keeps the first in memory)"),
         [this, s](Next next) {
             s->copyToClipboard({m_a});
             check(s->clipboardScene() == m_scene, QStringLiteral("A copied from %1").arg(m_scene));
             m_engine->newScene(true);
             waitFor(QStringLiteral("new scene shown"),
                     [this, s] {
                         return m_engine->sceneHandle() != m_scene && !m_engine->sceneHandle().isEmpty()
                                && s->scene() == m_engine->sceneHandle() && !m_engine->renderEngine().isEmpty();
                     },
                     [this, next] {
                         m_newScene = m_engine->sceneHandle();
                         check(m_engine->openScene(m_scene) && m_engine->openScenes().size() == 2,
                               QStringLiteral("two open scenes: %1 (kept) and %2 (new)").arg(m_scene, m_newScene));
                         check(m_engine->sceneTree()->containerCount() == 0, QStringLiteral("the new scene's tree is empty"));
                         next();
                     },
                     15000);
         }},
        {QStringLiteral("cross-scene paste into the empty scene"),
         [this, s](Next next) {
             check(s->hasClipboard(), QStringLiteral("the clipboard survived the switch (E§2.2)"));
             s->paste();
             waitFor(QStringLiteral("paste"), [this] { return rowByName(QStringLiteral("obc_m6_a")) != 0; }, [this, s, next] {
                 const int copy = rowByName(QStringLiteral("obc_m6_a"));
                 check(copy != 0 && copy != m_a, QStringLiteral("obc_m6_a pasted into %1 as #%2 (helper container path, E§2.3)").arg(m_newScene).arg(copy));
                 check(m_engine->sceneTree()->containerCount() == 1, QStringLiteral("the helper container was removed (%1 rows)").arg(m_engine->sceneTree()->containerCount()));
                 check(s->undoState().labels == QStringList{QStringLiteral("Create Containers")},
                       QStringLiteral("one 'Create Containers' step in the new scene's own instance (%1)").arg(s->undoState().labels.join(u',')));
                 s->undo();
                 waitIdle([this, s, next] {
                     check(m_engine->sceneTree()->containerCount() == 0, QStringLiteral("undo of the paste empties the scene"));
                     s->redo();
                     waitIdle([this, next] {
                         check(rowByName(QStringLiteral("obc_m6_a")) != 0, QStringLiteral("redo restores the pasted container"));
                         m_engine->queryDirty(m_newScene, [this, next](bool d) {
                             check(d, QStringLiteral("the new scene is dirty"));
                             next();
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("revert of the background scene"),
         [this, link](Next next) {
             const int oldA = m_a;
             link->send(cmd::nameSet(oldA, QStringLiteral("obc_m6_a_unsaved")), this, [this, oldA, next](const EngineReply &) {
                 m_engine->queryDirty(m_scene, [this, oldA, next](bool d) {
                     check(d, QStringLiteral("%1 dirty after a rename in the background").arg(m_scene));
                     m_engine->revertScene(
                         [this, oldA, next](bool ok, const QString &err) {
                             check(ok, QStringLiteral("SCENE RELOAD + MARK_UNCHANGED of %1 %2").arg(m_scene, err));
                             m_engine->queryDirty(m_scene, [this, oldA, next](bool d2) {
                                 check(!d2, QStringLiteral("IS_CHANGED = 0 after the revert"));
                                 get(cmd::loc(oldA) + QStringLiteral("*NAME GET"), [this, oldA, next](bool, const QString &p) {
                                     check(p.trimmed() != QLatin1String("obc_m6_a_unsaved"),
                                           QStringLiteral("the old handle #%1 no longer names the unsaved rename (%2)").arg(oldA).arg(p.trimmed().left(60)));
                                     next();
                                 });
                             });
                         },
                         m_scene);
                 });
             });
         }},
        {QStringLiteral("switch back without reload"),
         [this, s](Next next) {
             const int oldA = m_a;
             m_engine->switchToScene(m_scene);
             waitFor(QStringLiteral("switch back"),
                     [this, s] { return m_engine->sceneHandle() == m_scene && s->scene() == m_scene && rowByName(QStringLiteral("obc_m6_a")) != 0; },
                     [this, s, oldA, next] {
                         m_a = rowByName(QStringLiteral("obc_m6_a"));
                         check(m_a != 0 && m_a != oldA, QStringLiteral("the saved name is back with a new handle (#%1 -> #%2, E§3.6)").arg(oldA).arg(m_a));
                         check(rowByName(QStringLiteral("obc_m6_a_unsaved")) == 0, QStringLiteral("the unsaved rename is gone"));
                         check(s->undoState().labels.isEmpty(), QStringLiteral("fresh undo history after the revert (%1 steps)").arg(s->undoState().labels.size()));
                         next();
                     },
                     15000);
         }},
        {QStringLiteral("close the background scene"),
         [this, link](Next next) {
             m_engine->closeScene(m_newScene);
             waitFor(QStringLiteral("close"), [this] { return m_engine->openScenes().size() == 1; }, [this, link, next] {
                 link->send(scmd::sceneInfo(), this, [this, next](const EngineReply &r) {
                     bool still = false;
                     for (const SceneInfoEntry &e : parseSceneInfoEntries(r.payload))
                         still = still || e.handle == m_newScene;
                     check(!still, QStringLiteral("%1 closed (SCENE INFO)").arg(m_newScene));
                     next();
                 });
             });
         }},
        {QStringLiteral("duplicate"),
         [this, s](Next next) {
             const int before = m_engine->sceneTree()->containerCount();
             s->duplicate({m_a});
             waitIdle([this, s, before, next] {
                 const QList<int> sel = s->selection();
                 check(m_engine->sceneTree()->containerCount() == before + 1 && sel.size() == 1 && sel.first() != m_a,
                       QStringLiteral("Duplicate: one copy, selected (E§2.4)"));
                 check(s->undoState().undoLabel() == QLatin1String("Create Containers"), QStringLiteral("Duplicate is one 'Create Containers' step"));
                 next();
             });
         }},
        {QStringLiteral("subscene asset"),
         [this](Next next) {
             makeSceneAsset(m_subPath, QStringLiteral("sub_box"), [this, next](const QString &uuid) {
                 m_subUuid = uuid;
                 next();
             });
         }},
        {QStringLiteral("subscene: add and assign"),
         [this, s, show](Next next) {
             if (m_subUuid.isEmpty())
                 return next();
             s->createAtEnd();
             waitIdle([this, s, show, next] {
                 m_host = m_engine->sceneTree()->lastRootHandle();
                 s->rename({m_host}, QStringLiteral("obc_m6_host"));
                 show(QStringLiteral("Subscene"));
                 m_p.subscene->setHost(m_host, QStringLiteral("obc_m6_host"));
                 m_p.subscene->subscene()->addPlaceholder(m_host, [this, next] {
                     check(m_p.subscene->subscene()->state().valid && !m_p.subscene->subscene()->state().assigned,
                           QStringLiteral("SUBSCENE placeholder added (Add Subscene)"));
                     m_p.subscene->subscene()->assign(m_subUuid, [this, next] {
                         const auto &st = m_p.subscene->subscene()->state();
                         check(st.assigned && st.uuid == m_subUuid && st.grouped && st.rows.size() == 1
                                   && st.rows.value(0).name == QLatin1String("sub_box"),
                               QStringLiteral("scene assigned: %1 %2, grouped, %3 row(s)").arg(st.name, st.uuid).arg(st.rows.size()));
                         next();
                     });
                 });
             });
         }},
        {QStringLiteral("subscene: template and overview"),
         [this, link, show, grab](Next next) {
             if (m_subUuid.isEmpty())
                 return next();
             link->send(scmd::sceneInfo(), this, [this, show, grab, next](const EngineReply &r) {
                 bool tmpl = false;
                 for (const SceneInfoEntry &e : parseSceneInfoEntries(r.payload))
                     tmpl = tmpl || (e.uuid == m_subUuid && e.isTemplate());
                 check(tmpl, QStringLiteral("SCENE INFO lists the subscene template (channel=1, no session; E§4.3)"));
                 show(QStringLiteral("SceneOverview"));
                 m_p.overview->setScene(m_scene, m_scene);
                 waitFor(QStringLiteral("overview"), [this] { return !m_p.overview->busy(); }, [this, grab, next] {
                     bool host = false, sub = false;
                     for (const OverviewEntry &e : m_p.overview->entries()) {
                         host = host || (e.isSubsceneHost() && e.object == cmd::loc(m_host));
                         sub = sub || (e.isScene() && e.object == m_subUuid);
                     }
                     check(host && sub, QStringLiteral("Scene Overview: SUBSCENE host row and the subscene's SCENE row (E§7)"));
                     grab(QStringLiteral("SceneOverview"), QStringLiteral("overview"));
                     next();
                 });
             });
         }},
        {QStringLiteral("subscene: ungroup / group"),
         [this](Next next) {
             if (m_subUuid.isEmpty())
                 return next();
             if (!m_engine->link()->capabilities().canUngroupSubscene) {
                 skip(QStringLiteral("subscene ungroup / group: not available on this backend (NC SU-08)"));
                 return next();
             }
             SubsceneSession *sub = m_p.subscene->subscene();
             sub->ungroup([this, sub, next] {
                 waitIdle([this, sub, next] {
                     const int box = rowByName(QStringLiteral("sub_box"));
                     const SceneTreeRow *r = m_engine->sceneTree()->row(box);
                     check(!sub->state().grouped && r && m_engine->sceneTree()->parentHandle(box) == m_host && r->locked,
                           QStringLiteral("UNGROUP: sub_box is a real, locked child of the host (E§4.4)"));
                     sub->group([this, sub, next] {
                         waitIdle([this, sub, next] {
                             check(sub->state().grouped && rowByName(QStringLiteral("sub_box")) == 0,
                                   QStringLiteral("GROUP: the subscene collapses again"));
                             next();
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("subscene: save to database without the lock flags"),
         [this, link, grab](Next next) {
             if (m_subUuid.isEmpty())
                 return next();
             m_p.subscene->saveToDatabase(true, [this, link, grab, next](bool ok, const QString &t) {
                 check(ok, QStringLiteral("SAVE_TO_DATABASE: %1").arg(t));
                 check(!m_p.subscene->subscene()->state().anyLocked(), QStringLiteral("the subscene's containers are unlocked after the save"));
                 link->send(scmd::sceneInfo(), this, [this, link, grab, next](const EngineReply &r) {
                     QString tmpl;
                     for (const SceneInfoEntry &e : parseSceneInfoEntries(r.payload))
                         if (e.uuid == m_subUuid && e.isTemplate())
                             tmpl = e.handle;
                     if (tmpl.isEmpty()) {
                         check(false, QStringLiteral("template found after the save"));
                         return next();
                     }
                     link->send(cmd::treeGetEx(tmpl), this, [this, grab, next](const EngineReply &t) {
                         bool locked = false;
                         const auto rows = parseTreeGetEx(t.payload);
                         for (const SceneTreeRow &row : rows)
                             locked = locked || row.locked;
                         check(!rows.isEmpty() && !locked, QStringLiteral("the saved scene (reloaded template) has no lock = 1 flags (E§4.4 hazard)"));
                         grab(QStringLiteral("Subscene"), QStringLiteral("subscene"));
                         next();
                     });
                 });
             });
         }},
        {QStringLiteral("subscene: open its asset as a normal scene"),
         [this, s](Next next) {
             if (m_subUuid.isEmpty())
                 return next();
             m_engine->loadSceneByUuid(m_subUuid, true);
             waitFor(QStringLiteral("subscene asset open"),
                     [this, s] { return m_engine->sceneUuid() == m_subUuid && s->scene() == m_engine->sceneHandle(); },
                     [this, next] {
                         const QString copy = m_engine->sceneHandle();
                         check(m_engine->openScenes().size() == 2 && rowByName(QStringLiteral("sub_box")) != 0,
                               QStringLiteral("subscene asset open for editing as %1 (host scene kept)").arg(copy));
                         m_engine->switchToScene(m_scene);
                         waitFor(QStringLiteral("back to the host"), [this] { return m_engine->sceneHandle() == m_scene && rowByName(QStringLiteral("obc_m6_host")) != 0; },
                                 [this, copy, next] {
                                     m_engine->closeScene(copy);
                                     waitFor(QStringLiteral("close the copy"), [this] { return m_engine->openScenes().size() == 1; }, [this, next] {
                                         check(true, QStringLiteral("back on the host scene, the subscene's editing copy closed"));
                                         next();
                                     });
                                 },
                                 15000);
                     },
                     15000);
         }},
        {QStringLiteral("subscene: remove"),
         [this](Next next) {
             if (m_subUuid.isEmpty())
                 return next();
             m_p.subscene->setHost(m_host, QStringLiteral("obc_m6_host"));
             waitIdle([this, next] {
                 m_p.subscene->subscene()->remove([this, next] {
                     check(!m_p.subscene->subscene()->state().assigned, QStringLiteral("SUBSCENE DELETE (Delete SUBSCENE step)"));
                     next();
                 });
             });
         }},
        {QStringLiteral("script: add and compile with an error"),
         [this, s, show](Next next) {
             s->createAtEnd();
             waitIdle([this, s, show, next] {
                 m_scripted = m_engine->sceneTree()->lastRootHandle();
                 s->rename({m_scripted}, QStringLiteral("obc_m6_scripted"));
                 s->containerEdit({m_scripted}, QStringLiteral("Add Script"), {script::addScriptMutation(m_scripted)}, true);
                 waitIdle([this, show, next] {
                     bool has = false;
                     if (const SceneTreeRow *r = m_engine->sceneTree()->row(m_scripted))
                         for (const TreeItem &it : r->items)
                             has = has || it.name == QLatin1String("SCRIPT");
                     check(has, QStringLiteral("SCRIPT SET SCRIPT*SCRIPT: the row shows a script (Add Script)"));
                     if (!m_engine->backend()->capabilities().hasScripting) {
                         skip(QStringLiteral("script compile with an error: VizScript not available (NR§8)"));
                         next();
                         return;
                     }
                     show(QStringLiteral("ScriptEditor"));
                     m_p.script->showContainerScript(m_scripted, QStringLiteral("obc_m6_scripted"));
                     waitFor(QStringLiteral("script loaded"),
                             [this] { return m_p.script->session()->owner() == cmd::loc(m_scripted) && !m_p.script->session()->busy(); },
                             [this, next] {
                                 m_p.script->editor()->setPlainText(QStringLiteral("sub OnInit()\n\tthis.name = = \"x\"\nend sub\n"));
                                 m_p.script->compileAndRun();
                                 waitIdle([this, next] {
                                     const script::CompileStatus &c = m_p.script->session()->lastCompile();
                                     check(c.valid && !c.ok && c.line == 2, QStringLiteral("compile error reported at line %1 col %2: %3").arg(c.line).arg(c.column).arg(c.message));
                                     check(m_p.script->statusText().startsWith(QLatin1String("Error")), QStringLiteral("status bar shows the error"));
                                     check(m_p.script->editor()->textCursor().blockNumber() + 1 == 2, QStringLiteral("cursor moved to the error line"));
                                     next();
                                 });
                             });
                 });
             });
         }},
        {QStringLiteral("script: fix, run, parameters, stop"),
         [this, grab](Next next) {
             if (!m_engine->backend()->capabilities().hasScripting) {
                 skip(QStringLiteral("script run, parameters, tracepoints, stop: VizScript not available (NR§8)"));
                 next();
                 return;
             }
             const QString fixed = QStringLiteral("sub OnInitParameters()\n\tRegisterParameterInt(\"count\", \"Count\", 3, 0, 10)\nend sub\n"
                                                  "sub OnInit()\n\tthis.name = \"obc_m6_scripted_ok\"\nend sub\n");
             // The left column's script tab is open before the compile: the new
             // parameter must reach it (ui §5.5); the dock has no parameter page.
             m_engine->session()->select({m_scripted});
             waitIdle([this, fixed, grab, next] {
             m_p.openScriptTab();
             bool tab = false;
             m_p.scriptTabParams(&tab);
             check(tab, QStringLiteral("left column shows the container's script tab"));
             m_p.script->editor()->setPlainText(fixed);
             m_p.script->compileAndRun();
             waitIdle([this, fixed, grab, next] {
                 script::ScriptSession *ss = m_p.script->session();
                 check(m_p.script->findChildren<ui::PluginPage *>().isEmpty(), QStringLiteral("Script Editor has no parameter page"));
                 bool shown = false;
                 const QStringList names = m_p.scriptTabParams(&shown);
                 check(shown && names.contains(QLatin1String("count")), QStringLiteral("compiled parameter on the left column: %1").arg(names.join(u' ')));
                 check(ss->lastCompile().ok && ss->state() == script::State::Running,
                       QStringLiteral("fixed script compiles and runs (%1, %2)").arg(ss->lastCompile().message, script::stateWord(ss->state())));
                 get(cmd::loc(m_scripted) + QStringLiteral("*NAME GET"), [this, fixed, grab, next](bool, const QString &n) {
                     check(n.trimmed() == QLatin1String("obc_m6_scripted_ok"), QStringLiteral("OnInit ran: container renamed to '%1'").arg(n.trimmed()));
                     get(script::sourceGet(cmd::loc(m_scripted)), [this, fixed, grab, next](bool, const QString &src) {
                         check(script::stripSource(src) == fixed, QStringLiteral("SOURCE_CODE round trip (quoted SET, E§8.2)"));
                         get(script::instance(cmd::loc(m_scripted)) + QStringLiteral("*count GET"), [this, grab, next](bool ok, const QString &c) {
                             check(ok && c.trimmed() == QLatin1String("3"), QStringLiteral("script parameter count = %1 (E§8.6)").arg(c.trimmed()));
                             grab(QStringLiteral("ScriptEditor"), QStringLiteral("script"));
                             m_p.script->session()->toggleTracepoint(5);
                             get(script::tracepoints(cmd::loc(m_scripted)), [this, next](bool, const QString &tp) {
                                 check(script::parseTracepoints(tp).contains(5), QStringLiteral("tracepoint on line 5 (%1)").arg(tp.trimmed()));
                                 m_p.script->session()->toggleTracepoint(5);
                                 m_p.script->stop();
                                 waitIdle([this, next] {
                                     check(m_p.script->session()->state() == script::State::Editing, QStringLiteral("Stop Script -> EDITING"));
                                     next();
                                 });
                             });
                         });
                     });
                 });
             }, 400);
             });
         }},
        {QStringLiteral("archive: export"),
         [this, archive, root](Next next) {
             makeSceneAsset(m_archPath, QStringLiteral("archived_box"), [this, archive, root, next](const QString &uuid) {
                 m_archUuid = uuid;
                 if (uuid.isEmpty())
                     return next();
                 if (QFileInfo::exists(m_archiveFile)) {
                     check(false, QStringLiteral("refusing to overwrite %1").arg(m_archiveFile));
                     return next();
                 }
                 archive->clear([this, archive, root, next] {
                     archive->add(QStringLiteral("SCENE"), m_archUuid, [this, archive, root, next](bool ok, const QString &err) {
                         check(ok, QStringLiteral("ARCHIVE*SCENE ADD %1 %2").arg(m_archUuid, err));
                         archive->list([this, archive, root, next](const archive::ArchiveSession::Listing &l) {
                             check(archive::allUnder(l.content, root) && l.content.size() >= 1,
                                   QStringLiteral("archive content under %1: %2").arg(root, l.content.value(0).word()));
                             archive->store(m_archiveFile, [this, archive, next](bool ok2, const QString &err2) {
                                 check(ok2 && QFileInfo(m_archiveFile).size() > 0,
                                       QStringLiteral("ARCHIVE STORE %1 (%2 bytes) %3").arg(m_archiveFile).arg(QFileInfo(m_archiveFile).size()).arg(err2));
                                 archive->list([this, next](const archive::ArchiveSession::Listing &l2) {
                                     check(l2.content.isEmpty(), QStringLiteral("STORE clears the archive (E§5.4)"));
                                     next();
                                 });
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("archive: list and import our own archive"),
         [this, archive, root](Next next) {
             if (m_archUuid.isEmpty() || !QFileInfo::exists(m_archiveFile))
                 return next();
             archive->open(m_archiveFile, [this, archive, root, next](const archive::ArchiveSession::Listing &l) {
                 const bool ours = l.ok && archive::allUnder(l.content, root);
                 check(ours, QStringLiteral("ARCHIVE OPEN of our export: %1 item(s), all under %2").arg(l.content.size()).arg(root));
                 if (!ours) {
                     archive->clear();
                     return next();
                 }
                 const QList<archive::Item> content = l.content;
                 // Delete the source asset (ours, under the test root) so the import re-creates it.
                 m_gh->resolveFolderPath(root, this, [this, archive, root, content, next](const GhError &e, GhUuid folder) {
                     if (e) {
                         check(false, QStringLiteral("test folder %1: %2").arg(root, e.message()));
                         return next();
                     }
                     m_gh->fileId(folder, m_archPath.section(u'/', -1), gh::ObjectType::Scene, this,
                                  [this, archive, root, content, folder, next](const GhError &e2, GhUuid file) {
                                      if (e2) {
                                          check(false, QStringLiteral("archive source asset: %1").arg(e2.message()));
                                          return next();
                                      }
                                      m_gh->deleteFile(folder, file, this, [this, archive, root, content, next](const GhError &e3) {
                                          check(!e3, QStringLiteral("deleted %1 from the hub before the import").arg(m_archPath));
                                          archive->plan(content, [this, archive, root, next](const archive::ImportPlan &p) {
                                              check(!p.anyExisting() && p.everything(), QStringLiteral("existence check: every item is new"));
                                              archive->import(m_archiveFile, p, root, [this, archive, next](bool ok, const QString &err) {
                                                  check(ok, QStringLiteral("ARCHIVE IMPORT (as is) %1").arg(err));
                                                  m_gh->resolveFolderPath(m_p.restrictRoot, this, [this, archive, next](const GhError &e4, GhUuid f) {
                                                      m_gh->fileId(f, m_archPath.section(u'/', -1), gh::ObjectType::Scene, this,
                                                                   [this, archive, e4, next](const GhError &e5, GhUuid id) {
                                                                       check(!e4 && !e5 && id.toEngineString() == m_archUuid,
                                                                             QStringLiteral("the scene is back at its archived path with its archived uuid %1").arg(id.toEngineString()));
                                                                       // A second plan now finds it: the conflict check works.
                                                                       archive->open(m_archiveFile, [this, archive, next](const archive::ArchiveSession::Listing &l2) {
                                                                           archive->plan(l2.content, [this, archive, next](const archive::ImportPlan &p2) {
                                                                               check(p2.anyExisting() && p2.selected().isEmpty(),
                                                                                     QStringLiteral("re-check: the item exists and is skipped by default (no second import)"));
                                                                               archive->clear([next] { next(); });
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
         }},
        {QStringLiteral("file import"),
         [this, link, root](Next next) {
             QDir().mkpath(m_importDir);
             QImage img(32, 32, QImage::Format_RGB32);
             img.fill(QColor(200, 40, 40));
             const QString png = QDir(m_importDir).filePath(m_imgName + QStringLiteral(".png"));
             const QString obj = QDir(m_importDir).filePath(m_geoName + QStringLiteral(".obj"));
             img.save(png);
             QFile f(obj);
             if (f.open(QIODevice::WriteOnly))
                 f.write("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
             f.close();
             link->send(fileimport::listCmd(m_importDir, QStringLiteral("ALL"), link->paths()), this, [this, png, obj, root, next](const EngineReply &r) {
                 const auto files = fileimport::parseImportable(r.payload);
                 // A backend without a geometry importer lists only the image (NC FI-01, FI-04).
                 bool geomListed = false;
                 for (const fileimport::ImportableFile &f : files)
                     geomListed = geomListed || f.type == QLatin1String("GEOM");
                 if (!geomListed)
                     skip(QStringLiteral("OBJ import: no geometry importer in this backend (NC§22)"));
                 check(files.size() == (geomListed ? 2 : 1),
                       QStringLiteral("GET_IMPORTABLE_FILES lists %1 file(s) in %2").arg(files.size()).arg(m_importDir));
                 auto *imp = new fileimport::Importer(m_engine->link(), this);
                 auto asked = std::make_shared<int>(0);
                 imp->setResolver([asked](const fileimport::Job &, std::function<void(const fileimport::Resolution &)> reply) {
                     ++*asked;
                     reply({fileimport::Resolution::Kind::Skip, {}});
                 });
                 QList<fileimport::Job> jobs{{png, QStringLiteral("IMAGE"), root, m_imgName, QStringLiteral("DXTSMART")}};
                 if (geomListed)
                     jobs.append({obj, QStringLiteral("GEOM"), root, m_geoName, {}});
                 imp->run(jobs, root, [this, imp, asked, jobs, root, next](const QList<fileimport::Result> &res) {
                     check(*asked == 0 && res.size() == jobs.size() && res[0].imported && (res.size() < 2 || res[1].imported),
                           QStringLiteral("imported %1 and %2 (%3, %4)").arg(m_imgName, m_geoName, res.value(0).location, res.value(1).location));
                     get(fileimport::existCmd(QStringLiteral("IMAGE"), root, m_imgName), [this, imp, asked, jobs, root, next](bool, const QString &ex) {
                         check(ex.trimmed() == QLatin1String("1"), QStringLiteral("IMAGE EXIST after the import = %1").arg(ex.trimmed()));
                         imp->run({jobs.first()}, root, [this, imp, asked, next](const QList<fileimport::Result> &res2) {
                             check(*asked == 1 && res2.size() == 1 && res2[0].skipped && !res2[0].imported,
                                   QStringLiteral("second import of the same name: conflict asked, skipped (E§6.4)"));
                             imp->deleteLater();
                             next();
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("dropped file classification"),
         [this, link](Next next) {
             // ui/editor-m6.md §7.5: what the engine says about a file dropped on the Asset View.
             const QString png = QDir(m_importDir).filePath(m_imgName + QStringLiteral(".png"));
             get(fileimport::importableCmd(png, link->paths()), [this, link, next](bool sent, const QString &p) {
                 QString type, name;
                 const bool ok = sent && fileimport::parseIsImportable(p, &type, &name);
                 check(ok && type == QLatin1String("IMAGE") && name == m_imgName, QStringLiteral("MAIN IS_IMPORTABLE -> %1").arg(p.trimmed()));
                 get(fileimport::importableCmd(QDir(m_importDir).filePath(QStringLiteral("nothing.xyz")), link->paths()),
                     [this, next](bool sent2, const QString &p2) {
                         QString t, n;
                         check(!sent2 || !fileimport::parseIsImportable(p2, &t, &n), QStringLiteral("an unknown file is not importable"));
                         next();
                     });
             });
         }},
        {QStringLiteral("FBX scene import"),
         [this, link, root](Next next) {
             // specs/protocol/fbx-import.md §1.2: our own one-triangle ASCII FBX through the import task.
             const QString name = QStringLiteral("obc_m6_fbx_") + m_stamp;
             const QString file = QDir(m_importDir).filePath(name + QStringLiteral(".fbx"));
             QFile f(file);
             if (f.open(QIODevice::WriteOnly)) {
                 f.write("; FBX 7.4.0 project file\nFBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n}\n"
                         "Objects:  {\n\tGeometry: 5, \"Geometry::g\", \"Mesh\" {\n"
                         "\t\tVertices: *9 {\n\t\t\ta: 0,0,0,10,0,0,0,10,0\n\t\t}\n\t\tPolygonVertexIndex: *3 {\n\t\t\ta: 0,1,-3\n\t\t}\n\t}\n"
                         "\tModel: 7, \"Model::obc_tri\", \"Mesh\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n"
                         "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",1,2,3\n\t\t}\n\t}\n}\n"
                         "Connections:  {\n\tC: \"OO\",5,7\n\tC: \"OO\",7,0\n}\n");
                 f.close();
             }
             get(fileimport::importableCmd(file, link->paths()), [this, link, root, name, file, next](bool sent, const QString &p) {
                 QString type, n;
                 const bool scene = sent && fileimport::parseIsImportable(p, &type, &n) && type == QLatin1String("SCENE") && n == name;
                 if (!scene) {
                     skip(QStringLiteral("FBX import: not available on this backend (%1)").arg(p.trimmed()));
                     return next();
                 }
                 auto *imp = new fileimport::Importer(m_engine->link(), this);
                 fileimport::Job job{file, QStringLiteral("SCENE"), root, name};
                 imp->run({job}, root, [this, imp, root, name, next](const QList<fileimport::Result> &res) {
                     imp->deleteLater();
                     check(res.size() == 1 && res[0].imported, QStringLiteral("FBX imported as %1 %2").arg(res.value(0).location, res.value(0).error));
                     get(fileimport::existCmd(QStringLiteral("SCENE"), root, name), [this, next](bool, const QString &ex) {
                         check(ex.trimmed() == QLatin1String("1"), QStringLiteral("SCENE EXIST after the FBX import = %1").arg(ex.trimmed()));
                         next();
                     });
                 });
             });
         }},
        {QStringLiteral("OBJ and FBX export"),
         [this, link, root](Next next) {
             // specs/protocol/obc-export.md: the imported geometry back to OBJ, the imported FBX scene back to FBX.
             using namespace assetexport;
             if (!supported(link, Kind::Geometry) || !supported(link, Kind::Scene)) {
                 skip(QStringLiteral("OBJ / FBX export: not available on this backend"));
                 return next();
             }
             const QString dir = QDir(m_importDir).filePath(QStringLiteral("export3d"));
             QDir().mkpath(dir);
             const QString scene = QStringLiteral("obc_m6_fbx_") + m_stamp;
             auto *exp = new Exporter(link, this);
             exp->run({{Kind::Geometry, root + u'/' + m_geoName, m_geoName},
                       {Kind::Scene, root + u'/' + scene, scene},
                       {Kind::Scene, root + u'/' + scene + QStringLiteral("_missing"), scene + QStringLiteral("_missing")}},
                      dir, Options(), [this, exp, dir, scene, next](const QList<Result> &res) {
                          exp->deleteLater();
                          QFile obj(QDir(dir).filePath(m_geoName + QStringLiteral(".obj")));
                          const QByteArray objText = obj.open(QIODevice::ReadOnly) ? obj.readAll() : QByteArray();
                          check(res.size() == 3 && res[0].exported && objText.contains("\nv ") && objText.contains("\nf "),
                                QStringLiteral("geometry exported to %1: %2 bytes (%3)").arg(res.value(0).files.value(0)).arg(objText.size()).arg(res.value(0).error));
                          QFile fbx(QDir(dir).filePath(scene + QStringLiteral(".fbx")));
                          const QByteArray head = fbx.open(QIODevice::ReadOnly) ? fbx.read(20) : QByteArray();
                          check(res.size() == 3 && res[1].exported && head.startsWith("Kaydara FBX Binary") && fbx.size() > 1000,
                                QStringLiteral("scene exported to %1: %2 bytes (%3)").arg(res.value(1).files.value(0)).arg(fbx.size()).arg(res.value(1).error));
                          check(res.size() == 3 && !res[2].exported && !res[2].error.isEmpty(),
                                QStringLiteral("a missing scene is reported: %1").arg(res.value(2).error));
                          next();
                      });
         }},
        {QStringLiteral("image export"),
         [this, link, root](Next next) {
             // specs/protocol/image-export.md: the engine writes the imported picture back to files.
             const QString dir = QDir(m_importDir).filePath(QStringLiteral("export"));
             QDir().mkpath(dir);
             const QString loc = QStringLiteral("IMAGE*") + root.mid(1) + u'/' + m_imgName;
             auto *exp = new imageexport::Exporter(link, this);
             exp->run({{loc, m_imgName}, {loc + QStringLiteral("_missing"), m_imgName + QStringLiteral("_missing")}}, dir, QStringLiteral("png"),
                      [this, exp, dir, loc, next](const QList<imageexport::Result> &res) {
                          const QImage img(res.value(0).file);
                          const QColor c = img.pixelColor(img.isNull() ? QPoint() : QPoint(16, 16));
                          check(res.size() == 2 && res[0].exported && img.size() == QSize(32, 32) && !img.hasAlphaChannel()
                                    && qAbs(c.red() - 200) <= 1 && qAbs(c.green() - 40) <= 1 && qAbs(c.blue() - 40) <= 1,
                                QStringLiteral("exported %1: %2x%3, alpha %4, pixel %5 (%6)")
                                    .arg(res.value(0).file).arg(img.width()).arg(img.height()).arg(img.hasAlphaChannel()).arg(c.name(), res.value(0).error));
                          check(res.size() == 2 && !res[1].exported && res[1].error.contains(QLatin1String("does not exist in Imagepool")),
                                QStringLiteral("a missing image is reported and does not stop the rest: %1").arg(res.value(1).error));
                          exp->run({{loc, m_imgName}}, dir, QStringLiteral("tga"), [this, exp, dir, next](const QList<imageexport::Result> &res2) {
                              const QFileInfo fi(QDir(dir).filePath(m_imgName + QStringLiteral(".tga")));
                              // 18-byte header + 32*32*3: an RGB picture stays RGB (IE§4.1).
                              check(res2.value(0).exported && fi.size() == 18 + 32 * 32 * 3,
                                    QStringLiteral("tga export: %1 bytes (%2)").arg(fi.size()).arg(res2.value(0).error));
                              exp->deleteLater();
                              next();
                          });
                      });
         }},
        {QStringLiteral("merge, geometry save and load"),
         [this, link, root](Next next) {
             // specs/protocol/merge-split-geometry.md: merge a group, save its geometry as an
             // asset, load the asset on another container, split the reference.
             SceneSession *s = m_engine->session();
             if (!link->capabilities().canMergeGeometry || !s) {
                 skip(QStringLiteral("merge / geometry save: not available on this backend (NC T-29)"));
                 return next();
             }
             const QString scene = s->scene();
             const QString name = QStringLiteral("obc_m6_merged_") + m_stamp;
             auto handleOf = [](const QString &payload) { return payload.trimmed().mid(1).toInt(); };
             get(cmd::treeCreate(scene, TreePos::Top), [=, this](bool, const QString &g) {
                 const int group = handleOf(g);
                 get(cmd::treeCreate(scene, TreePos::Right, group), [=, this](bool, const QString &c) {
                     const int child = handleOf(c);
                     check(group > 0 && child > 0, QStringLiteral("group #%1 with child #%2").arg(group).arg(child));
                     const QString G = cmd::loc(group);
                     link->post(cmd::loc(child) + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
                     get(G + QStringLiteral("*GEOM GET_GROUP"), [=, this](bool, const QString &before) {
                         link->post(cmd::merge(group, true, true));
                         get(G + QStringLiteral("*GEOM GET_GROUP"), [=, this](bool, const QString &after) {
                             check(before.trimmed() == QLatin1String("GROUP") && after.trimmed() == QLatin1String("UNGROUP"),
                                   QStringLiteral("GET_GROUP %1 -> %2 by MERGE 1 1").arg(before.trimmed(), after.trimmed()));
                             s->saveGeometryAsset(group, root + u'/' + name, [=, this](const QString &uuid, const QString &error) {
                                 check(error.isEmpty() && uuid.startsWith(u'<'), QStringLiteral("GEOM SAVE_TO_DATABASE -> %1 %2").arg(uuid, error));
                                 get(fileimport::existCmd(QStringLiteral("GEOM"), root, name), [=, this](bool, const QString &ex) {
                                     check(ex.trimmed() == QLatin1String("1"), QStringLiteral("GEOM EXIST after the save = %1").arg(ex.trimmed()));
                                     get(G + QStringLiteral("*GEOM*TYPE GET"), [=, this](bool, const QString &own) {
                                         check(own.trimmed() == QLatin1String("DEFAULT"),
                                               QStringLiteral("the saved container keeps its own geometry (TYPE %1)").arg(own.trimmed()));
                                         get(cmd::treeCreate(scene, TreePos::Top), [=, this](bool, const QString &u) {
                                             const int user = handleOf(u);
                                             const QString U = cmd::loc(user);
                                             get(U + QStringLiteral("*GEOM SET ") + uuid, [=, this](bool okSet, const QString &) {
                                                 get(U + QStringLiteral("*GEOM*TYPE GET"), [=, this](bool, const QString &type) {
                                                     get(U + QStringLiteral("*GEOM GET_GROUP"), [=, this](bool, const QString &grp) {
                                                         check(okSet && type.trimmed() == QLatin1String("REFERENCE") && grp.trimmed() == QLatin1String("UNGROUP"),
                                                               QStringLiteral("loaded on #%1: TYPE %2, GET_GROUP %3").arg(user).arg(type.trimmed(), grp.trimmed()));
                                                         link->post(cmd::split(user, false));
                                                         get(U + QStringLiteral("*GEOM GET_GROUP"), [=, this](bool, const QString &split) {
                                                             check(split.trimmed() == QLatin1String("GROUP"),
                                                                   QStringLiteral("split of the reference copies the tree (GET_GROUP %1)").arg(split.trimmed()));
                                                             link->post(cmd::split(group, false));
                                                             get(G + QStringLiteral("*GEOM GET_GROUP"), [=, this](bool, const QString &back) {
                                                                 check(back.trimmed() == QLatin1String("GROUP"),
                                                                       QStringLiteral("split of the merged group (GET_GROUP %1)").arg(back.trimmed()));
                                                                 s->refresh();
                                                                 next();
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
                     });
                 });
             });
         }},
        {QStringLiteral("configuration (read only)"),
         [this](Next next) {
             auto *cfg = new config::EngineConfig(m_engine->link(), this);
             cfg->read({QStringLiteral("CFG_FILE_PATH"), QStringLiteral("IMPORT_DEFAULT_TYPE"), QStringLiteral("TREE_COLORS"),
                        QStringLiteral("IMPORT*1*TYPE"), QStringLiteral("SCENE_DEFAULTS*RENDERENGINE_VERSION")},
                       [this, cfg, next](const QHash<QString, QString> &v) {
                           // Without an engine configuration file the path reads empty (NC CF-02).
                           const bool cfgFile = m_engine->backend()->capabilities().canWriteEngineConfig;
                           // The original's .cfg, or an OBC renderer's obc-renderer.conf (config=obc, SG§3.1).
                           const QString cfgPath = v.value(QStringLiteral("CFG_FILE_PATH"));
                           check((!cfgFile || cfgPath.endsWith(QLatin1String(".cfg"), Qt::CaseInsensitive) || cfgPath.endsWith(QLatin1String(".conf")))
                                     && !v.value(QStringLiteral("TREE_COLORS")).isEmpty(),
                                 QStringLiteral("CONFIGURATION reads: %1, import default %2, render engine %3")
                                     .arg(v.value(QStringLiteral("CFG_FILE_PATH")), v.value(QStringLiteral("IMPORT_DEFAULT_TYPE")),
                                          v.value(QStringLiteral("SCENE_DEFAULTS*RENDERENGINE_VERSION"))));
                           cfg->deleteLater();
                           next();
                       });
         }},
        {QStringLiteral("On Air state (read only)"),
         [this](Next next) {
             get(QStringLiteral("MAIN IS_ON_AIR"), [this, next](bool ok, const QString &p) {
                 check(ok && p.trimmed() == QLatin1String("0"), QStringLiteral("MAIN IS_ON_AIR = %1 (Edit mode)").arg(p.trimmed()));
                 next();
             });
         }},
        {QStringLiteral("live inputs"),
         [this, s, link, grab, show](Next next) {
             // live-inputs.md, live-sources.md: an OBC renderer with a source on Live1 (its
             // configuration's [livein.1], e.g. lavfi:testsrc2): no CONFIGURATION SET is sent.
             if (!link->capabilities().hasToken(QStringLiteral("live-inputs"))) {
                 skip(QStringLiteral("live inputs: the engine has no OBC sources (capability live-inputs)"));
                 next();
                 return;
             }
             auto status = std::make_shared<QString>();
             auto poll = std::make_shared<std::function<void(int)>>();
             *poll = [this, status, poll, s, link, grab, show, next](int left) {
                 get(QStringLiteral("CONFIGURATION*OBC_LIVEIN*1*STATUS GET"), [=, this](bool, const QString &st) {
                     *status = st.trimmed();
                     if (*status == QLatin1String("NO_SOURCE")) {
                         skip(QStringLiteral("live inputs: Live1 has no source in the renderer's configuration"));
                         next();
                         return;
                     }
                     if (!status->startsWith(QLatin1String("OK")) && left > 0) {
                         QTimer::singleShot(200, this, [poll, left] { (*poll)(left - 1); });
                         return;
                     }
                     check(status->startsWith(QLatin1String("OK")), QStringLiteral("Live1 source status: %1").arg(*status));
                     // The editor's drop of Live1 onto empty tree space: a container with the channel as texture.
                     s->dropMediaAsset(0, 1);
                     waitFor(QStringLiteral("the Live1 container"), [this] { return rowByName(QStringLiteral("Live1")) != 0; }, [=, this] {
                         const int c = rowByName(QStringLiteral("Live1"));
                         get(m_scene + QStringLiteral("*VIDEO*VIDEOIN*1*TARGET GET"), [=, this](bool, const QString &t) {
                             check(t.trimmed() == QLatin1String("TEXTURE") || t.trimmed() == QLatin1String("HYBRID"),
                                   QStringLiteral("Live1 dropped: the channel is used as texture (%1)").arg(t.trimmed()));
                             get(m_scene + QStringLiteral("*VIDEO*VIDEOIN*1*RESOLUTION GET"), [=, this](bool, const QString &res) {
                                 check(status->mid(3).startsWith(res.trimmed()), QStringLiteral("the channel's resolution follows the source (%1)").arg(res.trimmed()));
                                 // Live2 as a DVE through the Media Asset manager's command (LI§2.5).
                                 link->send(cmd::rememberStart({m_scene + QStringLiteral("*VIDEO*VIDEOIN*2")}, QStringLiteral("Set to DVE")));
                                 link->send(m_scene + QStringLiteral("*VIDEO*VIDEOIN*2*TARGET SET DVE"));
                                 link->send(cmd::rememberEnd());
                                 get(m_scene + QStringLiteral("*MEDIA_ASSETS*DVE*DATA GET"), [=, this](bool, const QString &dve) {
                                     check(dve.contains(QLatin1String("{ LIVE2 1 \"Live2\"")), QStringLiteral("Live2 in the DVE list"));
                                     show(QStringLiteral("Media"));
                                     if (m_p.media) {
                                         m_p.media->session()->refresh();
                                         m_p.media->selectChannel(2);
                                     }
                                     QTimer::singleShot(1500, this, [=, this] {
                                         if (m_p.media) {
                                             bool listed = false;
                                             for (const media::Entry &e : m_p.media->session()->list(QStringLiteral("DVE")))
                                                 listed = listed || e.liveChannel() == 2;
                                             check(listed, QStringLiteral("the Media dock lists Live2 as DVE"));
                                         }
                                         grab(QStringLiteral("Media"), QStringLiteral("live_inputs"));
                                         // Back as it was (after the grab, 250 ms later): Live2 inactive, the container removed.
                                         QTimer::singleShot(600, this, [=, this] {
                                             link->send(m_scene + QStringLiteral("*VIDEO*VIDEOIN*2*TARGET SET INACTIVE"));
                                             s->deleteContainers({c});
                                             waitFor(QStringLiteral("the Live1 container removed"), [this] { return rowByName(QStringLiteral("Live1")) == 0; }, next);
                                         });
                                     });
                                 });
                             });
                         });
                     });
                 });
             };
             (*poll)(50);
         }},
        {QStringLiteral("clip channels"),
         [this, s, link, grab, show](Next next) {
             // clip-channels.md, clip-players.md: an OBC renderer with clip players and a clip in
             // its clip root ([clipin] root): the root listed through the renderer, Clip1 dropped on
             // the tree, the clip loaded and played, the stage clip channel created. No
             // CONFIGURATION SET is sent.
             if (!link->capabilities().hasToken(QStringLiteral("clip-channels"))) {
                 skip(QStringLiteral("clip channels: the engine has no OBC clip players (capability clip-channels)"));
                 next();
                 return;
             }
             get(QStringLiteral("CONFIGURATION*OBC_CLIPIN*LIST GET \"\""), [=, this](bool ok, const QString &list) {
                 QString clip;
                 for (const QString &line : list.split(u'\n', Qt::SkipEmptyParts)) {
                     const QString name = line.mid(2).section(u' ', 0, -2);
                     if (line.startsWith(QLatin1String("F ")) && QRegularExpression(QStringLiteral("\\.(mov|mp4|mxf|avi|mkv)$"), QRegularExpression::CaseInsensitiveOption).match(name).hasMatch()) {
                         clip = name;
                         break;
                     }
                 }
                 check(ok, QStringLiteral("the renderer lists its clip root"));
                 if (clip.isEmpty()) {
                     skip(QStringLiteral("clip channels: no clip in the renderer's clip root"));
                     next();
                     return;
                 }
                 s->dropMediaAsset(0, media::ClipPictureBase + 1);
                 waitFor(QStringLiteral("the Clip1 container"), [this] { return rowByName(QStringLiteral("Clip1")) != 0; }, [=, this] {
                     const int c = rowByName(QStringLiteral("Clip1"));
                     const QString C = m_scene + QStringLiteral("*VIDEO*CLIPIN*1");
                     link->send(cmd::rememberStart({C}, QStringLiteral("Clip")));
                     link->send(C + QStringLiteral("*NAME SET \"<clip_root>%1\"").arg(clip));
                     link->send(cmd::rememberEnd());
                     link->send(C + QStringLiteral("*CONTROL PLAY"));
                     auto poll = std::make_shared<std::function<void(int)>>();
                     *poll = [=, this](int left) {
                         get(C + QStringLiteral("*STATUS GET"), [=, this](bool, const QString &st) {
                             const qint64 pos = st.section(QStringLiteral("current_position "), 1).section(u'\n', 0, 0).toLongLong();
                             if (pos <= 2 && left > 0) {
                                 QTimer::singleShot(100, this, [poll, left] { (*poll)(left - 1); });
                                 return;
                             }
                             check(pos > 2, QStringLiteral("Clip1 plays %1 (position %2)").arg(clip).arg(pos));
                             show(QStringLiteral("Media"));
                             if (m_p.media) {
                                 m_p.media->session()->refresh();
                                 m_p.media->selectChannel(media::ClipPictureBase + 1);
                             }
                             // The stage clip channel (CL§4.1): Clip1 → Clip in a director, one key.
                             get(m_scene + QStringLiteral("*STAGE ADD ClipCheck"), [=, this](bool, const QString &) {
                                 get(C + QStringLiteral(" CREATE_ANIMATION_CHANNEL ID ClipCheck"), [=, this](bool okc, const QString &ch) {
                                     check(okc && ch.trimmed().startsWith(u'#'), QStringLiteral("the Clip stage channel created (%1)").arg(ch.trimmed()));
                                     get(ch.trimmed() + QStringLiteral(" ADD_KEYFRAME_AT_TIME 0"), [=, this](bool, const QString &key) {
                                         get(key.trimmed() + QStringLiteral("*CLIPNAME SET \"<clip_root>%1\"").arg(clip), [=, this](bool, const QString &) {
                                             get(key.trimmed() + QStringLiteral("*DATA GET"), [=, this](bool, const QString &data) {
                                                 check(data.startsWith(QLatin1String("KEYFRAME CVKeyframeTarga3200Clip")) && data.contains(clip),
                                                       QStringLiteral("the clip key holds the clip"));
                                                 QTimer::singleShot(1200, this, [=, this] {
                                                     grab(QStringLiteral("Media"), QStringLiteral("clip_channels"));
                                                     QTimer::singleShot(600, this, [=, this] {
                                                         link->send(C + QStringLiteral("*CONTROL FLUSH"));
                                                         link->send(m_scene + QStringLiteral("*STAGE*DIRECTOR*$ClipCheck DELETE"));
                                                         link->send(C + QStringLiteral("*TARGET SET INACTIVE"));
                                                         s->deleteContainers({c});
                                                         waitFor(QStringLiteral("the Clip1 container removed"), [this] { return rowByName(QStringLiteral("Clip1")) == 0; }, next);
                                                     });
                                                 });
                                             });
                                         });
                                     });
                                 });
                             });
                         });
                     };
                     (*poll)(60);
                 });
             });
         }},
        {QStringLiteral("global media assets"),
         [this, s, show, grab](Next next) {
             // ui/global-media-assets.md GMA§1, §2.5, §2.6: the Scene tab's Global Media Assets
             // panel and the Global Settings image zones send the GMA§ commands through their
             // models (one undo step each), the Media dock's Foreground entry its graphics target;
             // each step read back independently, then everything set back.
             if (!m_p.scene) {
                 skip(QStringLiteral("global media assets: no Scene tab"));
                 next();
                 return;
             }
             show(QStringLiteral("Scene"));
             m_p.scene->showPanel(ScenePanel::kMediaAssetsPanel);
             props::PropertyModel *gma = m_p.scene->panelModel(ScenePanel::kMediaAssetsPanel);
             props::PropertyModel *global = m_p.scene->panelModel(ScenePanel::kGlobalSettingsPanel);
             if (!gma || !global) {
                 check(false, QStringLiteral("the Global Media Assets and Global Settings panels exist"));
                 next();
                 return;
             }
             const QString S = m_scene;
             waitFor(QStringLiteral("the panel's values"), [gma] { return gma->hasData() && !gma->isRefreshing(); }, [=, this] {
                 check(gma->value(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL")).available, QStringLiteral("GMA panel: VBI Source read"));
                 const QString vbiBefore = gma->value(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL")).value.toString();
                 const bool dveBefore = gma->value(QStringLiteral("VIDEO*GLOBAL*SHOW_INPUT_CHANNELS")).value.toBool();
                 const QString gfxBefore = gma->value(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL")).value.toString();
                 gma->commit(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL"), QStringLiteral("CLIP3"));
                 gma->commit(QStringLiteral("VIDEO*GLOBAL*SHOW_INPUT_CHANNELS"), !dveBefore);
                 gma->commit(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL"), QStringLiteral("GFX32"));
                 waitIdle([=, this] {
                     check(s->undoState().labels.contains(QStringLiteral("VBI Source")) && s->undoState().labels.contains(QStringLiteral("GFX Video Output")),
                           QStringLiteral("GMA panel: one undo step per row, labelled with the row"));
                     get(S + QStringLiteral("*VIDEO*GLOBAL*VBI_CHANNEL GET"), [=, this](bool, const QString &vbi) {
                         check(vbi.trimmed() == QLatin1String("CLIP3"), QStringLiteral("VBI Source → %1").arg(vbi.trimmed()));
                         get(S + QStringLiteral("*VIDEO*GLOBAL*GFX_OUT_CHANNEL GET"), [=, this](bool, const QString &gfx) {
                             check(gfx.startsWith(QLatin1String("GFX32")), QStringLiteral("GFX Video Output → %1").arg(gfx.trimmed()));
                             gma->refresh();
                             waitFor(QStringLiteral("re-read"), [gma] { return !gma->isRefreshing(); }, [=, this] {
                                 check(gma->value(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL")).value.toString() == QLatin1String("GFX32"),
                                       QStringLiteral("the GFX row shows GFX 32 (the warning parsed apart)"));
                                 grab(QStringLiteral("Scene"), QStringLiteral("global_media_assets"));
                                 // Global Settings: Live1 on the Background zone, Active.
                                 global->commit(QStringLiteral("BACKGROUND*IMAGE*IMAGE"), QStringLiteral("BUILT_IN*IMAGE*LIVE1"));
                                 global->commit(QStringLiteral("BACKGROUND*IMAGE*ACTIVE"), true);
                                 waitIdle([=, this] {
                                     get(S + QStringLiteral("*BACKGROUND*IMAGE*NAME GET"), [=, this](bool, const QString &name) {
                                         check(name.trimmed() == QLatin1String("LIVE1"), QStringLiteral("Background zone → %1").arg(name.trimmed()));
                                         get(S + QStringLiteral("*BACKGROUND*IMAGE*ACTIVE GET"), [=, this](bool, const QString &act) {
                                             check(act.trimmed() == QLatin1String("1"), QStringLiteral("Background zone Active"));
                                             m_p.scene->showPanel(ScenePanel::kGlobalSettingsPanel);
                                             grab(QStringLiteral("Scene"), QStringLiteral("image_zones"));
                                             QTimer::singleShot(700, this, [=, this] {
                                             get(S + QStringLiteral("*VIDEO*VIDEOIN*1*TARGET GET"), [=, this](bool, const QString &t) {
                                                 info(QStringLiteral("Live1's target after the zone drop: %1 (GMA-Q2)").arg(t.trimmed()));
                                                 // The Media dock's Foreground entry: Remove → INACTIVE, then back.
                                                 if (m_p.media)
                                                     m_p.media->session()->setGraphicsTarget(true, false);
                                                 waitIdle([=, this] {
                                                     get(S + QStringLiteral("*VIDEO*FOREGROUND_GRAPHICS_TARGET GET"), [=, this](bool, const QString &fg) {
                                                         if (m_p.media)
                                                             check(fg.trimmed() == QLatin1String("INACTIVE"), QStringLiteral("Foreground entry removed → %1").arg(fg.trimmed()));
                                                         if (m_p.media)
                                                             m_p.media->session()->setGraphicsTarget(true, true);
                                                         global->commit(QStringLiteral("BACKGROUND*IMAGE*IMAGE"), QVariant::fromValue(props::AssetRef{}));
                                                         global->commit(QStringLiteral("BACKGROUND*IMAGE*ACTIVE"), false);
                                                         gma->commit(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL"), vbiBefore.isEmpty() ? QStringLiteral("LIVE1") : vbiBefore);
                                                         gma->commit(QStringLiteral("VIDEO*GLOBAL*SHOW_INPUT_CHANNELS"), dveBefore);
                                                         gma->commit(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL"), gfxBefore.isEmpty() ? QStringLiteral("INACTIVE") : gfxBefore);
                                                         waitIdle([=, this] {
                                                             get(S + QStringLiteral("*VIDEO*FOREGROUND_GRAPHICS_TARGET GET"), [=, this](bool, const QString &fg2) {
                                                                 check(fg2.trimmed() == QLatin1String("DVE"), QStringLiteral("Foreground entry back (DVE)"));
                                                                 get(S + QStringLiteral("*BACKGROUND*IMAGE*NAME GET"), [=, this](bool, const QString &n2) {
                                                                     check(n2.trimmed() == QLatin1String("<texture>"), QStringLiteral("Background zone cleared"));
                                                                     m_p.scene->showPanel(ScenePanel::kGlobalSettingsPanel);
                                                                     next();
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
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("gfx channels"),
         [this, link, s, show](Next next) {
             // gfx-channels.md GFX§2.2, §2.5, §2.6 (OBC Renderer: `gfx-channels`): the subscene asset into
             // the engine's GFX1 from this scene, its tree through the channel, the overview row, cleared.
             if (!link->capabilities().hasToken(QStringLiteral("gfx-channels")) || m_subUuid.isEmpty()) {
                 skip(QStringLiteral("gfx channels: no gfx-channels capability or no scene asset"));
                 return next();
             }
             const QString g = m_scene + QStringLiteral("*GFX*1");
             get(g + QStringLiteral(" SET_OBJECT ") + m_subUuid, [=, this](bool ok, const QString &) {
                 check(ok, QStringLiteral("GFX1 SET_OBJECT <scene asset>"));
                 get(g + QStringLiteral(" GET_OBJECT"), [=, this](bool, const QString &h) {
                     check(h.trimmed().startsWith(u'#'), QStringLiteral("GFX1 GET_OBJECT → %1").arg(h.trimmed()));
                     get(g + QStringLiteral("*TREE GET"), [=, this](bool, const QString &tree) {
                         check(tree.contains(QLatin1String("sub_box")), QStringLiteral("GFX1*TREE GET forwards into the channel's scene"));
                         get(m_scene + QStringLiteral("*MEDIA_ASSETS*OVERVIEW*H_DATA GET"), [=, this](bool, const QString &o) {
                             check(o.contains(QLatin1String(" GFX GFX1 GFX1 ")), QStringLiteral("OVERVIEW*H_DATA lists GFX1 with its scene"));
                             get(g + QStringLiteral(" SET_OBJECT"), [=, this](bool okc, const QString &) {
                                 get(g + QStringLiteral(" GET_OBJECT"), [=, this](bool, const QString &h2) {
                                     check(okc && h2.trimmed().isEmpty(), QStringLiteral("GFX1 cleared"));
                                     // GFX1 dropped onto empty tree space exactly as a Live channel: a container
                                     // GFX1 with the channel as texture (V4: the slot's mip filter off).
                                     s->dropMediaAsset(0, media::GfxPictureBase + 1);
                                     waitFor(QStringLiteral("the GFX1 container"), [this] { return rowByName(QStringLiteral("GFX1")) != 0; }, [=, this] {
                                         const int c = rowByName(QStringLiteral("GFX1"));
                                         get(g + QStringLiteral("*TARGET GET"), [=, this](bool, const QString &t) {
                                             check(t.trimmed() == QLatin1String("TEXTURE") || t.trimmed() == QLatin1String("HYBRID"),
                                                   QStringLiteral("GFX1 dropped on the tree: used as texture (%1)").arg(t.trimmed()));
                                             const bool v4 = s->renderEngine() != QLatin1String("V3");
                                             get(QStringLiteral("#%1*%2").arg(c).arg(v4 ? QStringLiteral("MATERIAL_DEFINITION*COLOR*FILTER_MIP GET") : QStringLiteral("TEXTURE*NAME GET")),
                                                 [=, this](bool, const QString &v) {
                                                 check(v.trimmed() == (v4 ? QLatin1String("NONE") : QLatin1String("GFX1")),
                                                       QStringLiteral("GFX1 container: %1 %2").arg(v4 ? QStringLiteral("slot mip filter") : QStringLiteral("texture"), v.trimmed()));
                                                 // Its scene through the Media dock (GFX tab), shown and cleared again.
                                                 show(QStringLiteral("Media"));
                                                 if (m_p.media)
                                                     m_p.media->setGfxScene(media::GfxPictureBase + 1, m_subUuid);
                                                 get(g + QStringLiteral(" GET_OBJECT"), [=, this](bool, const QString &h3) {
                                                     check(!m_p.media || h3.trimmed().startsWith(u'#'), QStringLiteral("GFX1 scene set from the Media dock"));
                                                     if (m_p.media)
                                                         m_p.media->setGfxScene(media::GfxPictureBase + 1, QString());
                                                     s->deleteContainers({c});
                                                     waitFor(QStringLiteral("the GFX1 container removed"), [this] { return rowByName(QStringLiteral("GFX1")) == 0; }, [=, this] {
                                                         link->send(g + QStringLiteral("*TARGET SET INACTIVE"));
                                                         next();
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
             });
         }},
        {QStringLiteral("hold"),
         [this, holdMs, show](Next next) {
             show(QStringLiteral("History"));
             info(QStringLiteral("holding %1 ms (scene %2)").arg(holdMs).arg(m_scene));
             QTimer::singleShot(holdMs, this, next);
         }},
    };
    runStep(0);
}

void M6SelfTest::runStep(int i)
{
    if (i >= m_steps.size() || m_abort) {
        qInfo().noquote() << "m6selftest: RESULT TABLE";
        for (const QString &r : std::as_const(m_results))
            qInfo().noquote() << "m6selftest: |" << r;
        const bool ok = m_failures.isEmpty();
        const QString summary = QStringLiteral("%1 checks, %2 failed%3").arg(m_checks).arg(m_failures.size())
                                    .arg(m_failures.isEmpty() ? QString() : QStringLiteral(": ") + m_failures.join(QStringLiteral("; ")));
        if (m_done)
            m_done(ok, summary);
        return;
    }
    qInfo().noquote() << "m6selftest: step" << m_steps[i].name;
    m_steps[i].run([this, i] { QTimer::singleShot(0, this, [this, i] { runStep(i + 1); }); });
}

} // namespace obc
