#include "AnimSelfTest.h"

#include "EngineController.h"
#include "docks/PropertyPanels.h"
#include "model/PropertyValues.h"
#include "model/AnimFields.h"
#include "model/StageSession.h"
#include "props/EditorForm.h"
#include "props/EditorPages.h"
#include "stage/StageController.h"
#include "stage/StageDock.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QLoggingCategory>
#include <QProcess>
#include <QTimer>

#include <cmath>
#include <memory>

namespace obc {

using namespace obc::anim;

AnimSelfTest::AnimSelfTest(EngineController *engine, Panels panels, QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_p(std::move(panels))
{
}

void AnimSelfTest::check(bool ok, const QString &what)
{
    ++m_checks;
    qInfo().noquote() << "animselftest:" << (ok ? "OK  " : "FAIL") << what;
    if (!ok)
        m_failures << what;
}

void AnimSelfTest::info(const QString &what)
{
    qInfo().noquote() << "animselftest: INFO" << what;
}

void AnimSelfTest::waitIdle(Next next, int extraMs)
{
    StageSession *st = m_engine->stage();
    const bool busy = m_engine->session()->busy() || st->busy() || st->isRefreshing() || m_engine->link()->pendingCount() > 0;
    if (busy) {
        QTimer::singleShot(30, this, [this, next, extraMs] { waitIdle(next, extraMs); });
        return;
    }
    QTimer::singleShot(extraMs, this, [this, next] {
        StageSession *st2 = m_engine->stage();
        if (m_engine->session()->busy() || st2->busy() || st2->isRefreshing() || m_engine->link()->pendingCount() > 0) {
            waitIdle(next, 120);
            return;
        }
        next();
    });
}

void AnimSelfTest::expect(const QString &what, const QString &location, std::function<bool(const QString &)> pred, Next next)
{
    m_engine->link()->send(location + QStringLiteral(" GET"), this, [this, what, location, pred, next](const EngineReply &r) {
        const bool ok = r.ok() && pred(r.payload);
        QString shown = r.ok() ? r.payload : QStringLiteral("ERROR ") + r.errorReason;
        shown.replace(u'\n', QStringLiteral("\\n"));
        check(ok, QStringLiteral("%1 (%2 GET -> '%3')").arg(what, location, shown.left(140)));
        next();
    });
}

void AnimSelfTest::expectNum(const QString &what, const QString &location, double expected, Next next, double tol)
{
    expect(what, location,
           [expected, tol](const QString &p) {
               const auto n = pv::parseNumbers(p.trimmed());
               return n && !n->isEmpty() && std::abs(n->first() - expected) <= tol * std::max(1.0, std::abs(expected));
           },
           next);
}

int AnimSelfTest::stackPos() const
{
    return m_engine->session()->undoState().position;
}

QString AnimSelfTest::stackLabel() const
{
    return m_engine->session()->undoState().undoLabel();
}

void AnimSelfTest::select(int handle, const QString &path, Next next, int tries)
{
    ContainerPanel *cp = m_p.container;
    if (tries == 0) {
        if (m_p.showDock)
            m_p.showDock(QStringLiteral("Container"));
        m_engine->session()->select({handle});
    }
    ui::EditorPage *page = cp->currentPage();
    bool ready = !cp->loading() && page && cp->currentPropertyPath() == path;
    if (ready && page->model())
        ready = page->model()->hasData() && !page->model()->isRefreshing();
    if (ready && page->pluginModel())
        ready = page->pluginModel()->ready() && !page->pluginModel()->isRefreshing();
    if (!ready) {
        if (tries > 200) {
            check(false, QStringLiteral("editor page %1 opened").arg(path));
            next();
            return;
        }
        if (!cp->loading() && cp->currentPropertyPath() != path && tries > 1)
            cp->openProperty(path);
        QTimer::singleShot(50, this, [this, handle, path, next, tries] { select(handle, path, next, tries + 1); });
        return;
    }
    waitIdle(next, 200);
}

void AnimSelfTest::seek(double t, Next next)
{
    m_p.controller->seekActive(t);
    waitIdle([this, t, next] {
        expectNum(QStringLiteral("seek: %1*TIME = %2").arg(m_dir).arg(t), m_dir + QStringLiteral("*TIME"), t, next);
    });
}

QString AnimSelfTest::keyAt(const QString &channel, double localTime) const
{
    const Channel *c = m_engine->stage()->model().channel(channel);
    if (!c)
        return {};
    for (const Key &k : c->keys)
        if (sameTime(k.data.time, localTime, m_engine->stage()->rate()))
            return k.handle;
    return {};
}

void AnimSelfTest::capture(const QString &name, std::function<void(const QString &)> done)
{
    if (!m_engine->backend()->capabilities().hostsForeignWindow) {
        // The backend's own view: its last presented frame (NB§4), no window capture.
        const QImage frame = m_engine->backend()->grabSceneFrame(false);
        if (frame.isNull() || m_p.shotBase.isEmpty()) {
            info(QStringLiteral("capture %1 skipped (no view frame / --screenshot missing)").arg(name));
            done(QString());
            return;
        }
        const QString out = m_p.shotBase + u'-' + name + QStringLiteral(".png");
        const bool ok = frame.save(out);
        info(QStringLiteral("view frame %1: %2").arg(name, ok ? out : QStringLiteral("not saved")));
        done(ok ? out : QString());
        return;
    }
    // kwincap of our embedded engine view (QUESTIONS.md M5-Q4): crops the capture to the window.
    const QString tool = qEnvironmentVariable("OBC_KWINCAP");
    const quint64 xid = m_p.viewXid ? m_p.viewXid() : 0;
    if (tool.isEmpty() || !xid || m_p.shotBase.isEmpty()) {
        info(QStringLiteral("capture %1 skipped (OBC_KWINCAP / view / --screenshot missing)").arg(name));
        done(QString());
        return;
    }
    const QString out = m_p.shotBase + u'-' + name + QStringLiteral(".png");
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p, out, done, name, xid](int code) {
        const QString text = QString::fromUtf8(p->readAllStandardOutput() + p->readAllStandardError()).trimmed();
        info(QStringLiteral("kwincap %1 (xid 0x%2) exit %3: %4").arg(name).arg(xid, 0, 16).arg(code).arg(text.left(200)));
        p->deleteLater();
        done(QFileInfo::exists(out) ? out : QString());
    });
    p->start(tool, {QStringLiteral("0x%1").arg(xid, 0, 16), out});
}

// ---------------------------------------------------------------------------

void AnimSelfTest::run(int holdMs, std::function<void(bool, const QString &)> done)
{
    m_done = std::move(done);
    m_scene = m_engine->sceneHandle();
    StageSession *st = m_engine->stage();
    SceneSession *s = m_engine->session();
    stage::StageController *ctl = m_p.controller;
    stage::StageDock *dock = m_p.stage;
    auto showStage = [this] {
        if (m_p.showDock)
            m_p.showDock(QStringLiteral("Stage"));
    };
    auto grab = [this](const QString &n) {
        if (m_p.grab)
            m_p.grab(n);
    };
    auto posButton = [this]() -> ui::KeyButton * {
        ui::EditorPage *p = m_p.container->currentPage();
        return p && p->form() ? p->form()->keyButton(QStringLiteral("POSITION*X")) : nullptr;
    };

    m_steps = {
        {QStringLiteral("environment"),
         [this, st](Next next) {
             check(!m_scene.isEmpty() && !m_engine->sceneIsShared(), QStringLiteral("a scene of our own is open"));
             check(m_engine->hasEditor(), QStringLiteral("the scene is shown in OBC's view (%1)").arg(m_engine->editorLocation()));
             if (!st->hasData())
                 st->refresh();
             waitIdle([this, st, next] {
                 const StageModel &m = st->model();
                 m_initialDirectors = int(m.directorHandles().size());
                 m_initialChannels = int(m.channelHandles().size());
                 const QStringList top = m.topLevelDirectors();
                 m_sceneDirector = top.value(0);
                 m_sceneDirectorTime = st->directorTime(m_sceneDirector);
                 check(st->hasData(), QStringLiteral("stage read: %1 director(s), %2 channel(s); field rate %3/s")
                                          .arg(m_initialDirectors)
                                          .arg(m_initialChannels)
                                          .arg(st->rate().fieldsPerSecond));
                 next();
             });
         }},
        {QStringLiteral("setup"),
         [this, s](Next next) {
             const QList<int> before = m_engine->sceneTree()->handlesInOrder();
             s->createAtEnd();
             waitIdle([this, s, before, next] {
                 for (int h : m_engine->sceneTree()->handlesInOrder())
                     if (!before.contains(h))
                         m_rect = h;
                 check(m_rect != 0, QStringLiteral("test container created"));
                 if (!m_rect) {
                     next();
                     return;
                 }
                 s->rename({m_rect}, QStringLiteral("obc_anim_rect"));
                 s->addProperty({m_rect}, PropertySource::fromId(QStringLiteral("BUILT_IN*GEOM*Rectangle")));
                 waitIdle(next, 400);
             });
         }},
        {QStringLiteral("add director"),
         [this, st, ctl, showStage, grab](Next next) {
             showStage();
             const int before = stackPos();
             st->addDirector(QStringLiteral("obc_m5"), {}, [this, ctl](const QString &h) {
                 m_dir = h;
                 ctl->userPickedDirector(h);
             });
             waitIdle([this, st, before, grab, next] {
                 const Director *d = st->model().director(m_dir);
                 check(d && d->name == QLatin1String("obc_m5") && d->parent.isEmpty(),
                       QStringLiteral("director obc_m5 created (%1)").arg(m_dir));
                 check(stackPos() == before + 1 && stackLabel() == QLatin1String("Add Director"),
                       QStringLiteral("one undo step 'Add Director' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                 check(st->activeDirector() == m_dir, QStringLiteral("obc_m5 is the active director"));
                 grab(QStringLiteral("stage-director"));
                 next();
             });
         }},
        {QStringLiteral("key button: create channel + first key"),
         [this, st, posButton](Next next) {
             if (m_dir.isEmpty() || !m_rect) {
                 next();
                 return;
             }
             seek(0.0, [this, st, posButton, next] {
                 select(m_rect, QStringLiteral("TRANSFORMATION"), [this, st, posButton, next] {
                     ui::KeyButton *b = posButton();
                     check(b != nullptr, QStringLiteral("Position row has a key button"));
                     if (!b) {
                         next();
                         return;
                     }
                     check(b->state() == FieldState::NotAnimated, QStringLiteral("Position not animated before"));
                     const int before = stackPos();
                     b->click();
                     waitIdle([this, st, b, before, next] {
                         AnimField f;
                         f.scene = m_scene;
                         f.owner = QStringLiteral("#%1*TRANSFORMATION").arg(m_rect);
                         f.property = QStringLiteral("POSITION");
                         m_posChannel = st->index()->channelIn(f, m_dir);
                         const Channel *c = st->model().channel(m_posChannel);
                         check(c && c->name == QLatin1String("Position") && c->actorHandle == QStringLiteral("#%1").arg(m_rect),
                               QStringLiteral("key button created the Position channel %1 in obc_m5").arg(m_posChannel));
                         check(c && c->keys.size() == 1 && std::abs(c->keys[0].data.time) < 1e-6,
                               QStringLiteral("one key at 0 s (%1 keys)").arg(c ? c->keys.size() : -1));
                         check(stackPos() == before + 1 && stackLabel() == QLatin1String("Add Keyframe"),
                               QStringLiteral("one undo step 'Add Keyframe' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                         b->refresh();
                         check(b->state() == FieldState::Keyed, QStringLiteral("key button shows keyed at the marker"));
                         next();
                     });
                 });
             });
         }},
        {QStringLiteral("key button: second key at 1 s"),
         [this, st, posButton, grab](Next next) {
             if (m_posChannel.isEmpty()) {
                 next();
                 return;
             }
             seek(1.0, [this, st, posButton, grab, next] {
                 ui::EditorPage *page = m_p.container->currentPage();
                 ui::EditorForm *f = page ? page->form() : nullptr;
                 ui::KeyButton *b = posButton();
                 if (!f || !b) {
                     check(false, QStringLiteral("transformation editor still open"));
                     next();
                     return;
                 }
                 // A time change re-evaluates the property: set the time first, then the value (A§5.10).
                 f->numberField(QStringLiteral("POSITION*X"))->typeAndCommit(QStringLiteral("100"));
                 waitIdle([this, st, b, grab, next] {
                     check(b->unkeyedChange(), QStringLiteral("edited animated field shows an unkeyed change"));
                     b->click();
                     waitIdle([this, st, grab, next] {
                         const Channel *c = st->model().channel(m_posChannel);
                         check(c && c->keys.size() == 2, QStringLiteral("Position has 2 keys (%1)").arg(c ? c->keys.size() : -1));
                         const QString k1 = keyAt(m_posChannel, 1.0);
                         check(!k1.isEmpty(), QStringLiteral("key at 1 s has a handle (%1)").arg(k1));
                         grab(QStringLiteral("stage-keys"));
                         if (k1.isEmpty()) {
                             next();
                             return;
                         }
                         expect(QStringLiteral("key at 1 s holds X = 100"), k1 + QStringLiteral("*XYZ"),
                                [](const QString &p) {
                                    const auto n = pv::parseNumbers(p);
                                    return n && n->size() == 3 && std::abs(n->at(0) - 100) < 1e-3;
                                },
                                next);
                     });
                 });
             });
         }},
        {QStringLiteral("plugin key button (CHANNEL_FORCED)"),
         [this, st](Next next) {
             if (m_dir.isEmpty()) {
                 next();
                 return;
             }
             select(m_rect, QStringLiteral("GEOM"), [this, st, next] {
                 auto *pp = qobject_cast<ui::PluginPage *>(m_p.container->currentPage());
                 ui::KeyButton *b = pp ? pp->keyButton(QStringLiteral("width")) : nullptr;
                 check(b != nullptr, QStringLiteral("Rectangle width row has a key button"));
                 if (!b) {
                     next();
                     return;
                 }
                 b->click(); // at 1 s: creates the width channel through CHANNEL_FORCED
                 waitIdle([this, st, pp, b, next] {
                     m_widthChannel = st->index()->channelIn(
                         pluginField(m_scene, QStringLiteral("#%1*GEOM").arg(m_rect), QStringLiteral("width"), {}), m_dir);
                     const Channel *c = st->model().channel(m_widthChannel);
                     check(c && c->subClass == QLatin1String("GEOM_PLUGIN") && c->keys.size() == 1,
                           QStringLiteral("width channel %1 under GEOM_PLUGIN with one key").arg(m_widthChannel));
                     seek(0.0, [this, st, pp, b, next] {
                         if (ui::NumberField *nf = pp->numberField(QStringLiteral("width")))
                             nf->typeAndCommit(QStringLiteral("50"));
                         waitIdle([this, st, b, next] {
                             b->click();
                             waitIdle([this, st, next] {
                                 const Channel *c = st->model().channel(m_widthChannel);
                                 check(c && c->keys.size() == 2, QStringLiteral("width has 2 keys"));
                                 const QString k0 = keyAt(m_widthChannel, 0.0);
                                 if (k0.isEmpty()) {
                                     check(false, QStringLiteral("width key at 0 s"));
                                     next();
                                     return;
                                 }
                                 expectNum(QStringLiteral("width key at 0 s = 50"), k0 + QStringLiteral("*VALUE"), 50, next);
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("key frame editor: value"),
         [this, dock, showStage](Next next) {
             const QString k1 = keyAt(m_widthChannel, 1.0);
             if (k1.isEmpty()) {
                 check(false, QStringLiteral("width key at 1 s exists"));
                 next();
                 return;
             }
             showStage();
             dock->state()->selectKeys({k1});
             waitIdle([this, dock, k1, next] {
                 stage::StageObjectEditor *ed = dock->objectEditor();
                 ui::EditorForm *f = ed->form();
                 check(ed->subject() == k1 && f, QStringLiteral("object editor shows the key %1").arg(k1));
                 if (!f || !f->numberField(QStringLiteral("VALUE"))) {
                     next();
                     return;
                 }
                 const int before = stackPos();
                 f->numberField(QStringLiteral("VALUE"))->typeAndCommit(QStringLiteral("150"));
                 waitIdle([this, k1, before, next] {
                     check(stackPos() == before + 1 && stackLabel() == QLatin1String("Keyframe Value"),
                           QStringLiteral("one undo step 'Keyframe Value' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                     expectNum(QStringLiteral("key value = 150"), k1 + QStringLiteral("*VALUE"), 150, next);
                 });
             });
         }},
        {QStringLiteral("curve check (M5-Q8)"),
         [this, st, ctl](Next next) {
             // Engine evaluation vs our curve on the width channel (0 s: 50, 1 s: 150), default handles.
             const QString k0 = keyAt(m_widthChannel, 0.0), k1 = keyAt(m_widthChannel, 1.0);
             if (k0.isEmpty() || k1.isEmpty()) {
                 next();
                 return;
             }
             st->loadHandles(m_widthChannel);
             auto samples = std::make_shared<QList<double>>(QList<double>{0.25, 0.5, 0.75});
             auto step = std::make_shared<std::function<void(int)>>();
             *step = [this, st, ctl, k0, k1, samples, step, next](int i) {
                 if (i >= samples->size()) {
                     next();
                     return;
                 }
                 const double t = samples->at(i);
                 ctl->seekActive(t);
                 waitIdle([this, st, k0, k1, t, step, i] {
                     m_engine->link()->send(QStringLiteral("#%1*GEOM*width GET").arg(m_rect), this, [this, st, k0, k1, t, step, i](const EngineReply &r) {
                         const BezierHandle h0 = st->handle(k0, QStringLiteral("HANDLE"));
                         const BezierHandle h1 = st->handle(k1, QStringLiteral("HANDLE"));
                         const double ours = segmentValueAt(0, 50, h0.right, 1, 150, h1.left, t);
                         const double engine = pv::parseNumber(r.trimmed()).value_or(qQNaN());
                         const QString line = QStringLiteral("t=%1 engine=%2 ours=%3 diff=%4 (handles %5 | %6)")
                                                  .arg(t)
                                                  .arg(engine, 0, 'f', 4)
                                                  .arg(ours, 0, 'f', 4)
                                                  .arg(engine - ours, 0, 'f', 4)
                                                  .arg(handleDataText(h0), handleDataText(h1));
                         m_q8 << line;
                         info(QStringLiteral("M5-Q8 sample: ") + line);
                         (*step)(i + 1);
                     });
                 }, 150);
             };
             (*step)(0);
         }},
        {QStringLiteral("interpolation preset"),
         [this, dock](Next next) {
             const QString k1 = keyAt(m_widthChannel, 1.0);
             if (k1.isEmpty()) {
                 next();
                 return;
             }
             dock->state()->selectKeys({k1});
             const int before = stackPos();
             dock->setInterpolation(QStringLiteral("LINEAR_LINEAR"));
             waitIdle([this, k1, before, next] {
                 check(stackPos() == before + 1 && stackLabel() == QLatin1String("Interpolation"),
                       QStringLiteral("one undo step 'Interpolation' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                 expect(QStringLiteral("LINEAR_LINEAR by handle"), k1 + QStringLiteral("*HANDLE*DATA"),
                        [](const QString &p) { return p.trimmed().startsWith(QLatin1String("LINEAR")); }, next);
             });
         }},
        {QStringLiteral("drag a key (dopesheet), undo, redo"),
         [this, s, dock, grab](Next next) {
             const QString k1 = keyAt(m_posChannel, 1.0);
             if (k1.isEmpty()) {
                 check(false, QStringLiteral("Position key at 1 s exists"));
                 next();
                 return;
             }
             dock->state()->selectKeys({k1});
             const int before = stackPos();
             stage::DopesheetPane *d = dock->dopesheet();
             d->beginKeyDrag();
             for (int i = 1; i <= 10; ++i)
                 d->updateKeyDrag(0.02 * i); // the drag preview, field by field
             grab(QStringLiteral("stage-drag"));
             d->endKeyDrag();
             waitIdle([this, s, k1, before, next] {
                 check(stackPos() == before + 1 && stackLabel() == QLatin1String("Move Keyframes"),
                       QStringLiteral("drag = one undo step 'Move Keyframes' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                 expectNum(QStringLiteral("dragged key at 1.2 s"), k1 + QStringLiteral("*TIME"), 1.2, [this, s, k1, next] {
                     s->undo();
                     waitIdle([this, s, k1, next] {
                         expectNum(QStringLiteral("undo: key back at 1 s"), k1 + QStringLiteral("*TIME"), 1.0, [this, s, k1, next] {
                             s->redo();
                             waitIdle([this, k1, next] {
                                 expectNum(QStringLiteral("redo: key at 1.2 s"), k1 + QStringLiteral("*TIME"), 1.2, next);
                             });
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("stop point"),
         [this, dock](Next next) {
             if (m_dir.isEmpty()) {
                 next();
                 return;
             }
             seek(0.5, [this, dock, next] {
                 const int before = stackPos();
                 dock->addEventAtMarker(QStringLiteral("STOP"));
                 waitIdle([this, before, next] {
                     check(stackPos() == before + 1 && stackLabel() == QLatin1String("Add Stop"),
                           QStringLiteral("one undo step 'Add Stop' (stack %1 -> %2 '%3')").arg(before).arg(stackPos()).arg(stackLabel()));
                     const Director *d = m_engine->stage()->model().director(m_dir);
                     check(d && d->events.size() == 1 && std::abs(d->events[0].time - 0.5) < 1e-4 && d->events[0].type == QLatin1String("STOP"),
                           QStringLiteral("stop shown in the stage at 0.5 s"));
                     expect(QStringLiteral("stop at 0.5 s in the event list"), m_dir + QStringLiteral("*EVENT"),
                            [](const QString &p) {
                                const QList<EventEntry> e = parseEventList(p);
                                return e.size() == 1 && std::abs(e[0].time - 0.5) < 1e-4 && e[0].typeCode == 0;
                            },
                            next);
                 });
             });
         }},
        {QStringLiteral("scrub"),
         [this, ctl](Next next) {
             if (m_dir.isEmpty()) {
                 next();
                 return;
             }
             auto i = std::make_shared<int>(0);
             auto tick = std::make_shared<std::function<void()>>();
             *tick = [this, ctl, i, tick, next] {
                 if (++*i <= 20) {
                     ctl->seekActive(0.05 * *i, true); // coalesced to ≤ 30 Hz (A§6.5)
                     QTimer::singleShot(10, this, *tick);
                     return;
                 }
                 ctl->seekActive(0.6, false);
                 waitIdle([this, next] {
                     expectNum(QStringLiteral("scrub ends at 0.6 s"), m_dir + QStringLiteral("*TIME"), 0.6, [this, next] {
                         expect(QStringLiteral("scrubbing evaluates the animation (0 < X < 100 at 0.6 s)"),
                                QStringLiteral("#%1*TRANSFORMATION*POSITION").arg(m_rect),
                                [](const QString &p) {
                                    const auto n = pv::parseNumbers(p);
                                    return n && n->size() == 3 && n->at(0) > 0.5 && n->at(0) < 99.5;
                                },
                                next);
                     });
                 });
             };
             (*tick)();
         }},
        {QStringLiteral("Q4: playback in OBC's view"),
         [this, st, ctl](Next next) {
             if (m_sceneDirector.isEmpty()) {
                 info(QStringLiteral("Q4: the scene has no director of its own; playing obc_m5 only"));
                 m_sceneDirector = m_dir;
             }
             ctl->selectAllDirectors();
             auto advanced = std::make_shared<double>(0);
             auto last = std::make_shared<double>(st->directorTime(m_sceneDirector));
             auto samples = std::make_shared<int>(0);
             auto running = std::make_shared<bool>(false);
             auto conn = std::make_shared<QMetaObject::Connection>();
             const QString sd = m_sceneDirector;
             *conn = connect(ctl->playback(), &PlaybackController::status, this,
                             [advanced, last, samples, running, sd](const QString &d, bool run, double t) {
                                 if (d != sd)
                                     return;
                                 ++*samples;
                                 *running = *running || run;
                                 if (t > *last)
                                     *advanced += t - *last; // robust to a loop wrap
                                 *last = t;
                             });
             auto wall = std::make_shared<QElapsedTimer>();
             wall->start();
             ctl->play();
             QTimer::singleShot(2000, this, [this, conn, advanced, samples, running, wall, next] {
                 QObject::disconnect(*conn);
                 const double secs = wall->elapsed() / 1000.0;
                 const double rate = *advanced / secs;
                 const QString what = QStringLiteral("Q4: %1 STATUS polls in %2 s; RUNNING=%3; director time advanced %4 s (rate %5)")
                                          .arg(*samples)
                                          .arg(secs, 0, 'f', 2)
                                          .arg(*running ? QStringLiteral("yes") : QStringLiteral("no"))
                                          .arg(*advanced, 0, 'f', 3)
                                          .arg(rate, 0, 'f', 3);
                 m_q4 << what;
                 check(*samples >= 20, QStringLiteral("Q4: polled #d*STATUS every 50 ms (%1 polls)").arg(*samples));
                 check(*running && *advanced > 0.5 * secs, what);
                 // Our director stopped at its stop point (0.5 s) when played from the start.
                 expect(QStringLiteral("obc_m5 halted at its stop point"), m_dir + QStringLiteral("*STATUS"),
                        [](const QString &p) {
                            const auto s = parseStatus(p.trimmed());
                            return s && !s->running && std::abs(s->time - 0.5) < 0.05;
                        },
                        next);
             });
         }},
        {QStringLiteral("Q4: visible motion + hold"),
         [this, holdMs, grab](Next next) {
             qInfo().noquote() << "animselftest: HOLD" << holdMs << "ms while playing - scene" << m_scene << "director"
                               << m_sceneDirector << "view xid" << QStringLiteral("0x%1").arg(m_p.viewXid ? m_p.viewXid() : 0, 0, 16);
             grab(QStringLiteral("stage-playing"));
             const int first = std::max(500, std::min(3000, holdMs / 4));
             const int second = std::max(first + 1500, holdMs / 2);
             QTimer::singleShot(first, this, [this, second, first, holdMs, next] {
                 capture(QStringLiteral("q4-a"), [this, second, first, holdMs, next](const QString &a) {
                     QTimer::singleShot(second - first, this, [this, a, second, holdMs, next] {
                         capture(QStringLiteral("q4-b"), [this, a, second, holdMs, next](const QString &b) {
                             if (!a.isEmpty() && !b.isEmpty()) {
                                 const QImage ia(a), ib(b);
                                 qint64 differ = 0, total = 0;
                                 if (ia.size() == ib.size() && !ia.isNull()) {
                                     for (int y = 0; y < ia.height(); y += 2)
                                         for (int x = 0; x < ia.width(); x += 2) {
                                             ++total;
                                             const QRgb p = ia.pixel(x, y), q = ib.pixel(x, y);
                                             if (std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) + std::abs(qBlue(p) - qBlue(q)) > 30)
                                                 ++differ;
                                         }
                                 }
                                 const double frac = total ? double(differ) / double(total) : 0.0;
                                 m_shots << a << b;
                                 m_q4 << QStringLiteral("view captures %1 and %2 differ in %3 % of the pixels").arg(a, b).arg(frac * 100, 0, 'f', 1);
                                 check(frac > 0.01, QStringLiteral("Q4: visible motion in OBC's view (%1 % of pixels changed)").arg(frac * 100, 0, 'f', 1));
                             }
                             QTimer::singleShot(std::max(0, holdMs - second), this, next);
                         });
                     });
                 });
             });
         }},
        {QStringLiteral("stop playback"),
         [this, ctl](Next next) {
             ctl->stop();
             QTimer::singleShot(400, this, [this, next] {
                 expect(QStringLiteral("scene director stopped"), m_sceneDirector + QStringLiteral("*STATUS"),
                        [](const QString &p) {
                            const auto s = parseStatus(p.trimmed());
                            return s && !s->running;
                        },
                        next);
             });
         }},
        {QStringLiteral("clean up"),
         [this, st, s, ctl](Next next) {
             // The scene's own director back where it was, then delete our objects.
             if (!m_sceneDirector.isEmpty() && m_sceneDirector != m_dir)
                 ctl->playback()->seekDirector(m_sceneDirector, m_sceneDirectorTime);
             if (!m_dir.isEmpty())
                 st->deleteDirector(m_dir);
             waitIdle([this, st, s, next] {
                 check(m_dir.isEmpty() || !st->model().director(m_dir), QStringLiteral("director obc_m5 deleted"));
                 s->clearSelection();
                 if (m_rect)
                     s->deleteContainers({m_rect});
                 waitIdle([this, st, next] {
                     check(!m_rect || !m_engine->sceneTree()->contains(m_rect), QStringLiteral("test container deleted"));
                     const int dirs = int(st->model().directorHandles().size());
                     const int chans = int(st->model().channelHandles().size());
                     check(dirs == m_initialDirectors && chans == m_initialChannels,
                           QStringLiteral("stage back to %1 director(s), %2 channel(s) (now %3, %4)")
                               .arg(m_initialDirectors)
                               .arg(m_initialChannels)
                               .arg(dirs)
                               .arg(chans));
                     next();
                 }, 500);
             }, 300);
         }},
    };
    runStep(0);
}

void AnimSelfTest::runStep(int i)
{
    if (i >= m_steps.size()) {
        const bool ok = m_failures.isEmpty();
        QString summary = ok ? QStringLiteral("all %1 checks passed").arg(m_checks)
                             : QStringLiteral("%1 of %2 checks FAILED: %3")
                                   .arg(m_failures.size())
                                   .arg(m_checks)
                                   .arg(m_failures.join(QStringLiteral("; ")));
        for (const QString &q : std::as_const(m_q4))
            qInfo().noquote() << "animselftest: Q4" << q;
        for (const QString &q : std::as_const(m_q8))
            qInfo().noquote() << "animselftest: Q8" << q;
        qInfo().noquote() << "animselftest:" << summary;
        if (m_done)
            m_done(ok, summary);
        return;
    }
    qInfo().noquote() << "animselftest: --" << m_steps[i].name;
    m_steps[i].run([this, i] { waitIdle([this, i] { runStep(i + 1); }, 100); });
}

} // namespace obc
