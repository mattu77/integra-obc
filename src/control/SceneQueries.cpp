#include "SceneQueries.h"

#include "ActionCommands.h"
#include "LivePreview.h"

#include <QJsonObject>

#include <algorithm>

#include <QPointer>
#include <QRegularExpression>

#include <memory>

namespace obc::control {

QList<DirectorInfo> parseAllDirectors(const QString &reply)
{
    static const QRegularExpression re(QStringLiteral("\\{\\s*(#\\d+)\\s+(\\S+)\\s+([^}]*?)\\s*\\}"));
    QList<DirectorInfo> out;
    for (auto it = re.globalMatch(reply); it.hasNext();) {
        const auto m = it.next();
        DirectorInfo d;
        d.handle = m.captured(1);
        d.path = m.captured(2);
        const QString names = m.captured(3);
        d.depth = int(d.path.count(u'/'));
        // A sub-director is addressed by its `$`-joined name path (A§3.3 addressing).
        d.name = d.depth == 0 ? names : (names.startsWith(u'$') ? names : u'$' + names);
        if (d.name.isEmpty())
            continue;
        out << d;
    }
    return out;
}

bool parseEventKeyFull(const QString &reply, QString *name, double *time, QString *type)
{
    static const QRegularExpression re(QStringLiteral("\\{([^}]*)\\}\\s+(\\S+)\\s+(\\S+)"));
    const auto m = re.match(reply);
    if (!m.hasMatch())
        return false;
    *name = m.captured(1);
    *time = m.captured(2).toDouble();
    *type = m.captured(3);
    return true;
}

bool fieldTarget(const QString &location, const QList<TreeNode> &nodes, QStringList *names, QString *property)
{
    static const QRegularExpression re(QStringLiteral("^(#\\d+)\\*(.+)$"));
    const auto m = re.match(location.trimmed());
    if (!m.hasMatch())
        return false;
    const QString h = m.captured(1);
    for (const TreeNode &t : nodes)
        if (t.handle == h) {
            *names = t.names;
            QString prop = m.captured(2);
            if (prop == QLatin1String("GEOM*FUSION_TEXT*UTF8_TEXT"))
                prop = QStringLiteral("GEOM*UTF8_TEXT"); // X-20: the form both engines answer
            *property = prop;
            return true;
        }
    return false;
}

int parseEventCount(const QString &reply)
{
    QString t = reply.trimmed();
    if (t.startsWith(u'{'))
        t.remove(0, 1);
    if (t.endsWith(u'}'))
        t.chop(1);
    return int(t.split(u' ', Qt::SkipEmptyParts).size() / 3);
}

bool parseEventKey(const QString &reply, QString *name, QString *type)
{
    static const QRegularExpression re(QStringLiteral("\\{([^}]*)\\}\\s+\\S+\\s+(\\S+)"));
    const auto m = re.match(reply);
    if (!m.hasMatch())
        return false;
    if (name)
        *name = m.captured(1);
    if (type)
        *type = m.captured(2);
    return true;
}

EngineConnection *queryEngine(const EnginePool *pool, QString *why)
{
    if (!pool) {
        if (why)
            *why = QStringLiteral("no renderers");
        return nullptr;
    }
    const EngineSetup &s = pool->setup();
    for (const ChannelDef *ch : {s.preview(), s.program()}) {
        if (!ch)
            continue;
        for (const QString &id : ch->engines)
            if (EngineConnection *c = pool->connection(id); c && c->state() == EngineConnection::State::Connected)
                return c;
    }
    if (why)
        *why = QStringLiteral("no renderer of the Preview or Program channel is connected");
    return nullptr;
}

namespace {

struct DirectorRead
{
    QPointer<EngineConnection> conn;
    QPointer<QObject> ctx;
    std::function<void(const DirectorList &)> done;
    DirectorList result;
    int pending = 0;
    bool finished = false;

    void finish()
    {
        if (finished)
            return;
        finished = true;
        if (ctx && done)
            done(result);
    }
    void fail(const QString &error)
    {
        result.ok = false;
        result.error = error;
        finish();
    }
};

// One command as its own job; `fn(reply, error)`.
void ask(const std::shared_ptr<DirectorRead> &r, const QString &command, std::function<void(const QString &reply, bool error)> fn)
{
    if (!r->conn) {
        r->fail(QStringLiteral("the renderer went away"));
        return;
    }
    auto reply = std::make_shared<QString>();
    auto isError = std::make_shared<bool>(false);
    r->conn->enqueue(
        {command},
        [reply, isError](const QString &, const QString &rep, bool error) {
            *reply = rep;
            *isError = error;
        },
        [fn, reply, isError](bool ok, const QString &error) { fn(ok ? *reply : (reply->isEmpty() ? error : *reply), !ok || *isError); });
}

void readEvents(const std::shared_ptr<DirectorRead> &r)
{
    if (r->result.directors.isEmpty()) {
        r->result.ok = true;
        r->finish();
        return;
    }
    r->pending = int(r->result.directors.size());
    for (int di = 0; di < r->result.directors.size(); ++di) {
        const QString h = r->result.directors[di].handle;
        ask(r, h + QStringLiteral("*EVENT GET"), [r, di, h](const QString &reply, bool error) {
            const int n = error ? 0 : parseEventCount(reply);
            if (n == 0) {
                if (--r->pending == 0) {
                    r->result.ok = true;
                    r->finish();
                }
                return;
            }
            auto left = std::make_shared<int>(n);
            auto names = std::make_shared<QList<std::pair<QString, QString>>>(n);
            for (int i = 0; i < n; ++i)
                ask(r, QStringLiteral("%1*EVENT_CHANNEL*KEYN*%2*DATA GET").arg(h).arg(i), [r, di, i, left, names](const QString &rep, bool err) {
                    QString name, type;
                    if (!err && parseEventKey(rep, &name, &type))
                        (*names)[i] = {name, type};
                    if (--*left > 0)
                        return;
                    DirectorInfo &d = r->result.directors[di];
                    for (const auto &[nm, ty] : std::as_const(*names)) {
                        if (nm.isEmpty())
                            continue;
                        if (ty == QLatin1String("STOP") || ty == QLatin1String("LOCAL_STOP"))
                            d.stops << nm;
                        else if (ty == QLatin1String("TAG"))
                            d.tags << nm;
                    }
                    if (--r->pending == 0) {
                        r->result.ok = true;
                        r->finish();
                    }
                });
        });
    }
}

// Several commands as one job (no other job between them); `fn(replies, error)` with
// the replies so far and the first error (an ERROR reply or the transport's reason).
template<typename R>
void askAll(const std::shared_ptr<R> &r, const QStringList &commands, std::function<void(const QStringList &replies, const QString &error)> fn)
{
    if (!r->conn) {
        r->fail(QStringLiteral("the renderer went away"));
        return;
    }
    auto replies = std::make_shared<QStringList>();
    r->conn->enqueue(
        commands, [replies](const QString &, const QString &rep, bool) { *replies << rep; },
        [fn, replies](bool ok, const QString &error) { fn(*replies, ok ? QString() : error); });
}

} // namespace

QList<TreeNode> parseTree(const QString &reply)
{
    QList<TreeNode> out;
    QHash<QString, QStringList> namesOf; // index path → name path
    qsizetype i = 0;
    const qsizetype n = reply.size();
    while (i < n) {
        if (reply.at(i) != u'{') {
            ++i;
            continue;
        }
        // One top-level group, with nested braces (the GET_EX property list).
        int depth = 0;
        qsizetype j = i;
        for (; j < n; ++j) {
            if (reply.at(j) == u'{')
                ++depth;
            else if (reply.at(j) == u'}' && --depth == 0)
                break;
        }
        const QString group = reply.mid(i + 1, j - i - 1);
        i = j + 1;
        const qsizetype inner = group.indexOf(u'{');
        const QStringList head = (inner < 0 ? group : group.left(inner)).split(u' ', Qt::SkipEmptyParts);
        if (head.size() < 3)
            continue;
        TreeNode t;
        t.path = head[0];
        t.handle = head[1].startsWith(u'#') ? head[1] : u'#' + head[1];
        t.name = head[2];
        t.depth = int(t.path.count(u'/'));
        const QString parent = t.path.contains(u'/') ? t.path.section(u'/', 0, -2) : QString();
        t.names = namesOf.value(parent) << t.name;
        namesOf.insert(t.path, t.names);
        if (inner >= 0) {
            QString items = group.mid(inner + 1);
            if (items.endsWith(u'}'))
                items.chop(1);
            for (const QString &tok : items.split(u' ', Qt::SkipEmptyParts)) {
                if (const qsizetype f = tok.indexOf(QLatin1String("*FUNCTION*")); f >= 0)
                    t.functions << tok.mid(f + 10);
                else if (tok.startsWith(QLatin1String("GEOM*")))
                    t.hasGeometry = true;
            }
        }
        out << t;
    }
    return out;
}

namespace {

struct TreeRead
{
    QPointer<EngineConnection> conn;
    QPointer<QObject> ctx;
    std::function<void(const SceneTree &)> done;
    SceneTree result;
    bool finished = false;

    void finish()
    {
        if (finished)
            return;
        finished = true;
        if (ctx && done)
            done(result);
    }
    void fail(const QString &error)
    {
        result.ok = false;
        result.error = error;
        finish();
    }
};

struct TemplateReadState
{
    QPointer<EngineConnection> conn;
    QPointer<QObject> ctx;
    std::function<void(const TemplateRead &)> done;
    TemplateRead result;
    QString handle;
    QList<TreeNode> tree; // the object scene's tree (field targets, CT§12.1)
    QString scene;        // as the action stores it
    bool finished = false;

    void finish()
    {
        if (finished)
            return;
        finished = true;
        if (ctx && done)
            done(result);
    }
    void fail(const QString &error)
    {
        result.ok = false;
        result.error = error;
        finish();
    }
};

const QString kTreeEx = QStringLiteral("*TREE GET_EX 1 1 0 1");

// `SCENE LOAD <S>` → `fn(handle)` (PO-20: into memory, on no layer).
template<typename R>
void loadScene(const std::shared_ptr<R> &r, const QString &scene, std::function<void(const QString &handle)> fn)
{
    askAll(r, {QStringLiteral("SCENE LOAD ") + quoteArg(scene)}, [r, fn](const QStringList &replies, const QString &error) {
        const QString h = replies.value(0).trimmed();
        if (!error.isEmpty() || !h.startsWith(u'#')) {
            r->fail(!error.isEmpty() ? error : QStringLiteral("SCENE LOAD answered \"%1\"").arg(h));
            return;
        }
        fn(h);
    });
}

void readTl(const std::shared_ptr<TemplateReadState> &r);

void readFields(const std::shared_ptr<TemplateReadState> &r)
{
    const QString co = controlObjectLocation(r->handle, r->result.controlObject);
    askAll(r, {co + QStringLiteral("*in SET LIST"), co + QStringLiteral("*result GET")}, [r, co](const QStringList &replies, const QString &error) {
        if (!error.isEmpty()) {
            r->fail(error);
            return;
        }
        r->result.fields = parseFieldList(replies.value(1));
        for (TemplateField &f : r->result.fields)
            fieldTarget(f.location, r->tree, &f.target, &f.property);
        if (r->result.fields.isEmpty()) {
            readTl(r);
            return;
        }
        auto left = std::make_shared<int>(int(r->result.fields.size()));
        for (const TemplateField &f : std::as_const(r->result.fields)) {
            const QString id = f.id;
            askAll(r, {co + QStringLiteral("*in SET ON ") + id + QStringLiteral(" GET"), co + QStringLiteral("*result GET")},
                   [r, id, left](const QStringList &replies, const QString &error) {
                       if (error.isEmpty() && replies.size() == 2)
                           r->result.values.insert(id, unwrapFieldValue(replies.at(1)));
                       if (--*left == 0)
                           readTl(r);
                   });
        }
    });
}


// CT§12.1: the layer director's events, one KEYN read per event.
void readTlEvents(const std::shared_ptr<TemplateReadState> &r, const QString &director)
{
    askAll(r, {director + QStringLiteral("*EVENT GET")}, [r, director](const QStringList &replies, const QString &error) {
        const int n = error.isEmpty() ? parseEventCount(replies.value(0)) : 0;
        if (n == 0) {
            r->result.ok = true;
            r->finish();
            return;
        }
        QStringList cmds;
        for (int i = 0; i < n; ++i)
            cmds << QStringLiteral("%1*EVENT_CHANNEL*KEYN*%2*DATA GET").arg(director).arg(i);
        askAll(r, cmds, [r](const QStringList &replies, const QString &) {
            QList<tl::Event> events;
            for (const QString &rep : replies) {
                tl::Event e;
                if (parseEventKeyFull(rep, &e.name, &e.time, &e.type) && !e.name.isEmpty())
                    events << e;
            }
            std::stable_sort(events.begin(), events.end(), [](const tl::Event &a, const tl::Event &b) { return a.time < b.time; });
            r->result.tl.events = events;
            r->result.ok = true;
            r->finish();
        });
    });
}

void readTlMaster(const std::shared_ptr<TemplateReadState> &r)
{
    QString why;
    const QString master = tl::masterPath(r->scene, r->result.tl.background, &why);
    if (master.isEmpty()) {
        r->result.tlError = why;
        r->result.ok = true;
        r->finish();
        return;
    }
    r->result.tl.master = master;
    askAll(r, {QStringLiteral("SCENE LOAD ") + quoteArg(scenePath(master))}, [r, master](const QStringList &replies, const QString &error) {
        const QString h = replies.value(0).trimmed();
        if (!error.isEmpty() || !h.startsWith(u'#')) {
            r->result.tlError = QStringLiteral("the master /%1 could not be loaded: %2").arg(master, error.isEmpty() ? h : error);
            r->result.ok = true;
            r->finish();
            return;
        }
        askAll(r, {h + kTreeEx, h + QStringLiteral("*STAGE GET_ALL_DIRECTORS")}, [r](const QStringList &replies, const QString &error) {
            if (!error.isEmpty()) {
                r->result.tlError = error;
                r->result.ok = true;
                r->finish();
                return;
            }
            for (const TreeNode &t : parseTree(replies.value(0)))
                if (t.functions.contains(QLatin1String("Toggle")) && !r->result.tl.layers.contains(t.name))
                    r->result.tl.layers << t.name;
            QString director;
            for (const DirectorInfo &d : parseAllDirectors(replies.value(1)))
                if (d.depth == 0 && d.name == r->result.tl.layer) {
                    director = d.handle;
                    break;
                }
            if (director.isEmpty()) {
                r->result.ok = true;
                r->finish();
                return;
            }
            readTlEvents(r, director);
        });
    });
}

void readTl(const std::shared_ptr<TemplateReadState> &r)
{
    const QString co = controlObjectLocation(r->handle, r->result.controlObject);
    QStringList cmds;
    for (const char *p : {"trio_loadable", "layer", "state", "background", "cancel_continues", "description"})
        cmds << co + QStringLiteral("*") + QLatin1String(p) + QStringLiteral(" GET");
    askAll(r, cmds, [r](const QStringList &replies, const QString &error) {
        if (error.isEmpty() && replies.size() >= 6 && !replies.at(5).startsWith(QLatin1String("ERROR")))
            r->result.description = replies.at(5).trimmed();
        if (!error.isEmpty() || replies.size() < 5 || replies.at(0).trimmed() != QLatin1String("1")) {
            r->result.ok = true; // not a TL template (or an engine without these parameters)
            r->finish();
            return;
        }
        tl::Info &i = r->result.tl;
        i.on = true;
        i.layer = replies.at(1).trimmed();
        i.state = replies.at(2).trimmed();
        i.background = replies.at(3).trimmed();
        i.cancelContinues = replies.at(4).trimmed() == QLatin1String("1");
        readTlMaster(r);
    });
}
} // namespace

void readTree(EnginePool *pool, const QString &scene, const QString &layer, QObject *ctx,
              std::function<void(const SceneTree &)> done)
{
    auto r = std::make_shared<TreeRead>();
    r->ctx = ctx;
    r->done = std::move(done);
    QString why;
    r->conn = queryEngine(pool, &why);
    if (!r->conn) {
        r->fail(why);
        return;
    }
    r->result.engine = r->conn->def().name;
    const auto list = [r](const QString &source) {
        r->result.source = source;
        askAll(r, {source + kTreeEx}, [r](const QStringList &replies, const QString &error) {
            if (!error.isEmpty()) {
                r->fail(error);
                return;
            }
            r->result.nodes = parseTree(replies.value(0));
            r->result.ok = true;
            r->finish();
        });
    };
    const QString s = scenePath(scene);
    if (s.isEmpty()) {
        list(QStringLiteral("RENDERER*") + (layerWords().contains(layer) ? layer : QStringLiteral("MAIN_LAYER")));
        return;
    }
    loadScene(r, s, list);
}

void readTemplate(EnginePool *pool, const QString &scene, const QStringList &controlObject, QObject *ctx,
                  std::function<void(const TemplateRead &)> done)
{
    auto r = std::make_shared<TemplateReadState>();
    r->ctx = ctx;
    r->done = std::move(done);
    QString why;
    r->conn = queryEngine(pool, &why);
    if (!r->conn) {
        r->fail(why);
        return;
    }
    r->result.engine = r->conn->def().name;
    const QString s = scenePath(scene);
    if (s.isEmpty()) {
        r->fail(QStringLiteral("no scene"));
        return;
    }
    r->scene = scene;
    loadScene(r, s, [r, controlObject](const QString &h) {
        r->handle = h;
        askAll(r, {h + kTreeEx}, [r, controlObject](const QStringList &replies, const QString &error) {
            if (!error.isEmpty()) {
                r->fail(error);
                return;
            }
            r->tree = parseTree(replies.value(0));
            if (!controlObject.isEmpty()) {
                r->result.controlObject = controlObject;
                readFields(r);
                return;
            }
            for (const TreeNode &t : std::as_const(r->tree))
                if (t.functions.contains(QLatin1String("ControlObject"))) {
                    r->result.controlObject = t.names;
                    break;
                }
            if (r->result.controlObject.isEmpty()) {
                r->fail(QStringLiteral("the scene has no ControlObject"));
                return;
            }
            readFields(r);
        });
    });
}

void readDirectors(EnginePool *pool, const QString &scene, const QString &layer, QObject *ctx,
                   std::function<void(const DirectorList &)> done)
{
    auto r = std::make_shared<DirectorRead>();
    r->ctx = ctx;
    r->done = std::move(done);
    QString why;
    r->conn = queryEngine(pool, &why);
    if (!r->conn) {
        r->fail(why);
        return;
    }
    r->result.engine = r->conn->def().name;
    const auto listDirectors = [r](const QString &source) {
        r->result.source = source;
        ask(r, source + QStringLiteral("*STAGE GET_ALL_DIRECTORS"), [r](const QString &reply, bool error) {
            if (error) {
                r->fail(reply);
                return;
            }
            r->result.directors = parseAllDirectors(reply);
            readEvents(r);
        });
    };
    const QString s = scenePath(scene);
    if (s.isEmpty()) {
        listDirectors(QStringLiteral("RENDERER*") + (layer.isEmpty() ? QStringLiteral("MAIN_LAYER") : layer));
        return;
    }
    // PO-20: into memory only; the layers are not touched.
    ask(r, QStringLiteral("SCENE LOAD ") + quoteArg(s), [r, listDirectors](const QString &reply, bool error) {
        const QString h = reply.trimmed();
        if (error || !h.startsWith(u'#')) {
            r->fail(error ? reply : QStringLiteral("SCENE LOAD answered \"%1\"").arg(h));
            return;
        }
        listDirectors(h);
    });
}

void applyTemplateRead(Action &a, const TemplateRead &r)
{
    if (containerNames(a, "controlObject").isEmpty())
        setContainerNames(a, r.controlObject, "controlObject");
    const QHash<QString, QString> old = templateValues(a);
    QJsonObject values;
    for (const TemplateField &f : r.fields) {
        if (old.contains(f.id))
            values.insert(f.id, old.value(f.id));
        else if (r.values.contains(f.id))
            values.insert(f.id, r.values.value(f.id));
    }
    a.data.insert(QStringLiteral("values"), values);
    setTemplateFields(a, r.fields);
    setTemplateDefaults(a, r.values);
    if (r.tl.on)
        tl::setInfo(a, r.tl);
    else
        tl::clearInfo(a);
}

QString templateReadStatus(const TemplateRead &r)
{
    QString s = r.fields.isEmpty() ? QStringLiteral("The ControlObject %1 has no fields (%2).").arg(containerPathText(r.controlObject), r.engine)
                                   : QStringLiteral("%1 field%2 of %3 read from %4.")
                                         .arg(r.fields.size())
                                         .arg(r.fields.size() == 1 ? "" : "s")
                                         .arg(containerPathText(r.controlObject), r.engine);
    if (r.tl.on && !r.tlError.isEmpty())
        s += QStringLiteral(" Transition Logic: ") + r.tlError;
    return s;
}

QString tlStatusHtml(const Action &a)
{
    if (!tl::isTlTemplate(a))
        return {};
    const tl::Info i = tl::info(a);
    QString s = QStringLiteral("<b>Transition Logic</b>: layer <b>%1</b>, state <b>%2</b>, master /%3")
                    .arg(i.layer.toHtmlEscaped(), i.state.toHtmlEscaped(), i.master.toHtmlEscaped());
    if (i.cancelContinues)
        s += QStringLiteral(", continues filtered");
    const QStringList p = tl::problems(i);
    for (const QString &x : p)
        s += QStringLiteral("<br><span style=\"color:#e0a040\">%1</span>").arg(x.toHtmlEscaped());
    int untargeted = 0;
    const QHash<QString, QString> values = templateValues(a);
    for (const TemplateField &f : templateFields(a))
        if (values.contains(f.id) && (f.target.isEmpty() || f.property.isEmpty()))
            ++untargeted;
    if (untargeted)
        s += QStringLiteral("<br><span style=\"color:#e0a040\">%1 field%2 cannot be set in the loaded object (no container)</span>")
                 .arg(untargeted)
                 .arg(untargeted == 1 ? "" : "s");
    return s;
}

} // namespace obc::control
