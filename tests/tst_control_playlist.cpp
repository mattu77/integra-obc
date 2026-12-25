// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// OBC Control's Playlists (specs/control/README.md CT§13.7 tst_control_playlist): the model
// (numbers, add / duplicate / remove / move, the cursor, the JSON round trip with unknown keys,
// a project without playlists unchanged), the runner against fake renderers (Take with Advance
// after Take and the Preview read of the next page, Continue / Update / Take Out on the cursor
// page, Take Out All with one out per TL layer, Initialize per master, next / previous, the
// refusals) and the REST endpoints (CT§13.5); groups, sorting, the clipboard form, the carousel
// (CT§13.1a–d) and Filter Continues (CT§12.2).
#include "ActionCommands.h"
#include "ControlExecutor.h"
#include "FakeEngine.h"
#include "Playlist.h"
#include "RestServer.h"
#include "TemplateFields.h"
#include "TileFields.h"
#include "TlTemplate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>

using namespace obc::control;

namespace {
const QString kTree = QStringLiteral("RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1");
const QString kMasterTree = QStringLiteral(
    " {1 100 bug 1 0 {1 0 #100*FUNCTION*Toggle}} {1/1 101 holder 1} {1/1/1 102 current 1} {1/1/2 103 other 1}"
    " {2 200 lower 1 0 {1 0 #200*FUNCTION*Toggle}} {2/1 201 holder 1} {2/1/1 202 current 1} {2/1/2 203 other 1}");
const QString kCopyTree = QStringLiteral(" {1 300 object 1} {1/1 301 txt 1}");

quint16 freePort()
{
    QTcpServer s;
    s.listen(QHostAddress::LocalHost, 0);
    return s.serverPort();
}

Action tlTemplate(const QString &scene, const QString &layer, const QString &state, const QString &value)
{
    Action a = Action::create(ActionType::Template, scene);
    a.setStr("scene", QStringLiteral("show/") + scene);
    TemplateField f;
    f.id = QStringLiteral("name");
    f.type = QStringLiteral("text");
    f.description = QStringLiteral("Name");
    f.target = {QStringLiteral("object"), QStringLiteral("txt")};
    f.property = QStringLiteral("GEOM*UTF8_TEXT");
    setTemplateFields(a, {f});
    setTemplateValue(a, QStringLiteral("name"), value);
    tl::Info i;
    i.on = true;
    i.layer = layer;
    i.state = state;
    i.master = QStringLiteral("show/master");
    i.layers = {QStringLiteral("bug"), QStringLiteral("lower")};
    if (layer == QLatin1String("lower"))
        i.events = {{QStringLiteral("O"), QStringLiteral("STOP"), 0}, {QStringLiteral("A"), QStringLiteral("STOP"), 1}, {QStringLiteral("B"), QStringLiteral("STOP"), 2}};
    else
        i.events = {{QStringLiteral("O"), QStringLiteral("STOP"), 0}, {QStringLiteral("A"), QStringLiteral("STOP"), 1}};
    tl::setInfo(a, i);
    return a;
}

struct Host : RestHost
{
    Project project;
    PlaylistRunner *runner = nullptr;
    const Project &restProject() const override { return project; }
    bool restOnAir() const override { return true; }
    bool restSetFields(const QString &, const QHash<QString, QString> &, QString *) override { return false; }
    PlaylistRunner *restPlaylists() override { return runner; }
    bool restSetPageFields(const QString &pageId, const QHash<QString, QString> &values, QString *) override
    {
        for (Playlist &pl : project.playlists)
            if (Page *p = pl.page(pageId)) {
                Action a = p->action();
                for (auto it = values.begin(); it != values.end(); ++it)
                    setFieldValue(a, it.key(), it.value());
                p->data = a.data;
                return true;
            }
        return false;
    }
    void restCursorSet(const QString &plId, const QString &pageId) override
    {
        for (Playlist &pl : project.playlists)
            if (pl.id == plId)
                pl.cursor = pageId;
    }
};

struct Reply
{
    int status = 0;
    QByteArray body;
    QJsonObject object() const { return QJsonDocument::fromJson(body).object(); }
    QJsonArray array() const { return QJsonDocument::fromJson(body).array(); }
};
} // namespace

class TstControlPlaylist : public QObject
{
    Q_OBJECT

    FakeEngine *m_pgm = nullptr;
    FakeEngine *m_pvw = nullptr;
    EnginePool *m_pool = nullptr;
    ControlExecutor *m_exec = nullptr;
    PlaylistRunner *m_runner = nullptr;
    Host m_host;
    QNetworkAccessManager m_net;

    struct Result {
        bool done = false, ok = false;
        QString error;
        PlaylistRunner::Result run;
    };
    Result op(PlaylistRunner::Op o, const QString &page = {})
    {
        auto r = std::make_shared<Result>();
        r->run = m_runner->run(QStringLiteral("Show"), o, page, [r](bool ok, const QString &e) {
            r->done = true;
            r->ok = ok;
            r->error = e;
        });
        if (!r->run.started)
            return *r;
        (void)QTest::qWaitFor([r] { return r->done; }, 5000);
        return *r;
    }
    static QStringList sent(FakeEngine *e)
    {
        QStringList out;
        for (const QString &l : e->receivedNormalized())
            out << l.mid(2);
        return out;
    }
    Playlist &pl() { return m_host.project.playlists[0]; }

    Reply call(RestServer &rest, const QByteArray &method, const QString &path, const QByteArray &body = {})
    {
        QUrl url(QStringLiteral("http://127.0.0.1:%1%2").arg(rest.port()).arg(path));
        QNetworkRequest req(url);
        req.setTransferTimeout(10000);
        if (!body.isEmpty())
            req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
        QNetworkReply *r = m_net.sendCustomRequest(req, method, body);
        if (!QTest::qWaitFor([r] { return r->isFinished(); }, 15000))
            return {};
        Reply out;
        out.status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        out.body = r->readAll();
        r->deleteLater();
        return out;
    }

    void makeShow()
    {
        Playlist p = playlist::create(QStringLiteral("Show"));
        playlist::add(p, playlist::fromTemplate(tlTemplate(QStringLiteral("name_a"), QStringLiteral("lower"), QStringLiteral("A"), QStringLiteral("Anna")),
                                                QStringLiteral("1001")));
        playlist::add(p, playlist::fromTemplate(tlTemplate(QStringLiteral("name_b"), QStringLiteral("lower"), QStringLiteral("B"), QStringLiteral("Bob")),
                                                QStringLiteral("1002")));
        playlist::add(p, playlist::fromTemplate(tlTemplate(QStringLiteral("logo"), QStringLiteral("bug"), QStringLiteral("A"), QStringLiteral("Logo")),
                                                QStringLiteral("1003")));
        m_host.project = Project::createDefault();
        m_host.project.playlists = {p};
    }

private slots:
    void init()
    {
        m_pgm = new FakeEngine(this);
        m_pvw = new FakeEngine(this);
        for (FakeEngine *e : {m_pgm, m_pvw}) {
            QVERIFY(e->listen());
            e->setAnswerUnknownWithEmpty(true);
            e->setReply(kTree, kMasterTree);
            e->setReply(QStringLiteral("#203*SUBSCENE*TREE GET"), kCopyTree);
            e->setReply(QStringLiteral("#202*SUBSCENE*TREE GET"), kCopyTree);
            e->setReply(QStringLiteral("#103*SUBSCENE*TREE GET"), kCopyTree);
            e->setReply(QStringLiteral("#102*SUBSCENE*TREE GET"), kCopyTree);
        }
        m_pool = new EnginePool(this);
        m_pool->setTimings(200, 3000);
        m_exec = new ControlExecutor(m_pool, this);
        EngineSetup s;
        s.engines << EngineDef{QStringLiteral("p"), QStringLiteral("PGM"), QStringLiteral("127.0.0.1"), m_pgm->port(), true}
                  << EngineDef{QStringLiteral("v"), QStringLiteral("PVW"), QStringLiteral("127.0.0.1"), m_pvw->port(), true};
        s.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {QStringLiteral("p")}}
                   << ChannelDef{QStringLiteral("Preview"), ChannelRole::Preview, {QStringLiteral("v")}};
        m_pool->apply(s);
        QVERIFY(QTest::qWaitFor([this] {
            for (EngineConnection *c : m_pool->connections())
                if (c->state() != EngineConnection::State::Connected)
                    return false;
            return true;
        }, 5000));
        makeShow();
        m_runner = new PlaylistRunner(m_exec, m_pool, [this] { return &m_host.project; }, this);
        m_host.runner = m_runner;
    }

    void cleanup()
    {
        delete m_runner;
        delete m_exec;
        delete m_pool;
        delete m_pgm;
        delete m_pvw;
    }

    void model()
    {
        Playlist p = playlist::create(QStringLiteral("News"));
        QVERIFY(!p.id.isEmpty());
        QCOMPARE(playlist::nextNumber(p), QStringLiteral("1000"));
        const QString a = playlist::add(p, playlist::empty(playlist::nextNumber(p)));
        QCOMPARE(p.cursor, a);
        const QString b = playlist::add(p, playlist::empty(playlist::nextNumber(p)));
        QCOMPARE(p.pages[1].number, QStringLiteral("1001"));
        QCOMPARE(p.cursor, a); // stays
        p.pages[1].number = QStringLiteral("2000");
        Page named = playlist::empty(QStringLiteral("intro"));
        playlist::add(p, named, 0);
        QCOMPARE(p.pages[0].number, QStringLiteral("intro"));
        QCOMPARE(playlist::nextNumber(p), QStringLiteral("2001"));
        // Duplicate after the original, with the next number and a new id.
        const QString d = playlist::duplicate(p, a);
        QCOMPARE(p.indexOf(d), p.indexOf(a) + 1);
        QCOMPARE(p.page(d)->number, QStringLiteral("2001"));
        QVERIFY(d != a);
        // Move, next / previous.
        QVERIFY(playlist::move(p, 0, 3));
        QCOMPARE(p.pages[3].number, QStringLiteral("intro"));
        QCOMPARE(playlist::nextId(p, a), d);
        QCOMPARE(playlist::previousId(p, a), QString());
        QCOMPARE(playlist::nextId(p, p.pages.last().id), QString());
        QVERIFY(!playlist::move(p, 0, 9));
        // Remove the cursor page: the cursor goes to the next page, else the previous.
        QVERIFY(playlist::remove(p, a));
        QCOMPARE(p.cursor, d);
        p.cursor = p.pages.last().id;
        QVERIFY(playlist::remove(p, p.cursor));
        QCOMPARE(p.cursor, p.pages.last().id);
        QVERIFY(!playlist::remove(p, QStringLiteral("nope")));
        QCOMPARE(p.findPage(QStringLiteral("2000"))->id, b);
        QCOMPARE(p.findPage(b)->id, b);

        // A page is a Template action with the page's id.
        const Page fp = playlist::fromTemplate(tlTemplate(QStringLiteral("name_a"), QStringLiteral("lower"), QStringLiteral("A"), QStringLiteral("Anna")),
                                               QStringLiteral("5"));
        QCOMPARE(fp.description, QStringLiteral("name_a"));
        const Action act = fp.action();
        QCOMPARE(act.kind(), ActionType::Template);
        QCOMPARE(act.id, fp.id);
        QVERIFY(tl::isTlTemplate(act));
        QCOMPARE(fp.title(), QStringLiteral("5 name_a"));
    }

    void json()
    {
        Project p = m_host.project;
        // A project without playlists writes no key.
        Project none = Project::createDefault();
        QVERIFY(!QJsonDocument::fromJson(none.toJson()).object().contains(QStringLiteral("playlists")));
        // Unknown keys kept on the playlist and the page.
        QJsonObject doc = QJsonDocument::fromJson(p.toJson()).object();
        QJsonArray pls = doc.value(QStringLiteral("playlists")).toArray();
        QCOMPARE(pls.size(), 1);
        QJsonObject plo = pls[0].toObject();
        plo.insert(QStringLiteral("futureList"), true);
        QJsonArray pages = plo.value(QStringLiteral("pages")).toArray();
        QCOMPARE(pages.size(), 3);
        QJsonObject pg = pages[1].toObject();
        pg.insert(QStringLiteral("futurePage"), 3);
        pages[1] = pg;
        plo.insert(QStringLiteral("pages"), pages);
        pls[0] = plo;
        doc.insert(QStringLiteral("playlists"), pls);
        Project back;
        QString err;
        QVERIFY2(back.fromJson(QJsonDocument(doc).toJson(), &err), qPrintable(err));
        QCOMPARE(back.playlists.size(), 1);
        QCOMPARE(back.playlists[0].pages.size(), 3);
        QCOMPARE(back.playlists[0].cursor, p.playlists[0].cursor);
        QCOMPARE(back.playlists[0].pages[2].data, p.playlists[0].pages[2].data);
        const QJsonObject again = QJsonDocument::fromJson(back.toJson()).object();
        QCOMPARE(again.value(QStringLiteral("playlists")).toArray()[0].toObject().value(QStringLiteral("futureList")), QJsonValue(true));
        QCOMPARE(again.value(QStringLiteral("playlists")).toArray()[0].toObject().value(QStringLiteral("pages")).toArray()[1].toObject().value(QStringLiteral("futurePage")),
                 QJsonValue(3));
        QVERIFY(!again.contains(QStringLiteral("futureList")));
        // An invalid cursor falls back to the first page.
        plo.insert(QStringLiteral("cursor"), QStringLiteral("gone"));
        QCOMPARE(Playlist::fromJson(plo).cursor, back.playlists[0].pages[0].id);
        QCOMPARE(m_host.project.playlist(QStringLiteral("Show"))->id, p.playlists[0].id);
    }

    void runner()
    {
        const QString p1 = pl().pages[0].id, p2 = pl().pages[1].id, p3 = pl().pages[2].id;
        QSignalSpy cursor(m_runner, &PlaylistRunner::cursorChanged);
        // Take page 1: on Program; the cursor advances and page 2 is read on Preview.
        Result r = op(PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(pl().cursor, p2);
        QVERIFY(cursor.size() >= 1);
        QVERIFY(sent(m_pgm).contains(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$lower GOTO_TRIO $O $A")));
        QTRY_COMPARE_WITH_TIMEOUT(m_exec->state(p2, QStringLiteral("Preview")).kind, StateKind::Error, 3000); // O → B is no pair
        QCOMPARE(m_exec->state(p1).kind, StateKind::OnAir);
        // Take page 2 (the cursor): A → B; the cursor on page 3, read on Preview (bug O → A).
        r = op(PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(pl().cursor, p3);
        QTRY_COMPARE_WITH_TIMEOUT(m_exec->state(p3, QStringLiteral("Preview")).kind, StateKind::OnAir, 3000);
        QCOMPARE(m_exec->state(p1).kind, StateKind::Idle);
        QCOMPARE(m_exec->state(p2).kind, StateKind::OnAir);
        // Take page 3 (other layer): last page, the cursor stays.
        r = op(PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(pl().cursor, p3);
        QCOMPARE(m_exec->tlLayersOnAir().size(), 2);
        // Continue / Update on the cursor page.
        m_pgm->clearReceived();
        QVERIFY(op(PlaylistRunner::Op::Continue).ok);
        QCOMPARE(sent(m_pgm), QStringList{QStringLiteral("RENDERER*MAIN_LAYER*TREE*$bug*FUNCTION*Toggle*continue INVOKE")});
        m_pgm->clearReceived();
        QVERIFY(op(PlaylistRunner::Op::Update).ok);
        QCOMPARE(sent(m_pgm).last(), QStringLiteral("#301*GEOM*UTF8_TEXT SET Logo"));
        // Previous / next.
        QVERIFY(op(PlaylistRunner::Op::Previous).ok);
        QCOMPARE(pl().cursor, p2);
        QVERIFY(op(PlaylistRunner::Op::Next).ok);
        QCOMPARE(pl().cursor, p3);
        QVERIFY(op(PlaylistRunner::Op::Next).ok);
        QCOMPARE(pl().cursor, p3); // the last page
        // Take Out All: one out per layer, Program only.
        m_pgm->clearReceived();
        r = op(PlaylistRunner::Op::OutAll);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(sent(m_pgm).contains(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$lower GOTO_TRIO $B $O")));
        QVERIFY(sent(m_pgm).contains(QStringLiteral("RENDERER*MAIN_LAYER*STAGE*DIRECTOR*$bug GOTO_TRIO $A $O")));
        QCOMPARE(m_exec->tlLayersOnAir().size(), 0);
        // A page op by number, a refusal.
        r = op(PlaylistRunner::Op::Take, QStringLiteral("1002"));
        QVERIFY(!r.run.started || !r.ok);
        r = op(PlaylistRunner::Op::Take, QStringLiteral("nope"));
        QVERIFY(!r.run.started);
        QCOMPARE(r.run.code, 404);
        QCOMPARE(m_runner->run(QStringLiteral("other"), PlaylistRunner::Op::Take).code, 404);
        // Initialize: the master on Program and Preview.
        m_pgm->clearReceived();
        m_pvw->clearReceived();
        r = op(PlaylistRunner::Op::Initialize);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(sent(m_pgm).first(), QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/master"));
        QCOMPARE(sent(m_pvw).first(), QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/master"));
        // Without TL pages: 409.
        m_host.project.playlists[0] = playlist::create(QStringLiteral("Show"));
        QCOMPARE(m_runner->run(QStringLiteral("Show"), PlaylistRunner::Op::Initialize).code, 409);
        QCOMPARE(m_runner->run(QStringLiteral("Show"), PlaylistRunner::Op::Take).code, 409);
    }

    void plainTemplatePage()
    {
        // A page with a plain template runs like the Template action (Read = Preview).
        Action a = Action::create(ActionType::Template, QStringLiteral("Lower"));
        a.setStr("scene", QStringLiteral("show/lower"));
        setContainerNames(a, {QStringLiteral("CO")}, "controlObject");
        Playlist &p = pl();
        const QString id = playlist::add(p, playlist::fromTemplate(a, playlist::nextNumber(p)));
        Result r = op(PlaylistRunner::Op::Read, id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(sent(m_pvw).contains(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*show/lower")));
        QCOMPARE(m_exec->state(id, QStringLiteral("Preview")).kind, StateKind::OnAir);
        QCOMPARE(pl().cursor, id);
        r = op(PlaylistRunner::Op::Take, id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(m_exec->state(id).kind, StateKind::OnAir);
        QVERIFY(op(PlaylistRunner::Op::Out, id).ok);
        QCOMPARE(m_exec->state(id).kind, StateKind::Idle);
    }

    void groups()
    {
        Playlist p = playlist::create(QStringLiteral("G"));
        QStringList ids;
        for (int i = 0; i < 5; ++i)
            ids << playlist::add(p, playlist::empty(playlist::nextNumber(p)));
        // A group of pages 2 and 4: they gather at page 2's place.
        const QString g = playlist::addGroup(p, QStringLiteral("Lower thirds"), {ids[1], ids[3]});
        QCOMPARE(p.groups.size(), 1);
        QCOMPARE(playlist::groupPages(p, g), (QStringList{ids[1], ids[3]}));
        QCOMPARE(p.pages[1].id, ids[1]);
        QCOMPARE(p.pages[2].id, ids[3]);
        QCOMPARE(playlist::order(p), (QStringList{ids[0], ids[1], ids[3], ids[2], ids[4]}));
        const QList<playlist::Entry> e = playlist::entries(p);
        QCOMPARE(e.size(), 4);
        QCOMPARE(e[1].group, g);
        // Out of the group: right after it; into it: at its end.
        QVERIFY(playlist::setGroup(p, ids[1], {}));
        QCOMPARE(playlist::order(p), (QStringList{ids[0], ids[3], ids[1], ids[2], ids[4]}));
        QVERIFY(playlist::setGroup(p, ids[4], g));
        QCOMPARE(playlist::groupPages(p, g), (QStringList{ids[3], ids[4]}));
        QCOMPARE(playlist::order(p), (QStringList{ids[0], ids[3], ids[4], ids[1], ids[2]}));
        // Ctrl+Up on the group's first page leaves the group (in place); Ctrl+Down on an
        // ungrouped page before the group joins it at its start.
        QVERIFY(playlist::step(p, ids[3], -1));
        QCOMPARE(p.page(ids[3])->group, QString());
        QCOMPARE(playlist::order(p), (QStringList{ids[0], ids[3], ids[4], ids[1], ids[2]}));
        QVERIFY(playlist::step(p, ids[3], 1));
        QCOMPARE(playlist::groupPages(p, g), (QStringList{ids[3], ids[4]}));
        QVERIFY(playlist::step(p, ids[3], 1)); // inside the group: swap
        QCOMPARE(playlist::groupPages(p, g), (QStringList{ids[4], ids[3]}));
        // moveTo before a page inside the group without a group: after the group's block.
        QVERIFY(playlist::moveTo(p, ids[0], {}, ids[3]));
        QCOMPARE(playlist::order(p), (QStringList{ids[4], ids[3], ids[0], ids[1], ids[2]}));
        // The group's block moves as one.
        QVERIFY(playlist::moveGroup(p, g, {}));
        QCOMPARE(playlist::order(p), (QStringList{ids[0], ids[1], ids[2], ids[4], ids[3]}));
        // A page moved into the middle of the stored list keeps the group consecutive.
        QVERIFY(playlist::move(p, 4, 0));
        QCOMPARE(playlist::groupPages(p, g).size(), 2);
        QCOMPARE(p.pages[0].group, g);
        QCOMPARE(p.pages[1].group, g);
        // Empty groups come after the rest; delete keeps the pages.
        const QString empty = playlist::addGroup(p, QStringLiteral("Later"));
        QCOMPARE(playlist::entries(p).last().group, empty);
        QVERIFY(playlist::renameGroup(p, empty, QStringLiteral("Soon")));
        QCOMPARE(p.findGroup(QStringLiteral("Soon"))->id, empty);
        QVERIFY(playlist::removeGroup(p, g));
        QCOMPARE(p.pages.size(), 5);
        for (const Page &pg : p.pages)
            QVERIFY(pg.group.isEmpty());

        // JSON: groups, page group / duration, sort, carousel, unknown keys of each.
        Playlist q = playlist::create(QStringLiteral("J"));
        const QString a = playlist::add(q, playlist::empty(QStringLiteral("1")));
        const QString b = playlist::add(q, playlist::empty(QStringLiteral("2")));
        const QString gq = playlist::addGroup(q, QStringLiteral("Block"), {b});
        q.page(b)->duration = 2.5;
        q.groups[0].collapsed = true;
        q.groups[0].extra.insert(QStringLiteral("futureGroup"), 1);
        q.sortColumn = QStringLiteral("description");
        q.sortDescending = true;
        q.carouselDuration = 7;
        q.carouselLoop = false;
        QJsonObject o = q.toJson();
        QJsonObject car = o.value(QStringLiteral("carousel")).toObject();
        car.insert(QStringLiteral("futureCarousel"), true);
        o.insert(QStringLiteral("carousel"), car);
        const Playlist back = Playlist::fromJson(o);
        QCOMPARE(back.groups.size(), 1);
        QCOMPARE(back.groups[0].name, QStringLiteral("Block"));
        QVERIFY(back.groups[0].collapsed);
        QCOMPARE(back.page(b)->group, gq);
        QCOMPARE(back.page(b)->duration, 2.5);
        QCOMPARE(back.page(a)->duration, 0.0);
        QCOMPARE(back.sortColumn, QStringLiteral("description"));
        QVERIFY(back.sortDescending);
        QCOMPARE(back.carouselDuration, 7.0);
        QVERIFY(!back.carouselLoop);
        const QJsonObject again = back.toJson();
        QCOMPARE(again.value(QStringLiteral("groups")).toArray()[0].toObject().value(QStringLiteral("futureGroup")), QJsonValue(1));
        QCOMPARE(again.value(QStringLiteral("carousel")).toObject().value(QStringLiteral("futureCarousel")), QJsonValue(true));
        // A page of an unknown group is ungrouped; a split group is made consecutive.
        QJsonObject bad = o;
        QJsonArray pages = bad.value(QStringLiteral("pages")).toArray();
        QJsonObject p0 = pages[0].toObject();
        p0.insert(QStringLiteral("group"), QStringLiteral("nope"));
        pages[0] = p0;
        bad.insert(QStringLiteral("pages"), pages);
        QCOMPARE(Playlist::fromJson(bad).pages[0].group, QString());
        // Older files (no sort / carousel / groups) read with the defaults.
        QJsonObject old = o;
        old.remove(QStringLiteral("sort"));
        old.remove(QStringLiteral("carousel"));
        old.remove(QStringLiteral("groups"));
        const Playlist o2 = Playlist::fromJson(old);
        QCOMPARE(o2.sortColumn, QString());
        QCOMPARE(o2.carouselDuration, 5.0);
        QVERIFY(o2.carouselLoop);
        QCOMPARE(o2.page(b)->group, QString());
    }

    void sorting()
    {
        // Shown sorted by description; the stored order unchanged; next / previous and Advance
        // after Take follow the shown order.
        Playlist &p = pl();
        const QString p1 = p.pages[0].id, p2 = p.pages[1].id, p3 = p.pages[2].id;
        p.pages[0].description = QStringLiteral("Charlie");
        p.pages[1].description = QStringLiteral("alpha");
        p.pages[2].description = QStringLiteral("Bravo");
        p.sortColumn = QStringLiteral("description");
        QCOMPARE(playlist::order(p), (QStringList{p2, p3, p1}));
        QCOMPARE(p.pages[0].id, p1);
        QCOMPARE(playlist::nextId(p, p2), p3);
        QCOMPARE(playlist::previousId(p, p1), p3);
        p.sortDescending = true;
        QCOMPARE(playlist::order(p), (QStringList{p1, p3, p2}));
        // Numbers sort by value ("1000" after "999").
        p.pages[0].number = QStringLiteral("999");
        p.sortColumn = QStringLiteral("number");
        p.sortDescending = false;
        QCOMPARE(playlist::order(p).first(), p1);
        // Duration: the page's own, else the playlist default.
        p.pages[2].duration = 1;
        p.sortColumn = QStringLiteral("duration");
        QCOMPARE(playlist::order(p).first(), p3);
        // Groups sort as blocks, by their first page; pages sort inside.
        p.sortColumn = QStringLiteral("description");
        const QString g = playlist::addGroup(p, QStringLiteral("G"), {p1, p3});
        QCOMPARE(playlist::order(p), (QStringList{p2, p3, p1}));
        Q_UNUSED(g);
        // Advance after Take follows the shown order: take p3 (shown second, stored before p2) → p1.
        p.cursor = p3;
        Result r = op(PlaylistRunner::Op::Take);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(pl().cursor, p1);
        // "Sort playlist by": stored, the view sort off.
        QVERIFY(playlist::sortBy(pl(), QStringLiteral("description"), true));
        QCOMPARE(pl().sortColumn, QString());
        QCOMPARE(playlist::order(pl()), (QStringList{p1, p3, p2})); // the group (Charlie, Bravo) before alpha
        QCOMPARE(pl().pages[0].id, p1);
        QVERIFY(!playlist::sortBy(pl(), QStringLiteral("program"), false));
    }

    void clipboard()
    {
        Playlist &p = pl();
        const QString p1 = p.pages[0].id, p2 = p.pages[1].id, p3 = p.pages[2].id;
        const QString g = playlist::addGroup(p, QStringLiteral("Names"), {p1, p2});
        p.page(p1)->extra.insert(QStringLiteral("futurePage"), 1);
        // Copy a page and paste it after page 3: a new id and the next number, ungrouped.
        QJsonObject clip = playlist::copy(p, {p1});
        QCOMPARE(clip.value(QStringLiteral("items")).toArray().size(), 1);
        QStringList made = playlist::paste(p, clip, p3);
        QCOMPARE(made.size(), 1);
        QVERIFY(made[0] != p1);
        QCOMPARE(p.page(made[0])->number, QStringLiteral("1004"));
        QCOMPARE(p.page(made[0])->data, p.page(p1)->data);
        QCOMPARE(p.page(made[0])->extra.value(QStringLiteral("futurePage")), QJsonValue(1));
        QCOMPARE(p.page(made[0])->group, QString());
        QCOMPARE(p.indexOf(made[0]), p.indexOf(p3) + 1);
        // Pasted after a grouped page: into its group.
        made = playlist::paste(p, clip, p1);
        QCOMPARE(p.page(made[0])->group, g);
        QCOMPARE(playlist::groupPages(p, g).size(), 3);
        // A group with its pages into another playlist: a new group id, new page ids, numbers from 1000.
        clip = playlist::copy(p, {}, {g});
        Playlist other = playlist::create(QStringLiteral("Other"));
        made = playlist::paste(other, clip);
        QCOMPARE(made.size(), 3);
        QCOMPARE(other.groups.size(), 1);
        QVERIFY(other.groups[0].id != g);
        QCOMPARE(other.groups[0].name, QStringLiteral("Names"));
        QCOMPARE(other.pages[0].number, QStringLiteral("1000"));
        QCOMPARE(other.pages[2].number, QStringLiteral("1002"));
        QCOMPARE(other.cursor, made[0]);
        for (const Page &pg : other.pages)
            QCOMPARE(pg.group, other.groups[0].id);
        // A group pasted after a grouped page goes after that group (one level).
        made = playlist::paste(other, clip, other.pages[0].id);
        QCOMPARE(other.groups.size(), 2);
        QCOMPARE(playlist::entries(other).size(), 2);
        QCOMPARE(playlist::paste(other, QJsonObject{}), QStringList{});
    }

    void carousel()
    {
        // Three plain template pages (any order of takes works) and a short default duration.
        Playlist c = playlist::create(QStringLiteral("Loop"));
        QStringList ids;
        for (const char *scene : {"show/a", "show/b", "show/c"}) {
            Action a = Action::create(ActionType::Template, QString::fromLatin1(scene));
            a.setStr("scene", QString::fromLatin1(scene));
            ids << playlist::add(c, playlist::fromTemplate(a, playlist::nextNumber(c)));
        }
        c.carouselDuration = 0.3;
        c.pages[1].duration = 0.2;
        m_host.project.playlists << c;
        QSignalSpy changed(m_runner, &PlaylistRunner::carouselChanged);
        const auto loads = [this](const char *scene) {
            return int(sent(m_pgm).count(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT SCENE*") + QLatin1String(scene)));
        };
        m_pgm->clearReceived();
        PlaylistRunner::Result r = m_runner->startCarousel(QStringLiteral("Loop"));
        QVERIFY2(r.started, qPrintable(r.error));
        QVERIFY(m_runner->carousel(QStringLiteral("Loop")).running);
        QTRY_COMPARE_WITH_TIMEOUT(m_exec->state(ids[0]).kind, StateKind::OnAir, 3000);
        QCOMPARE(m_host.project.playlist(QStringLiteral("Loop"))->cursor, ids[0]);
        QCOMPARE(m_runner->carousel(QStringLiteral("Loop")).next, ids[1]);
        // On to b, c, and round to a again (loop).
        QTRY_COMPARE_WITH_TIMEOUT(loads("show/b"), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(loads("show/c"), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(loads("show/a"), 2, 3000);
        QVERIFY(changed.size() >= 4);
        // Take Out All stops it.
        r = m_runner->run(QStringLiteral("Loop"), PlaylistRunner::Op::OutAll);
        QVERIFY(r.started);
        QVERIFY(!m_runner->carousel(QStringLiteral("Loop")).running);
        QCOMPARE(m_runner->carousel(QStringLiteral("Loop")).stopReason, QStringLiteral("Take Out All"));
        const int a = loads("show/a");
        QTest::qWait(700);
        QCOMPARE(loads("show/a"), a);
        // No loop: from the cursor (page b) to the end, then it stops.
        Playlist *lp = m_host.project.playlist(QStringLiteral("Loop"));
        lp->carouselLoop = false;
        lp->cursor = ids[1];
        m_pgm->clearReceived();
        QVERIFY(m_runner->startCarousel(QStringLiteral("Loop")).started);
        QTRY_VERIFY_WITH_TIMEOUT(!m_runner->carousel(QStringLiteral("Loop")).running, 4000);
        QCOMPARE(loads("show/a"), 0);
        QCOMPARE(loads("show/b"), 1);
        QCOMPARE(loads("show/c"), 1);
        QCOMPARE(m_runner->carousel(QStringLiteral("Loop")).stopReason, QStringLiteral("the last page was taken"));
        // A group's carousel takes only its pages; stop by hand.
        const QString g = playlist::addGroup(*lp, QStringLiteral("Two"), {ids[0], ids[2]});
        lp->carouselLoop = true;
        m_pgm->clearReceived();
        QVERIFY(m_runner->startCarousel(QStringLiteral("Loop"), QStringLiteral("Two")).started);
        QCOMPARE(m_runner->carousel(QStringLiteral("Loop")).group, g);
        QTRY_COMPARE_WITH_TIMEOUT(loads("show/c"), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(loads("show/a"), 2, 3000);
        QCOMPARE(loads("show/b"), 0);
        QVERIFY(m_runner->stopCarousel(QStringLiteral("Loop")));
        QVERIFY(!m_runner->stopCarousel(QStringLiteral("Loop")));
        // Refusals.
        QCOMPARE(m_runner->startCarousel(QStringLiteral("nope")).code, 404);
        QCOMPARE(m_runner->startCarousel(QStringLiteral("Loop"), QStringLiteral("nope")).code, 404);
        QCOMPARE(m_runner->startCarousel(QStringLiteral("Loop"), QStringLiteral("Two"), ids[1]).code, 409);
        m_host.project.playlists << playlist::create(QStringLiteral("Empty"));
        QCOMPARE(m_runner->startCarousel(QStringLiteral("Empty")).code, 409);

        // REST: GET, start (a page), stop.
        RestServer rest(&m_host, m_exec, m_pool);
        RestSettings s;
        s.enabled = true;
        s.port = freePort();
        QVERIFY2(rest.apply(s), qPrintable(rest.error()));
        Reply rep = call(rest, "GET", QStringLiteral("/api/playlists/Loop"));
        QCOMPARE(rep.status, 200);
        QCOMPARE(rep.object().value(QStringLiteral("carousel")).toObject().value(QStringLiteral("duration")).toDouble(), 0.3);
        QCOMPARE(rep.object().value(QStringLiteral("groups")).toArray().size(), 1);
        QCOMPARE(rep.object().value(QStringLiteral("order")).toArray().size(), 3);
        QCOMPARE(rep.object().value(QStringLiteral("pages")).toArray()[2].toObject().value(QStringLiteral("duration")).toDouble(), 0.2); // stored: a, c (the group), b
        rep = call(rest, "POST", QStringLiteral("/api/playlists/Loop/carousel/start"), R"({"page":"1002"})");
        QVERIFY2(rep.status == 200, rep.body.constData());
        QVERIFY(rep.object().value(QStringLiteral("running")).toBool());
        QCOMPARE(rep.object().value(QStringLiteral("page")).toString(), ids[2]);
        QVERIFY(call(rest, "GET", QStringLiteral("/api/playlists/Loop/carousel")).object().value(QStringLiteral("running")).toBool());
        rep = call(rest, "POST", QStringLiteral("/api/playlists/Loop/carousel/stop"));
        QCOMPARE(rep.status, 200);
        QVERIFY(!rep.object().value(QStringLiteral("running")).toBool());
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Loop/carousel/jump")).status, 404);
        QCOMPARE(call(rest, "GET", QStringLiteral("/api/playlists/Loop/carousel/start")).status, 405);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Empty/carousel/start")).status, 409);
        rest.stop();
    }

    void filterContinues()
    {
        // CT§12.2: a TL page whose ControlObject has cancel_continues: once its object is on the
        // layer, Continue is not sent (refused before sending, the state unchanged); a take of an
        // unfiltered page on the layer allows it again.
        Playlist &p = pl();
        Action filtered = tlTemplate(QStringLiteral("name_f"), QStringLiteral("lower"), QStringLiteral("A"), QStringLiteral("F"));
        tl::Info i = tl::info(filtered);
        i.cancelContinues = true;
        tl::setInfo(filtered, i);
        const QString f = playlist::add(p, playlist::fromTemplate(filtered, QStringLiteral("2000")));
        p.advance = false;
        Result r = op(PlaylistRunner::Op::Take, f);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(m_exec->tlContinuesFiltered(QStringLiteral("Program"), QStringLiteral("lower")));
        QVERIFY(!m_runner->can(*p.page(f), PlaylistRunner::Op::Continue));
        // The other page of the layer cannot continue it either (Continue acts on the layer).
        QVERIFY(!m_runner->can(p.pages[0], PlaylistRunner::Op::Continue));
        QVERIFY(m_runner->can(p.pages[2], PlaylistRunner::Op::Continue)); // the bug layer
        m_pgm->clearReceived();
        r = op(PlaylistRunner::Op::Continue, f);
        QVERIFY(!r.run.started);
        QCOMPARE(r.run.code, 409);
        QVERIFY(r.run.error.contains(QLatin1String("Filter Continues")));
        QVERIFY(sent(m_pgm).isEmpty());
        QCOMPARE(m_exec->state(f).kind, StateKind::OnAir);
        // The same template as a tile action: the executor refuses it too.
        Action tile = filtered;
        tile.id = QStringLiteral("tile");
        bool done = false, ok = true;
        QString why;
        QVERIFY(!m_exec->trigger(tile, Verb::Continue, [&](bool k, const QString &e) {
            done = true;
            ok = k;
            why = e;
        }));
        QTRY_VERIFY(done);
        QVERIFY(!ok);
        QVERIFY(why.contains(QLatin1String("Filter Continues")));
        QVERIFY(sent(m_pgm).isEmpty());
        // An unfiltered page takes the layer (A → B): Continue goes out again.
        r = op(PlaylistRunner::Op::Take, p.pages[1].id);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!m_exec->tlContinuesFiltered(QStringLiteral("Program"), QStringLiteral("lower")));
        m_pgm->clearReceived();
        r = op(PlaylistRunner::Op::Continue, f);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(sent(m_pgm), QStringList{QStringLiteral("RENDERER*MAIN_LAYER*TREE*$lower*FUNCTION*Toggle*continue INVOKE")});
        // REST: the page's verbs omit continue while filtered.
        r = op(PlaylistRunner::Op::Take, f); // B → A
        QVERIFY2(r.ok, qPrintable(r.error));
        RestServer rest(&m_host, m_exec, m_pool);
        RestSettings s;
        s.enabled = true;
        s.port = freePort();
        QVERIFY2(rest.apply(s), qPrintable(rest.error()));
        const Reply rep = call(rest, "POST", QStringLiteral("/api/playlists/Show/pages/2000/continue"));
        QCOMPARE(rep.status, 409);
        const QJsonArray pages = call(rest, "GET", QStringLiteral("/api/playlists/Show")).object().value(QStringLiteral("pages")).toArray();
        QVERIFY(!pages[3].toObject().value(QStringLiteral("verbs")).toArray().contains(QStringLiteral("continue")));
        rest.stop();
        // Out empties the layer: no filter any more.
        QVERIFY(op(PlaylistRunner::Op::Out, f).ok);
        QVERIFY(!m_exec->tlContinuesFiltered(QStringLiteral("Program"), QStringLiteral("lower")));
    }

    void rest()
    {
        RestServer rest(&m_host, m_exec, m_pool);
        RestSettings s;
        s.enabled = true;
        s.port = freePort();
        QVERIFY2(rest.apply(s), qPrintable(rest.error()));
        Reply r = call(rest, "GET", QStringLiteral("/api/playlists"));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.array().size(), 1);
        QCOMPARE(r.array()[0].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Show"));
        QCOMPARE(r.array()[0].toObject().value(QStringLiteral("pages")).toInt(), 3);
        r = call(rest, "GET", QStringLiteral("/api/playlists/Show"));
        QCOMPARE(r.status, 200);
        const QJsonArray pages = r.object().value(QStringLiteral("pages")).toArray();
        QCOMPARE(pages.size(), 3);
        QCOMPARE(pages[0].toObject().value(QStringLiteral("number")).toString(), QStringLiteral("1001"));
        QCOMPARE(pages[0].toObject().value(QStringLiteral("tl")).toObject().value(QStringLiteral("layer")).toString(), QStringLiteral("lower"));
        QVERIFY(pages[0].toObject().value(QStringLiteral("verbs")).toArray().contains(QStringLiteral("take")));
        QCOMPARE(call(rest, "GET", QStringLiteral("/api/playlists/nope")).status, 404);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists")).status, 405);

        // Take the cursor page, the cursor advances.
        r = call(rest, "POST", QStringLiteral("/api/playlists/Show/take"));
        QCOMPARE(r.status, 200);
        QVERIFY(r.object().value(QStringLiteral("ok")).toBool());
        QCOMPARE(r.object().value(QStringLiteral("cursor")).toString(), pl().pages[1].id);
        QCOMPARE(m_exec->state(pl().pages[0].id).kind, StateKind::OnAir);
        // A refusal (no neighbours: O → … the bug page is fine, take page 1003 then 1002 → B from A is fine) —
        // the unknown op and page.
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/jump")).status, 404);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/pages/9999/take")).status, 404);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/pages/1001/outall")).status, 404);
        // Cursor PUT by number.
        r = call(rest, "PUT", QStringLiteral("/api/playlists/Show/cursor"), R"({"page":"1003"})");
        QCOMPARE(r.status, 200);
        QCOMPARE(pl().cursor, pl().pages[2].id);
        QCOMPARE(call(rest, "PUT", QStringLiteral("/api/playlists/Show/cursor"), R"({"page":"x"})").status, 404);
        // Fields of a page; PUT with send=update on a page on air.
        r = call(rest, "GET", QStringLiteral("/api/playlists/Show/pages/1001/fields"));
        QCOMPARE(r.status, 200);
        QCOMPARE(r.object().value(QStringLiteral("fields")).toArray()[0].toObject().value(QStringLiteral("value")).toString(), QStringLiteral("Anna"));
        m_pgm->clearReceived();
        r = call(rest, "PUT", QStringLiteral("/api/playlists/Show/pages/1001/fields?send=update"), R"({"name":"Ann"})");
        QCOMPARE(r.status, 200);
        QCOMPARE(templateValues(pl().pages[0].action()).value(QStringLiteral("name")), QStringLiteral("Ann"));
        QCOMPARE(sent(m_pgm).last(), QStringLiteral("#301*GEOM*UTF8_TEXT SET Ann"));
        QCOMPARE(call(rest, "PUT", QStringLiteral("/api/playlists/Show/pages/1001/fields"), R"({"zzz":"1"})").status, 400);
        // A page verb: continue; a non-neighbour refusal answers 502 (refused by the executor).
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/pages/1001/continue")).status, 200);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/pages/1001/out")).status, 200);
        r = call(rest, "POST", QStringLiteral("/api/playlists/Show/pages/1002/take"));
        QVERIFY2(r.status == 502, r.body.constData());
        QVERIFY(r.object().value(QStringLiteral("error")).toString().contains(QLatin1String("neighbours")));
        // Next / previous, out all, initialize.
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/previous")).status, 200);
        QCOMPARE(pl().cursor, pl().pages[0].id);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/next")).status, 200);
        QCOMPARE(pl().cursor, pl().pages[1].id);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/outall")).status, 200);
        QCOMPARE(call(rest, "POST", QStringLiteral("/api/playlists/Show/initialize")).status, 200);
        // No playlist runner: 404.
        m_host.runner = nullptr;
        QCOMPARE(call(rest, "GET", QStringLiteral("/api/playlists")).status, 404);
        m_host.runner = m_runner;
        rest.stop();
    }
};

QTEST_GUILESS_MAIN(TstControlPlaylist)
#include "tst_control_playlist.moc"
