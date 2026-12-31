#include "PropSelfTest.h"
#include "props/CurveEditors.h"
#include "model/PluginPageLayout.h"
#include "props/PropWidgets.h"

#include <QTabWidget>

#include "EngineController.h"
#include "docks/PropertyPanels.h"
#include "gh/AssetServerClient.h"
#include "gh/GhRecords.h"
#include "model/PropertyValues.h"
#include "props/EditorForm.h"
#include "props/EditorPages.h"
#include "props/PropWidgets.h"
#include "props/ScreenSection.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>

#include <cmath>
#include <memory>

namespace obc {

using namespace obc::props;

// ---------------------------------------------------------------------------
// EDITED_OBJECTS = camera (shared with the tree self-test)

void checkEditedObjectsIsCamera(EngineController *engine, QObject *context,
                                std::function<void(bool, const QString &)> done)
{
    const QString scene = engine->sceneHandle();
    CommandBackend *link = engine->link();
    link->send(scene + QStringLiteral("*EDITED_OBJECTS GET"), context, [engine, link, context, done](const EngineReply &r) {
        const QString p = r.trimmed();
        if (!r.ok()) {
            done(false, QStringLiteral("EDITED_OBJECTS GET failed: ") + r.errorReason);
            return;
        }
        if (p.contains(QLatin1String("CAMERA"))) {
            done(true, p);
            return;
        }
        // The engine answers with the camera object's handle ({#8924}).
        static const QRegularExpression re(QStringLiteral("#(\\d+)"));
        QStringList handles;
        for (auto it = re.globalMatch(p); it.hasNext();)
            handles << it.next().captured(0);
        if (handles.size() != 1) {
            done(false, QStringLiteral("expected one camera, got '%1'").arg(p));
            return;
        }
        const QString h = handles.first();
        link->send(h + QStringLiteral("*OBJECT_TYPE GET"), context, [engine, h, p, done](const EngineReply &t) {
            const QString type = t.trimmed();
            if (t.ok() && type == QLatin1String("Rendercamera")) {
                done(true, QStringLiteral("%1 (OBJECT_TYPE %2)").arg(p, type));
                return;
            }
            if (t.ok()) {
                done(false, QStringLiteral("%1 is a %2, not a camera").arg(h, type));
                return;
            }
            // Tolerated: not a container of our tree (M4-I1).
            const bool container = engine->sceneTree()->contains(h.mid(1).toInt());
            done(!container, QStringLiteral("%1: OBJECT_TYPE unreadable (%2); %3").arg(p, t.errorReason,
                                                                                      container ? QStringLiteral("it is a container")
                                                                                                : QStringLiteral("not a container: tolerated")));
        });
    });
}

// ---------------------------------------------------------------------------

PropSelfTest::PropSelfTest(EngineController *engine, gh::AssetServerClient *gh, Panels panels, QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_gh(gh)
    , m_p(std::move(panels))
{
}

void PropSelfTest::check(bool ok, const QString &what)
{
    ++m_checks;
    qInfo().noquote() << "propselftest:" << (ok ? "OK  " : "FAIL") << what;
    if (!ok)
        m_failures << what;
}

void PropSelfTest::skip(const QString &what, const QString &why)
{
    qInfo().noquote() << "propselftest: SKIP" << what << "-" << why;
    m_skipped << what;
}

void PropSelfTest::waitIdle(Next next, int extraMs)
{
    SceneSession *s = m_engine->session();
    if (s->busy() || m_engine->link()->pendingCount() > 0) {
        QTimer::singleShot(40, this, [this, next, extraMs] { waitIdle(next, extraMs); });
        return;
    }
    QTimer::singleShot(extraMs, this, [this, next] {
        if (m_engine->session()->busy() || m_engine->link()->pendingCount() > 0) {
            waitIdle(next, 120);
            return;
        }
        next();
    });
}

void PropSelfTest::waitPage(const QString &path, Next next, int tries)
{
    ContainerPanel *cp = m_p.container;
    ui::EditorPage *page = cp->currentPage();
    bool ready = !cp->loading() && page && cp->currentPropertyPath() == path;
    if (ready && page->model())
        ready = page->model()->hasData() && !page->model()->isRefreshing();
    if (ready && page->pluginModel())
        ready = page->pluginModel()->ready() && !page->pluginModel()->isRefreshing();
    if (!ready) {
        if (tries > 200) { // 10 s
            check(false, QStringLiteral("editor page %1 opened").arg(path));
            next();
            return;
        }
        if (!cp->loading() && cp->currentPropertyPath() != path)
            cp->openProperty(path);
        QTimer::singleShot(50, this, [this, path, next, tries] { waitPage(path, next, tries + 1); });
        return;
    }
    waitIdle(next, 150);
}

void PropSelfTest::expect(const QString &what, const QString &location, std::function<bool(const QString &)> pred,
                          Next next)
{
    m_engine->link()->send(location + QStringLiteral(" GET"), this, [this, what, location, pred, next](const EngineReply &r) {
        const bool ok = r.ok() && pred(r.payload);
        QString shown = r.ok() ? r.payload : QStringLiteral("ERROR ") + r.errorReason;
        shown.replace(u'\n', QStringLiteral("\\n"));
        check(ok, QStringLiteral("%1 (%2 GET -> '%3')").arg(what, location, shown.left(120)));
        next();
    });
}

void PropSelfTest::expectEq(const QString &what, const QString &location, const QString &expected, Next next)
{
    expect(what, location, [expected](const QString &p) { return p.trimmed() == expected; }, next);
}

void PropSelfTest::expectNum(const QString &what, const QString &location, double expected, Next next)
{
    expect(what, location,
           [expected](const QString &p) {
               const auto n = pv::parseNumbers(p.trimmed());
               return n && !n->isEmpty() && std::abs(n->first() - expected) < 1e-3 * std::max(1.0, std::abs(expected));
           },
           next);
}

int PropSelfTest::stackPos() const
{
    return m_engine->session()->undoState().position;
}

QString PropSelfTest::stackLabel() const
{
    return m_engine->session()->undoState().undoLabel();
}

int PropSelfTest::newHandle(const QList<int> &before) const
{
    for (int h : m_engine->sceneTree()->handlesInOrder())
        if (!before.contains(h))
            return h;
    return 0;
}

void PropSelfTest::makeContainer(const QString &name, const QStringList &adds, std::function<void(int)> then)
{
    SceneSession *s = m_engine->session();
    const QList<int> before = m_engine->sceneTree()->handlesInOrder();
    s->createAtEnd();
    waitIdle([this, s, before, name, adds, then] {
        const int h = newHandle(before);
        if (!h) {
            check(false, QStringLiteral("create container %1").arg(name));
            then(0);
            return;
        }
        m_created << h;
        s->rename({h}, name);
        for (const QString &id : adds)
            s->addProperty({h}, PropertySource::fromId(id));
        waitIdle([then, h] { then(h); }, 400);
    });
}

void PropSelfTest::checkReveal(QWidget *slot, const QString &what, Next next)
{
    auto *box = slot ? slot->findChild<QFrame *>(QStringLiteral("assetSlot")) : nullptr;
    if (!box || !m_p.openAssetFolder || !m_p.selectedAsset) {
        check(false, what + QStringLiteral(": no slot"));
        next();
        return;
    }
    m_p.openAssetFolder(QStringLiteral("/Demo"));
    QPointer<QFrame> guard(box);
    QTimer::singleShot(1200, this, [this, guard, what, next] {
        check(guard && m_p.selectedAsset() != m_imageUuid, what + QStringLiteral(": another folder is shown first"));
        if (!guard) {
            next();
            return;
        }
        const QPoint c = guard->rect().center();
        QMouseEvent e(QEvent::MouseButtonDblClick, c, guard->mapToGlobal(c), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(guard, &e);
        auto tries = std::make_shared<int>(0);
        auto *t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this, t, tries, what, next] {
            const bool shown = m_p.selectedAsset() == m_imageUuid;
            if (!shown && ++*tries < 50)
                return;
            t->stop();
            t->deleteLater();
            check(shown, what + QStringLiteral(": double-click selects the image in the Asset View"));
            next();
        });
        t->start(100);
    });
}

void PropSelfTest::select(int handle, const QString &path, Next next)
{
    if (m_p.showDock)
        m_p.showDock(QStringLiteral("Container"));
    m_engine->session()->select({handle});
    QTimer::singleShot(100, this, [this, path, next] {
        m_p.container->openProperty(path);
        waitPage(path, next);
    });
}

// ---------------------------------------------------------------------------

void PropSelfTest::run(const QString &imagePathIn, int holdMs, std::function<void(bool, const QString &)> done)
{
    m_done = std::move(done);
    m_scene = m_engine->sceneHandle();
    const QString imagePath = imagePathIn.isEmpty() ? QStringLiteral("/Library/refmaps/bleu1") : imagePathIn;
    CommandBackend *link = m_engine->link();
    SceneSession *s = m_engine->session();
    ContainerPanel *cp = m_p.container;
    auto form = [cp]() -> ui::EditorForm * { return cp->currentPage() ? cp->currentPage()->form() : nullptr; };
    auto model = [cp]() -> PropertyModel * { return cp->currentPage() ? cp->currentPage()->model() : nullptr; };
    auto loc = [](int h) { return QStringLiteral("#%1").arg(h); };
    auto grab = [this](const QString &n) {
        if (m_p.grab)
            m_p.grab(n);
    };

    m_steps = {
        {QStringLiteral("environment"),
         [this](Next next) {
             qInfo().noquote() << "propselftest: scene" << m_scene << m_engine->sceneName() << "pipeline"
                               << m_engine->renderEngine();
             check(!m_scene.isEmpty() && !m_engine->sceneIsShared(), QStringLiteral("a scene of our own is open"));
             checkEditedObjectsIsCamera(m_engine, this, [this, next](bool ok, const QString &d) {
                 check(ok, QStringLiteral("scene editor looks through the current camera (EDITED_OBJECTS: %1)").arg(d));
                 next();
             });
         }},
        {QStringLiteral("image lookup"),
         [this, imagePath](Next next) {
             if (!m_gh || !m_gh->isLoggedIn()) {
                 skip(QStringLiteral("image lookup"), QStringLiteral("not logged in"));
                 next();
                 return;
             }
             const QString folder = imagePath.section(u'/', 0, -2);
             const QString name = imagePath.section(u'/', -1);
             m_gh->resolveFolderPath(folder, this, [this, name, next](const gh::GhError &e, gh::GhUuid f) {
                 if (e) {
                     skip(QStringLiteral("image lookup"), QStringLiteral("folder not found"));
                     next();
                     return;
                 }
                 m_gh->fileId(f, name, gh::ObjectType::Image, this, [this, next](const gh::GhError &e2, gh::GhUuid id) {
                     if (!e2)
                         m_imageUuid = id.toEngineString();
                     qInfo().noquote() << "propselftest: image" << m_imageUuid;
                     next();
                 });
             });
         }},
        {QStringLiteral("setup"),
         [this](Next next) {
             makeContainer(QStringLiteral("obc_prop_rect"),
                           {QStringLiteral("BUILT_IN*GEOM*Rectangle"),
                            QStringLiteral("MATERIAL_DEFINITION*RenderSystemMaterialPhong"), QStringLiteral("ALPHA"),
                            QStringLiteral("KEY"), QStringLiteral("EXPERT"), QStringLiteral("BUILT_IN*FUNCTION*Coco")},
                           [this, next](int h) {
                               m_rect = h;
                               check(h != 0, QStringLiteral("test container obc_prop_rect"));
                               next();
                           });
         }},
        {QStringLiteral("transformation"),
         [this, s, form, loc, grab](Next next) {
             select(m_rect, QStringLiteral("TRANSFORMATION"), [this, s, form, loc, grab, next] {
                 check(m_p.container->currentKind() == EditorKind::Transformation, QStringLiteral("Transformation editor shown"));
                 ui::EditorForm *f = form();
                 if (!f) {
                     next();
                     return;
                 }
                 grab(QStringLiteral("transformation"));
                 const int before = stackPos();
                 // Typed expression into Position X (the widget path of Enter).
                 f->numberField(QStringLiteral("POSITION*X"))->typeAndCommit(QStringLiteral("12.5+2.5"));
                 waitIdle([this, s, f, loc, before, next] {
                     check(stackPos() == before + 1 && stackLabel() == QLatin1String("Position X"),
                           QStringLiteral("typed Position X = one undo step 'Position X' (stack %1 -> %2 '%3')")
                               .arg(before).arg(stackPos()).arg(stackLabel()));
                     expectNum(QStringLiteral("Position X = 12.5+2.5"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*POSITION*X"), 15, [this, s, f, loc, next] {
                         // A drag gesture: many values, one bracket, one step.
                         const int b2 = stackPos();
                         f->dragBegin(QStringLiteral("ROTATION*Z"));
                         auto values = std::make_shared<int>(0);
                         auto tick = std::make_shared<std::function<void()>>();
                         *tick = [this, f, values, tick, b2, s, loc, next] {
                             if (++*values <= 10) {
                                 f->dragValue(QStringLiteral("ROTATION*Z"), *values * 5.0);
                                 QTimer::singleShot(15, this, *tick);
                                 return;
                             }
                             f->dragEnd();
                             waitIdle([this, b2, s, loc, next] {
                                 check(stackPos() == b2 + 1 && stackLabel() == QLatin1String("Rotation Z"),
                                       QStringLiteral("drag of Rotation Z = exactly one undo step (stack %1 -> %2 '%3')")
                                           .arg(b2).arg(stackPos()).arg(stackLabel()));
                                 expectNum(QStringLiteral("drag result Rotation Z = 50"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*ROTATION*Z"), 50, [this, s, loc, next] {
                                     // Undo and redo that gesture.
                                     s->undo();
                                     waitIdle([this, s, loc, next] {
                                         expectNum(QStringLiteral("undo restores Rotation Z = 0"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*ROTATION*Z"), 0, [this, s, loc, next] {
                                             s->redo();
                                             waitIdle([this, loc, next] {
                                                 expectNum(QStringLiteral("redo restores Rotation Z = 50"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*ROTATION*Z"), 50, next);
                                             });
                                         });
                                     });
                                 });
                             });
                         };
                         (*tick)();
                     });
                 });
             });
         }},
        {QStringLiteral("transformation: no empty bracket, lock, pivot, mode, relative"),
         [this, form, model, loc](Next next) {
             ui::EditorForm *f = form();
             PropertyModel *m = model();
             if (!f || !m) {
                 next();
                 return;
             }
             const int before = stackPos();
             // A press without a change must not record a step (P§2.2).
             f->dragBegin(QStringLiteral("POSITION*Y"));
             f->dragValue(QStringLiteral("POSITION*Y"), m->value(QStringLiteral("POSITION*Y")).value);
             f->dragEnd();
             // Same value typed again: no bracket either.
             f->numberField(QStringLiteral("POSITION*X"))->typeAndCommit(QStringLiteral("15"));
             waitIdle([this, f, m, loc, before, next] {
                 check(stackPos() == before, QStringLiteral("no undo step for a gesture without a change (stack %1 -> %2)").arg(before).arg(stackPos()));
                 // Scale lock L (engine 0, the default): one axis sets all three.
                 f->commitValue(QStringLiteral("SCALING*LOCK"), 0.0);
                 f->numberField(QStringLiteral("SCALING*X"))->typeAndCommit(QStringLiteral("2"));
                 waitIdle([this, f, m, loc, next] {
                     expect(QStringLiteral("scale lock L: X=2 sets all axes"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*SCALING"),
                            [](const QString &p) {
                                const auto n = pv::parseNumbers(p);
                                return n && n->size() == 3 && n->at(0) == 2 && n->at(1) == 2 && n->at(2) == 2;
                            },
                            [this, f, m, loc, next] {
                                // P: the others keep the ratio.
                                f->commitValue(QStringLiteral("SCALING*LOCK"), 2.0);
                                waitIdle([this, f, m, loc, next] {
                                    f->numberField(QStringLiteral("SCALING*Y"))->typeAndCommit(QStringLiteral("4"));
                                    waitIdle([this, f, m, loc, next] {
                                        expect(QStringLiteral("scale lock P: Y 2->4 doubles X and Z"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*SCALING"),
                                               [](const QString &p) {
                                                   const auto n = pv::parseNumbers(p);
                                                   return n && n->size() == 3 && n->at(0) == 4 && n->at(1) == 4 && n->at(2) == 4;
                                               },
                                               [this, f, m, loc, next] {
                                                   f->commitValue(QStringLiteral("SCALING*LOCK"), 0.0);
                                                   f->numberField(QStringLiteral("CENTER*Y"))->typeAndCommit(QStringLiteral("5"));
                                                   f->commitValue(QStringLiteral("ROTATION_ORDER"), QStringLiteral("ZYX"));
                                                   waitIdle([this, f, m, loc, next] {
                                                       expectNum(QStringLiteral("pivot per axis: CENTER*Y = 5"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*CENTER*Y"), 5, [this, f, m, loc, next] {
                                                           expectEq(QStringLiteral("rotation order by name"), loc(m_rect) + QStringLiteral("*ROTATION_ORDER"), QStringLiteral("ZYX"), [this, f, m, loc, next] {
                                                               const double y = m->value(QStringLiteral("POSITION*Y")).value.toDouble();
                                                               f->setRelative(true);
                                                               f->numberField(QStringLiteral("POSITION*Y"))->typeAndCommit(QStringLiteral("10"));
                                                               f->setRelative(false);
                                                               waitIdle([this, loc, y, next] {
                                                                   expectNum(QStringLiteral("relative mode adds 10 to Position Y"), loc(m_rect) + QStringLiteral("*TRANSFORMATION*POSITION*Y"), y + 10, next);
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
        {QStringLiteral("container general"),
         [this, form, loc](Next next) {
             ui::EditorForm *f = form();
             if (!f) {
                 next();
                 return;
             }
             f->commitValue(QStringLiteral("GUI_COLOR_INDEX"), 3.0);
             waitIdle([this, loc, next] {
                 expectEq(QStringLiteral("container colour label = 3"), loc(m_rect) + QStringLiteral("*GUI_COLOR_INDEX"), QStringLiteral("3"), next);
             });
         }},
        {QStringLiteral("screen transformations"),
         [this, s, loc](Next next) {
             makeContainer(QStringLiteral("obc_prop_screen"), {QStringLiteral("BUILT_IN*GEOM*Rectangle")}, [this, s, loc, next](int h) {
                 m_screen = h;
                 if (!h) {
                     next();
                     return;
                 }
                 const QString t = loc(h) + QStringLiteral("*TRANSFORMATION");
                 m_engine->link()->post(t + QStringLiteral("*ROTATION SET 0 0 50"));
                 select(h, QStringLiteral("TRANSFORMATION"), [this, s, t, next] {
                     ui::EditorPage *page = m_p.container->currentPage();
                     auto *sec = page ? page->findChild<ui::ScreenSection *>() : nullptr;
                     check(sec != nullptr, QStringLiteral("Screen Transformations section present"));
                     if (!sec) {
                         next();
                         return;
                     }
                     sec->read();
                     waitIdle([this, s, t, sec, next] {
                         check(!sec->data().valid, QStringLiteral("rotated Z 50: screen values invalid (status '%1')").arg(sec->data().status));
                         const int b0 = stackPos();
                         sec->faceCamera();
                         waitIdle([this, s, t, sec, b0, next] {
                             sec->read();
                             waitIdle([this, s, t, sec, b0, next] {
                                 check(stackPos() == b0 + 1 && stackLabel() == QLatin1String("Face Camera"),
                                       QStringLiteral("Face camera = one undo step (stack %1 -> %2 '%3')").arg(b0).arg(stackPos()).arg(stackLabel()));
                                 check(sec->data().valid, QStringLiteral("after Face camera the screen values are valid (status '%1')").arg(sec->data().status));
                                 const int b1 = stackPos();
                                 sec->boxField(0)->typeAndCommit(QStringLiteral("100"));
                                 waitIdle([this, s, t, sec, b1, next] {
                                     check(stackPos() == b1 + 1 && stackLabel() == QLatin1String("Screen Position X"),
                                           QStringLiteral("typed Bounding Box X = one step 'Screen Position X' (%1 -> %2 '%3')").arg(b1).arg(stackPos()).arg(stackLabel()));
                                     expectNum(QStringLiteral("Bounding Box X = 100"), t + QStringLiteral("*SCREEN_POSITION*X"), 100, [this, s, t, sec, next] {
                                         sec->sizeField(0)->typeAndCommit(QStringLiteral("400"));
                                         waitIdle([this, s, t, sec, next] {
                                             expectNum(QStringLiteral("Screen Size X = 400"), t + QStringLiteral("*SCREEN_SIZE*X"), 400, [this, s, t, sec, next] {
                                               m_engine->link()->send(t + QStringLiteral("*SCREEN_POSITION*X GET"), this, [this, s, t, sec, next](const EngineReply &before) {
                                                 const double prevX = before.payload.section(u' ', 0, 0).toDouble();
                                                 sec->centerToCamera();
                                                 waitIdle([this, s, t, sec, prevX, next] {
                                                     m_engine->link()->send(t + QStringLiteral("*DATA GET 1 0"), this, [this, s, t, sec, prevX, next](const EngineReply &r) {
                                                         const auto d = props::screen::parseData(r.payload);
                                                         const double half = sec->outputWidth() / 2;
                                                         check(d.valid && std::abs(d.pivotX - half) < 0.01,
                                                               QStringLiteral("Center to camera puts the pivot at x %1 (got %2)").arg(half).arg(d.pivotX));
                                                         s->undo();
                                                         waitIdle([this, t, prevX, next] {
                                                             expectNum(QStringLiteral("undo Center to camera restores Bounding Box X = %1").arg(prevX),
                                                                       t + QStringLiteral("*SCREEN_POSITION*X"), prevX, next);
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
        {QStringLiteral("alpha"),
         [this, form, loc, grab](Next next) {
             select(m_rect, QStringLiteral("ALPHA"), [this, form, loc, grab, next] {
                 check(m_p.container->currentKind() == EditorKind::Alpha, QStringLiteral("Alpha editor shown"));
                 if (ui::EditorForm *f = form())
                     f->numberField(QStringLiteral("ALPHA"))->typeAndCommit(QStringLiteral("55.5"));
                 grab(QStringLiteral("alpha"));
                 waitIdle([this, loc, next] {
                     expectNum(QStringLiteral("Alpha = 55.5"), loc(m_rect) + QStringLiteral("*ALPHA*ALPHA"), 55.5, [this, loc, next] {
                         bool known = false;
                         const bool on = m_p.container->dotState(QStringLiteral("ALPHA"), &known);
                         check(known && on, QStringLiteral("fresh Alpha shown ON (ACTIVE reads 0, inverted read)"));
                         m_p.container->toggleDot(QStringLiteral("ALPHA"), false);
                         waitIdle([this, loc, next] {
                             // Off = SET 0, which reads back 1 (P§4.2).
                             expectEq(QStringLiteral("Alpha dot off: ALPHA*ACTIVE reads 1"), loc(m_rect) + QStringLiteral("*ALPHA*ACTIVE"), QStringLiteral("1"), [this, loc, next] {
                                 m_p.container->toggleDot(QStringLiteral("ALPHA"), true);
                                 waitIdle([this, loc, next] {
                                     expectEq(QStringLiteral("Alpha dot on: SET 1 reads 0"), loc(m_rect) + QStringLiteral("*ALPHA*ACTIVE"), QStringLiteral("0"), next);
                                 });
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("key"),
         [this, form, loc, grab](Next next) {
             select(m_rect, QStringLiteral("KEY"), [this, form, loc, grab, next] {
                 check(m_p.container->currentKind() == EditorKind::Key, QStringLiteral("Key editor shown"));
                 if (ui::EditorForm *f = form()) {
                     QComboBox *c = f->combo(QStringLiteral("RENDER_MODE"));
                     const int i = c ? c->findData(QStringLiteral("ONE_MINUS_SRC_ALPHA")) : -1;
                     if (c && i >= 0) {
                         c->setCurrentIndex(i);
                         emit c->activated(i); // the combo's user path
                     }
                     f->commitValue(QStringLiteral("DRAW_KEY"), false);
                 }
                 grab(QStringLiteral("key"));
                 waitIdle([this, loc, next] {
                     expectEq(QStringLiteral("Key render mode by name"), loc(m_rect) + QStringLiteral("*KEY*RENDER_MODE"), QStringLiteral("ONE_MINUS_SRC_ALPHA"), [this, loc, next] {
                         expectEq(QStringLiteral("Key Draw Key off"), loc(m_rect) + QStringLiteral("*KEY*DRAW_KEY"), QStringLiteral("0"), next);
                     });
                 });
             });
         }},
        {QStringLiteral("expert"),
         [this, form, loc, grab](Next next) {
             select(m_rect, QStringLiteral("EXPERT"), [this, form, loc, grab, next] {
                 check(m_p.container->currentKind() == EditorKind::Expert, QStringLiteral("Expert editor shown"));
                 if (ui::EditorForm *f = form()) {
                     f->commitValue(QStringLiteral("DRAW_MODE"), QStringLiteral("WIREFRAME"));
                     f->numberField(QStringLiteral("WIREFRAME_WIDTH"))->typeAndCommit(QStringLiteral("2.5"));
                 }
                 grab(QStringLiteral("expert"));
                 waitIdle([this, loc, next] {
                     expectEq(QStringLiteral("Expert draw mode"), loc(m_rect) + QStringLiteral("*EXPERT*DRAW_MODE"), QStringLiteral("WIREFRAME"), [this, loc, next] {
                         expectNum(QStringLiteral("Expert line width"), loc(m_rect) + QStringLiteral("*EXPERT*WIREFRAME_WIDTH"), 2.5, next);
                     });
                 });
             });
         }},
        {QStringLiteral("phong material"),
         [this, form, model, loc, grab](Next next) {
             select(m_rect, QStringLiteral("MATERIAL_DEFINITION"), [this, form, model, loc, grab, next] {
                 check(m_p.container->currentKind() == EditorKind::MaterialPhong, QStringLiteral("Phong material editor shown"));
                 ui::EditorForm *f = form();
                 PropertyModel *m = model();
                 if (!f || !m) {
                     next();
                     return;
                 }
                 f->numberField(QStringLiteral("SHININESS"))->typeAndCommit(QStringLiteral("45"));
                 waitIdle([this, m, f, loc, grab, next] {
                 // Colour dialog: live previews, then OK = one step.
                 const int before = stackPos();
                 m->beginGesture(QStringLiteral("Base Color"));
                 for (double g : {0.2, 0.4, 0.6})
                     m->gestureValue(QStringLiteral("BASE_COLOR"), QVariant::fromValue(QList<double>{1.0, g, 0.0, 1.0}));
                 QTimer::singleShot(80, this, [this, m, f, loc, before, grab, next] {
                     m->endGesture();
                     waitIdle([this, m, f, loc, before, grab, next] {
                         check(stackPos() == before + 1 && stackLabel() == QLatin1String("Base Color"),
                               QStringLiteral("colour preview gesture = one step 'Base Color' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                         expect(QStringLiteral("Phong base colour (engine 0..1)"), loc(m_rect) + QStringLiteral("*MATERIAL_DEFINITION*BASE_COLOR"),
                                [](const QString &p) {
                                    const auto c = pv::parseColor(p);
                                    return c && std::abs(c->r - 1) < 1e-3 && std::abs(c->g - 0.6) < 1e-3 && c->b == 0;
                                },
                                [this, m, f, loc, grab, next] {
                                    expectNum(QStringLiteral("Phong shininess"), loc(m_rect) + QStringLiteral("*MATERIAL_DEFINITION*SHININESS"), 45, [this, m, f, loc, grab, next] {
                                        // Sampler: wrap + byte border colour.
                                        f->commitValue(QStringLiteral("COLOR*WRAP_U"), QStringLiteral("CLAMP_TO_BORDER"));
                                        f->commitValue(QStringLiteral("COLOR*BORDER_COLOR"), QVariant::fromValue(QList<double>{1.0, 0.0, 0.0, 1.0}));
                                        if (!m_imageUuid.isEmpty()) {
                                            props::AssetRef a;
                                            a.uuid = m_imageUuid;
                                            f->commitValue(QStringLiteral("COLOR"), QVariant::fromValue(a));
                                        }
                                        waitIdle([this, m, f, loc, grab, next] {
                                            expectEq(QStringLiteral("sampler Wrap U by name"), loc(m_rect) + QStringLiteral("*MATERIAL_DEFINITION*COLOR*WRAP_U"), QStringLiteral("CLAMP_TO_BORDER"), [this, m, f, loc, grab, next] {
                                                expect(QStringLiteral("border colour sent as bytes reads 1 0 0 1"), loc(m_rect) + QStringLiteral("*MATERIAL_DEFINITION*COLOR*BORDER_COLOR"),
                                                       [](const QString &p) {
                                                           const auto c = pv::parseColor(p);
                                                           return c && c->r == 1 && c->g == 0 && c->a == 1;
                                                       },
                                                       [this, m, f, loc, grab, next] {
                                                           if (m_imageUuid.isEmpty()) {
                                                               skip(QStringLiteral("image slot"), QStringLiteral("no image"));
                                                               next();
                                                               return;
                                                           }
                                                           expect(QStringLiteral("image slot assigned"), loc(m_rect) + QStringLiteral("*MATERIAL_DEFINITION*COLOR"),
                                                                  [](const QString &p) { return p.startsWith(QLatin1String("TEXTURE_IMAGE*#")); },
                                                                  [this, m, f, loc, grab, next] {
                                                                      m->refresh();
                                                                      waitIdle([this, m, f, loc, grab, next] {
                                                                          const props::AssetRef a = m->value(QStringLiteral("COLOR")).value.value<props::AssetRef>();
                                                                          check(a.uuid == m_imageUuid && !a.name.isEmpty() && !a.name.startsWith(u'#') && a.size.width() > 0,
                                                                                QStringLiteral("slot shows the image: %1 %2x%3").arg(a.name).arg(a.size.width()).arg(a.size.height()));
                                                                          grab(QStringLiteral("phong"));
                                                                          f->commitValue(QStringLiteral("COLOR"), QVariant::fromValue(props::AssetRef{}));
                                                                          waitIdle([this, loc, next] {
                                                                              expectEq(QStringLiteral("image slot cleared"), loc(m_rect) + QStringLiteral("*MATERIAL_DEFINITION*COLOR"), QString(), next);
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
        {QStringLiteral("pbr material"),
         [this, form, loc, grab](Next next) {
             makeContainer(QStringLiteral("obc_prop_pbr"),
                           {QStringLiteral("BUILT_IN*GEOM*Cube"), QStringLiteral("MATERIAL_DEFINITION*RenderSystemMaterialPBR")},
                           [this, form, loc, grab, next](int h) {
                               m_pbr = h;
                               select(h, QStringLiteral("MATERIAL_DEFINITION"), [this, form, loc, grab, next] {
                                   check(m_p.container->currentKind() == EditorKind::MaterialPbr, QStringLiteral("PBR material editor shown"));
                                   if (ui::EditorForm *f = form()) {
                                       f->numberField(QStringLiteral("ROUGHNESS_FACTOR"))->typeAndCommit(QStringLiteral("0.25"));
                                       f->numberField(QStringLiteral("METALLIC_FACTOR"))->typeAndCommit(QStringLiteral("1"));
                                   }
                                   grab(QStringLiteral("pbr"));
                                   waitIdle([this, loc, next] {
                                       expectNum(QStringLiteral("PBR roughness"), loc(m_pbr) + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS_FACTOR"), 0.25, [this, loc, next] {
                                           expectNum(QStringLiteral("PBR metallic"), loc(m_pbr) + QStringLiteral("*MATERIAL_DEFINITION*METALLIC_FACTOR"), 1, next);
                                       });
                                   });
                               });
                           });
         }},
        {QStringLiteral("invisible material"),
         [this, form, loc, grab](Next next) {
             // specs/plugins/im.md PIM§7.5: the Invisible page edits the three properties.
             makeContainer(QStringLiteral("obc_prop_invisible"),
                           {QStringLiteral("BUILT_IN*GEOM*Rectangle"), QStringLiteral("MATERIAL_DEFINITION*RenderSystemMaterialInvisible")},
                           [this, form, loc, grab, next](int h) {
                               m_invisible = h;
                               select(h, QStringLiteral("MATERIAL_DEFINITION"), [this, form, loc, grab, next] {
                                   check(m_p.container->currentKind() == EditorKind::MaterialInvisible, QStringLiteral("Invisible material editor shown"));
                                   if (ui::EditorForm *f = form())
                                       f->numberField(QStringLiteral("ROUGHNESS"))->typeAndCommit(QStringLiteral("2"));
                                   grab(QStringLiteral("invisible"));
                                   waitIdle([this, loc, next] {
                                       // ROUGHNESS clamps to 1 (PIM§2).
                                       expectNum(QStringLiteral("Invisible roughness"), loc(m_invisible) + QStringLiteral("*MATERIAL_DEFINITION*ROUGHNESS"), 1, next);
                                   });
                               });
                           });
         }},
        {QStringLiteral("classic material + texture"),
         [this, form, loc, grab](Next next) {
             makeContainer(QStringLiteral("obc_prop_classic"), {QStringLiteral("BUILT_IN*GEOM*Rectangle")},
                           [this, form, loc, grab, next](int h) {
                               m_classic = h;
                               // Classic material and texture (V3 properties; tried on this scene).
                               QStringList cmds{loc(h) + QStringLiteral("*MATERIAL CREATE")};
                               if (!m_imageUuid.isEmpty())
                                   cmds << loc(h) + QStringLiteral("*IMAGE SET ") + m_imageUuid;
                               CommandBackend *l = m_engine->link();
                               l->send(cmd::rememberStart({loc(h)}, QStringLiteral("Add Material")));
                               for (const QString &c : cmds) {
                                   if (cmd::isImageAssignment(c))
                                       cmd::sendImageAssignment(l, c, this); // G11
                                   else
                                       l->post(c);
                               }
                               l->post(cmd::rememberEnd());
                               m_engine->session()->refreshUndoStack();
                               m_engine->session()->refresh();
                               waitIdle([this, form, loc, grab, next] {
                                   select(m_classic, QStringLiteral("MATERIAL"), [this, form, loc, grab, next] {
                                       if (m_p.container->currentKind() != EditorKind::MaterialClassic) {
                                           check(false, QStringLiteral("classic material created on this scene"));
                                           next();
                                           return;
                                       }
                                       if (ui::EditorForm *f = form()) {
                                           f->commitValue(QStringLiteral("DIFFUSE"), QVariant::fromValue(QList<double>{0.0, 1.0, 0.0, 1.0}));
                                           f->numberField(QStringLiteral("SHININESS"))->typeAndCommit(QStringLiteral("64"));
                                       }
                                       grab(QStringLiteral("material-classic"));
                                       waitIdle([this, form, loc, grab, next] {
                                           expect(QStringLiteral("classic diffuse (engine colour)"), loc(m_classic) + QStringLiteral("*MATERIAL*DIFFUSE"),
                                                  [](const QString &p) {
                                                      const auto c = pv::parseColor(p);
                                                      return c && c->r == 0 && c->g == 1 && c->b == 0;
                                                  },
                                                  [this, form, loc, grab, next] {
                                                      expectNum(QStringLiteral("classic shininess"), loc(m_classic) + QStringLiteral("*MATERIAL*SHININESS"), 64, [this, form, loc, grab, next] {
                                                          if (m_imageUuid.isEmpty()) {
                                                              skip(QStringLiteral("classic texture"), QStringLiteral("no image"));
                                                              next();
                                                              return;
                                                          }
                                                          select(m_classic, QStringLiteral("TEXTURE"), [this, form, loc, grab, next] {
                                                              check(m_p.container->currentKind() == EditorKind::Texture, QStringLiteral("classic Texture editor shown"));
                                                              if (ui::EditorForm *f = form()) {
                                                                  f->commitValue(QStringLiteral("WRAP"), QStringLiteral("CLAMP"));
                                                                  f->numberField(QStringLiteral("POSITION*X"))->typeAndCommit(QStringLiteral("0.25"));
                                                              }
                                                              grab(QStringLiteral("texture"));
                                                              waitIdle([this, loc, next] {
                                                                  expectEq(QStringLiteral("texture wrap"), loc(m_classic) + QStringLiteral("*TEXTURE*WRAP"), QStringLiteral("CLAMP"), [this, loc, next] {
                                                                      expectNum(QStringLiteral("texture position X"), loc(m_classic) + QStringLiteral("*TEXTURE*POSITION*X"), 0.25, next);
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
        {QStringLiteral("v4 light"),
         [this, form, model, loc, grab](Next next) {
             makeContainer(QStringLiteral("obc_prop_light"), {QStringLiteral("LIGHT")}, [this, form, model, loc, grab, next](int h) {
                 m_light = h;
                 select(h, QStringLiteral("LIGHT"), [this, form, model, loc, grab, next] {
                     check(m_p.container->currentKind() == EditorKind::LightV4, QStringLiteral("V4 Light editor shown (LIGHT CREATE DirectionalLight)"));
                     expectEq(QStringLiteral("added light class"), loc(m_light) + QStringLiteral("*LIGHT*OBJECT_TYPE"), QStringLiteral("DirectionalLight"), [this, form, model, loc, grab, next] {
                         PropertyModel *m = model();
                         if (!m) {
                             next();
                             return;
                         }
                         // Light Type segment "Spot" (the button's own click).
                         const int before = stackPos();
                         m->runBracket(QStringLiteral("Change Light Type"), {loc(m_light)},
                                       {loc(m_light) + QStringLiteral("*LIGHT CREATE SpotLight")});
                         waitIdle([this, form, loc, grab, before, next] {
                             check(stackLabel() == QLatin1String("Change Light Type") && stackPos() == before + 1,
                                   QStringLiteral("light type change = one step 'Change Light Type'"));
                             expectEq(QStringLiteral("light type Spot"), loc(m_light) + QStringLiteral("*LIGHT*OBJECT_TYPE"), QStringLiteral("SpotLight"), [this, form, loc, grab, next] {
                                 if (ui::EditorForm *f = form()) {
                                     f->numberField(QStringLiteral("INTENSITY"))->typeAndCommit(QStringLiteral("3"));
                                     // inner (45) > new outer (40): the editor clamps inner too.
                                     f->numberField(QStringLiteral("OUTER_CONE_ANGLE"))->typeAndCommit(QStringLiteral("40"));
                                 }
                                 grab(QStringLiteral("light-v4"));
                                 waitIdle([this, loc, next] {
                                     expectNum(QStringLiteral("light intensity"), loc(m_light) + QStringLiteral("*LIGHT*INTENSITY"), 3, [this, loc, next] {
                                         expectNum(QStringLiteral("cone order kept: inner clamped to outer 40"), loc(m_light) + QStringLiteral("*LIGHT*INNER_CONE_ANGLE"), 40, next);
                                     });
                                 });
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("v4 text"),
         [this, form, loc, grab](Next next) {
             makeContainer(QStringLiteral("obc_prop_text"), {QStringLiteral("BUILT_IN*GEOM*TEXT")}, [this, form, loc, grab, next](int h) {
                 m_text = h;
                 select(h, QStringLiteral("GEOM"), [this, form, loc, grab, next] {
                     check(m_p.container->currentKind() == EditorKind::TextV4, QStringLiteral("Viz Engine Text editor shown"));
                     const QString text = QString::fromUtf8("Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 \"OBC\" {x}\nline 2");
                     if (ui::EditorForm *f = form()) {
                         f->commitValue(QStringLiteral("UTF8_TEXT"), text);
                         f->numberField(QStringLiteral("EDITOR*FONT_SIZE"))->typeAndCommit(QStringLiteral("80"));
                     }
                     grab(QStringLiteral("text-v4"));
                     waitIdle([this, loc, text, next] {
                         expect(QStringLiteral("UTF8_TEXT stored verbatim (quotes, braces, newline, UTF-8)"), loc(m_text) + QStringLiteral("*GEOM*UTF8_TEXT"),
                                [text](const QString &p) { return p == text; },
                                [this, loc, next] {
                                    expectEq(QStringLiteral("font size 80.0 -> engine 800"), loc(m_text) + QStringLiteral("*GEOM*EDITOR*FONT_SIZE"), QStringLiteral("800"), next);
                                });
                     });
                 });
             });
         }},
        {QStringLiteral("classic text"),
         [this, form, loc, grab](Next next) {
             makeContainer(QStringLiteral("obc_prop_ctext"), {QStringLiteral("BUILT_IN*GEOM*CLASSIC_TEXT")}, [this, form, loc, grab, next](int h) {
                 m_ctext = h;
                 select(h, QStringLiteral("GEOM"), [this, form, loc, grab, next] {
                     check(m_p.container->currentKind() == EditorKind::TextClassic, QStringLiteral("Classic Text editor shown"));
                     if (ui::EditorForm *f = form()) {
                         f->commitValue(QStringLiteral("TEXT"), QStringLiteral("Classic words"));
                         f->commitValue(QStringLiteral("ORIENTATION"), QStringLiteral("CENTER"));
                     }
                     grab(QStringLiteral("text-classic"));
                     waitIdle([this, loc, next] {
                         expect(QStringLiteral("classic TEXT (one trailing newline)"), loc(m_ctext) + QStringLiteral("*GEOM*TEXT"),
                                [](const QString &p) { return p == QLatin1String("Classic words\n"); },
                                [this, loc, next] {
                                    expectEq(QStringLiteral("classic orientation"), loc(m_ctext) + QStringLiteral("*GEOM*ORIENTATION"), QStringLiteral("CENTER"), next);
                                });
                     });
                 });
             });
         }},
        {QStringLiteral("geometry plugin page"),
         [this, cp, loc, grab](Next next) {
             select(m_rect, QStringLiteral("GEOM"), [this, cp, loc, grab, next] {
                 check(cp->currentKind() == EditorKind::GeometryPlugin, QStringLiteral("generated geometry page shown"));
                 ui::EditorPage *page = cp->currentPage();
                 PluginEditorModel *pm = page ? page->pluginModel() : nullptr;
                 if (!pm) {
                     next();
                     return;
                 }
                 const int i = pm->indexOf(QStringLiteral("width"));
                 check(i >= 0 && pm->params()[i].type == plugin::ParamType::Float && pm->params().size() == pm->states().size(),
                       QStringLiteral("Rectangle descriptors parsed (%1 params, %2 states)").arg(pm->params().size()).arg(pm->states().size()));
                 grab(QStringLiteral("plugin-geometry"));
                 auto *pp = static_cast<ui::PluginPage *>(page);
                 if (ui::NumberField *nf = pp->numberField(QStringLiteral("width")))
                     nf->typeAndCommit(QStringLiteral("150.5"));
                 pm->commit(QStringLiteral("Mode"), 1); // RADIO: by index
                 waitIdle([this, pm, loc, next] {
                 const int before = stackPos();
                 pm->beginGesture(QStringLiteral("height"));
                 for (int k = 1; k <= 6; ++k)
                     pm->gestureValue(QStringLiteral("height"), 100.0 + k * 10);
                 QTimer::singleShot(60, this, [this, pm, loc, before, next] {
                     pm->endGesture();
                     waitIdle([this, loc, before, next] {
                         check(stackPos() == before + 1 && stackLabel() == QLatin1String("Height"),
                               QStringLiteral("plugin drag = one step 'Height' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                         expectNum(QStringLiteral("plugin FLOAT width"), loc(m_rect) + QStringLiteral("*GEOM*width"), 150.5, [this, loc, next] {
                             expectEq(QStringLiteral("plugin RADIO Mode = index 1"), loc(m_rect) + QStringLiteral("*GEOM*Mode"), QStringLiteral("1"), [this, loc, next] {
                                 expectNum(QStringLiteral("plugin drag result height = 160"), loc(m_rect) + QStringLiteral("*GEOM*height"), 160, next);
                             });
                         });
                     });
                 });
                 });
             });
         }},
        {QStringLiteral("function plugin page"),
         [this, cp, loc, grab](Next next) {
             select(m_rect, QStringLiteral("FUNCTION*Coco"), [this, cp, loc, grab, next] {
                 check(cp->currentKind() == EditorKind::FunctionPlugin, QStringLiteral("generated function page shown (Coco)"));
                 PluginEditorModel *pm = cp->currentPage() ? cp->currentPage()->pluginModel() : nullptr;
                 if (!pm) {
                     next();
                     return;
                 }
                 grab(QStringLiteral("plugin-function"));
                 pm->commit(QStringLiteral("number"), 3);
                 pm->commit(QStringLiteral("clear"), true);
                 pm->setActive(false);
                 waitIdle([this, pm, loc, next] {
                     expectEq(QStringLiteral("function INT number = 3"), loc(m_rect) + QStringLiteral("*FUNCTION*Coco*number"), QStringLiteral("3"), [this, pm, loc, next] {
                         expectEq(QStringLiteral("function BOOL clear = 1"), loc(m_rect) + QStringLiteral("*FUNCTION*Coco*clear"), QStringLiteral("1"), [this, pm, loc, next] {
                             expectEq(QStringLiteral("function switched off"), loc(m_rect) + QStringLiteral("*FUNCTION*Coco*ACTIVE"), QStringLiteral("0"), [this, pm, next] {
                                 pm->setActive(true);
                                 waitIdle(next);
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("image slots reveal their image"),
         [this, cp, form](Next next) {
             if (m_imageUuid.isEmpty()) {
                 skip(QStringLiteral("image slots reveal their image"), QStringLiteral("no image"));
                 next();
                 return;
             }
             // The first image slot of the shown page, filled or not.
             auto slotOf = [](QWidget *page) { return page ? page->findChild<ui::AssetSlot *>() : nullptr; };
             auto zone = [this, slotOf, next] {
                 // Scene settings: the Background drop zone.
                 if (m_p.showDock)
                     m_p.showDock(QStringLiteral("Scene"));
                 m_p.scene->showPanel(0);
                 waitIdle([this, slotOf, next] {
                     QWidget *row = m_p.scene->findChild<QWidget *>(QStringLiteral("imageZone_BACKGROUND"));
                     ui::AssetSlot *slot = slotOf(row);
                     if (!slot) {
                         check(false, QStringLiteral("scene background slot found"));
                         next();
                         return;
                     }
                     emit slot->assetDropped(m_imageUuid, QStringLiteral("image"));
                     waitIdle([this, slot = QPointer<ui::AssetSlot>(slot), next] {
                         checkReveal(slot, QStringLiteral("scene background slot (%1)").arg(slot ? slot->assetRef() : QString()), [slot, next] {
                             if (slot)
                                 emit slot->clearRequested();
                             next();
                         });
                     }, 1500);
                 }, 1500);
             };
             auto classic = [this, cp, slotOf, zone] {
                 select(m_classic, QStringLiteral("TEXTURE"), [this, cp, slotOf, zone] {
                     waitIdle([this, cp, slotOf, zone] {
                         ui::AssetSlot *slot = slotOf(cp->currentPage());
                         checkReveal(slot, QStringLiteral("Legacy texture slot (%1)").arg(slot ? slot->assetRef() : QString()), zone);
                     }, 600);
                 });
             };
             select(m_rect, QStringLiteral("MATERIAL_DEFINITION"), [this, cp, form, slotOf, classic] {
                 props::AssetRef a;
                 a.uuid = m_imageUuid;
                 if (ui::EditorForm *f = form())
                     f->commitValue(QStringLiteral("COLOR"), QVariant::fromValue(a));
                 waitIdle([this, cp, slotOf, classic] {
                     ui::AssetSlot *slot = slotOf(cp->currentPage());
                     checkReveal(slot, QStringLiteral("Modern material slot (%1)").arg(slot ? slot->assetRef() : QString()), classic);
                 }, 1500);
             });
         }},
        {QStringLiteral("container slot (Autofollow)"),
         [this, cp, grab](Next next) {
             // The slot shows the container's name; a double-click on its icon selects the container and
             // shows its row, also under a closed parent.
             SceneTreeModel *tree = m_engine->sceneTree();
             int child = 0, parent = 0;
             for (int h : tree->handlesInOrder())
                 if (const int up = tree->parentHandle(h); up && !tree->row(up)->merged()) {
                     child = h;
                     parent = up;
                     break;
                 }
             if (!child) {
                 check(true, QStringLiteral("container slot: the scene has no child container, skipped"));
                 next();
                 return;
             }
             makeContainer(QStringLiteral("obc_prop_slot"), {QStringLiteral("BUILT_IN*FUNCTION*Autofollow")}, [this, cp, grab, tree, child, parent, next](int h) {
                 select(h, QStringLiteral("FUNCTION*Autofollow"), [this, cp, grab, tree, child, parent, next] {
                     PluginEditorModel *pm = cp->currentPage() ? cp->currentPage()->pluginModel() : nullptr;
                     if (!pm) {
                         check(false, QStringLiteral("Autofollow page shown"));
                         next();
                         return;
                     }
                     pm->commit(QStringLiteral("REFER_CONTAINER"), QStringLiteral("#%1").arg(child));
                     m_engine->session()->setOpen(parent, false);
                     waitIdle([this, cp, grab, tree, child, parent, next] {
                         ui::AssetSlot *slot = cp->currentPage() ? cp->currentPage()->findChild<ui::AssetSlot *>() : nullptr;
                         auto *name = slot ? slot->findChild<QLabel *>(QStringLiteral("assetName")) : nullptr;
                         auto *box = slot ? slot->findChild<QFrame *>(QStringLiteral("assetSlot")) : nullptr;
                         check(name && name->text() == tree->row(child)->name,
                               QStringLiteral("container slot shows the name '%1'").arg(name ? name->text() : QString()));
                         grab(QStringLiteral("plugin-container-slot"));
                         if (!box) {
                             next();
                             return;
                         }
                         check(tree->row(parent)->open == 0, QStringLiteral("container slot: the parent is closed"));
                         const QPoint c = box->rect().center();
                         QMouseEvent e(QEvent::MouseButtonDblClick, c, box->mapToGlobal(c), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                         QCoreApplication::sendEvent(box, &e);
                         waitIdle([this, tree, child, parent, next] {
                             check(m_engine->session()->selection() == QList<int>{child}, QStringLiteral("container slot: double-click selects the container"));
                             check(tree->row(parent)->open == 1, QStringLiteral("container slot: its parent is opened"));
                             bool shown = false;
                             for (QWidget *w : QApplication::allWidgets())
                                 if (auto *v = qobject_cast<QTreeView *>(w); v && v->model() == tree) {
                                     const QModelIndex i = tree->indexForHandle(child);
                                     shown = shown || (v->isVisible() && v->selectionModel()->isSelected(i) && v->viewport()->rect().intersects(v->visualRect(i)));
                                 }
                             check(shown, QStringLiteral("container slot: the row is selected and visible in the Scene Tree"));
                             next();
                         });
                     }, 400);
                 });
             });
         }},
        {QStringLiteral("curve editors (CFxPlusPlus)"),
         [this, cp, loc, grab](Next next) {
             // The custom page's curve and colour ramp (particles.md §6.2): a key added on the graph and on
             // the ramp reaches the plugin as the canonical string, one undo step each.
             makeContainer(QStringLiteral("obc_prop_cfx"), {QStringLiteral("BUILT_IN*FUNCTION*CFxPlusPlus")}, [this, cp, loc, grab, next](int h) {
                 if (!h) {
                     next();
                     return;
                 }
                 select(h, QStringLiteral("FUNCTION*CFxPlusPlus"), [this, cp, loc, grab, h, next] {
                     ui::EditorPage *page = cp->currentPage();
                     auto *g = page ? page->findChild<ui::CurveGraph *>(QStringLiteral("curve_alpha_curve")) : nullptr;
                     auto *ge = page ? page->findChild<ui::GradientEditor *>(QStringLiteral("gradient_color")) : nullptr;
                     check(g && ge, QStringLiteral("CFxPlusPlus page has the curve and colour ramp editors"));
                     if (!g || !ge) {
                         next();
                         return;
                     }
                     grab(QStringLiteral("plugin-curves"));
                     const int before = stackPos();
                     g->setKeys(0, props::parseCurve(QStringLiteral("0 1 1 1")));
                     g->addKey(0, 0.5, 0.25);
                     waitIdle([this, loc, h, ge, before, next] {
                         check(stackPos() == before + 1, QStringLiteral("curve key = one undo step (stack %1 -> %2)").arg(before).arg(stackPos()));
                         expect(QStringLiteral("alpha_curve key at 0.5"), loc(h) + QStringLiteral("*FUNCTION*CFxPlusPlus*alpha_curve"),
                                [](const QString &p) { return p.contains(QLatin1String("0.5 0.25")); },
                                [this, loc, h, ge, next] {
                                    ge->addKey(0.5);
                                    ge->setSelectedColor(0, 1, 0);
                                    waitIdle([this, loc, h, next] {
                                        expect(QStringLiteral("colour ramp key at 0.5 green"), loc(h) + QStringLiteral("*FUNCTION*CFxPlusPlus*color"),
                                               [](const QString &p) { return p.contains(QLatin1String("0.5 0 1 0")); }, next);
                                    });
                                });
                     });
                 });
             });
         }},
        {QStringLiteral("tabbed page (Particle System)"),
         [this, cp, loc, grab](Next next) {
             // particles.md §6.2: the top block and the six tabs; the modes not chosen are greyed; the Alpha
             // curve writes the plugin's string. Modern scenes only (the class is V4).
             if (m_engine->renderEngine() != QLatin1String("V4")) {
                 skip(QStringLiteral("Particle System page"), QStringLiteral("not a Modern scene"));
                 next();
                 return;
             }
             makeContainer(QStringLiteral("obc_prop_ps"), {QStringLiteral("BUILT_IN*RENDERER_SHADER*ParticleSystem")}, [this, cp, loc, grab, next](int h) {
                 if (!h) {
                     next();
                     return;
                 }
                 select(h, QStringLiteral("RENDERER_SHADER_PLUGIN"), [this, cp, loc, grab, h, next] {
                     ui::EditorPage *page = cp->currentPage();
                     auto *tabs = page ? page->findChild<QTabWidget *>(QStringLiteral("pluginTabs")) : nullptr;
                     QStringList titles;
                     for (int i = 0; tabs && i < tabs->count(); ++i)
                         titles << tabs->tabText(i);
                     check(titles == QStringList{QStringLiteral("Emission"), QStringLiteral("Force"), QStringLiteral("Texture"), QStringLiteral("Size"),
                                                 QStringLiteral("Color"), QStringLiteral("Alpha")},
                           QStringLiteral("Particle System tabs (%1)").arg(titles.join(u',')));
                     auto *g = page ? page->findChild<ui::CurveGraph *>(QStringLiteral("curve_alpha_curve")) : nullptr;
                     check(g != nullptr, QStringLiteral("Alpha tab has the curve editor"));
                     if (!tabs || !g) {
                         next();
                         return;
                     }
                     auto *pp = static_cast<ui::PluginPage *>(page);
                     ui::NumberField *cubeX = pp->numberField(QStringLiteral("cube_x"));
                     ui::NumberField *radius = pp->numberField(QStringLiteral("sphere_radius"));
                     check(cubeX && !cubeX->isEnabled() && radius && radius->isEnabled(),
                           QStringLiteral("Cube X greyed, Sphere Radius live for the Sphere emitter"));
                     // One tab per picture: the grab is taken 250 ms later.
                     tabs->setCurrentIndex(0);
                     grab(QStringLiteral("plugin-ps-emission"));
                     QTimer::singleShot(400, this, [this, loc, h, tabs, g, grab, next] {
                         tabs->setCurrentIndex(4);
                         grab(QStringLiteral("plugin-ps-color"));
                         QTimer::singleShot(400, this, [this, loc, h, tabs, g, grab, next] {
                             tabs->setCurrentIndex(5);
                             grab(QStringLiteral("plugin-ps-alpha"));
                             QTimer::singleShot(400, this, [this, loc, h, tabs, g, next] {
                             g->addKey(0, 0.5, 0.5);
                             // The page's own instance path (the slot's parameters, read independently).
                             ui::EditorPage *pg = m_p.container->currentPage();
                             const QString inst = pg && pg->pluginModel() ? pg->pluginModel()->instance() : loc(h) + QStringLiteral("*RENDERER_SHADER_PLUGIN");
                             waitIdle([this, inst, tabs, next] {
                                 expect(QStringLiteral("Particle System alpha_curve key at 0.5"), inst + QStringLiteral("*alpha_curve"),
                                        [](const QString &p) { return p.contains(QLatin1String("0.5 0.5")); },
                                        [tabs, next] {
                                            tabs->setCurrentIndex(0);
                                            next();
                                        });
                             });
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("shader plugin page (SoftMask)"),
         [this, cp, s, link, loc, grab](Next next) {
             // A shader dragged from the Plugins panel onto the row (ui/scene-tree.md §3.5,
             // specs/plugins/shaders.md PSH§2.5): `SHADER SET` in an undo bracket, the row's item with
             // the class of its icon, then the generated page with the Active box.
             s->addProperty({m_rect}, PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*SoftMask"), QStringLiteral("SoftMask")));
             waitIdle([this, cp, s, link, loc, grab, next] {
                 link->send(loc(m_rect) + QStringLiteral("*SHADER GET"), this, [this, cp, s, loc, grab, next](const EngineReply &r) {
                 check(r.ok() && r.payload.trimmed() == loc(m_rect) + QStringLiteral("*SHADER*SoftMask"), QStringLiteral("shader added by the drop path (SHADER GET %1)").arg(r.payload.trimmed()));
                 check(s->undoState().undoLabel().endsWith(QLatin1String("Add SoftMask")), QStringLiteral("undo step \"Add SoftMask\" (%1)").arg(s->undoState().undoLabel()));
                 const SceneTreeRow *row = s->model()->row(m_rect);
                 QString cls;
                 for (const TreeItem &i : row ? row->items : QList<TreeItem>{})
                     if (i.isShader())
                         cls = i.cls;
                 check(cls == QLatin1String("SoftMask"), QStringLiteral("tree row carries the shader with its class (%1)").arg(cls));
                 waitIdle([this, cp, loc, grab, next] {
                     select(m_rect, QStringLiteral("SHADER"), [this, cp, loc, grab, next] {
                         check(cp->currentKind() == EditorKind::ShaderPlugin, QStringLiteral("generated shader page shown (SoftMask)"));
                         PluginEditorModel *pm = cp->currentPage() ? cp->currentPage()->pluginModel() : nullptr;
                         if (!pm) {
                             next();
                             return;
                         }
                         QStringList names, labels;
                         for (const plugin::ParamDescriptor &d : pm->params()) {
                             if (d.type == plugin::ParamType::Info)
                                 continue; // the class's info text, the last entry of every descriptor
                             names << d.name;
                             labels << d.label();
                         }
                         check(names == QStringList{QStringLiteral("Progress"), QStringLiteral("Rotation"), QStringLiteral("KeepAspect"), QStringLiteral("CenterX"),
                                                    QStringLiteral("CenterY"), QStringLiteral("GradientWidth"), QStringLiteral("Invert"),
                                                    QStringLiteral("MirrorGradient"), QStringLiteral("Blank"), QStringLiteral("trackedObject")},
                               QStringLiteral("SoftMask parameters as declared (%1)").arg(names.join(u' ')));
                         check(labels.value(2) == QLatin1String("Keep Aspect") && labels.value(9) == QLatin1String("Tracking"),
                               QStringLiteral("SoftMask labels (%1)").arg(labels.join(QStringLiteral(" | "))));
                         const int t = pm->indexOf(QStringLiteral("trackedObject"));
                         check(t >= 0 && pm->params()[t].type == plugin::ParamType::Container, QStringLiteral("Tracking is a container reference"));
                         check(pm->hasActive() && pm->active(), QStringLiteral("shader Active shown and on after SHADER SET"));
                         pm->commit(QStringLiteral("Rotation"), 51);
                         pm->commit(QStringLiteral("GradientWidth"), 16);
                         pm->commit(QStringLiteral("Invert"), true);
                         pm->commit(QStringLiteral("trackedObject"), loc(m_rect));
                         waitIdle([this, pm, loc, grab, next] {
                             grab(QStringLiteral("plugin-shader"));
                             waitIdle([this, pm, loc, next] { // the picture is taken before the shader is switched off
                             expectNum(QStringLiteral("shader FLOAT Rotation = 51"), loc(m_rect) + QStringLiteral("*SHADER*Rotation"), 51, [this, pm, loc, next] {
                                 expectEq(QStringLiteral("shader BOOL Invert = 1"), loc(m_rect) + QStringLiteral("*SHADER*Invert"), QStringLiteral("1"), [this, pm, loc, next] {
                                     expectEq(QStringLiteral("shader Tracking = the container"), loc(m_rect) + QStringLiteral("*SHADER*trackedObject"), loc(m_rect), [this, pm, loc, next] {
                                         pm->setActive(false);
                                         waitIdle([this, pm, loc, next] {
                                             expectEq(QStringLiteral("shader switched off"), loc(m_rect) + QStringLiteral("*SHADER*ACTIVE"), QStringLiteral("0"), [this, pm, next] {
                                                 pm->setActive(true);
                                                 waitIdle(next, 400);
                                             });
                                         });
                                     });
                                 });
                             });
                             }, 500);
                         });
                     });
                 }, 300);
                 });
             });
         }},
        {QStringLiteral("shader plugin page (FilterColorBalance)"),
         [this, cp, s, link, loc, grab](Next next) {
             // PSH§1.5: the four declared parameters with the original's labels; the hidden Mode
             // (not in the descriptor) has no row.
             link->send(loc(m_rect) + QStringLiteral("*SHADER SET BUILT_IN*SHADER*FilterColorBalance"), this, [this, cp, s, loc, grab, next](const EngineReply &r) {
                 check(r.ok(), QStringLiteral("SHADER SET BUILT_IN*SHADER*FilterColorBalance"));
                 s->refresh();
                 waitIdle([this, cp, loc, grab, next] {
                     select(m_rect, QStringLiteral("SHADER"), [this, cp, loc, grab, next] {
                         check(cp->currentKind() == EditorKind::ShaderPlugin, QStringLiteral("generated shader page shown (FilterColorBalance)"));
                         PluginEditorModel *pm = cp->currentPage() ? cp->currentPage()->pluginModel() : nullptr;
                         if (!pm) {
                             next();
                             return;
                         }
                         QStringList names, labels;
                         for (const plugin::ParamDescriptor &d : pm->params()) {
                             if (d.type == plugin::ParamType::Info)
                                 continue;
                             names << d.name;
                             labels << d.label();
                         }
                         const QStringList four{QStringLiteral("Brightness"), QStringLiteral("Contrast"), QStringLiteral("Saturation"), QStringLiteral("Hue")};
                         check(names == four, QStringLiteral("FilterColorBalance parameters as declared, no Mode row (%1)").arg(names.join(u' ')));
                         check(labels == four, QStringLiteral("FilterColorBalance labels (%1)").arg(labels.join(QStringLiteral(" | "))));
                         check(pm->hasActive() && pm->active(), QStringLiteral("shader Active shown and on after SHADER SET"));
                         pm->commit(QStringLiteral("Brightness"), 76);
                         pm->commit(QStringLiteral("Hue"), 19);
                         waitIdle([this, loc, grab, next] {
                             grab(QStringLiteral("plugin-shader-colorbalance"));
                             waitIdle([this, loc, next] {
                                 expectNum(QStringLiteral("shader FLOAT Brightness = 76"), loc(m_rect) + QStringLiteral("*SHADER*Brightness"), 76, [this, loc, next] {
                                     expectNum(QStringLiteral("shader FLOAT Hue = 19"), loc(m_rect) + QStringLiteral("*SHADER*Hue"), 19, [this, loc, next] {
                                         expectEq(QStringLiteral("hidden Mode untouched"), loc(m_rect) + QStringLiteral("*SHADER*Mode"), QStringLiteral("0"), next);
                                     });
                                 });
                             }, 500);
                         });
                     });
                 }, 300);
             });
         }},
        {QStringLiteral("shader plugin page (FilterBlur)"),
         [this, cp, s, link, loc, grab](Next next) {
             // PB4G§2.1.3: Quality (Low / Normal / High) and Range.
             link->send(loc(m_rect) + QStringLiteral("*SHADER SET BUILT_IN*SHADER*FilterBlur"), this, [this, cp, s, loc, grab, next](const EngineReply &r) {
                 check(r.ok(), QStringLiteral("SHADER SET BUILT_IN*SHADER*FilterBlur"));
                 s->refresh();
                 waitIdle([this, cp, loc, grab, next] {
                     select(m_rect, QStringLiteral("SHADER"), [this, cp, loc, grab, next] {
                         check(cp->currentKind() == EditorKind::ShaderPlugin, QStringLiteral("generated shader page shown (FilterBlur)"));
                         PluginEditorModel *pm = cp->currentPage() ? cp->currentPage()->pluginModel() : nullptr;
                         if (!pm) {
                             next();
                             return;
                         }
                         QStringList names;
                         for (const plugin::ParamDescriptor &d : pm->params())
                             if (d.type != plugin::ParamType::Info)
                                 names << d.name;
                         check(names == QStringList{QStringLiteral("Quality"), QStringLiteral("Range")}, QStringLiteral("FilterBlur parameters as declared (%1)").arg(names.join(u' ')));
                         const int q = pm->indexOf(QStringLiteral("Quality"));
                         check(q >= 0 && pm->params()[q].type == plugin::ParamType::Radio, QStringLiteral("Quality is a choice"));
                         pm->commit(QStringLiteral("Quality"), 2);
                         pm->commit(QStringLiteral("Range"), 100);
                         waitIdle([this, loc, grab, next] {
                             grab(QStringLiteral("plugin-shader-blur"));
                             waitIdle([this, loc, next] {
                                 expectEq(QStringLiteral("shader RADIO Quality = 2"), loc(m_rect) + QStringLiteral("*SHADER*Quality"), QStringLiteral("2"), [this, loc, next] {
                                     expectNum(QStringLiteral("shader FLOAT Range = 100"), loc(m_rect) + QStringLiteral("*SHADER*Range"), 100, next);
                                 });
                             }, 500);
                         });
                     });
                 }, 300);
             });
         }},
        {QStringLiteral("shader removed from the row, undone"),
         [this, s, loc](Next next) {
             // The icon's menu / the trash: `#c*SHADER DELETE` (P-14) in an undo bracket.
             const SceneTreeRow *row = s->model()->row(m_rect);
             TreeItem shader;
             for (const TreeItem &i : row ? row->items : QList<TreeItem>{})
                 if (i.isShader())
                     shader = i;
             check(shader.isShader() && shader.cls == QLatin1String("FilterBlur"), QStringLiteral("row shows the replacing shader (%1)").arg(shader.cls));
             s->deleteProperty(m_rect, shader);
             waitIdle([this, s, loc, next] {
                 expectEq(QStringLiteral("shader deleted"), loc(m_rect) + QStringLiteral("*SHADER"), QString(), [this, s, loc, next] {
                     bool left = false;
                     if (const SceneTreeRow *r = s->model()->row(m_rect))
                         for (const TreeItem &i : r->items)
                             left = left || i.isShader();
                     check(!left, QStringLiteral("row without the shader icon"));
                     s->undo();
                     waitIdle([this, loc, next] {
                         expectEq(QStringLiteral("delete undone"), loc(m_rect) + QStringLiteral("*SHADER"), loc(m_rect) + QStringLiteral("*SHADER*FilterBlur"), next);
                     }, 500);
                 });
             });
         }},
        {QStringLiteral("push button (INVOKE)"),
         [this, cp](Next next) {
             makeContainer(QStringLiteral("obc_prop_line"), {QStringLiteral("BUILT_IN*GEOM*2DLine")}, [this, cp, next](int h) {
                 m_line = h;
                 select(h, QStringLiteral("GEOM"), [this, cp, next] {
                     PluginEditorModel *pm = cp->currentPage() ? cp->currentPage()->pluginModel() : nullptr;
                     if (!pm) {
                         check(false, QStringLiteral("2DLine page"));
                         next();
                         return;
                     }
                     const int i = pm->indexOf(QStringLiteral("newLine"));
                     check(i >= 0 && pm->params()[i].type == plugin::ParamType::PushButton, QStringLiteral("2DLine 'New Line' push button parsed"));
                     const int before = stackPos();
                     const bool invoked = pm->invoke(QStringLiteral("newLine"));
                     waitIdle([this, invoked, before, next] {
                         // No bracket of ours: a step may only come from the plugin itself.
                         check(invoked && stackLabel() != QLatin1String("New Line"),
                               QStringLiteral("INVOKE sent without a REMEMBER bracket (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                         next();
                     }, 600);
                 });
             });
         }},
        {QStringLiteral("camera"),
         [this, grab](Next next) {
             if (m_p.showDock)
                 m_p.showDock(QStringLiteral("Camera"));
             CameraPanel *c = m_p.camera;
             c->expand(2);
             waitIdle([this, c, grab, next] {
                 ui::EditorForm *f = c->detailForm();
                 PropertyModel *row = c->rowModel(2);
                 if (!f || !row) {
                     check(false, QStringLiteral("camera 2 expanded"));
                     next();
                     return;
                 }
                 const int before = stackPos();
                 f->numberField(QStringLiteral("ZOOM"))->typeAndCommit(QStringLiteral("33"));
                 row->commit(QStringLiteral("CAMERA_NAME"), QStringLiteral("OBC cam"));
                 grab(QStringLiteral("camera"));
                 waitIdle([this, before, next] {
                     check(stackPos() == before + 2, QStringLiteral("camera edits = two steps (stack %1 -> %2)").arg(before).arg(stackPos()));
                     expectNum(QStringLiteral("camera 2 angle"), m_scene + QStringLiteral("*CAMERA2*ZOOM"), 33, [this, next] {
                         expectEq(QStringLiteral("camera 2 name (engine string)"), m_scene + QStringLiteral("*CAMERA2*CAMERA_NAME"), QStringLiteral("OBC cam"), next);
                     });
                 });
             });
         }},
        {QStringLiteral("camera orthogonal"),
         [this, grab](Next next) {
             // ui §8 / RC§5: the View toggle to Orthogonal = one undo step; the frustum is recomputed
             // from the distance to the origin and ZOOM; the expanded parameters show Transform with
             // Position X/Y only (no Z, Direction or Lens); undo brings Perspective back.
             CameraPanel *c = m_p.camera;
             c->expand(2);
             waitIdle([this, c, grab, next] {
                 PropertyModel *row = c->rowModel(2);
                 if (!c->detailForm() || !row) {
                     check(false, QStringLiteral("camera 2 expanded"));
                     next();
                     return;
                 }
                 const int before = stackPos();
                 row->commit(QStringLiteral("VIEW"), QStringLiteral("ORTHOGONAL"));
                 waitIdle([this, c, before, grab, next] {
                     ui::EditorForm *f = c->detailForm();
                     grab(QStringLiteral("camera-orthogonal"));
                     const bool shown = f && f->numberField(QStringLiteral("POSITION*X")) && f->numberField(QStringLiteral("POSITION*X"))->isVisibleTo(f);
                     const bool noZoom = f && f->numberField(QStringLiteral("ZOOM")) && !f->numberField(QStringLiteral("ZOOM"))->isVisibleTo(f);
                     const bool noZ = f && f->numberField(QStringLiteral("POSITION*Z")) && !f->numberField(QStringLiteral("POSITION*Z"))->isVisibleTo(f);
                     const bool noPan = f && f->numberField(QStringLiteral("PAN")) && !f->numberField(QStringLiteral("PAN"))->isVisibleTo(f);
                     check(shown && noZoom && noZ && noPan, QStringLiteral("orthogonal camera shows Position X/Y only (x %1, no zoom %2, no z %3, no pan %4)")
                                                                .arg(shown).arg(noZoom).arg(noZ).arg(noPan));
                     check(stackPos() == before + 1, QStringLiteral("View toggle = one step (stack %1 -> %2)").arg(before).arg(stackPos()));
                     // The row's View toggle shows the Orthogonal icon, no letter, the tooltip kept.
                     const QToolButton *vb = c->viewButton(2);
                     check(vb && !vb->icon().isNull() && vb->text().isEmpty()
                               && vb->property("viewIcon").toString() == QLatin1String("camera-view-orthogonal")
                               && vb->toolTip().contains(QLatin1String("orthogonal")),
                           QStringLiteral("View toggle shows the orthogonal icon (%1, text '%2')")
                               .arg(vb ? vb->property("viewIcon").toString() : QStringLiteral("-"), vb ? vb->text() : QString()));
                     // Camera 2 at -100 0 500 with ZOOM 33 (the step before): t = d·tan(16.5°).
                     const double t = std::sqrt(100.0 * 100 + 500.0 * 500) * std::tan(16.5 * M_PI / 180);
                     expect(QStringLiteral("camera 2 frustum recomputed"), m_scene + QStringLiteral("*CAMERA2*FRUSTUM"),
                            [t](const QString &p) {
                                const auto n = pv::parseNumbers(p.trimmed());
                                return n && n->size() == 4 && std::abs(n->at(3) - t) < 0.01 && std::abs(n->at(1) - t * 16 / 9) < 0.01;
                            },
                            [this, c, next] {
                                m_engine->session()->undo();
                                waitIdle([this, c, next] {
                                    expectEq(QStringLiteral("undo View (Perspective again)"), m_scene + QStringLiteral("*CAMERA2*VIEW"), QStringLiteral("PERSPECTIVE"), [this, c, next] {
                                        waitIdle([this, c, next] {
                                            ui::EditorForm *f = c->detailForm();
                                            check(f && f->numberField(QStringLiteral("ZOOM")) && f->numberField(QStringLiteral("ZOOM"))->isVisibleTo(f),
                                                  QStringLiteral("perspective camera shows the Lens again"));
                                            const QToolButton *vb = c->viewButton(2);
                                            check(vb && !vb->icon().isNull() && vb->property("viewIcon").toString() == QLatin1String("camera-view-perspective"),
                                                  QStringLiteral("View toggle shows the perspective icon again"));
                                            next();
                                        }, 800);
                                    });
                                });
                            });
                 }, 300);
             });
         }},
        {QStringLiteral("scene light"),
         [this, grab](Next next) {
             if (m_p.showDock)
                 m_p.showDock(QStringLiteral("Light"));
             LightPanel *l = m_p.light;
             l->expand(2);
             waitIdle([this, l, grab, next] {
                 ui::EditorForm *f = l->detailForm();
                 if (!f) {
                     check(false, QStringLiteral("light 2 expanded"));
                     next();
                     return;
                 }
                 f->numberField(QStringLiteral("CUTOFF"))->typeAndCommit(QStringLiteral("45"));
                 l->setLightFlag(2, QStringLiteral("VISIBLE"), true);
                 grab(QStringLiteral("light"));
                 waitIdle([this, l, next] {
                     expectNum(QStringLiteral("scene light 2 cone angle"), m_scene + QStringLiteral("*LIGHT2*CUTOFF"), 45, [this, l, next] {
                         expectEq(QStringLiteral("scene light 2 visible"), m_scene + QStringLiteral("*LIGHT2*VISIBLE"), QStringLiteral("1"), [this, l, next] {
                             check(l->lights().size() == 8 && l->lights().value(1).visible, QStringLiteral("light list re-read (8 rows, light 2 visible)"));
                             next();
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("scene settings"),
         [this, grab](Next next) {
             if (m_p.showDock)
                 m_p.showDock(QStringLiteral("Scene"));
             ScenePanel *sp = m_p.scene;
             sp->showPanel(1);
             waitIdle([this, sp, grab, next] {
                 ui::EditorForm *f = sp->panelForm(1);
                 PropertyModel *m = sp->panelModel(1);
                 const bool bloom = m->value(QStringLiteral("GLOBALS*BLOOM")).value.toBool();
                 const int before = stackPos();
                 f->commitValue(QStringLiteral("GLOBALS*BLOOM"), !bloom);
                 grab(QStringLiteral("scene-rendering"));
                 waitIdle([this, sp, bloom, before, grab, next] {
                     check(stackPos() == before + 1 && stackLabel() == QLatin1String("Bloom"), QStringLiteral("Bloom = one step 'Bloom'"));
                     expectEq(QStringLiteral("GLOBALS*BLOOM toggled"), m_scene + QStringLiteral("*GLOBALS*BLOOM"), bloom ? QStringLiteral("0") : QStringLiteral("1"), [this, sp, bloom, grab, next] {
                         // Undo restores (bracket on #S*GLOBALS).
                         m_engine->session()->undo();
                         waitIdle([this, sp, bloom, grab, next] {
                             expectEq(QStringLiteral("undo Bloom (remembered #S*GLOBALS)"), m_scene + QStringLiteral("*GLOBALS*BLOOM"), bloom ? QStringLiteral("1") : QStringLiteral("0"), [this, sp, grab, next] {
                                 sp->showPanel(0);
                                 waitIdle([this, sp, grab, next] {
                                     ui::EditorForm *g = sp->panelForm(0);
                                     PropertyModel *gm = sp->panelModel(0);
                                     const QVariant old = gm->value(QStringLiteral("BACKGROUND*COLOR*COLOR")).value;
                                     g->commitValue(QStringLiteral("BACKGROUND*COLOR*COLOR"), QVariant::fromValue(QList<double>{0.1, 0.2, 0.3, 1.0}));
                                     grab(QStringLiteral("scene-global"));
                                     waitIdle([this, old, next] {
                                         expect(QStringLiteral("background colour"), m_scene + QStringLiteral("*BACKGROUND*COLOR*COLOR"),
                                                [](const QString &p) {
                                                    const auto c = pv::parseColor(p);
                                                    return c && std::abs(c->r - 0.1) < 1e-3 && std::abs(c->b - 0.3) < 1e-3;
                                                },
                                                [this, next] {
                                                    // Undo restores the background (remembered #S*BACKGROUND*COLOR, [I] P§2.1).
                                                    m_engine->session()->undo();
                                                    waitIdle([this, next] {
                                                        expect(QStringLiteral("undo background colour (remembered #S*BACKGROUND*COLOR)"), m_scene + QStringLiteral("*BACKGROUND*COLOR*COLOR"),
                                                               [](const QString &p) {
                                                                   const auto c = pv::parseColor(p);
                                                                   return c && std::abs(c->r - 0.1) > 1e-3;
                                                               },
                                                               next);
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
        {QStringLiteral("scene ambient occlusion"),
         [this](Next next) {
             ScenePanel *sp = m_p.scene;
             sp->showPanel(1);
             waitIdle([this, sp, next] {
                 // The Ambient Occlusion header switch writes AO*MODE (the renderer's SSAO, R4P§1).
                 QCheckBox *sw = sp->panelForm(1)->checkBox(QStringLiteral("AO*MODE"));
                 if (!sw) {
                     check(false, QStringLiteral("Ambient Occlusion switch present"));
                     next();
                     return;
                 }
                 const bool was = sw->isChecked();
                 sw->click();
                 waitIdle([this, was, next] {
                     expectEq(QStringLiteral("AO switch sets AO*MODE"), m_scene + QStringLiteral("*AO*MODE"),
                              was ? QStringLiteral("INACTIVE") : QStringLiteral("SSAO"), [this, was, next] {
                                  m_engine->session()->undo();
                                  waitIdle([this, was, next] {
                                      expectEq(QStringLiteral("undo AO switch"), m_scene + QStringLiteral("*AO*MODE"),
                                               was ? QStringLiteral("SSAO") : QStringLiteral("INACTIVE"), next);
                                  });
                              });
                 });
             });
         }},
        {QStringLiteral("hold"),
         [this, holdMs](Next next) {
             if (m_p.showDock)
                 m_p.showDock(QStringLiteral("Container"));
             if (m_rect)
                 m_engine->session()->select({m_rect});
             if (holdMs <= 0) {
                 next();
                 return;
             }
             qInfo().noquote() << "propselftest: HOLD" << holdMs << "ms - scene" << m_scene << "containers" << m_created;
             QTimer::singleShot(holdMs, this, next);
         }},
        {QStringLiteral("clean up"),
         [this, s](Next next) {
             QList<int> del;
             for (int h : std::as_const(m_created))
                 if (m_engine->sceneTree()->contains(h))
                     del << h;
             s->clearSelection();
             s->deleteContainers(del);
             waitIdle([this, del, next] {
                 bool gone = true;
                 for (int h : del)
                     gone = gone && !m_engine->sceneTree()->contains(h);
                 check(gone, QStringLiteral("test containers deleted"));
                 next();
             });
         }},
    };
    Q_UNUSED(link);
    Q_UNUSED(model);
    runStep(0);
}

void PropSelfTest::runStep(int i)
{
    if (i >= m_steps.size()) {
        const bool ok = m_failures.isEmpty();
        QString summary = ok ? QStringLiteral("all %1 checks passed").arg(m_checks)
                             : QStringLiteral("%1 of %2 checks FAILED: %3")
                                   .arg(m_failures.size())
                                   .arg(m_checks)
                                   .arg(m_failures.join(QStringLiteral("; ")));
        if (!m_skipped.isEmpty())
            summary += QStringLiteral(" (skipped: %1)").arg(m_skipped.join(QStringLiteral(", ")));
        qInfo().noquote() << "propselftest:" << summary;
        if (m_done)
            m_done(ok, summary);
        return;
    }
    qInfo().noquote() << "propselftest: --" << m_steps[i].name;
    m_steps[i].run([this, i] { waitIdle([this, i] { runStep(i + 1); }, 100); });
}

} // namespace obc
