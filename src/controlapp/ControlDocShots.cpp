// The pictures of the user manual (docs/manual/images/control-*.png): `obc-control
// --doc-shots <dir>`, run by tools/manual/shots.sh offscreen with private XDG folders.
//
// A neutral sample project is built in memory (no file is read or written), its renderers
// are a stand-in in this process: a small server on 127.0.0.1 that answers every command
// of the command protocol (`<id> <command>\0` → `<id> <answer>\0`) without rendering
// anything, so that tiles, the log and the status bar show what they show with real
// renderers. The window, its menus, the block menu, Action editor pages, the tiles and the
// dialogs are grabbed by Qt (QWidget::grab, never a screen capture).
//
//   OBC_DOC_SHOTS_RENDERER_PORT  the stand-in's port (default 47416)
//   OBC_DOC_SHOTS_WEB_PORT       the REST API / web panel port (default 47417); the
//                                status bar shows the default port 9200 instead
//   OBC_DOC_SHOTS_WEB_DONE       a file: after the pictures the web panel keeps running,
//                                `<dir>/control-web.ready` (its address) is written, and the
//                                program quits once this file exists (at most 180 s), so
//                                that tools/manual/shots.sh can render the panel's page
#include "ControlWindow.h"

#include "ActionCanvas.h"
#include "ActionCommands.h"
#include "ActionForm.h"
#include "ContainerPick.h"
#include "ControlLayout.h"
#include "EnginesDialog.h"
#include "Playlist.h"
#include "PlaylistView.h"
#include "RestDialog.h"
#include "SceneQueries.h"
#include "TemplateFields.h"
#include "TemplateFieldsForm.h"
#include "TileFields.h"
#include "TlTemplate.h"

#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QScrollArea>
#include <QStatusBar>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QTreeWidget>

#include <cstdio>
#include <functional>
#include <memory>

namespace obc::control {

namespace {

// The renderer stand-in: every command is answered at once. A text container is a
// Modern text, a visibility is on, a ControlObject reports no error, anything naming
// "Missing" fails as a renderer would for an object it does not have. The main layer's
// tree is a Transition Logic master with the layers `lower` and `bug` (CT§12), and an
// object loaded into a layer has a container `object` / `Name`.
class DocRenderer : public QTcpServer
{
public:
    explicit DocRenderer(QObject *parent)
        : QTcpServer(parent)
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::readyRead, s, [s, buffer] {
                    *buffer += s->readAll();
                    qsizetype end;
                    while ((end = buffer->indexOf('\0')) >= 0) {
                        const QByteArray msg = buffer->left(end);
                        buffer->remove(0, end + 1);
                        const qsizetype sp = msg.indexOf(' ');
                        const QByteArray id = sp < 0 ? msg : msg.left(sp);
                        const QByteArray command = sp < 0 ? QByteArray() : msg.mid(sp + 1);
                        s->write(id + ' ' + answer(command) + '\0');
                    }
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }

private:
    static QByteArray answer(const QByteArray &command)
    {
        if (command.contains("Missing"))
            return "ERROR object not found";
        if (command.endsWith("*GEOM*OBJECT_TYPE GET"))
            return "FusionText";
        if (command.endsWith("*error GET"))
            return "";
        if (command.endsWith("*ACTIVE GET"))
            return "1";
        if (command == "MAIN VERSION")
            return "OBC Renderer";
        if (command == "RENDERER*MAIN_LAYER*TREE GET_EX 1 1 0 1")
            return " {1 2001 bug 1 0 {1 0 #2001*FUNCTION*Toggle}} {1/1 2002 holder 1} {1/1/1 2003 current 1} {1/1/2 2004 other 1}"
                   " {2 2011 lower 1 0 {1 0 #2011*FUNCTION*Toggle}} {2/1 2012 holder 1} {2/1/1 2013 current 1} {2/1/2 2014 other 1}";
        if (command.endsWith("*SUBSCENE*TREE GET"))
            return " {1 2101 object 1} {1/1 2102 Name 1} {1/2 2103 Role 1}";
        return "1";
    }
};

quint16 envPort(const char *name, quint16 def)
{
    const int p = qEnvironmentVariableIntValue(name);
    return p > 0 && p < 65536 ? quint16(p) : def;
}

Action place(Action a, int col, int row, int cols = 1, int rows = 1)
{
    a.placed = true;
    a.layout = GridRect{col, row, cols, rows};
    return a;
}

TemplateField field(const char *id, const char *type, const char *description, int maxchar = -1, const char *min = "", const char *max = "")
{
    TemplateField f;
    f.id = QString::fromLatin1(id);
    f.type = QString::fromLatin1(type);
    f.description = QString::fromUtf8(description);
    f.maxchar = maxchar;
    f.min = QString::fromLatin1(min);
    f.max = QString::fromLatin1(max);
    return f;
}

Action lowerThird(const QString &name, const QString &person, const QString &role)
{
    Action a = Action::create(ActionType::Template, name);
    a.setStr("scene", QStringLiteral("/Shows/Studio/LowerThird"));
    a.setStr("layer", QStringLiteral("FRONT_LAYER"));
    setContainerNames(a, {QStringLiteral("LowerThird")}, "controlObject");
    setTemplateFields(a, {field("name", "text", "Name", 40), field("role", "text", "Role", 60), field("style", "integer", "Style", -1, "0", "2")});
    setTemplateValue(a, QStringLiteral("name"), person);
    setTemplateValue(a, QStringLiteral("role"), role);
    setTemplateValue(a, QStringLiteral("style"), QStringLiteral("1"));
    a.data.insert(QStringLiteral("tileFields"), QJsonArray{QStringLiteral("name"), QStringLiteral("role")});
    return a;
}

// The sample project: a studio show of three tabs, every action type.
// A Transition Logic template of the sample show (CT§12): an object scene of the folder
// /Shows/News, its master /Shows/News/Graphics, the layers `lower` (O, Left, Right) and `bug` (O, In).
Action tlTemplate(const QString &name, const QString &scene, const QString &layer, const QString &state, const QString &person,
                  const QString &role = {})
{
    Action a = Action::create(ActionType::Template, name);
    a.setStr("scene", QStringLiteral("/Shows/News/") + scene);
    setContainerNames(a, {QStringLiteral("object")}, "controlObject");
    TemplateField n = field("name", "text", "Name", 40);
    n.target = {QStringLiteral("object"), QStringLiteral("Name")};
    n.property = QStringLiteral("GEOM*UTF8_TEXT");
    QList<TemplateField> fields{n};
    if (!role.isNull()) {
        TemplateField r = field("role", "text", "Role", 60);
        r.target = {QStringLiteral("object"), QStringLiteral("Role")};
        r.property = QStringLiteral("GEOM*UTF8_TEXT");
        fields << r;
        setTemplateValue(a, QStringLiteral("role"), role);
    }
    setTemplateFields(a, fields);
    setTemplateValue(a, QStringLiteral("name"), person);
    tl::Info i;
    i.on = true;
    i.layer = layer;
    i.state = state;
    i.background = QStringLiteral("Graphics");
    i.master = QStringLiteral("Shows/News/Graphics");
    i.layers = {QStringLiteral("bug"), QStringLiteral("lower")};
    if (layer == QLatin1String("lower"))
        i.events = {{QStringLiteral("O"), QStringLiteral("STOP"), 0}, {QStringLiteral("Left"), QStringLiteral("STOP"), 1},
                    {QStringLiteral("Right"), QStringLiteral("STOP"), 2}};
    else
        i.events = {{QStringLiteral("O"), QStringLiteral("STOP"), 0}, {QStringLiteral("In"), QStringLiteral("STOP"), 1}};
    tl::setInfo(a, i);
    return a;
}

Project sampleProject(QStringList *ids)
{
    Project p;
    Tab show{QStringLiteral("Show"), {}, {}};

    Action opener = Action::create(ActionType::SceneLoader, QStringLiteral("Opener"));
    opener.setStr("scene", QStringLiteral("/Shows/Studio/Opener"));
    opener.shortcut = QStringLiteral("Ctrl+1");
    opener.tooltip = QStringLiteral("The show's opening sequence");
    show.actions << place(opener, 0, 0);

    Action logoIn = Action::create(ActionType::Director, QStringLiteral("Logo in"));
    logoIn.setStr("director", QStringLiteral("Logo"));
    logoIn.shortcut = QStringLiteral("Ctrl+2");
    show.actions << place(logoIn, 1, 0);

    Action logoOut = Action::create(ActionType::Director, QStringLiteral("Logo out"));
    logoOut.setStr("director", QStringLiteral("Logo"));
    logoOut.setStr("op", QStringLiteral("GOTO"));
    logoOut.setStr("from", QStringLiteral("In"));
    logoOut.setStr("to", QStringLiteral("Out"));
    show.actions << place(logoOut, 2, 0);

    Action third = lowerThird(QStringLiteral("Lower third"), QStringLiteral("Speaker One"), QStringLiteral("Studio guest"));
    third.titleSize = QStringLiteral("large");
    third.shortcut = QStringLiteral("Ctrl+3");
    show.actions << place(third, 3, 0, 2, 2);

    Action allOut = Action::create(ActionType::SceneOut, QStringLiteral("All out"));
    allOut.setFlag("allLayers", true);
    show.actions << place(allOut, 5, 0);

    Action clock = Action::create(ActionType::Visibility, QStringLiteral("Clock on / off"));
    setContainerNames(clock, {QStringLiteral("Clock")});
    clock.setStr("mode", QStringLiteral("dual"));
    show.actions << place(clock, 0, 1);

    Action sponsor = Action::create(ActionType::Image, QStringLiteral("Sponsor logo"));
    setContainerNames(sponsor, {QStringLiteral("Sponsor"), QStringLiteral("Logo")});
    sponsor.setStr("image", QStringLiteral("/Shows/Images/Missing_sponsor"));
    show.actions << place(sponsor, 1, 1);

    Action cam = Action::create(ActionType::Camera, QStringLiteral("Camera 2"));
    cam.setNumber("camera", 2);
    show.actions << place(cam, 2, 1);

    Action cleanup = Action::create(ActionType::Cleanup, QStringLiteral("Cleanup"));
    show.actions << place(cleanup, 5, 1);

    Action brk = Action::create(ActionType::Group, QStringLiteral("Break"));
    {
        Action out = Action::create(ActionType::SceneOut, QStringLiteral("Clear front"));
        out.setStr("layer", QStringLiteral("FRONT_LAYER"));
        Action bumper = Action::create(ActionType::Director, QStringLiteral("Bumper"));
        bumper.setStr("director", QStringLiteral("Bumper"));
        bumper.delayMs = 500;
        Action loop = Action::create(ActionType::SceneLoader, QStringLiteral("Break loop"));
        loop.setStr("scene", QStringLiteral("/Shows/Studio/BreakLoop"));
        loop.delayMs = 2000;
        brk.children << place(out, 0, 0) << place(bumper, 1, 0) << place(loop, 2, 0);
    }
    brk.shortcut = QStringLiteral("Ctrl+B");
    show.actions << place(brk, 0, 2, 3, 2);

    Action headline = Action::create(ActionType::Text, QStringLiteral("Headline"));
    setContainerNames(headline, {QStringLiteral("Ticker"), QStringLiteral("Text")});
    headline.setStr("text", QStringLiteral("Markets close higher"));
    headline.data.insert(QStringLiteral("tileFields"), QJsonArray{QStringLiteral("text")});
    show.actions << place(headline, 3, 2, 2, 2);

    Action clockCopy = links::makeLinkedCopy(show.actions[5]);
    p.tabs << show;

    Tab thirds{QStringLiteral("Lower thirds"), {}, {}};
    thirds.actions << place(lowerThird(QStringLiteral("Presenter"), QStringLiteral("Host Name"), QStringLiteral("Presenter")), 0, 0, 2, 2)
                   << place(lowerThird(QStringLiteral("Reporter"), QStringLiteral("Reporter Name"), QStringLiteral("On location")), 2, 0, 2, 2);
    p.tabs << thirds;

    Tab tools{QStringLiteral("Utilities"), {}, {}};
    Action version = Action::create(ActionType::Command, QStringLiteral("Renderer version"));
    version.setStr("commands", QStringLiteral("MAIN VERSION\nMAIN IS_ON_AIR"));
    tools.actions << place(version, 0, 0);
    Action move = Action::create(ActionType::Transformation, QStringLiteral("Logo position"));
    setContainerNames(move, {QStringLiteral("Logo")});
    move.data.insert(QStringLiteral("position"), QJsonArray{-420, 260, 0});
    move.data.insert(QStringLiteral("scaling"), QJsonArray{0.8, 0.8, 1});
    move.setFlag("useScaling", true);
    tools.actions << place(move, 1, 0);
    Action fade = Action::create(ActionType::Alpha, QStringLiteral("Logo half"));
    setContainerNames(fade, {QStringLiteral("Logo")});
    fade.setNumber("alpha", 50);
    tools.actions << place(fade, 2, 0);
    Action omo = Action::create(ActionType::Omo, QStringLiteral("Weather icon"));
    setContainerNames(omo, {QStringLiteral("Weather"), QStringLiteral("Icons")});
    omo.setNumber("value", 2);
    tools.actions << place(omo, 3, 0);
    tools.actions << place(clockCopy, 0, 1);
    p.tabs << tools;

    // Transition Logic (CT§12): a template per layer and the master's initialization.
    Tab news{QStringLiteral("News graphics"), {}, {}};
    Action tlName = tlTemplate(QStringLiteral("Name left"), QStringLiteral("NameLeft"), QStringLiteral("lower"), QStringLiteral("Left"),
                               QStringLiteral("Anchor Name"), QStringLiteral("News anchor"));
    Action tlInit = Action::create(ActionType::TlInit, QStringLiteral("Initialize graphics"));
    tlInit.setStr("scene", QStringLiteral("/Shows/News/Graphics"));
    news.actions << place(tlName, 0, 0, 2, 2) << place(tlInit, 2, 0);
    p.tabs << news;

    // CT§13: a playlist of the news, Transition Logic pages and a plain lower third.
    Playlist pl = playlist::create(QStringLiteral("Evening news"));
    const auto add = [&pl](Action a, const char *number, const char *description) {
        Page page = playlist::fromTemplate(a, QString::fromLatin1(number));
        page.description = QString::fromUtf8(description);
        playlist::add(pl, page);
    };
    add(tlTemplate(QStringLiteral("Name left"), QStringLiteral("NameLeft"), QStringLiteral("lower"), QStringLiteral("Left"),
                   QStringLiteral("Anchor Name"), QStringLiteral("News anchor")),
        "1001", "Anchor Name, News anchor");
    add(tlTemplate(QStringLiteral("Name right"), QStringLiteral("NameRight"), QStringLiteral("lower"), QStringLiteral("Right"),
                   QStringLiteral("Reporter Name"), QStringLiteral("On location")),
        "1002", "Reporter Name, On location");
    add(tlTemplate(QStringLiteral("Live bug"), QStringLiteral("LiveBug"), QStringLiteral("bug"), QStringLiteral("In"), QStringLiteral("LIVE")),
        "1003", "LIVE bug");
    add(tlTemplate(QStringLiteral("Name left"), QStringLiteral("NameLeft"), QStringLiteral("lower"), QStringLiteral("Left"),
                   QStringLiteral("Guest Name"), QStringLiteral("Studio guest")),
        "1004", "Guest Name, Studio guest");
    add(lowerThird(QStringLiteral("Lower third"), QStringLiteral("Weather Presenter"), QStringLiteral("Weather")), "1005",
        "Weather Presenter (plain template)");
    // CT§13.1a, c: the two name straps in a group; the bug stays 10 s in a carousel.
    playlist::addGroup(pl, QStringLiteral("Name straps"), {pl.pages[0].id, pl.pages[1].id});
    pl.pages[2].duration = 10;
    p.playlists << pl;

    for (const Action *a : {&opener, &logoIn, &logoOut, &third, &clock, &sponsor, &brk, &headline, &cleanup, &version, &move, &allOut, &cam,
                            &tlName, &tlInit})
        *ids << a->id;
    return p;
}

} // namespace

void ControlWindow::runDocShots(const QString &dir)
{
    QDir().mkpath(dir);
    auto failures = std::make_shared<int>(0);
    auto save = [dir, failures](const QString &name, const QPixmap &pm) {
        const QString file = QDir(dir).filePath(name + QStringLiteral(".png"));
        const bool ok = !pm.isNull() && pm.save(file);
        if (!ok)
            ++*failures;
        std::fprintf(stderr, "doc-shots: %s %s\n", qPrintable(file), ok ? "saved" : "FAILED");
    };
    // A popup that a step opens with exec() (it blocks): grabbed and closed from a timer.
    auto grabPopup = [save](const QString &name) {
        QTimer::singleShot(500, qApp, [save, name] {
            if (QWidget *w = QApplication::activePopupWidget()) {
                save(name, w->grab());
                w->close();
            }
        });
    };

    // The renderer stand-in and the renderers: Program and Preview, both on it.
    auto *renderer = new DocRenderer(this);
    const quint16 rport = envPort("OBC_DOC_SHOTS_RENDERER_PORT", 47416);
    if (!renderer->listen(QHostAddress::LocalHost, rport))
        std::fprintf(stderr, "doc-shots: the renderer stand-in cannot listen on port %u\n", unsigned(rport));
    EngineSetup setup;
    EngineDef studio;
    studio.id = EngineSetup::newEngineId();
    studio.name = QStringLiteral("Studio 1");
    studio.port = rport;
    EngineDef preview = studio;
    preview.id = EngineSetup::newEngineId();
    preview.name = QStringLiteral("Preview 1");
    setup.engines << studio << preview;
    setup.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {studio.id}}
                   << ChannelDef{QStringLiteral("Preview"), ChannelRole::Preview, {preview.id}};
    m_pool->apply(setup);

    // The project, as if opened from a file (its name only: nothing is read or written).
    QStringList ids;
    m_project = sampleProject(&ids);
    m_path = QStringLiteral("studio-show.obcctl");
    m_dbRef = {};
    m_exec->reset();
    m_form->clear();
    setDirty(false);
    rebuildTabs();
    m_playlists->reload();
    setLiveEdits(true);
    setOnAir(false);
    const QString opener = ids.value(0), third = ids.value(3), sponsor = ids.value(5), brk = ids.value(6);

    // Remote access: the REST API and the web panel on a private port; the status bar shows
    // the default one.
    const quint16 wport = envPort("OBC_DOC_SHOTS_WEB_PORT", 47417);
    RestSettings rs;
    rs.enabled = true;
    rs.webEnabled = true;
    rs.port = wport;
    if (!m_rest->apply(rs))
        std::fprintf(stderr, "doc-shots: the web panel cannot listen on port %u: %s\n", unsigned(wport), qPrintable(m_rest->error()));
    updateRestStatus();
    const auto neutralPort = [this, wport] {
        for (QLabel *l : {m_restLabel, m_webLabel})
            l->setText(l->text().replace(QStringLiteral(":%1").arg(wport), QStringLiteral(":9200")));
    };
    neutralPort();

    removeDockWidget(m_logDock);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);
    m_formDock->show();
    m_logDock->show();
    resize(1480, 940);
    show();
    resizeDocks({m_formDock}, {420}, Qt::Horizontal);
    resizeDocks({m_logDock}, {170}, Qt::Vertical);

    struct Step {
        int delayMs;
        std::function<void()> run;
    };
    auto steps = std::make_shared<QList<Step>>();
    // Some actions run on the stand-in: two on air, one in error, one previewed.
    steps->append({1500, [this, opener, third, sponsor] {
                       m_log->clear();
                       for (const QString &id : {opener, third, sponsor})
                           trigger(id, Verb::Execute);
                       trigger(opener, Verb::Preview);
                   }});
    steps->append({800, [this, third, neutralPort] {
                       selectAction(third);
                       neutralPort();
                   }});
    steps->append({800, [this, save] { save(QStringLiteral("control-window"), grab()); }});
    // The tiles alone (the first four rows of the tab).
    steps->append({0, [this, save, third] {
                       if (ActionCanvas *c = currentCanvas()) {
                           c->selectId(QString());
                           const QRect r = c->cellRect(QPoint(0, 0)).united(c->cellRect(QPoint(5, 3)));
                           save(QStringLiteral("control-tiles"), c->viewport()->grab(r.adjusted(-6, -6, 6, 6)));
                       }
                       selectAction(third); // the Actions menu shows the verbs of a selected template
                   }});
    // The menus of the menu bar.
    for (QAction *m : menuBar()->actions()) {
        QMenu *menu = m->menu();
        if (!menu)
            continue;
        const QString name = QStringLiteral("control-menu-") + m->text().remove(u'&').toLower();
        const QPoint at = mapToGlobal(QPoint(40, 30));
        steps->append({0, [menu, at] { menu->popup(at); }});
        steps->append({400, [menu, save, name] {
                           save(name, menu->grab());
                           menu->hide();
                       }});
    }
    // The block menu of the group.
    steps->append({0, [this, brk, grabPopup] {
                       grabPopup(QStringLiteral("control-block-menu"));
                       selectAction(brk);
                       showActionMenu(brk, mapToGlobal(QPoint(200, 200)));
                   }});
    // Action editor pages: a free-standing editor at its full height for each type shown.
    const QList<QPair<QString, QString>> pages{{QStringLiteral("scene-loader"), ids.value(0)}, {QStringLiteral("director"), ids.value(2)},
                                               {QStringLiteral("template"), ids.value(3)},     {QStringLiteral("container"), ids.value(10)},
                                               {QStringLiteral("text"), ids.value(7)},         {QStringLiteral("group"), ids.value(6)},
                                               {QStringLiteral("command"), ids.value(9)},      {QStringLiteral("cleanup"), ids.value(8)},
                                               {QStringLiteral("scene-out"), ids.value(11)},   {QStringLiteral("camera"), ids.value(12)},
                                               {QStringLiteral("tl-template"), ids.value(13)}, {QStringLiteral("tl-init"), ids.value(14)}};
    for (const auto &[name, id] : pages) {
        steps->append({300, [this, save, name, id] {
                           const Action *a = m_project.find(id);
                           if (!a)
                               return;
                           auto *f = new ActionForm(false);
                           f->setAttribute(Qt::WA_DeleteOnClose);
                           f->setChannels(channelNames());
                           f->setContext(m_db, m_pool);
                           f->setPickExisting([](const QString &) { return QList<Action>(); });
                           f->linkCounter = [this](const QString &x) { return links::otherCount(m_project, x); };
                           f->setAction(*a);
                           f->resize(420, 200);
                           f->adjustSize();
                           f->resize(420, qMax(200, f->sizeHint().height()));
                           f->show();
                           QTimer::singleShot(300, f, [f, save, name] {
                               save(QStringLiteral("control-editor-") + name, f->grab());
                               f->close();
                           });
                       }});
    }
    // The Playlists tab (CT§13): two Transition Logic layers on air, the next page read on
    // Preview, the plain lower third on air.
    steps->append({300, [this] {
                       showPlaylists(true);
                       m_log->clear();
                       const Playlist &pl = m_project.playlists.first();
                       m_playlists->selectPage(pl.pages[4].id);
                       m_playlists->runOp(PlaylistRunner::Op::Take);
                   }});
    const auto pageOp = [this](int page, PlaylistRunner::Op op) {
        m_playlists->selectPage(m_project.playlists.first().pages[page].id);
        m_playlists->runOp(op);
    };
    // Read 1001, Take it (1002 is read next), Take the bug 1003 (1004 is read next).
    steps->append({500, [pageOp] { pageOp(0, PlaylistRunner::Op::Read); }});
    steps->append({500, [pageOp] { pageOp(0, PlaylistRunner::Op::Take); }});
    steps->append({500, [pageOp] { pageOp(2, PlaylistRunner::Op::Take); }});
    steps->append({800, [this, save] {
                       save(QStringLiteral("control-playlists"), grab());
                   }});
    steps->append({300, [this, save] {
                       auto *d = new PlaylistKeysDialog(this);
                       d->setAttribute(Qt::WA_DeleteOnClose);
                       d->show();
                       QTimer::singleShot(400, d, [d, save] {
                           save(QStringLiteral("control-playlist-keys"), d->grab());
                           d->close();
                       });
                   }});
    // CT§13.1b, c: sorted by Description, the group's carousel running.
    steps->append({300, [this] {
                       m_playlists->runOp(PlaylistRunner::Op::OutAll);
                       Playlist &pl = m_project.playlists.first();
                       pl.carouselDuration = 6;
                       m_playlists->reload();
                       m_playlists->setSort(QStringLiteral("description"));
                       m_playlists->selectGroup(pl.groups.first().id);
                       m_playlists->startCarousel();
                   }});
    steps->append({900, [this, save] { save(QStringLiteral("control-playlist-carousel"), grab()); }});
    steps->append({600, [this] {
                       // Back to the Actions tab and the window as it was.
                       m_playlists->stopCarousel();
                       m_playlists->setSort({});
                       m_playlists->runOp(PlaylistRunner::Op::OutAll);
                       showPlaylists(false);
                   }});
    // On Air mode.
    steps->append({600, [this] { setOnAir(true); }});
    steps->append({600, [this, save] { save(QStringLiteral("control-window-onair"), grab()); }});
    steps->append({0, [this] { setOnAir(false); }});
    // Renderers & Channels with a neutral studio setup (not applied).
    steps->append({300, [this, save] {
                       EngineSetup s;
                       const auto engine = [&s](const char *name, const char *host) {
                           EngineDef e;
                           e.id = EngineSetup::newEngineId();
                           e.name = QString::fromLatin1(name);
                           e.host = QString::fromLatin1(host);
                           s.engines << e;
                           return e.id;
                       };
                       const QString a = engine("Studio 1", "render-1"), b = engine("Studio 1 backup", "render-2"),
                                     c = engine("Preview 1", "preview-1");
                       s.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {a, b}}
                                  << ChannelDef{QStringLiteral("Preview"), ChannelRole::Preview, {c}};
                       auto *d = new EnginesDialog(s, this);
                       d->setAttribute(Qt::WA_DeleteOnClose);
                       d->show();
                       QTimer::singleShot(400, d, [d, save] {
                           save(QStringLiteral("control-renderers"), d->grab());
                           d->close();
                       });
                   }});
    // Remote Access: both on, this computer only, the panel protected (a placeholder
    // stands for a stored hash; no password is typed or stored).
    steps->append({600, [this, save] {
                       RestSettings s;
                       s.enabled = true;
                       s.webEnabled = true;
                       s.webPasswordProtected = true;
                       s.webPasswordHash = QStringLiteral("placeholder");
                       auto *d = new RestDialog(s, QStringLiteral("Running on port 9200."), this);
                       d->setAttribute(Qt::WA_DeleteOnClose);
                       d->show();
                       QTimer::singleShot(400, d, [d, save] {
                           save(QStringLiteral("control-remote-access"), d->grab());
                           d->close();
                       });
                   }});
    // Pick a container: a sample tree as a renderer reports it.
    steps->append({600, [this, save] {
                       SceneTree tree;
                       tree.ok = true;
                       tree.engine = QStringLiteral("Preview 1");
                       tree.source = QStringLiteral("RENDERER*MAIN_LAYER");
                       int handle = 1000;
                       const auto node = [&tree, &handle](const char *path, QStringList names, QStringList functions, bool geom) {
                           TreeNode n;
                           n.path = QString::fromLatin1(path);
                           n.handle = QStringLiteral("#%1").arg(++handle);
                           n.name = names.last();
                           n.names = names;
                           n.depth = int(n.path.count(u'/'));
                           n.functions = functions;
                           n.hasGeometry = geom;
                           tree.nodes << n;
                       };
                       node("1", {QStringLiteral("Background")}, {}, true);
                       node("2", {QStringLiteral("Logo")}, {QStringLiteral("Alpha")}, true);
                       node("3", {QStringLiteral("Ticker")}, {}, false);
                       node("3/1", {QStringLiteral("Ticker"), QStringLiteral("Bar")}, {}, true);
                       node("3/2", {QStringLiteral("Ticker"), QStringLiteral("Text")}, {}, true);
                       node("4", {QStringLiteral("Weather")}, {}, false);
                       node("4/1", {QStringLiteral("Weather"), QStringLiteral("Icons")}, {QStringLiteral("Omo")}, false);
                       node("5", {QStringLiteral("Clock")}, {}, true);
                       auto *d = new ContainerPickDialog(tree, {QStringLiteral("Ticker"), QStringLiteral("Text")}, {}, this);
                       d->setAttribute(Qt::WA_DeleteOnClose);
                       d->show();
                       QTimer::singleShot(400, d, [d, save] {
                           save(QStringLiteral("control-pick-container"), d->grab());
                           d->close();
                       });
                   }});
    // The end: at once, or after the web panel's picture.
    const QString webDone = qEnvironmentVariable("OBC_DOC_SHOTS_WEB_DONE");
    steps->append({800, [this, dir, webDone, failures, wport] {
                       if (webDone.isEmpty() || !m_rest->webRunning()) {
                           std::fprintf(stderr, "doc-shots: done\n");
                           QApplication::exit(*failures ? 1 : 0);
                           return;
                       }
                       // The panel's page in a browser (shots.sh): the window as it is now.
                       QFile ready(QDir(dir).filePath(QStringLiteral("control-web.ready")));
                       if (ready.open(QIODevice::WriteOnly))
                           ready.write(QStringLiteral("http://127.0.0.1:%1/panel/\n").arg(wport).toUtf8());
                       ready.close();
                       auto waited = std::make_shared<int>(0);
                       auto *poll = new QTimer(this);
                       connect(poll, &QTimer::timeout, this, [poll, waited, webDone, failures] {
                           *waited += 200;
                           if (QFileInfo::exists(webDone) || *waited > 180000) {
                               poll->stop();
                               std::fprintf(stderr, "doc-shots: done\n");
                               QApplication::exit(*failures ? 1 : 0);
                           }
                       });
                       poll->start(200);
                   }});

    QPointer<ControlWindow> self(this);
    auto next = std::make_shared<std::function<void(int)>>();
    *next = [self, steps, next](int i) {
        if (!self || i >= steps->size())
            return;
        QTimer::singleShot((*steps)[i].delayMs, self, [self, steps, next, i] {
            if (!self)
                return;
            (*steps)[i].run();
            (*next)(i + 1);
        });
    };
    (*next)(0);
}

} // namespace obc::control
