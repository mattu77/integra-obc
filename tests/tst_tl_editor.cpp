// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The editor side of Transition Logic (specs/plugins/transition-logic.md TL§4, §6.3), against the
// in-process native backend with a private in-memory store and OBC-made scenes only:
//  - the pure helpers of the Transition Logic dock's model (prefix, transitions, classification);
//  - the stage's push-button channels (rows, keys with a direction, copy, move, delete);
//  - the dock's model building a master: layers, states with the default keys, renames, deletes,
//    an object scene in the master's folder and the scene list's classification;
//  - the generated pages of Toggle (`advanced`) and ControlObject (the Transition Logic fields);
//  - the dock following the scene tree and the Stage (§6.5b): a layer container renamed in the
//    tree and the rename undone, a stop removed on the Stage, a scrub onto a stop.
#include "docks/TransitionLogicDock.h"
#include "model/PluginEditorModel.h"
#include "model/SceneSession.h"
#include "model/SceneTree.h"
#include "model/StageData.h"
#include "model/StageSession.h"
#include "model/TransitionLogic.h"
#include "native/AssetStore.h"
#include "native/testing/NativeBackend.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QListWidget>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

#include <memory>

using namespace obc;

namespace {

QString sync(CommandBackend &b, const QString &cmd)
{
    QString out;
    bool done = false;
    b.send(cmd, [&](const EngineReply &r) {
        out = r.ok() ? r.payload : QStringLiteral("ERROR ") + r.errorReason;
        done = true;
    });
    QElapsedTimer t;
    t.start();
    while (!done && t.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return out;
}

// Runs an asynchronous step of the session and waits for its end.
bool run(const std::function<void(tl::Session::Done)> &step, QString *error = nullptr)
{
    bool finished = false, ok = false;
    step([&](bool good, const QString &e) {
        finished = true;
        ok = good;
        if (error)
            *error = e;
    });
    QElapsedTimer t;
    t.start();
    while (!finished && t.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return finished && ok;
}

void waitFor(const std::function<void(std::function<void()>)> &step)
{
    bool finished = false;
    step([&] { finished = true; });
    QElapsedTimer t;
    t.start();
    while (!finished && t.elapsed() < 10000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QVERIFY(finished);
}

tl::TlEvent ev(const char *name, const char *type, double t)
{
    tl::TlEvent e;
    e.name = QString::fromLatin1(name);
    e.type = QString::fromLatin1(type);
    e.time = t;
    return e;
}

QString directorOf(CommandBackend &b, const QString &scene, const QString &name)
{
    for (const anim::DirectorEntry &d : anim::parseAllDirectors(sync(b, scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"))))
        if (d.namePath == name)
            return d.handle;
    return {};
}

} // namespace

class TstTlEditor : public QObject
{
    Q_OBJECT

    native::NativeBackend m_b;
    std::shared_ptr<native::MemoryAssetStore> m_store = std::make_shared<native::MemoryAssetStore>();

    QString newScene(bool v4 = true)
    {
        const QString S = sync(m_b, QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        if (v4)
            sync(m_b, S + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        return S;
    }

private slots:
    void initTestCase()
    {
        m_store->addFolder(QStringLiteral("/tltest"));
        m_b.setAssetStore(m_store);
        m_b.start();
        QVERIFY(m_b.isConnected());
    }

    void helpers()
    {
        QCOMPARE(tl::togglePrefix({}, QStringLiteral("lay")), QStringLiteral("lay"));
        QCOMPARE(tl::togglePrefix({QStringLiteral("grp")}, QStringLiteral("lay2")), QStringLiteral("grp,lay2"));
        // TL§1.2 [V p39]: the last 19 characters.
        QCOMPARE(tl::togglePrefix({QStringLiteral("a"), QStringLiteral("bbbbbbbbbb"), QStringLiteral("cccccccccc")}, QStringLiteral("lay")),
                 QStringLiteral("bbbb,cccccccccc,lay"));
        const QList<tl::TlEvent> e{ev("O", "STOP", 0), ev("A", "STOP", 1), ev("O", "STOP", 2), ev("B", "STOP", 3), ev("A", "STOP", 4)};
        const auto t = tl::transitions(e);
        QCOMPARE(t.size(), 4);
        QVERIFY(tl::canAnimate(e, QStringLiteral("O"), QStringLiteral("A")));
        QVERIFY(tl::canAnimate(e, QStringLiteral("A"), QStringLiteral("B"))); // reverse of B→A
        QVERIFY(!tl::canAnimate(e, QStringLiteral("O"), QStringLiteral("O")));
        // A tag separates its neighbours (TL§1.4 [V p11]).
        const QList<tl::TlEvent> tagged{ev("X", "STOP", 1), ev("T", "TAG", 1.5), ev("Y", "STOP", 2)};
        QVERIFY(!tl::canAnimate(tagged, QStringLiteral("X"), QStringLiteral("Y")));
        QVERIFY(tl::transitions(tagged).isEmpty());
        QCOMPARE(tl::stateAt(e, 3), QStringLiteral("B"));
        QCOMPARE(tl::stateAt(e, 2.5), QStringLiteral("O"));
        const auto k = tl::segmentKeys(1, 2);
        QCOMPARE(k.size(), 4);
        QCOMPARE(k[0].button, QStringLiteral("out"));
        QCOMPARE(k[0].time, 1.02);
        QCOMPARE(k[0].direction, QStringLiteral("NORMAL"));
        QCOMPARE(k[1].time, 1.98);
        QCOMPARE(k[1].direction, QStringLiteral("REVERSE"));
        QCOMPARE(k[2].button, QStringLiteral("switch_in"));
        QCOMPARE(k[2].direction, QStringLiteral("NORMAL"));
        QCOMPARE(tl::objectLocation(QStringLiteral("f/obj")), QStringLiteral("SCENE*/f/obj"));
        QCOMPARE(tl::validName(QStringLiteral("LOWER THIRD")), QStringLiteral("LOWER_THIRD"));
        QVERIFY(tl::validName(QStringLiteral("a$b")).isEmpty());

        // The colours of the scene list (TL§4).
        tl::TlLayer l;
        l.name = QStringLiteral("Banner");
        l.events = {ev("O", "STOP", 0), ev("LOWER", "STOP", 1)};
        tl::TlScene s;
        s.read = true;
        tl::classify(s, QStringLiteral("default"), {l});
        QCOMPARE(s.kind, tl::SceneKind::Unrelated);
        s.hasControlObject = true;
        tl::classify(s, QStringLiteral("default"), {l});
        QCOMPARE(s.kind, tl::SceneKind::Unrelated);
        s.transitionLogic = true;
        s.layer = QStringLiteral("Banner,Ticker");
        tl::classify(s, QStringLiteral("default"), {l});
        QCOMPARE(s.kind, tl::SceneKind::Legacy);
        s.layer = QStringLiteral("Banner");
        s.state = QStringLiteral("LOWER");
        tl::classify(s, QStringLiteral("default"), {l}); // empty background = "default"
        QCOMPARE(s.kind, tl::SceneKind::Valid);
        tl::classify(s, QStringLiteral("other"), {l});
        QCOMPARE(s.kind, tl::SceneKind::Unsuitable);
        s.state = QStringLiteral("FULL");
        tl::classify(s, QStringLiteral("default"), {l});
        QCOMPARE(s.kind, tl::SceneKind::Unsuitable);
        QVERIFY(s.reason.contains(QLatin1String("FULL")));
    }

    void stageParsesButtonChannels()
    {
        const QList<anim::StageRow> rows = anim::parseStageAll(QStringLiteral(
            "{ 0 CDirectorTree #10 \"lay\" 1 0 0 0 0 } { 0/0 CONTAINER #11 \"lay\" 1 0 1 0 {} } "
            "{ 0/0/0 FUNC_PLUGIN #12 \"Toggle\" 1 0 2 0 {} } { 0/0/0/0 CVChannelPushButton #13 \"out\" -1 0 3 0 {} } "));
        QCOMPARE(rows.size(), 4);
        QCOMPARE(rows[3].kind, anim::RowKind::Channel);
        anim::StageModel m;
        m.setRows(rows);
        const anim::Channel *c = m.channel(QStringLiteral("#13"));
        QVERIFY(c);
        QVERIFY(c->isButton());
        QCOMPARE(c->director, QStringLiteral("#10"));
        QCOMPARE(c->actorHandle, QStringLiteral("#11"));
        QCOMPARE(c->subName, QStringLiteral("Toggle"));
        const auto k = anim::parseKeyData(QStringLiteral("KEYFRAME CVKeyframePushButton {} 0.980000 REVERSE"));
        QVERIFY(k);
        QCOMPARE(k->cls, QStringLiteral("CVKeyframePushButton"));
        QCOMPARE(k->time, 0.98);
        QCOMPARE(k->eventDirection, QStringLiteral("REVERSE"));
        QVERIFY(k->values.isEmpty());
    }

    // The dock's model builds a master, edits it, and the Stage shows Toggle's keys.
    void buildMaster()
    {
        const QString S = newScene();
        tl::Session tls(&m_b);
        tls.setScene(S);
        waitFor([&](auto done) { tls.refresh(done); });
        QVERIFY(tls.layers().isEmpty());
        QVERIFY(tls.masterPath().isEmpty()); // unsaved

        QString error;
        QVERIFY2(run([&](auto d) { tls.addLayer(QStringLiteral("Banner"), d); }, &error), qPrintable(error));
        QCOMPARE(tls.layers().size(), 1);
        const tl::TlLayer *l = tls.layer(QStringLiteral("Banner"));
        QVERIFY(l);
        QVERIFY(!l->director.isEmpty());
        QVERIFY(l->sideA && l->sideB);
        QCOMPARE(l->prefix, QStringLiteral("Banner"));
        QCOMPARE(l->stateNames(), QStringList{QStringLiteral("O")});
        QVERIFY(!directorOf(m_b, S, QStringLiteral("Banner,AX")).isEmpty());
        QCOMPARE(tls.currentState(QStringLiteral("Banner")), QStringLiteral("O"));
        // Same name twice, a comma: refused.
        QVERIFY(!run([&](auto d) { tls.addLayer(QStringLiteral("Banner"), d); }));
        QVERIFY(!run([&](auto d) { tls.addLayer(QStringLiteral("a,b"), d); }));

        QVERIFY2(run([&](auto d) { tls.addState(QStringLiteral("Banner"), QStringLiteral("LOWER"), d); }, &error), qPrintable(error));
        QVERIFY2(run([&](auto d) { tls.addState(QStringLiteral("Banner"), QStringLiteral("O"), d); }, &error), qPrintable(error));
        l = tls.layer(QStringLiteral("Banner"));
        QCOMPARE(l->events.size(), 3);
        QCOMPARE(l->events[1].name, QStringLiteral("LOWER"));
        QCOMPARE(l->events[1].time, 1.0);
        QCOMPARE(l->events[2].time, 2.0);
        QCOMPARE(tl::transitions(l->events).size(), 2);

        // The default keys of both segments on Toggle's `out` and `switch_in` channels (TL§1.5).
        anim::StageSession st(&m_b);
        st.setScene(S);
        QSignalSpy read(&st, &anim::StageSession::refreshed);
        st.refresh();
        QVERIFY(read.wait(5000));
        QStringList outKeys, inKeys, buttons;
        QString outChannel;
        for (const QString &h : st.model().channelHandles()) {
            const anim::Channel *c = st.model().channel(h);
            if (!c->isButton())
                continue;
            QCOMPARE(c->director, l->director);
            buttons << c->name;
            QStringList &into = c->name == QLatin1String("out") ? outKeys : inKeys;
            if (c->name == QLatin1String("out"))
                outChannel = h;
            if (c->name == QLatin1String("switch"))
                QVERIFY(c->keys.isEmpty());
            for (const anim::Key &k : c->keys)
                into << QStringLiteral("%1 %2").arg(k.data.time).arg(k.data.eventDirection);
        }
        buttons.sort();
        QCOMPARE(buttons, (QStringList{QStringLiteral("out"), QStringLiteral("switch"), QStringLiteral("switch_in")}));
        QCOMPARE(outKeys, (QStringList{QStringLiteral("0.02 NORMAL"), QStringLiteral("0.98 REVERSE"), QStringLiteral("1.02 NORMAL"),
                                       QStringLiteral("1.98 REVERSE")}));
        QCOMPARE(inKeys, (QStringList{QStringLiteral("0.02 REVERSE"), QStringLiteral("0.98 NORMAL"), QStringLiteral("1.02 REVERSE"),
                                      QStringLiteral("1.98 NORMAL")}));

        // Stage edits of a button key: move, direction, copy by drag, delete.
        const anim::Channel *out = st.model().channel(outChannel);
        const QString k0 = out->keys[0].handle;
        QVERIFY(!k0.isEmpty());
        st.moveKeys({k0}, 0.1);
        QTRY_VERIFY(std::abs(sync(m_b, k0 + QStringLiteral("*TIME GET")).toDouble() - 0.12) < 1e-4);
        QCOMPARE(sync(m_b, k0 + QStringLiteral("*DIRECTION SET BOTH")), QString());
        QCOMPARE(sync(m_b, k0 + QStringLiteral("*DIRECTION GET")), QStringLiteral("BOTH"));
        st.refresh();
        QVERIFY(read.wait(5000));
        st.copyKeysBy({k0}, 0.2);
        QTRY_VERIFY(st.model().channel(outChannel) && st.model().channel(outChannel)->keys.size() == 5);
        bool copied = false;
        for (const anim::Key &k : st.model().channel(outChannel)->keys)
            copied = copied || (std::abs(k.data.time - 0.32) < 1e-4 && k.data.eventDirection == QLatin1String("BOTH"));
        QVERIFY(copied);
        st.deleteKeys({k0});
        QTRY_VERIFY(st.model().channel(outChannel) && st.model().channel(outChannel)->keys.size() == 4);

        // States: rename, delete (a tag, renamed), the out state kept.
        QVERIFY(run([&](auto d) { tls.renameState(QStringLiteral("Banner"), QStringLiteral("LOWER"), QStringLiteral("SMALL"), d); }));
        QCOMPARE(tls.layer(QStringLiteral("Banner"))->stateNames(), (QStringList{QStringLiteral("O"), QStringLiteral("SMALL")}));
        QVERIFY(!run([&](auto d) { tls.deleteState(QStringLiteral("Banner"), QStringLiteral("O"), d); }));
        QVERIFY(!run([&](auto d) { tls.renameState(QStringLiteral("Banner"), QStringLiteral("O"), QStringLiteral("X"), d); }));
        QVERIFY(run([&](auto d) { tls.addState(QStringLiteral("Banner"), QStringLiteral("FULL"), d); }));
        QVERIFY(run([&](auto d) { tls.deleteState(QStringLiteral("Banner"), QStringLiteral("FULL"), d); }));
        l = tls.layer(QStringLiteral("Banner"));
        QCOMPARE(l->events.size(), 4);
        QCOMPARE(l->events[3].type, QStringLiteral("TAG"));
        QCOMPARE(l->events[3].name, QStringLiteral("deleted_FULL"));
        QCOMPARE(l->stateNames(), (QStringList{QStringLiteral("O"), QStringLiteral("SMALL")}));

        // Rename the layer: container, director, sides and Toggle's directors follow; Toggle
        // still finds its sides (a switch swaps current and other).
        QVERIFY2(run([&](auto d) { tls.renameLayer(QStringLiteral("Banner"), QStringLiteral("Lower"), d); }, &error), qPrintable(error));
        l = tls.layer(QStringLiteral("Lower"));
        QVERIFY(l);
        QVERIFY(!tls.layer(QStringLiteral("Banner")));
        QCOMPARE(l->prefix, QStringLiteral("Lower"));
        QVERIFY(l->sideA && l->sideB && !l->director.isEmpty());
        for (const char *d : {"Lower,AX", "Lower,AO", "Lower,BX", "Lower,BO"})
            QVERIFY2(!directorOf(m_b, S, QString::fromLatin1(d)).isEmpty(), d);
        QVERIFY(directorOf(m_b, S, QStringLiteral("Banner,AX")).isEmpty());
        QVERIFY(sync(m_b, QStringLiteral("#%1 GET 0").arg(l->sideB)).contains(QLatin1String(" other")));
        QCOMPARE(sync(m_b, QStringLiteral("#%1*FUNCTION*Toggle*switch INVOKE").arg(l->container)), QString());
        QVERIFY2(sync(m_b, QStringLiteral("#%1 GET 0").arg(l->sideB)).contains(QLatin1String(" current")),
                 qPrintable(sync(m_b, QStringLiteral("#%1 GET 0").arg(l->sideB))));

        // Jump: the director on the state's stop (SHOW $<state>), no key fired.
        QVERIFY(run([&](auto d) { tls.jump(QStringLiteral("Lower"), QStringLiteral("SMALL"), d); }));
        QCOMPARE(sync(m_b, l->director + QStringLiteral("*TIME GET")).toDouble(), 1.0);
        QCOMPARE(tls.currentState(QStringLiteral("Lower")), QStringLiteral("SMALL"));
        // SMALL and O are neighbours: GOTO_TRIO back to the out state.
        QVERIFY(run([&](auto d) { tls.animate(QStringLiteral("Lower"), QStringLiteral("O"), d); }));
        QCOMPARE(tls.currentState(QStringLiteral("Lower")), QStringLiteral("O"));

        QVERIFY(run([&](auto d) { tls.deleteLayer(QStringLiteral("Lower"), d); }));
        QVERIFY(tls.layers().isEmpty());
        QVERIFY(directorOf(m_b, S, QStringLiteral("Lower")).isEmpty());
        QVERIFY(directorOf(m_b, S, QStringLiteral("Lower,AX")).isEmpty());
    }

    // An object scene made by the dock, the scene list's classes, a check.
    void objectScenes()
    {
        const QString draft = newScene();
        const QString uuid = sync(m_b, QStringLiteral("SCENE SAVE_AS \"%1\" \"/tltest/master\"").arg(draft));
        QVERIFY2(uuid.startsWith(u'<'), qPrintable(uuid));
        sync(m_b, QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(draft));
        const QString S = sync(m_b, QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid)).section(u'*', -1);
        QVERIFY2(S.startsWith(u'#'), qPrintable(S));
        // Scenes of the folder that are not objects of this master.
        auto plain = [&](const QString &name, const QString &layer) {
            const QString P = newScene();
            if (!layer.isEmpty()) {
                const QString c = sync(m_b, P + QStringLiteral("*TREE CREATE TOP"));
                sync(m_b, c + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject"));
                sync(m_b, c + QStringLiteral("*FUNCTION*ControlObject*trio_loadable SET 1"));
                sync(m_b, c + QStringLiteral("*FUNCTION*ControlObject*layer SET ") + layer);
                sync(m_b, c + QStringLiteral("*FUNCTION*ControlObject*state SET LOWER"));
                sync(m_b, c + QStringLiteral("*FUNCTION*ControlObject*background SET master"));
            }
            QVERIFY(sync(m_b, QStringLiteral("SCENE SAVE_AS \"%1\" \"/tltest/%2\"").arg(P, name)).startsWith(u'<'));
            sync(m_b, QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(P));
        };
        plain(QStringLiteral("plain"), {});
        plain(QStringLiteral("wrong"), QStringLiteral("Ticker"));
        plain(QStringLiteral("combo"), QStringLiteral("Banner,Ticker"));
        tl::Session tls(&m_b);
        QString listedFolder;
        // The folder's scenes, as the hub lists them (name and id).
        tls.setSceneLister([&](const QString &folder, QObject *, std::function<void(const QList<tl::Session::SceneRef> &, const QString &)> done) {
            listedFolder = folder;
            QList<tl::Session::SceneRef> out;
            for (const codec::AssetId &id : m_store->ids())
                if (const auto *f = m_store->file(id); f && f->item.type == 48 && f->folderPath.endsWith(QLatin1String("tltest")))
                    out << tl::Session::SceneRef{QString::fromUtf8(f->item.name), id.toEngineString(true)};
            done(out, {});
        });
        tls.setScene(S);
        waitFor([&](auto done) { tls.refresh(done); });
        QCOMPARE(tls.masterPath(), QStringLiteral("tltest/master"));
        QCOMPARE(tls.masterName(), QStringLiteral("master"));
        QCOMPARE(tls.folder(), QStringLiteral("tltest"));
        QVERIFY(run([&](auto d) { tls.addLayer(QStringLiteral("Banner"), d); }));
        QVERIFY(run([&](auto d) { tls.addState(QStringLiteral("Banner"), QStringLiteral("LOWER"), d); }));
        QString error;
        // Without a background scene saved first, or with the master's name: refused.
        QVERIFY(!run([&](auto d) { tls.createObjectScene(QStringLiteral("Banner"), QStringLiteral("LOWER"), QStringLiteral("master"), d); }));
        QVERIFY2(run([&](auto d) { tls.createObjectScene(QStringLiteral("Banner"), QStringLiteral("LOWER"), QStringLiteral("obj1"), d); }, &error),
                 qPrintable(error));
        QCOMPARE(listedFolder, QStringLiteral("tltest"));
        QCOMPARE(tls.scenes().size(), 4); // the master itself is not listed
        auto kind = [&](const char *n) { return tls.sceneByName(QString::fromLatin1(n)) ? tls.sceneByName(QString::fromLatin1(n))->kind : tl::SceneKind::Unknown; };
        QCOMPARE(kind("obj1"), tl::SceneKind::Valid);
        QCOMPARE(kind("plain"), tl::SceneKind::Unrelated);
        QCOMPARE(kind("wrong"), tl::SceneKind::Unsuitable);
        QCOMPARE(kind("combo"), tl::SceneKind::Legacy);
        const tl::TlScene *o = tls.sceneByName(QStringLiteral("obj1"));
        QCOMPARE(o->layer, QStringLiteral("Banner"));
        QCOMPARE(o->state, QStringLiteral("LOWER"));
        QCOMPARE(o->background, QStringLiteral("master"));
        // The object scene: a root container `object` with the ControlObject, saved, not left open.
        const QString loaded = sync(m_b, QStringLiteral("SCENE LOAD \"%1\" -1").arg(o->uuid)).section(u'*', -1);
        QVERIFY2(loaded.startsWith(u'#'), qPrintable(loaded));
        QVERIFY(sync(m_b, loaded + QStringLiteral("*TREE GET_EX 1 1 0 1")).contains(QLatin1String("object")));
        QCOMPARE(sync(m_b, loaded + QStringLiteral("*RENDERENGINE_VERSION GET")), QStringLiteral("V4"));
        sync(m_b, QStringLiteral("SCENE CLOSE \"%1\" DEFAULT").arg(loaded));
        // A state renamed in the master: the object no longer fits; a check reads it again.
        QVERIFY(run([&](auto d) { tls.renameState(QStringLiteral("Banner"), QStringLiteral("LOWER"), QStringLiteral("SMALL"), d); }));
        QCOMPARE(kind("obj1"), tl::SceneKind::Unsuitable);
        bool checked = false;
        tls.checkScene(QStringLiteral("obj1"), [&](const tl::TlScene &s) {
            checked = true;
            QCOMPARE(s.kind, tl::SceneKind::Unsuitable);
            QVERIFY(s.reason.contains(QLatin1String("LOWER")));
        });
        QTRY_VERIFY(checked);
        // Taking an unsuitable scene is refused before anything is sent.
        QVERIFY(!run([&](auto d) { tls.take(QStringLiteral("obj1"), d); }));
    }

    // The generated pages: Toggle's `advanced`, ControlObject's Transition Logic fields.
    void pluginPages()
    {
        const QString S = newScene();
        const QString c = sync(m_b, S + QStringLiteral("*TREE CREATE TOP"));
        sync(m_b, c + QStringLiteral("*NAME SET lay"));
        QCOMPARE(sync(m_b, c + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*Toggle")), QString());
        props::PluginEditorModel pm(&m_b);
        pm.setInstance(c, c + QStringLiteral("*FUNCTION*Toggle"), QStringLiteral("BUILT_IN*FUNCTION*Toggle"));
        QSignalSpy refreshed(&pm, &props::PluginEditorModel::refreshed);
        pm.open();
        QTRY_VERIFY(pm.ready());
        auto shown = [&](const char *name) {
            const int i = pm.indexOf(QString::fromLatin1(name));
            return i >= 0 && i < pm.states().size() && pm.states()[i].show;
        };
        QVERIFY(shown("object"));
        QVERIFY(shown("switch"));
        QVERIFY(shown("default_keyframes"));
        QVERIFY(!shown("preload"));
        QVERIFY(!shown("delete_cached"));
        refreshed.clear();
        QVERIFY(pm.commit(QStringLiteral("advanced"), true));
        QTRY_VERIFY(shown("preload"));
        QVERIFY(shown("delete_cached"));
        QVERIFY(shown("switch"));
        // Buttons press with INVOKE (TL§2): default keys need a layer director, none here.
        QVERIFY(pm.invoke(QStringLiteral("switch")));

        const QString o = sync(m_b, S + QStringLiteral("*TREE CREATE BOTTOM ") + c);
        QCOMPARE(sync(m_b, o + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject")), QString());
        props::PluginEditorModel co(&m_b);
        co.setInstance(o, o + QStringLiteral("*FUNCTION*ControlObject"), QStringLiteral("BUILT_IN*FUNCTION*ControlObject"));
        co.open();
        QTRY_VERIFY(co.ready());
        auto coShown = [&](const char *name) {
            const int i = co.indexOf(QString::fromLatin1(name));
            return i >= 0 && i < co.states().size() && co.states()[i].show;
        };
        QVERIFY(coShown("trio_loadable"));
        QVERIFY(!coShown("layer"));
        QVERIFY(!coShown("state"));
        QVERIFY(coShown("viz_layer"));
        QVERIFY(co.commit(QStringLiteral("trio_loadable"), true));
        QTRY_VERIFY(coShown("layer"));
        QVERIFY(coShown("state"));
        QVERIFY(coShown("background"));
        QVERIFY(coShown("cancel_continues"));
        QVERIFY(!coShown("viz_layer"));
        QVERIFY(!coShown("use_all_directors"));
    }

    // The dock: lists follow the model; adding through the model selects; the graph's nodes.
    void dock()
    {
        const QString S = newScene();
        TransitionLogicDock dock(&m_b);
        dock.resize(700, 400);
        dock.show();
        dock.setActive(true);
        dock.setScene(S);
        QTRY_VERIFY(!dock.session()->isRefreshing());
        QCOMPARE(dock.layerList()->count(), 0);
        QVERIFY(run([&](auto d) { dock.session()->addLayer(QStringLiteral("Ticker"), d); }));
        QVERIFY(run([&](auto d) { dock.session()->addLayer(QStringLiteral("Bug"), d); }));
        QTRY_COMPARE(dock.layerList()->count(), 2);
        dock.selectLayer(QStringLiteral("Ticker"));
        QCOMPARE(dock.currentLayer(), QStringLiteral("Ticker"));
        QVERIFY(run([&](auto d) { dock.session()->addState(QStringLiteral("Ticker"), QStringLiteral("IN"), d); }));
        QTRY_COMPARE(dock.stateList()->count(), 2);
        QCOMPARE(dock.currentLayer(), QStringLiteral("Ticker")); // kept over the read
        QVERIFY(!dock.graph()->nodeCentre(QStringLiteral("IN")).isNull());
        QVERIFY(dock.graph()->nodeCentre(QStringLiteral("XX")).isNull());
        // A click on a node animates (GOTO_TRIO O → IN); the bold state follows.
        QSignalSpy played(&dock, &TransitionLogicDock::played);
        QTest::mouseClick(dock.graph(), Qt::LeftButton, {}, dock.graph()->nodeCentre(QStringLiteral("IN")).toPoint());
        QVERIFY(played.wait(3000));
        QCOMPARE(dock.session()->currentState(QStringLiteral("Ticker")), QStringLiteral("IN"));
        // Rename in the list: the layer (container, director) follows.
        QListWidgetItem *it = dock.layerList()->currentItem();
        QVERIFY(it);
        QSignalSpy edited(&dock, &TransitionLogicDock::sceneEdited);
        it->setText(QStringLiteral("Crawl"));
        QVERIFY(edited.wait(3000));
        QTRY_VERIFY(dock.session()->layer(QStringLiteral("Crawl")));
        QTRY_COMPARE(dock.currentLayer(), QStringLiteral("Crawl"));
        QCOMPARE(dock.session()->currentState(QStringLiteral("Crawl")), QStringLiteral("IN"));
        // Unsaved background scene: no object scenes yet.
        QVERIFY(dock.session()->masterPath().isEmpty());
        QCOMPARE(dock.sceneList()->count(), 0);
    }

    // §6.5b: the dock follows the tree and the Stage without a reopen; a hidden dock does not read.
    void dockFollowsEditor()
    {
        const QString S = newScene();
        SceneTreeModel model;
        SceneSession tree(&m_b, &model);
        tree.setScene(S, false);
        anim::StageSession st(&m_b);
        st.setScene(S);
        TransitionLogicDock dock(&m_b);
        dock.session()->setReadDelay(50);
        dock.follow(&tree, &st);
        dock.resize(700, 400);
        dock.show();
        dock.setActive(true);
        dock.setScene(S);
        QTRY_VERIFY(!dock.session()->isRefreshing());
        QVERIFY(run([&](auto d) { dock.session()->addLayer(QStringLiteral("Bug"), d); }));
        QVERIFY(run([&](auto d) { dock.session()->addLayer(QStringLiteral("Ticker"), d); }));
        QVERIFY(run([&](auto d) { dock.session()->addState(QStringLiteral("Ticker"), QStringLiteral("IN"), d); }));
        QVERIFY(run([&](auto d) { dock.session()->addState(QStringLiteral("Ticker"), QStringLiteral("FULL"), d); }));
        dock.selectLayer(QStringLiteral("Ticker"));
        QTRY_COMPARE(dock.stateList()->count(), 3);
        const int container = dock.session()->layer(QStringLiteral("Ticker"))->container;
        const QString dir = dock.session()->layer(QStringLiteral("Ticker"))->director;
        QSignalSpy staged(&st, &anim::StageSession::refreshed);
        st.refresh();
        QVERIFY(staged.wait(5000));
        QSignalSpy treeRead(&tree, &SceneSession::treeRefreshed);
        tree.refresh();
        QVERIFY(treeRead.wait(5000));

        // The layer's container renamed in the scene tree: the list shows the new name and keeps it
        // selected (the same container); undo brings the old name back.
        tree.rename({container}, QStringLiteral("Crawl"));
        QTRY_VERIFY(dock.session()->layer(QStringLiteral("Crawl")));
        QTRY_COMPARE(dock.currentLayer(), QStringLiteral("Crawl"));
        QCOMPARE(dock.layerList()->count(), 2);
        tree.undo();
        QTRY_VERIFY(dock.session()->layer(QStringLiteral("Ticker")));
        QTRY_COMPARE(dock.currentLayer(), QStringLiteral("Ticker"));
        QTRY_COMPARE(dock.stateList()->count(), 3);

        // A stop deleted on the Stage: the state goes from the list.
        QTRY_VERIFY(st.model().director(dir) && st.model().director(dir)->events.size() == 3);
        QString full;
        for (const anim::Event &e : st.model().director(dir)->events)
            if (e.name == QLatin1String("FULL"))
                full = e.handle;
        QVERIFY(!full.isEmpty());
        st.deleteEvents({full});
        QTRY_COMPARE(dock.stateList()->count(), 2);
        QVERIFY(!dock.session()->layer(QStringLiteral("Ticker"))->hasState(QStringLiteral("FULL")));

        // A scrub on the Stage onto IN's stop: IN is the current state (bold, the graph's).
        QCOMPARE(dock.session()->currentState(QStringLiteral("Ticker")), QStringLiteral("O"));
        st.setDirectorTime(dir, 1.0);
        QCOMPARE(dock.session()->currentState(QStringLiteral("Ticker")), QStringLiteral("IN"));
        QListWidgetItem *in = nullptr;
        for (int i = 0; i < dock.stateList()->count(); ++i)
            if (dock.stateList()->item(i)->data(Qt::UserRole).toString() == QLatin1String("IN"))
                in = dock.stateList()->item(i);
        QVERIFY(in && in->font().bold());

        // Hidden: no reads (the tree's reads are not followed).
        dock.setActive(false);
        tree.rename({container}, QStringLiteral("Hidden"));
        QTest::qWait(400);
        QVERIFY(dock.session()->layer(QStringLiteral("Ticker")));
        dock.setActive(true); // shown again: read once
        QTRY_VERIFY(dock.session()->layer(QStringLiteral("Hidden")));
    }

    void cleanupTestCase() { m_b.shutdown(); }
};

QTEST_MAIN(TstTlEditor)
#include "tst_tl_editor.moc"
