// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
#include "TransitionLogic.h"

#include "PropertyValues.h"
#include "SceneLifecycle.h"
#include "SceneSession.h"
#include "StageSession.h"
#include "TreeCommands.h"
#include "engine/CommandBackend.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <utility>

namespace obc::tl {

namespace {

const QString kToggle = QStringLiteral("Toggle");
const QString kControlObject = QStringLiteral("ControlObject");
const QString kOut = QStringLiteral("O");

QString num(double t)
{
    return QString::number(std::max(0.0, t), 'g', 12);
}

QString unquoted(QString s)
{
    s = s.trimmed();
    if (s.size() >= 2 && s.startsWith(u'"') && s.endsWith(u'"'))
        s = s.mid(1, s.size() - 2);
    return s;
}

bool hasFunction(const SceneTreeRow &r, const QString &name)
{
    for (const TreeItem &i : r.items)
        if (i.kind == TreeItem::Kind::Function && i.name == name)
            return true;
    return false;
}

// Sends `commands` in order; `done(firstError)` when every reply arrived.
void batch(CommandBackend *link, QObject *ctx, const QStringList &commands, std::function<void(const QString &error)> done)
{
    if (commands.isEmpty()) {
        done({});
        return;
    }
    auto left = std::make_shared<int>(int(commands.size()));
    auto error = std::make_shared<QString>();
    for (const QString &c : commands)
        link->send(c, ctx, [left, error, done, c](const EngineReply &r) {
            if (r.error && error->isEmpty())
                *error = r.errorReason.isEmpty() ? r.payload : r.errorReason;
            if (--*left == 0)
                done(*error);
        });
}

} // namespace

// ---------------------------------------------------------------------------
// TlLayer

QList<TlEvent> TlLayer::stops() const
{
    QList<TlEvent> out;
    for (const TlEvent &e : events)
        if (e.isStop())
            out << e;
    return out;
}

QStringList TlLayer::stateNames() const
{
    QStringList out;
    for (const TlEvent &e : events)
        if (e.isStop() && !out.contains(e.name))
            out << e.name;
    return out;
}

// ---------------------------------------------------------------------------
// Helpers

QString togglePrefix(const QStringList &ancestors, const QString &name)
{
    const QString joined = (QStringList(ancestors) << name).join(u',');
    return joined.size() > 19 ? joined.right(19) : joined;
}

QList<QPair<QString, QString>> transitions(const QList<TlEvent> &events)
{
    QList<QPair<QString, QString>> out;
    for (qsizetype i = 0; i + 1 < events.size(); ++i) {
        const TlEvent &a = events[i], &b = events[i + 1];
        if (!a.isStop() || !b.isStop() || a.name == b.name)
            continue;
        const QPair<QString, QString> p{a.name, b.name};
        if (!out.contains(p))
            out << p;
    }
    return out;
}

bool canAnimate(const QList<TlEvent> &events, const QString &from, const QString &to)
{
    // TL§1.4: the pair must be adjacent among all events (tags and pauses separate), either way.
    for (qsizetype i = 0; i + 1 < events.size(); ++i) {
        const QString &a = events[i].name, &b = events[i + 1].name;
        if ((a == from && b == to) || (a == to && b == from))
            return from != to;
    }
    return false;
}

QString stopAt(const QList<TlEvent> &events, double time)
{
    for (const TlEvent &e : events)
        if (e.isStop() && std::abs(e.time - time) < 1e-4)
            return e.name;
    return {};
}

QString stateAt(const QList<TlEvent> &events, double time)
{
    const QString s = stopAt(events, time);
    return s.isEmpty() ? kOut : s;
}

QList<SegmentKey> segmentKeys(double from, double to)
{
    // TL§1.5 [V]: `out` NORMAL just after the first stop and REVERSE just before the second,
    // `switch_in` the other way round.
    return {{QStringLiteral("out"), from + 0.02, QStringLiteral("NORMAL")},
            {QStringLiteral("out"), to - 0.02, QStringLiteral("REVERSE")},
            {QStringLiteral("switch_in"), to - 0.02, QStringLiteral("NORMAL")},
            {QStringLiteral("switch_in"), from + 0.02, QStringLiteral("REVERSE")}};
}

void classify(TlScene &s, const QString &masterName, const QList<TlLayer> &layers)
{
    s.reason.clear();
    if (!s.read) {
        s.kind = SceneKind::Unknown;
        return;
    }
    if (!s.hasControlObject) {
        s.kind = SceneKind::Unrelated;
        s.reason = QObject::tr("The scene has no ControlObject.");
        return;
    }
    if (!s.transitionLogic) {
        s.kind = SceneKind::Unrelated;
        s.reason = QObject::tr("Transition Logic is off in its ControlObject.");
        return;
    }
    if (s.layer.contains(u',')) {
        s.kind = SceneKind::Legacy;
        s.reason = QObject::tr("The layer identifier names several layers (the old combination form).");
        return;
    }
    const QString bg = s.background.isEmpty() ? QStringLiteral("default") : s.background;
    if (bg != masterName) {
        s.kind = SceneKind::Unsuitable;
        s.reason = QObject::tr("It is made for the background scene \"%1\".").arg(bg);
        return;
    }
    const TlLayer *l = nullptr;
    for (const TlLayer &x : layers)
        if (x.name == s.layer)
            l = &x;
    if (!l) {
        s.kind = SceneKind::Unsuitable;
        s.reason = s.layer.isEmpty() ? QObject::tr("The layer identifier is empty.")
                                     : QObject::tr("This background scene has no layer \"%1\".").arg(s.layer);
        return;
    }
    if (s.state.isEmpty() || !l->hasState(s.state)) {
        s.kind = SceneKind::Unsuitable;
        s.reason = s.state.isEmpty() ? QObject::tr("The state identifier is empty.")
                                     : QObject::tr("Layer \"%1\" has no state \"%2\".").arg(s.layer, s.state);
        return;
    }
    s.kind = SceneKind::Valid;
}

QString validName(const QString &name)
{
    return anim::StageSession::sanitizeName(name);
}

QString objectLocation(const QString &path)
{
    QString p = path;
    while (p.startsWith(u'/'))
        p.remove(0, 1);
    return QStringLiteral("SCENE*/") + p;
}

// ---------------------------------------------------------------------------
// Session

Session::Session(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
    m_readTimer.setSingleShot(true);
    m_readTimer.setInterval(300);
    connect(&m_readTimer, &QTimer::timeout, this, [this] {
        if (m_following && !m_scene.isEmpty())
            refresh();
    });
}

void Session::followEditor(SceneSession *tree, anim::StageSession *stage)
{
    // The tree and the stage are read again after every edit of their own, an undo / redo, a
    // notification of the renderer and (stage) a change another client made: reading after their
    // reads catches the layer containers and directors, the stops and the keys however changed.
    if (tree) {
        connect(tree, &SceneSession::treeRefreshed, this, &Session::scheduleRead);
        connect(tree, &SceneSession::undoStateChanged, this, &Session::scheduleRead);
    }
    if (stage) {
        connect(stage, &anim::StageSession::refreshed, this, &Session::scheduleRead);
        connect(stage, &anim::StageSession::bracketClosed, this, &Session::scheduleRead);
        connect(stage, &anim::StageSession::timeChanged, this, &Session::followTime);
    }
}

void Session::setFollowing(bool on)
{
    m_following = on;
    if (!on)
        m_readTimer.stop();
}

void Session::scheduleRead()
{
    if (m_following && !m_scene.isEmpty())
        m_readTimer.start();
}

bool Session::applyTime(TlLayer &l, double time)
{
    l.time = time;
    const QString s = stopAt(l.events, time);
    const auto leaving = m_leaving.constFind(l.name);
    if (leaving != m_leaving.cend()) {
        if (!s.isEmpty() && s == *leaving)
            return false; // still on the stop our GOTO_TRIO leaves
        m_leaving.erase(leaving);
    }
    if (s.isEmpty() || m_current.value(l.name) == s)
        return false;
    m_current.insert(l.name, s);
    return true;
}

void Session::followTime(const QString &director, double time)
{
    if (director.isEmpty())
        return;
    for (TlLayer &l : m_layers)
        if (l.director == director) {
            if (applyTime(l, time))
                emit currentChanged(l.name);
            return;
        }
}

void Session::finishWaiting()
{
    const QList<std::function<void()>> waiting = std::exchange(m_waiting, {});
    for (const auto &fn : waiting)
        if (fn)
            fn();
}

Session::~Session() = default;

void Session::setScene(const QString &scene)
{
    if (scene == m_scene)
        return;
    m_scene = scene;
    ++m_gen;
    ++m_scenesGen;
    m_reading = false;
    m_masterPath.clear();
    m_rows.clear();
    m_layers.clear();
    m_scenes.clear();
    m_current.clear();
    m_leaving.clear();
    m_readTimer.stop();
    emit changed();
    emit scenesChanged();
    finishWaiting(); // the reads of the old scene end here
}

void Session::ask(const QString &command, std::function<void(const EngineReply &)> fn)
{
    if (!m_link)
        return;
    m_link->send(command, this, std::move(fn));
}

const TlLayer *Session::layer(const QString &name) const
{
    for (const TlLayer &l : m_layers)
        if (l.name == name)
            return &l;
    return nullptr;
}

const TlScene *Session::sceneByName(const QString &name) const
{
    for (const TlScene &s : m_scenes)
        if (s.name == name)
            return &s;
    return nullptr;
}

QString Session::masterName() const
{
    return m_masterPath.section(u'/', -1);
}

QString Session::folder() const
{
    return m_masterPath.contains(u'/') ? m_masterPath.section(u'/', 0, -2) : QString();
}

QString Session::directorLocation(const QString &layer) const
{
    return m_scene + QStringLiteral("*STAGE*DIRECTOR*$") + layer;
}

QString Session::toggleLocation(const TlLayer &l) const
{
    return cmd::loc(l.container) + QStringLiteral("*FUNCTION*Toggle");
}

QString Session::currentState(const QString &layer) const
{
    return m_current.value(layer, kOut);
}

void Session::refresh(std::function<void()> done)
{
    if (done)
        m_waiting << std::move(done);
    if (!m_link || m_scene.isEmpty()) {
        finishWaiting();
        return;
    }
    m_readTimer.stop();
    const int gen = ++m_gen;
    m_reading = true;
    struct Read {
        QString path;
        QList<SceneTreeRow> rows;
        QList<anim::DirectorEntry> dirs;
        QList<TlLayer> layers;
        int pending = 0;
    };
    auto st = std::make_shared<Read>();
    auto finish = [this, gen, st] {
        if (gen != m_gen)
            return;
        QSet<QString> names;
        for (TlLayer &l : st->layers) {
            std::stable_sort(l.events.begin(), l.events.end(), [](const TlEvent &a, const TlEvent &b) { return a.time < b.time; });
            names.insert(l.name);
            // A layer seen for the first time, or whose state is gone (renamed or deleted on the
            // stage): the stop the director rests on, else `O`. Else the director's time on a stop
            // wins (the stage or another client moved it).
            if (!m_current.contains(l.name) || !l.hasState(m_current.value(l.name))) {
                m_current.insert(l.name, stateAt(l.events, l.time));
                m_leaving.remove(l.name);
            } else {
                applyTime(l, l.time);
            }
        }
        for (auto it = m_current.begin(); it != m_current.end();)
            it = names.contains(it.key()) ? std::next(it) : m_current.erase(it);
        for (auto it = m_leaving.begin(); it != m_leaving.end();)
            it = names.contains(it.key()) ? std::next(it) : m_leaving.erase(it);
        const bool pathChanged = m_masterPath != st->path;
        m_masterPath = st->path;
        m_rows = st->rows;
        m_layers = st->layers;
        m_reading = false;
        emit changed();
        // The scene list's classes depend on the layers and states.
        if (!pathChanged) {
            bool reclassified = false;
            for (TlScene &s : m_scenes) {
                const SceneKind kind = s.kind;
                const QString reason = s.reason;
                classify(s, masterName(), m_layers);
                reclassified = reclassified || kind != s.kind || reason != s.reason;
            }
            if (reclassified)
                emit scenesChanged();
        }
        finishWaiting();
    };
    auto one = [st, finish] {
        if (--st->pending == 0)
            finish();
    };
    st->pending = 1; // the guard, dropped by the last read below
    ask(m_scene + QStringLiteral("*LOCATION_PATH GET"), [st](const EngineReply &r) {
        const QString p = r.ok() ? r.trimmed() : QString();
        // "SCENE*folder/name"; an unsaved scene answers "SCENE*#123".
        if (p.startsWith(QLatin1String("SCENE*")) && !p.contains(u'#') && p.contains(u'/'))
            st->path = p.mid(6);
    });
    ask(cmd::treeGetEx(m_scene), [st](const EngineReply &r) {
        if (r.ok())
            st->rows = parseTreeGetEx(r.payload);
    });
    ask(m_scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"), [this, gen, st, one](const EngineReply &r) {
        if (gen != m_gen)
            return;
        if (r.ok())
            st->dirs = anim::parseAllDirectors(r.payload);
        QHash<QString, const SceneTreeRow *> byPath;
        for (const SceneTreeRow &row : std::as_const(st->rows))
            byPath.insert(row.pathString(), &row);
        for (const SceneTreeRow &row : std::as_const(st->rows)) {
            if (!hasFunction(row, kToggle))
                continue;
            TlLayer l;
            l.name = row.name;
            l.container = row.handle;
            for (int k = 1; k < row.path.size(); ++k) {
                QStringList parts;
                for (int i = 0; i < k; ++i)
                    parts << QString::number(row.path[i]);
                if (const SceneTreeRow *a = byPath.value(parts.join(u'/')))
                    l.ancestors << a->name;
            }
            l.prefix = togglePrefix(l.ancestors, l.name);
            for (const SceneTreeRow &c : std::as_const(st->rows)) {
                if (c.parentPathString() != row.pathString())
                    continue;
                if (c.name == l.prefix + QStringLiteral(",A"))
                    l.sideA = c.handle;
                else if (c.name == l.prefix + QStringLiteral(",B"))
                    l.sideB = c.handle;
            }
            for (const anim::DirectorEntry &d : std::as_const(st->dirs))
                if (!d.indexPath.contains(u'/') && d.namePath == l.name) {
                    l.director = d.handle;
                    break;
                }
            st->layers << l;
        }
        for (int li = 0; li < st->layers.size(); ++li) {
            const QString d = st->layers[li].director;
            if (d.isEmpty())
                continue;
            ++st->pending;
            ask(d + QStringLiteral("*TIME GET"), [st, li, one](const EngineReply &rr) {
                st->layers[li].time = pv::parseNumber(rr.trimmed()).value_or(0);
                one();
            });
            ++st->pending;
            ask(d + QStringLiteral("*EVENT GET"), [this, gen, st, li, d, one](const EngineReply &rr) {
                if (gen != m_gen)
                    return;
                const QList<anim::EventEntry> list = rr.ok() ? anim::parseEventList(rr.payload) : QList<anim::EventEntry>{};
                for (const anim::EventEntry &e : list) {
                    TlEvent ev;
                    ev.handle = e.handle;
                    ev.time = e.time;
                    ev.type = e.typeCode == 1 ? QStringLiteral("TAG") : e.typeCode == 3 ? QStringLiteral("PAUSE") : QStringLiteral("STOP");
                    st->layers[li].events << ev;
                }
                // Names and exact types from the event keys, in the same order (A§7).
                for (int i = 0; i < list.size(); ++i) {
                    ++st->pending;
                    ask(d + QStringLiteral("*EVENT_CHANNEL*KEYN*%1*DATA GET").arg(i), [st, li, i, one](const EngineReply &k) {
                        if (const auto kd = k.ok() ? anim::parseKeyData(k.payload) : std::nullopt; kd && i < st->layers[li].events.size()) {
                            TlEvent &e = st->layers[li].events[i];
                            e.name = kd->name;
                            if (!kd->eventType.isEmpty() && kd->eventType != QLatin1String("-1"))
                                e.type = kd->eventType;
                        }
                        one();
                    });
                }
                one();
            });
        }
        one(); // the guard
    });
}

// ---------------------------------------------------------------------------
// Scenes

void Session::readScene(const QString &name, std::function<void(const TlScene &)> done)
{
    TlScene s;
    s.name = name;
    s.path = folder().isEmpty() ? name : folder() + u'/' + name;
    if (const TlScene *known = sceneByName(name))
        s.uuid = known->uuid;
    auto sc = std::make_shared<TlScene>(s);
    auto finish = [this, sc, done] {
        classify(*sc, masterName(), m_layers);
        done(*sc);
    };
    // The scenes in memory before: a scene loaded only for this read is closed again.
    ask(QStringLiteral("SCENE INFO"), [this, sc, finish](const EngineReply &info) {
        QSet<QString> before;
        for (const SceneInfoEntry &e : parseSceneInfoEntries(info.payload))
            before.insert(e.handle);
        if (sc->uuid.isEmpty()) {
            sc->read = false;
            sc->reason = tr("The scene's id is not known.");
            finish();
            return;
        }
        ask(QStringLiteral("SCENE LOAD \"%1\" -1").arg(sc->uuid),
            [this, sc, finish, before](const EngineReply &r) {
                const auto h = reply::toHandle(r);
                if (!h) {
                    sc->read = false;
                    sc->reason = tr("The scene cannot be loaded: %1").arg(r.errorReason.isEmpty() ? r.payload : r.errorReason);
                    finish();
                    return;
                }
                const QString S = *h;
                auto close = [this, S, before, finish] {
                    if (!before.contains(S) && S != m_scene)
                        ask(scmd::close(S), [finish](const EngineReply &) { finish(); });
                    else
                        finish();
                };
                ask(cmd::treeGetEx(S), [this, sc, close](const EngineReply &t) {
                    sc->read = t.ok();
                    const QList<SceneTreeRow> rows = t.ok() ? parseTreeGetEx(t.payload) : QList<SceneTreeRow>{};
                    int co = 0;
                    for (const SceneTreeRow &row : rows)
                        if (hasFunction(row, kControlObject)) {
                            co = row.handle;
                            break;
                        }
                    sc->hasControlObject = co != 0;
                    if (!co) {
                        close();
                        return;
                    }
                    const QString base = cmd::loc(co) + QStringLiteral("*FUNCTION*ControlObject*");
                    ask(base + QStringLiteral("trio_loadable GET"), [sc](const EngineReply &v) { sc->transitionLogic = v.trimmed() == QLatin1String("1"); });
                    ask(base + QStringLiteral("layer GET"), [sc](const EngineReply &v) { sc->layer = v.ok() ? unquoted(v.payload) : QString(); });
                    ask(base + QStringLiteral("state GET"), [sc](const EngineReply &v) { sc->state = v.ok() ? unquoted(v.payload) : QString(); });
                    ask(base + QStringLiteral("background GET"), [sc, close](const EngineReply &v) {
                        sc->background = v.ok() ? unquoted(v.payload) : QString();
                        close();
                    });
                });
            });
    });
}

void Session::refreshScenes(std::function<void()> done)
{
    const int gen = ++m_scenesGen;
    if (!m_link || m_scene.isEmpty() || folder().isEmpty() || !m_lister) {
        m_scenes.clear();
        emit scenesChanged();
        if (done)
            done();
        return;
    }
    m_lister(folder(), this, [this, gen, done](const QList<SceneRef> &listed, const QString &error) {
        if (gen != m_scenesGen)
            return;
        if (!error.isEmpty())
            emit errorMessage(tr("The scenes of %1 cannot be listed: %2").arg(folder(), error));
        QList<SceneRef> refs;
        for (const SceneRef &r : listed)
            if (r.name != masterName())
                refs << r;
        std::sort(refs.begin(), refs.end(), [](const SceneRef &a, const SceneRef &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        QStringList names;
        m_scenes.clear();
        for (const SceneRef &r : std::as_const(refs)) {
            TlScene s;
            s.name = r.name;
            s.uuid = r.uuid;
            s.path = folder() + u'/' + r.name;
            m_scenes << s;
            names << r.name;
        }
        emit scenesChanged();
        if (names.isEmpty()) {
            if (done)
                done();
            return;
        }
        auto left = std::make_shared<int>(int(names.size()));
        for (const QString &n : std::as_const(names))
            readScene(n, [this, gen, left, done](const TlScene &s) {
                if (gen != m_scenesGen)
                    return;
                for (TlScene &x : m_scenes)
                    if (x.name == s.name)
                        x = s;
                if (--*left == 0) {
                    emit scenesChanged();
                    if (done)
                        done();
                }
            });
    });
}

void Session::checkScene(const QString &name, std::function<void(const TlScene &)> done)
{
    readScene(name, [this, done](const TlScene &s) {
        for (TlScene &x : m_scenes)
            if (x.name == s.name)
                x = s;
        emit scenesChanged();
        if (done)
            done(s);
    });
}

// ---------------------------------------------------------------------------
// Editing

void Session::finishEdit(const QString &what, bool ok, const QString &error, const Done &done)
{
    if (!ok)
        emit errorMessage(tr("%1: %2").arg(what, error));
    else
        emit statusMessage(what);
    emit edited();
    refresh([this, ok, error, done] {
        // Classes of the scene list depend on the layers and states.
        for (TlScene &s : m_scenes)
            classify(s, masterName(), m_layers);
        emit scenesChanged();
        if (done)
            done(ok, error);
    });
}

void Session::addLayer(const QString &nameIn, Done done)
{
    const QString name = validName(nameIn);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || m_scene.isEmpty())
        return fail(tr("No scene"));
    if (name.isEmpty() || name.contains(u','))
        return fail(tr("\"%1\" cannot be a layer name").arg(nameIn));
    if (layer(name))
        return fail(tr("There is already a layer \"%1\"").arg(name));
    int last = 0;
    for (const SceneTreeRow &r : std::as_const(m_rows))
        if (r.depth() == 1)
            last = r.handle;
    const QString S = m_scene;
    const QString what = tr("Layer \"%1\" added").arg(name);
    m_link->send(cmd::beginTree(QStringLiteral("Add Layer")));
    ask(last ? cmd::treeCreate(S, TreePos::Bottom, last) : cmd::treeCreate(S, TreePos::Top), [this, S, name, what, done](const EngineReply &r) {
        const auto h = reply::toHandle(r);
        if (!h) {
            m_link->send(cmd::endTree());
            finishEdit(what, false, r.errorReason.isEmpty() ? r.payload : r.errorReason, done);
            return;
        }
        // TL§1.2 / §4 [C]: the name, the layer director, Toggle, its button channels in that
        // director, and the out state at 0.
        QStringList c{*h + QStringLiteral("*NAME SET ") + ReplyParser::quote(name), S + QStringLiteral("*STAGE ADD ") + name,
                      *h + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")};
        for (const char *b : {"switch", "out", "switch_in"})
            c << *h + QStringLiteral("*FUNCTION*Toggle CREATE_ANIMATION_CHANNEL %1 %2").arg(QLatin1String(b), name);
        c << directorLocation(name) + QStringLiteral("*EVENT ADD_AT_TIME 0 O STOP") << cmd::endTree();
        batch(m_link, this, c, [this, what, done](const QString &e) { finishEdit(what, e.isEmpty(), e, done); });
    });
}

void Session::deleteLayer(const QString &name, Done done)
{
    const TlLayer *l = layer(name);
    if (!m_link || !l) {
        if (done)
            done(false, tr("No layer \"%1\"").arg(name));
        return;
    }
    QStringList c{cmd::beginTree(QStringLiteral("Delete Layer")), cmd::deleteContainers(m_scene, {l->container})};
    // The layer director and Toggle's four directors (TL§1.2), top level, by name.
    const QStringList names{l->name, l->prefix + QStringLiteral(",AX"), l->prefix + QStringLiteral(",AO"),
                            l->prefix + QStringLiteral(",BX"), l->prefix + QStringLiteral(",BO")};
    const QString what = tr("Layer \"%1\" deleted").arg(name);
    ask(m_scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"), [this, c, names, what, done](const EngineReply &r) mutable {
        for (const anim::DirectorEntry &d : anim::parseAllDirectors(r.payload))
            if (!d.indexPath.contains(u'/') && names.contains(d.namePath))
                c << m_scene + QStringLiteral("*STAGE DELETE_DIRECTOR ") + d.handle;
        c << cmd::endTree();
        batch(m_link, this, c, [this, what, done](const QString &e) { finishEdit(what, e.isEmpty(), e, done); });
    });
    m_current.remove(name);
}

void Session::renameLayer(const QString &name, const QString &newIn, Done done)
{
    const TlLayer *l = layer(name);
    const QString n = validName(newIn);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || !l)
        return fail(tr("No layer \"%1\"").arg(name));
    if (n.isEmpty() || n.contains(u','))
        return fail(tr("\"%1\" cannot be a layer name").arg(newIn));
    if (n == name)
        return done ? done(true, {}) : void();
    if (layer(n))
        return fail(tr("There is already a layer \"%1\"").arg(n));
    const QString oldPrefix = l->prefix, newPrefix = togglePrefix(l->ancestors, n);
    QStringList c{cmd::beginTree(QStringLiteral("Rename Layer")), cmd::nameSet(l->container, n)};
    if (!l->director.isEmpty())
        c << l->director + QStringLiteral("*NAME SET ") + ReplyParser::quote(n);
    if (l->sideA)
        c << cmd::nameSet(l->sideA, newPrefix + QStringLiteral(",A"));
    if (l->sideB)
        c << cmd::nameSet(l->sideB, newPrefix + QStringLiteral(",B"));
    const QString what = tr("Layer \"%1\" renamed to \"%2\"").arg(name, n);
    if (m_current.contains(name))
        m_current.insert(n, m_current.take(name));
    if (m_leaving.contains(name))
        m_leaving.insert(n, m_leaving.take(name));
    ask(m_scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"), [this, c, oldPrefix, newPrefix, what, done](const EngineReply &r) mutable {
        for (const anim::DirectorEntry &d : anim::parseAllDirectors(r.payload))
            for (const char *suffix : {",AX", ",AO", ",BX", ",BO"})
                if (!d.indexPath.contains(u'/') && d.namePath == oldPrefix + QLatin1String(suffix))
                    c << d.handle + QStringLiteral("*NAME SET ") + ReplyParser::quote(newPrefix + QLatin1String(suffix));
        c << cmd::endTree();
        batch(m_link, this, c, [this, what, done](const QString &e) { finishEdit(what, e.isEmpty(), e, done); });
    });
}

void Session::addState(const QString &layerName, const QString &stateIn, Done done)
{
    const TlLayer *l = layer(layerName);
    const QString n = validName(stateIn);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || !l)
        return fail(tr("No layer \"%1\"").arg(layerName));
    if (l->director.isEmpty())
        return fail(tr("Layer \"%1\" has no director of its name").arg(layerName));
    if (n.isEmpty())
        return fail(tr("\"%1\" cannot be a state name").arg(stateIn));
    const QList<TlEvent> stops = l->stops();
    if (!stops.isEmpty() && stops.last().name == n)
        return fail(tr("The last state is already \"%1\"").arg(n));
    double last = -1;
    for (const TlEvent &e : l->events)
        last = std::max(last, e.time);
    const double t = last < 0 ? 0.0 : last + 1.0;
    const QString stage = m_scene + QStringLiteral("*STAGE");
    const QString what = tr("State \"%1\" added to layer \"%2\"").arg(n, layerName);
    QStringList c{cmd::rememberStart({stage}, QStringLiteral("Add State")),
                  directorLocation(l->name) + QStringLiteral("*EVENT ADD_AT_TIME %1 %2 STOP").arg(num(t), n)};
    QList<SegmentKey> keys;
    if (!stops.isEmpty())
        keys = segmentKeys(stops.last().time, t); // the new segment (TL§1.5 [C])
    const QString toggle = toggleLocation(*l), dirName = l->name;
    batch(m_link, this, c, [this, keys, toggle, dirName, what, done](const QString &e) {
        if (!e.isEmpty()) {
            m_link->post(cmd::rememberEnd());
            finishEdit(what, false, e, done);
            return;
        }
        auto left = std::make_shared<int>(int(keys.size()) + 1);
        auto error = std::make_shared<QString>();
        auto one = [this, left, error, what, done] {
            if (--*left)
                return;
            m_link->post(cmd::rememberEnd());
            finishEdit(what, error->isEmpty(), *error, done);
        };
        for (const SegmentKey &k : keys) {
            const QString ch = toggle + QStringLiteral("*ANIMATION*CHANNEL_FORCED*$%1$%2").arg(dirName, k.button);
            ask(ch + QStringLiteral(" ADD_KEYFRAME_AT_TIME ") + num(k.time), [this, k, error, one](const EngineReply &r) {
                if (const auto h = reply::toHandle(r))
                    m_link->post(*h + QStringLiteral("*DIRECTION SET ") + k.direction);
                else if (error->isEmpty())
                    *error = r.errorReason.isEmpty() ? r.payload : r.errorReason;
                one();
            });
        }
        one();
    });
}

void Session::renameState(const QString &layerName, const QString &state, const QString &newIn, Done done)
{
    const TlLayer *l = layer(layerName);
    const QString n = validName(newIn);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || !l)
        return fail(tr("No layer \"%1\"").arg(layerName));
    if (state == kOut)
        return fail(tr("\"O\" is the out state of every layer and keeps its name"));
    if (n.isEmpty())
        return fail(tr("\"%1\" cannot be a state name").arg(newIn));
    QStringList c{cmd::rememberStart({m_scene + QStringLiteral("*STAGE")}, QStringLiteral("Rename State"))};
    for (const TlEvent &e : l->events)
        if (e.isStop() && e.name == state)
            c << e.handle + QStringLiteral("*NAME SET ") + n;
    c << cmd::rememberEnd();
    if (m_current.value(layerName) == state)
        m_current.insert(layerName, n);
    const QString what = tr("State \"%1\" renamed to \"%2\"").arg(state, n);
    batch(m_link, this, c, [this, what, done](const QString &e) { finishEdit(what, e.isEmpty(), e, done); });
}

void Session::deleteState(const QString &layerName, const QString &state, Done done)
{
    const TlLayer *l = layer(layerName);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || !l)
        return fail(tr("No layer \"%1\"").arg(layerName));
    if (state == kOut)
        return fail(tr("\"O\" is the out state of every layer and cannot be deleted"));
    QStringList c{cmd::rememberStart({m_scene + QStringLiteral("*STAGE")}, QStringLiteral("Delete State"))};
    // TL§4 [C]: the stop becomes a tag (not re-timed) and is renamed, so that GOTO_TRIO no longer
    // finds the state by its name.
    for (const TlEvent &e : l->events)
        if (e.isStop() && e.name == state)
            c << e.handle + QStringLiteral("*VALUE SET TAG") << e.handle + QStringLiteral("*NAME SET deleted_") + state;
    c << cmd::rememberEnd();
    if (m_current.value(layerName) == state)
        m_current.insert(layerName, kOut);
    const QString what = tr("State \"%1\" deleted").arg(state);
    batch(m_link, this, c, [this, what, done](const QString &e) { finishEdit(what, e.isEmpty(), e, done); });
}

void Session::createObjectScene(const QString &layerName, const QString &state, const QString &nameIn, Done done)
{
    const QString name = cmd::sanitizeName(nameIn).trimmed();
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || m_scene.isEmpty())
        return fail(tr("No scene"));
    if (folder().isEmpty())
        return fail(tr("Save the background scene first: object scenes go into its folder"));
    if (name.isEmpty() || name == masterName())
        return fail(tr("\"%1\" cannot be the name of an object scene").arg(nameIn));
    if (sceneByName(name))
        return fail(tr("There is already a scene \"%1\" in %2").arg(name, folder()));
    const QString path = u'/' + folder() + u'/' + name, master = masterName();
    ask(m_scene + QStringLiteral("*RENDERENGINE_VERSION GET"), [this, layerName, state, name, path, master, done](const EngineReply &ver) {
        const QString engine = ver.trimmed() == QLatin1String("V4") ? QStringLiteral("V4") : QStringLiteral("V3");
        ask(scmd::newScene(), [this, layerName, state, name, path, master, engine, done](const EngineReply &r) {
            const auto S = reply::toHandle(r);
            if (!S) {
                finishEdit(tr("Object scene"), false, r.errorReason.isEmpty() ? r.payload : r.errorReason, done);
                return;
            }
            m_link->post(*S + QStringLiteral("*RENDERENGINE_VERSION SET ") + engine);
            ask(cmd::treeCreate(*S, TreePos::Top), [this, S = *S, layerName, state, name, path, master, done](const EngineReply &cr) {
                const auto c = reply::toHandle(cr);
                auto save = [this, S, name, path, done](const QString &error) {
                    ask(scmd::saveAs(S, path), [this, S, name, error, done](const EngineReply &sv) {
                        const QString e = !error.isEmpty() ? error : sv.error ? (sv.errorReason.isEmpty() ? sv.payload : sv.errorReason) : QString();
                        if (e.isEmpty())
                            emit objectSceneCreated(name, sv.trimmed());
                        // The scene is on no editor: closed again (as a new scene asset, E§3.5).
                        ask(scmd::close(S), [this, name, e, done](const EngineReply &) {
                            if (!e.isEmpty())
                                emit errorMessage(tr("Object scene \"%1\": %2").arg(name, e));
                            else
                                emit statusMessage(tr("Object scene \"%1\" created").arg(name));
                            refreshScenes([e, done] {
                                if (done)
                                    done(e.isEmpty(), e);
                            });
                        });
                    });
                };
                if (!c) {
                    save(cr.errorReason.isEmpty() ? cr.payload : cr.errorReason);
                    return;
                }
                // TL§4 / §3.1 [C]: the root container `object` with a ControlObject, Transition
                // Logic on, the layer, the state and the background scene.
                const QString co = *c + QStringLiteral("*FUNCTION*ControlObject*");
                batch(m_link, this,
                      {*c + QStringLiteral("*NAME SET object"), *c + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject"),
                       co + QStringLiteral("trio_loadable SET 1"), co + QStringLiteral("layer SET ") + layerName,
                       co + QStringLiteral("state SET ") + state, co + QStringLiteral("background SET ") + master},
                      save);
            });
        });
    });
}

// ---------------------------------------------------------------------------
// Playing

void Session::animate(const QString &layerName, const QString &state, Done done)
{
    const TlLayer *l = layer(layerName);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || !l)
        return fail(tr("No layer \"%1\"").arg(layerName));
    if (l->director.isEmpty() || !l->hasState(state))
        return fail(tr("Layer \"%1\" has no state \"%2\"").arg(layerName, state));
    const QString from = currentState(layerName);
    if (from != state && !canAnimate(l->events, from, state))
        return fail(tr("Layer \"%1\" has no animation between \"%2\" and \"%3\": the two states must be neighbours on its director")
                        .arg(layerName, from, state));
    QStringList c;
    // Take out (TL§3.2): the empty object first, else the previous one comes back at O.
    if (state == kOut)
        c << toggleLocation(*l) + QStringLiteral("*object SET ");
    if (from == state)
        c << directorLocation(l->name) + QStringLiteral(" SHOW $") + state << toggleLocation(*l) + QStringLiteral("*switch INVOKE");
    else
        c << directorLocation(l->name) + QStringLiteral(" GOTO_TRIO $%1 $%2").arg(from, state);
    batch(m_link, this, c, [this, layerName, state, from, done](const QString &e) {
        if (e.isEmpty()) {
            m_current.insert(layerName, state);
            if (from != state)
                m_leaving.insert(layerName, from);
            else
                m_leaving.remove(layerName);
        } else {
            emit errorMessage(tr("Layer \"%1\" to \"%2\": %3").arg(layerName, state, e));
        }
        emit played();
        if (done)
            done(e.isEmpty(), e);
    });
}

void Session::jump(const QString &layerName, const QString &state, Done done)
{
    const TlLayer *l = layer(layerName);
    if (!m_link || !l || l->director.isEmpty() || !l->hasState(state)) {
        const QString e = tr("Layer \"%1\" has no state \"%2\"").arg(layerName, state);
        emit errorMessage(e);
        if (done)
            done(false, e);
        return;
    }
    ask(directorLocation(l->name) + QStringLiteral(" SHOW $") + state, [this, layerName, state, done](const EngineReply &r) {
        if (r.ok()) {
            m_current.insert(layerName, state);
            m_leaving.remove(layerName);
        }
        else
            emit errorMessage(tr("Layer \"%1\" to \"%2\": %3").arg(layerName, state, r.errorReason));
        emit played();
        if (done)
            done(r.ok(), r.errorReason);
    });
}

void Session::take(const QString &sceneName, Done done)
{
    const TlScene *s = sceneByName(sceneName);
    auto fail = [this, done](const QString &e) {
        emit errorMessage(e);
        if (done)
            done(false, e);
    };
    if (!m_link || !s)
        return fail(tr("No scene \"%1\"").arg(sceneName));
    if (s->kind != SceneKind::Valid)
        return fail(tr("\"%1\" cannot be taken here: %2").arg(sceneName, s->reason.isEmpty() ? tr("not read yet") : s->reason));
    const TlLayer *l = layer(s->layer);
    if (!l)
        return fail(tr("No layer \"%1\"").arg(s->layer));
    const QString layerName = s->layer, state = s->state;
    // TL§3.2: the object into `other`, then the layer to the object's state.
    ask(toggleLocation(*l) + QStringLiteral("*object SET ") + objectLocation(s->path),
        [this, layerName, state, sceneName, done](const EngineReply &r) {
            if (r.error) {
                const QString e = tr("\"%1\" not loaded: %2").arg(sceneName, r.errorReason);
                emit errorMessage(e);
                if (done)
                    done(false, e);
                return;
            }
            if (state == kOut) { // an object for the out state: no emptying first
                const TlLayer *l = layer(layerName);
                const QString from = currentState(layerName);
                QStringList c;
                if (from == state)
                    c << directorLocation(layerName) + QStringLiteral(" SHOW $O") << toggleLocation(*l) + QStringLiteral("*switch INVOKE");
                else
                    c << directorLocation(layerName) + QStringLiteral(" GOTO_TRIO $%1 $O").arg(from);
                batch(m_link, this, c, [this, layerName, from, done](const QString &e) {
                    if (e.isEmpty()) {
                        m_current.insert(layerName, kOut);
                        if (from != kOut)
                            m_leaving.insert(layerName, from);
                    }
                    emit played();
                    if (done)
                        done(e.isEmpty(), e);
                });
                return;
            }
            animate(layerName, state, done);
        });
}

} // namespace obc::tl
