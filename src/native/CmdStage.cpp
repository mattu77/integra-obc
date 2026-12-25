// NC§17 (stage: directors, events, rows), §18 (playback) — animation-commands.md A§2, §3, §6, §7, §8.
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Props.h"
#include "Stage.h"

#include "codec/LiveChannels.h"
#include "Templates.h"

#include <cmath>

namespace obc::native {

using namespace el;
using stage::DirNode;

namespace {

const QStringList &eventTypes()
{
    // 05C7 codes [I]: STOP 0, TAG 1, NEXT_SCENE 2, PAUSE 3, LOCAL_STOP 4.
    static const QStringList t{QStringLiteral("STOP"), QStringLiteral("TAG"), QStringLiteral("NEXT_SCENE"), QStringLiteral("PAUSE"),
                               QStringLiteral("LOCAL_STOP")};
    return t;
}
const QStringList &eventDirections()
{
    static const QStringList d{QString(), QStringLiteral("BOTH"), QStringLiteral("NORMAL"), QStringLiteral("REVERSE")}; // 05B8 [I]
    return d;
}

} // namespace

Element *eventList(Element *dir)
{
    return path(dir, {0x042A, 0x02CE, 0x02AE});
}

// A director entry (042F) from the parts scene's "Main", without its events.
Element newDirectorEntry(Runtime &rt, const QString &name)
{
    Element entry(0x042F);
    if (const Element *root = rt.templates().partsRoot(QStringLiteral("parts_v4")))
        if (const Element *list = path(root, {0x0690, 0x0740, 0x0740, 0x0744}))
            for (const Element &e : list->children)
                if (e.id == 0x042F && getString(path(&e, {0x0429, 0x0422})) == QLatin1String("Main"))
                    entry = e;
    if (Element *ev = eventList(kid(&entry, 0x0429))) {
        ev->children.clear();
        ev->parts.clear();
        ev->setPayload(u32Bytes(0));
    }
    setString(path(&entry, {0x0429, 0x0422}), name);
    return entry;
}

const Element *eventTemplate(Runtime &rt)
{
    if (const Element *root = rt.templates().partsRoot(QStringLiteral("parts_v4")))
        if (const Element *list = path(root, {0x0690, 0x0740, 0x0740, 0x0744}))
            for (const Element &e : list->children)
                if (e.id == 0x042F && getString(path(&e, {0x0429, 0x0422})) == QLatin1String("Main"))
                    if (const Element *ev = path(&e, {0x0429, 0x042A, 0x02CE, 0x02AE}); ev && !ev->children.empty())
                        return &ev->children.front();
    return nullptr;
}

namespace {

QString eventTypeName(const Element *ev)
{
    const quint32 t = getU32(kid(ev, 0x05C7));
    return t < quint32(eventTypes().size()) ? eventTypes()[int(t)] : QStringLiteral("-1");
}

int eventCode(const Element *ev)
{
    const quint32 t = getU32(kid(ev, 0x05C7));
    return t == 4 ? 0 : (t > 4 ? -1 : int(t));
}

} // namespace

// The stage rows of GET ALL (A§2.1), with their row numbers.
struct StageRow {
    QString path, cls, name;
    Handle handle = 0;
    int open = -1;
    bool director = false;
    Handle channel = 0; // for channel rows
};

// The actor row of a channel owner (A§2.1 field 2–4): a container, or a
// scene camera ("Rendercamera", "Camera<n>"), scene light ("LIGHT") or the
// scene ("SCENE") [I: light and scene row names].
static void actorRow(Runtime &rt, Scene &s, const Container &k, QString *cls, Handle *handle, QString *name)
{
    if (k.actor.isEmpty()) {
        *cls = QStringLiteral("CONTAINER");
        *handle = k.handle;
        *name = getString(kid(&k.get().el, 0x0317));
    } else if (k.actor.startsWith(QLatin1String("CAMERA"))) {
        const int n = k.actor.mid(6).toInt();
        *cls = QStringLiteral("Rendercamera");
        *handle = s.cameras.value(n - 1);
        *name = QStringLiteral("Camera%1").arg(n);
    } else if (k.actor.startsWith(QLatin1String("LIGHT"))) {
        const int n = k.actor.mid(5).toInt();
        *cls = QStringLiteral("LIGHT");
        *handle = s.lights.value(n - 1);
        *name = QStringLiteral("Light%1").arg(n);
    } else if (k.actor.startsWith(QLatin1String("GFX"))) {
        // A GFX channel (GFX§2.7 [V]: `CVGfxChannel #h "GFX 2"`).
        const int n = k.actor.mid(3).toInt();
        *cls = QStringLiteral("CVGfxChannel");
        *handle = rt.mediaChannelHandle(s.handle, codec::pictureOf(codec::MediaKind::Gfx, n));
        *name = QStringLiteral("GFX %1").arg(n);
    } else if (bool clip = false; const int n = stage::mediaActorChannel(k.actor, &clip)) {
        // A Live / Clip channel (CL§4.1 [V]: `CVClipInChannel #h "Clip 1"`; Live by analogy [I]).
        *cls = clip ? QStringLiteral("CVClipInChannel") : QStringLiteral("CVLiveInChannel");
        *handle = rt.mediaChannelHandle(s.handle, codec::pictureOf(clip ? codec::MediaKind::Clip : codec::MediaKind::Live, n));
        *name = (clip ? QStringLiteral("Clip %1") : QStringLiteral("Live %1")).arg(n);
    } else {
        *cls = QStringLiteral("SCENE");
        *handle = s.handle;
        *name = s.name;
    }
}

static QList<StageRow> stageRows(Runtime &rt, Scene &s)
{
    QList<StageRow> rows;
    const QList<DirNode> tree = stage::directors(s);
    // Every channel once, grouped by director path (one walk of the scene).
    QHash<QString, QList<stage::ChannelRef>> byDirector;
    for (const stage::ChannelRef &c : stage::channelsOf(rt, s, QString()))
        byDirector[stage::channelDirector(c.channel)].append(c);
    QSet<Handle> mergedDirectors;
    for (Container *k : rt.preorder(s, true))
        if (const Handle m = k->get().mergedDirector)
            mergedDirectors.insert(m);
    int insideMerged = 0;
    // A channel row, then the rows of its sub-channels (a split channel, S§12.3): open 1 on the
    // parent, and the sub rows' last path index is a running number over the reply
    // (`0/1/0/7` [V fbx-import commands.log]; per reply or per director [I]).
    int subRow = 0;
    auto channelRow = [&](const stage::ChannelRef &c, const QString &path) {
        StageRow cr;
        cr.path = path;
        cr.cls = stage::channelClassName(c.channel);
        cr.handle = cr.channel = c.id ? c.id->handle : 0;
        cr.name = stage::channelName(c.channel);
        const QList<Element *> subs = c.id ? stage::subChannels(c.channel) : QList<Element *>{};
        if (!subs.isEmpty() && !c.id->subs.isEmpty())
            cr.open = 1;
        rows.append(cr);
        for (int j = 0; j < subs.size() && j < c.id->subs.size(); ++j) {
            StageRow sr;
            sr.path = path + u'/' + QString::number(subRow++);
            sr.cls = stage::channelClassName(subs[j]);
            sr.handle = sr.channel = c.id->subs[j].handle;
            sr.name = stage::channelName(subs[j]);
            rows.append(sr);
        }
    };
    std::function<void(const DirNode &)> walk = [&](const DirNode &d) {
        StageRow dr;
        dr.path = d.path;
        dr.cls = QStringLiteral("CDirectorTree");
        dr.handle = d.handle;
        dr.name = getString(kid(d.dir, 0x0422));
        dr.director = true;
        const qsizetype at = rows.size();
        rows.append(dr);
        int child = 0;
        // Actors: containers with channels in this director, in tree order.
        const QList<stage::ChannelRef> chans = byDirector.value(d.path);
        // MS§3.4 rule 3: no rows below the directors of a merged geometry.
        if (Element *actions = insideMerged > 0 ? nullptr : kid(d.dir, 0x042B)) {
            const QList<ActionId> &ids = stage::actionIds(rt, s, d);
            int index = 0;
            for (Element &a : actions->children)
                if (a.id == 0x02CB) {
                    StageRow ar;
                    ar.path = d.path + u'/' + QString::number(child++);
                    ar.cls = QStringLiteral("CChannelAction");
                    ar.handle = ids.value(index++).handle;
                    ar.name = getString(kid(&a, 0x02B1));
                    rows.append(ar);
                }
        }
        // MS§3.4 rule 3: the channels of a merged geometry's containers are not listed.
        QList<Container *> actors;
        for (const stage::ChannelRef &c : chans)
            if (!actors.contains(c.container) && !rt.innerOwner(*c.container))
                actors.append(c.container);
        // The Live / Clip channels are actors under a scene row (CL§4.1 [V]); their channels by name.
        QList<Container *> media;
        for (Container *k : actors)
            if (stage::mediaActorChannel(k->actor))
                media.append(k);
        if (!media.isEmpty()) {
            StageRow sr;
            sr.path = d.path + u'/' + QString::number(child++);
            sr.cls = QStringLiteral("SCENE");
            sr.handle = s.handle;
            sr.name = s.name.isEmpty() ? QStringLiteral("Scene") : s.name;
            sr.open = 1;
            rows.append(sr);
            int mi = 0;
            for (Container *k : std::as_const(media)) {
                StageRow ar;
                ar.path = sr.path + u'/' + QString::number(mi++);
                actorRow(rt, s, *k, &ar.cls, &ar.handle, &ar.name);
                ar.open = 1;
                rows.append(ar);
                QList<stage::ChannelRef> own;
                for (const stage::ChannelRef &c : chans)
                    if (c.container == k)
                        own.append(c);
                std::stable_sort(own.begin(), own.end(), [](const stage::ChannelRef &a, const stage::ChannelRef &b) {
                    return stage::channelName(a.channel) < stage::channelName(b.channel);
                });
                int ci = 0;
                for (const stage::ChannelRef &c : std::as_const(own)) {
                    channelRow(c, ar.path + u'/' + QString::number(ci++));
                }
            }
        }
        for (Container *k : actors) {
            if (stage::mediaActorChannel(k->actor))
                continue;
            StageRow ar;
            ar.path = d.path + u'/' + QString::number(child++);
            actorRow(rt, s, *k, &ar.cls, &ar.handle, &ar.name);
            ar.open = 1;
            rows.append(ar);
            int sub = 0;
            // Channels on the actor itself first, then sub-objects (GEOM_PLUGIN, ALPHA, functions, shader).
            QList<QString> subOwners;
            for (const stage::ChannelRef &c : chans) {
                if (c.container != k)
                    continue;
                // A§4.3: a material definition's channels sit directly under the container.
                if (c.owner == QLatin1String("TRANSFORMATION") || c.owner.isEmpty() || c.owner == QLatin1String("MATERIAL_DEFINITION")) {
                    channelRow(c, ar.path + u'/' + QString::number(sub++));
                } else if (!subOwners.contains(c.owner)) {
                    subOwners.append(c.owner);
                }
            }
            static const QStringList order{QStringLiteral("GEOM"), QStringLiteral("TEXTURE"), QStringLiteral("ALPHA"), QStringLiteral("SHADER")};
            std::stable_sort(subOwners.begin(), subOwners.end(), [](const QString &a, const QString &b) {
                const int ia = order.indexOf(a) < 0 ? 99 : int(order.indexOf(a)), ib = order.indexOf(b) < 0 ? 99 : int(order.indexOf(b));
                return ia < ib;
            });
            for (const QString &owner : subOwners) {
                StageRow sr;
                sr.path = ar.path + u'/' + QString::number(sub++);
                sr.open = 1;
                if (owner == QLatin1String("GEOM")) {
                    sr.cls = QStringLiteral("GEOM_PLUGIN");
                    sr.handle = k->get().objects.value(QStringLiteral("GEOM_PLUGIN"));
                    sr.name = model::geometryPluginName(&k->get().el);
                } else if (owner == QLatin1String("ALPHA")) {
                    sr.cls = QStringLiteral("ALPHA");
                    sr.handle = k->get().objects.value(QStringLiteral("ALPHA"));
                    sr.name = QStringLiteral("Alpha");
                } else if (owner == QLatin1String("TEXTURE") || owner == QLatin1String("WINDOW_MASK") || owner == QLatin1String("EXPERT")) {
                    sr.cls = owner;
                    sr.handle = k->get().objects.value(owner);
                    sr.name = owner == QLatin1String("TEXTURE") ? QStringLiteral("Texture")
                              : owner == QLatin1String("EXPERT") ? QStringLiteral("Expert") : QStringLiteral("Window Mask");
                } else if (owner == QLatin1String("LIGHT")) {
                    sr.cls = v4LightClassName(model::slotObjectClass(const_cast<Element *>(&k->get().el), 3));
                    sr.handle = k->get().objects.value(owner);
                    sr.name = sr.cls;
                } else if (owner == QLatin1String("SCRIPT")) {
                    // A script instance with animated parameters (VR§5.3, c05).
                    sr.cls = QStringLiteral("FUNC_PLUGIN");
                    sr.handle = k->get().objects.value(QStringLiteral("SCRIPT*INSTANCE"));
                    // Named by SCRIPT*PLUGIN*NAME (VSG§1.4, a06: "sgname").
                    const QString n = getString(kid(path(const_cast<Element *>(&k->get().el), {0x0700, 0x0700, 0x0704, 0x0704}), 0x070D));
                    sr.name = n.isEmpty() ? QStringLiteral("Script") : n;
                } else {
                    sr.cls = owner.startsWith(QLatin1String("FUNCTION*")) ? QStringLiteral("FUNCTION_PLUGIN") : QStringLiteral("SHADER_PLUGIN");
                    sr.handle = k->get().objects.value(owner);
                    sr.name = owner.section(u'*', 1);
                }
                rows.append(sr);
                int n = 0;
                for (const stage::ChannelRef &c : chans) {
                    if (c.container != k || c.owner != owner)
                        continue;
                    channelRow(c, sr.path + u'/' + QString::number(n++));
                }
            }
        }
        // A merged director is created collapsed (MS§3.4): its rows show when it is opened.
        const bool mergedOne = mergedDirectors.contains(d.handle) || insideMerged > 0;
        const bool closed = mergedOne && s.side.value(QStringLiteral("DIRECTOR*%1*OPEN").arg(d.handle), QStringLiteral("1")) == QLatin1String("0");
        if (closed && !d.children.isEmpty()) {
            rows[at].open = 0;
            return;
        }
        insideMerged += mergedOne ? 1 : 0;
        for (int c : d.children) {
            ++child;
            walk(tree[c]);
        }
        insideMerged -= mergedOne ? 1 : 0;
        rows[at].open = rows.size() > at + 1 ? 1 : -1;
    };
    if (!tree.isEmpty())
        for (int c : tree.first().children)
            walk(tree[c]);
    return rows;
}

int stageRowOf(Runtime &rt, Scene &s, Handle h)
{
    const QList<StageRow> rows = stageRows(rt, s);
    for (int i = 0; i < rows.size(); ++i)
        if (rows[i].handle == h)
            return i;
    return -1;
}

Reply Commands::stageObject(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const QString S = loc(s.handle);
    QList<DirNode> tree = stage::directors(s);

    // Director addressing below the stage (A§3.2).
    if (!steps.isEmpty()) {
        const DirNode *d = nullptr;
        int used = 0;
        if (steps.first() == QLatin1String("DIRECTOR") && steps.size() >= 2) {
            const QString t = steps[1];
            if (t.startsWith(u'#'))
                d = stage::director(tree, handleOf(t));
            else if (t.startsWith(u'$'))
                d = stage::directorByName(tree, t.mid(1));
            else if (t.startsWith(u'/'))
                d = stage::directorByPath(tree, t.mid(1));
            else
                d = stage::directorByName(tree, t); // STAGE*DIRECTOR*<name> (PO-61, controllers)
            used = 2;
        } else if (steps.first().startsWith(u'$')) {
            d = stage::directorByName(tree, steps.first().mid(1));
            used = 1;
        }
        if (used) {
            if (!d)
                return fail(why::invalidLocation());
            ParsedCommand dd = c;
            dd.steps = QStringList{loc(d->handle)} + steps.mid(used);
            return directorObject(s, d->handle, dd, 1);
        }
    }

    if (steps.isEmpty()) {
        if (get && c.args.value(0) == QLatin1String("ALL")) {
            // The Stage poll (NF§4) re-reads this every second: the reply is reused
            // until the scene's content changes (evaluated values do not count).
            const QByteArray key = QByteArray::number(s.revision) + ':' + QByteArray::number(s.contentRevision) + ':'
                                   + QByteArray::number(s.markedChannel);
            if (key == s.stageAllKey)
                return ok(s.stageAll);
            QString out;
            const QList<StageRow> rows = stageRows(m_rt, s);
            out.reserve(rows.size() * 48);
            for (int i = 0; i < rows.size(); ++i) {
                // `{ <path> <class> #h "<name>" <open> 0 <row> <mark> <0|{}> } ` (A§2.1),
                // appended piece by piece (a stage poll, NF§4).
                const StageRow &r = rows[i];
                const int mark = r.channel && r.channel == s.markedChannel ? 1 : 0;
                out += QLatin1String("{ ");
                out += r.path;
                out += u' ';
                out += r.cls;
                out += QLatin1String(" #");
                out += QString::number(r.handle);
                out += QLatin1String(" \"");
                out += r.name;
                out += QLatin1String("\" ");
                out += QString::number(r.open);
                out += QLatin1String(" 0 ");
                out += QString::number(i);
                out += u' ';
                out += QString::number(mark);
                out += r.director ? QLatin1String(" 0 } ") : QLatin1String(" {} } ");
            }
            s.stageAllKey = key;
            s.stageAll = out;
            return ok(out);
        }
        if (get && c.args.value(0) == QLatin1String("DIRECTOR_TREE")) {
            QString out;
            const QList<StageRow> rows = stageRows(m_rt, s);
            for (int i = 0; i < rows.size(); ++i)
                if (rows[i].director)
                    out += QStringLiteral("{ %1 #%2 \"%3\" %4 %5 0 0 } ").arg(rows[i].path).arg(rows[i].handle).arg(rows[i].name).arg(rows[i].open).arg(i);
            return ok(out);
        }
        if (v == QLatin1String("GET_ALL_DIRECTORS") || v == QLatin1String("GET_TOPLEVEL_DIRECTORS")) {
            QString out;
            for (const DirNode &d : tree)
                if (d.depth > 0 && (v == QLatin1String("GET_ALL_DIRECTORS") || d.depth == 1))
                    out += QStringLiteral("{#%1 %2 %3} ").arg(d.handle).arg(d.path, d.namePath);
            return ok(out);
        }
        if (v == QLatin1String("ADD")) {
            // ST-04: a top-level director, the name stored literally.
            stage::EditTree t = stage::editTree(s);
            stage::EditTree::Node n;
            n.entry = newDirectorEntry(m_rt, fmt::engineString(c.raw));
            n.id.handle = m_rt.allocate(Obj::Director, s.handle);
            t.nodes.append(n);
            t.nodes[0].children.append(int(t.nodes.size()) - 1);
            stage::commitTree(m_rt, s, t);
            return ok();
        }
        if (v == QLatin1String("DELETE_DIRECTOR")) {
            const DirNode *d = stage::director(tree, handleOf(c.args.value(0)));
            if (!d)
                return fail(why::invalidLocation());
            // Its channels (in every container), events and sub-directors (ST-05).
            QList<int> doomed{d->index};
            for (int i = 0; i < doomed.size(); ++i)
                doomed += tree[doomed[i]].children;
            QSet<QString> paths;
            for (int i : doomed)
                paths.insert(tree[i].path);
            removeChannels(s, paths);
            stage::EditTree t = stage::editTree(s);
            for (int i : doomed) {
                m_rt.release(t.nodes[i].id.handle);
                for (Handle e : t.nodes[i].id.events)
                    m_rt.release(e);
                s.runs.remove(t.nodes[i].id.handle);
            }
            // Remove the subtree from its parent; renumber the indices.
            QList<stage::EditTree::Node> kept;
            QHash<int, int> remap;
            for (int i = 0; i < t.nodes.size(); ++i)
                if (!doomed.contains(i)) {
                    remap.insert(i, int(kept.size()));
                    kept.append(t.nodes[i]);
                }
            for (stage::EditTree::Node &n : kept) {
                QList<int> ch;
                for (int x : n.children)
                    if (remap.contains(x))
                        ch << remap.value(x);
                n.children = ch;
            }
            t.nodes = kept;
            stage::commitTree(m_rt, s, t);
            return ok();
        }
        if (v == QLatin1String("COPY_DIRECTOR")) {
            // ST-06: source, destination, where, copy-channels flag, name (A§3.1).
            const DirNode *src = stage::director(tree, handleOf(c.args.value(0)));
            const DirNode *dst = stage::director(tree, handleOf(c.args.value(1)));
            if (!src || !dst)
                return fail(why::invalidLocation());
            const QString where = c.args.value(2).toUpper();
            const bool withChannels = c.args.value(3) == QLatin1String("1");
            const QString name = c.args.value(4);
            const QString srcPath = src->path;
            stage::EditTree t = stage::editTree(s);
            stage::EditTree::Node n;
            n.entry = t.nodes[src->index].entry;
            setString(path(&n.entry, {0x0429, 0x0422}), name);
            n.id.handle = m_rt.allocate(Obj::Director, s.handle);
            for (int i = 0; i < t.nodes[src->index].id.events.size(); ++i)
                n.id.events.append(m_rt.allocate(Obj::Event, s.handle, n.id.handle));
            t.nodes.append(n);
            const int ni = int(t.nodes.size()) - 1;
            if (where == QLatin1String("UNDER")) {
                t.nodes[dst->index].children.append(ni);
            } else {
                QList<int> &sib = t.nodes[dst->parent < 0 ? 0 : dst->parent].children;
                const qsizetype at = sib.indexOf(dst->index);
                sib.insert(where == QLatin1String("BEFORE") ? at : at + 1, ni);
            }
            const Handle nh = n.id.handle;
            stage::commitTree(m_rt, s, t);
            if (withChannels) {
                const QList<DirNode> now = stage::directors(s);
                const DirNode *nd = stage::director(now, nh);
                // The source's path may have moved (an insert BEFORE it): find it by handle.
                const DirNode *srcNow = stage::director(now, handleOf(c.args.value(0)));
                if (nd && srcNow)
                    copyChannels(s, srcNow->path, nd->path);
            }
            Q_UNUSED(srcPath);
            return ok(loc(nh));
        }
        if (v == QLatin1String("OBC_MOVE_DIRECTOR")) {
            // OBC command: `OBC_MOVE_DIRECTOR #src #dst UNDER|BEFORE|AFTER` moves a director with its
            // sub-directors, channels and handles (Toggle places a loaded object's directors, TL§1.6).
            const DirNode *src = stage::director(tree, handleOf(c.args.value(0)));
            const DirNode *dst = stage::director(tree, handleOf(c.args.value(1)));
            const QString where = c.args.value(2).toUpper();
            if (!src || !dst || src->depth == 0 || (dst->depth == 0 && where != QLatin1String("UNDER")))
                return fail(why::invalidLocation());
            if (where != QLatin1String("UNDER") && where != QLatin1String("BEFORE") && where != QLatin1String("AFTER"))
                return fail(why::arguments());
            for (int p = dst->index; p > 0; p = tree[p].parent)
                if (p == src->index)
                    return fail(why::invalidLocation()); // into itself
            stage::EditTree t = stage::editTree(s);
            for (stage::EditTree::Node &n : t.nodes)
                n.children.removeAll(src->index);
            if (where == QLatin1String("UNDER")) {
                t.nodes[dst->index].children.append(src->index);
            } else {
                QList<int> &sib = t.nodes[dst->parent < 0 ? 0 : dst->parent].children;
                const qsizetype at = sib.indexOf(dst->index);
                sib.insert(where == QLatin1String("BEFORE") ? at : at + 1, src->index);
            }
            stage::commitTree(m_rt, s, t);
            return ok();
        }
        if (v == QLatin1String("SET_CURRENT")) {
            ParsedCommand d = ParsedCommand::parse(S + QStringLiteral("*STAGE*CURRENT_DIRECTOR SET ") + c.raw);
            return stageObject(s, d, first);
        }
        if (v == QLatin1String("SET_KEY"))
            return setKey(s, c);
        if (v == QLatin1String("CONVERT_GLOBAL_TO_OBJECT") || v == QLatin1String("CONVERT_OBJECT_TO_GLOBAL")) {
            const double t = fmt::time(c.args.value(0), m_rt.fieldRate);
            Container *k = containerOf(c.args.value(1));
            if (!k)
                return fail(why::invalidLocation());
            double off = s.side.value(QStringLiteral("ANIMATION_OFFSET*") + loc(k->handle)).toDouble();
            for (const stage::ChannelRef &ch : stage::channelsOf(m_rt, s, QString()))
                if (ch.container == k) {
                    if (const DirNode *d = stage::directorByPath(tree, stage::channelDirector(ch.channel)))
                        off += stage::offsetChain(tree, *d);
                    break;
                }
            return ok(fmt::shortDouble(v == QLatin1String("CONVERT_GLOBAL_TO_OBJECT") ? t - off : t + off));
        }
        if (v == QLatin1String("START") || v == QLatin1String("STOP") || v == QLatin1String("CONTINUE")
            || (v == QLatin1String("SHOW") && c.args.size() == 1)) {
            // The stage verbs scripts send ("<scene>*STAGE START|CONTINUE", A9) and SHOW <t> (the GFX
            // play controls, gfx-channels.md GFX§7): every top-level director, as its director-level verb.
            for (const DirNode &d : tree)
                if (d.depth == 1) {
                    ParsedCommand dc = ParsedCommand::parse(loc(d.handle) + u' ' + v + (v == QLatin1String("SHOW") ? u' ' + c.args[0] : QString()));
                    directorObject(s, d.handle, dc, 1);
                }
            gfxControlledStage(s, v == QLatin1String("SHOW") ? v + u' ' + c.args[0] : v); // GFX§8.2.6: CONTROLLED_ANIMATION channels follow
            return ok();
        }
        if (v == QLatin1String("SHOW")
            || v == QLatin1String("TO_START") || v == QLatin1String("TO_END") || v.startsWith(QLatin1String("GOTO_"))
            || v == QLatin1String("STOP_SELECTED_DIRECTORS") || v == QLatin1String("START_NOSTOP"))
            return fail(why::notAvailable()); // PB-05 (D): the editor uses director-level commands
        return fail(why::invalidCommand(v));
    }

    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("CStage"));
    if (prop == QLatin1String("TIMELINE*DATA") && get) {
        if (tree.size() <= 1)
            return ok(QStringLiteral("0.0000000000000000 0 1 {All}"));
        return ok(QStringLiteral("0.0000000000000000 0 0 {<None>}"));
    }
    if (prop == QLatin1String("OBC_SELECTED_DIRECTORS")) {
        // OBC only: the directors the playback buttons act on, as the scene stores them (A§3.4 [I]).
        if (get) {
            QStringList out;
            for (const DirNode &d : std::as_const(tree))
                if (d.index > 0 && getU8(kid(d.dir, 0x0426)))
                    out << loc(d.handle);
            return ok(out.join(u' '));
        }
        if (v == QLatin1String("SET")) {
            for (const DirNode &d : std::as_const(tree)) {
                if (d.index == 0)
                    continue;
                const bool on = c.args.contains(loc(d.handle));
                setU8(kid(d.dir, 0x0426), on);
                if (Element *copy = kid(d.dir, 0x043C); copy && copy->payloadSize() >= 5) {
                    QByteArray p = copy->payload();
                    p[4] = char(on);
                    copy->setPayload(p);
                }
            }
            return ok(); // like the editor's selection itself, not a change of the scene
        }
    }
    if (prop == QLatin1String("CURRENT_DIRECTOR") || prop == QLatin1String("DEFAULT_DIRECTOR")) {
        if (get) {
            // X3 (kept): a read on an empty stage creates "Default" (A§2.2).
            if (tree.size() <= 1) {
                ParsedCommand add = ParsedCommand::parse(S + QStringLiteral("*STAGE ADD Default"));
                stageObject(s, add, first);
                tree = stage::directors(s);
            }
            const DirNode *d = stage::director(tree, s.currentDirector);
            if (!d && tree.size() > 1)
                d = &tree[tree.first().children.value(0, 1)];
            return d ? ok(loc(d->handle)) : ok();
        }
        if (v == QLatin1String("SET")) {
            const DirNode *d = stage::director(tree, handleOf(c.args.value(0)));
            if (!d)
                return fail(why::invalidLocation());
            s.currentDirector = d->handle;
            command(QStringLiteral("ANIMATION OBJECT_CHANGED #%1 {CDirectorTree} -1 1").arg(d->handle));
            return ok();
        }
    }
    if (prop == QLatin1String("ANIMATION") && v == QLatin1String("GET_DIRECTOR_DATA"))
        return ok(directorData(s));
    if ((prop == QLatin1String("START_TIME") || prop == QLatin1String("END_TIME") || prop == QLatin1String("DURATION")) && get) {
        double start = 0, end = 0;
        for (const DirNode &d : tree)
            if (d.depth > 0)
                end = std::max(end, stage::directorLength(m_rt, s, d) + stage::offsetChain(tree, d));
        return ok(fmt::shortDouble(prop == QLatin1String("START_TIME") ? start : prop == QLatin1String("END_TIME") ? end : end - start));
    }
    return fail(why::invalidCommand(v));
}

QString Commands::directorData(Scene &s)
{
    // ST-28 (A§2.4) with its omissions: no sub-directors; sub-object channels
    // carry the actor's path and the name of the previous sub-object channel.
    const QList<DirNode> tree = stage::directors(s);
    QString out;
    QString lastSubName;
    int subIndex = 0;
    auto range = [](const QList<double> &t) {
        if (t.size() < 2)
            return QStringLiteral("{}");
        return QStringLiteral("{%1 %2 }").arg(fmt::fixed(*std::min_element(t.begin(), t.end())), fmt::fixed(*std::max_element(t.begin(), t.end())));
    };
    if (tree.isEmpty())
        return out;
    QSet<Handle> mergedDirectors;
    for (Container *k : m_rt.preorder(s, true))
        if (const Handle m = k->get().mergedDirector)
            mergedDirectors.insert(m);
    for (int di : tree.first().children) {
        const DirNode &d = tree[di];
        const bool mergedOne = mergedDirectors.contains(d.handle);
        QList<stage::ChannelRef> chans = stage::channelsOf(m_rt, s, d.path);
        double lo = 1e300, hi = -1e300;
        // MS§3.4: a merged director spans the channels of the directors inside it; none of
        // them is listed.
        QList<stage::ChannelRef> spanned = chans;
        {
            // … and so does a director that hosts one (V:1171).
            QList<QPair<int, bool>> inside;
            for (int ci : d.children)
                inside.append({ci, mergedOne || mergedDirectors.contains(tree[ci].handle)});
            for (int i = 0; i < inside.size(); ++i) {
                const auto [index, merged] = inside[i];
                if (merged)
                    spanned += stage::channelsOf(m_rt, s, tree[index].path);
                for (int ci : tree[index].children)
                    inside.append({ci, merged || mergedDirectors.contains(tree[ci].handle)});
            }
        }
        for (const stage::ChannelRef &c : std::as_const(spanned)) {
            const QList<Element *> ks = stage::keys(c.channel);
            if (ks.size() < 2)
                continue;
            for (Element *k : ks) {
                lo = std::min(lo, stage::keyTime(k));
                hi = std::max(hi, stage::keyTime(k));
            }
        }
        chans.removeIf([&](const stage::ChannelRef &c) { return m_rt.innerOwner(*c.container) != nullptr; });
        QString events;
        if (Element *ev = eventList(d.dir)) {
            const QList<Handle> ids = s.directors.value(d.index).events;
            int i = 0;
            for (Element &e : ev->children)
                events += QStringLiteral("%1 %2 %3 ").arg(ids.value(i++)).arg(fmt::fixedN(stage::keyTime(&e), 14)).arg(eventCode(&e));
        }
        out += QStringLiteral("{ DIRECTOR %1 %6 %2 #%3 %4 {%5} {0.000000 0.000000 } } ")
                   .arg(d.path, getString(kid(d.dir, 0x0422)))
                   .arg(d.handle)
                   .arg(lo <= hi ? QStringLiteral("{%1 %2 }").arg(fmt::fixed(lo), fmt::fixed(hi)) : QStringLiteral("{ }"), events)
                   .arg(mergedOne ? s.side.value(QStringLiteral("DIRECTOR*%1*OPEN").arg(d.handle), QStringLiteral("1")) : QStringLiteral("1"));
        if (Element *actions = kid(d.dir, 0x042B)) {
            const QList<ActionId> &ids = stage::actionIds(m_rt, s, d);
            int index = 0;
            for (Element &a : actions->children)
                if (a.id == 0x02CB) {
                    const QList<Element *> ks = stage::actionKeys(&a);
                    const ActionId id = ids.value(index);
                    double first = 0, last = -1;
                    QString keyList;
                    for (int i = 0; i < ks.size(); ++i) {
                        const double t = stage::keyTime(ks[i]);
                        first = i ? std::min(first, t) : t;
                        last = i ? std::max(last, t) : t;
                        const Element *block = kid(kid(ks[i], 0x05B1), 0x0210);
                        keyList += QStringLiteral("%1 %2 %3 %4 ").arg(id.keys.value(i)).arg(fmt::fixed(t)).arg(block ? getU32(kid(block, 0x0211)) : 0).arg(qint32(getU32(kid(ks[i], 0x05D0))));
                    }
                    out += QStringLiteral("{ ACTION %1/%2 -1 {%3} #%4 {%5 %6 } {%7} {0.000000 } #%8 } ")
                               .arg(d.path).arg(index)
                               .arg(getString(kid(&a, 0x02B1)))
                               .arg(id.handle)
                               .arg(fmt::fixed(first), fmt::fixed(last), keyList)
                               .arg(d.handle);
                    ++index;
                }
        }
        QList<Container *> actors;
        for (const stage::ChannelRef &c : chans)
            if (!actors.contains(c.container))
                actors.append(c.container);
        int ai = 0;
        for (Container *k : actors) {
            const QString ap = d.path + u'/' + QString::number(ai++);
            double clo = 1e300, chi = -1e300;
            for (const stage::ChannelRef &c : chans)
                if (c.container == k)
                    for (Element *e : stage::keys(c.channel)) {
                        clo = std::min(clo, stage::keyTime(e));
                        chi = std::max(chi, stage::keyTime(e));
                    }
            if (clo > chi)
                clo = chi = 0;
            QString cls, aname;
            Handle ah = 0;
            actorRow(m_rt, s, *k, &cls, &ah, &aname);
            out += QStringLiteral("{ %6 %1 1 %2 #%3 {%4 %5 } {} {0.000000 0.000000 } #%3 } ")
                       .arg(ap, aname)
                       .arg(ah)
                       .arg(fmt::fixed(clo), fmt::fixed(chi), k->actor.isEmpty() ? QStringLiteral("CONTAINER") : cls);
            int ci = 0;
            for (const stage::ChannelRef &c : chans) {
                if (c.container != k)
                    continue;
                const bool own = c.owner == QLatin1String("TRANSFORMATION") || c.owner.isEmpty() || c.owner == QLatin1String("MATERIAL_DEFINITION");
                const quint32 cls = stage::channelClassId(c.channel);
                const QString kind = cls == 5 ? QStringLiteral("POSITION") : cls == 6 ? QStringLiteral("ROTATION") : cls == 7 ? QStringLiteral("SCALING")
                                     : cls == 3 ? QStringLiteral("BOOL") : QStringLiteral("FLOAT");
                QList<double> times;
                QString keyList;
                const QList<Element *> ks = stage::keys(c.channel);
                for (int i = 0; i < ks.size(); ++i) {
                    times << stage::keyTime(ks[i]);
                    keyList += QStringLiteral("%1 %2 ").arg(c.id ? c.id->keys.value(i) : 0).arg(fmt::fixed(stage::keyTime(ks[i])));
                }
                QString name = stage::channelName(c.channel);
                QString p = ap + u'/' + QString::number(ci);
                if (!own) {
                    p = ap;
                    if (!lastSubName.isEmpty())
                        name = lastSubName;
                    lastSubName = name;
                } else {
                    ++ci;
                }
                out += QStringLiteral("{ %1 %2 -1 %3 #%4 %5 {%6}  {0 0 1 }  } ")
                           .arg(kind, p, name)
                           .arg(c.id ? c.id->handle : 0)
                           .arg(range(times), keyList);
                // The sub-channels of a split channel (S§12.3) as float channels after it, with
                // the paths of GET ALL [I: not recorded].
                const QList<Element *> subs = c.id ? stage::subChannels(c.channel) : QList<Element *>{};
                for (int j = 0; j < subs.size() && j < c.id->subs.size(); ++j) {
                    QList<double> st;
                    QString sk;
                    const QList<Element *> sks = stage::keys(subs[j]);
                    for (int i = 0; i < sks.size(); ++i) {
                        st << stage::keyTime(sks[i]);
                        sk += QStringLiteral("%1 %2 ").arg(c.id->subs[j].keys.value(i)).arg(fmt::fixed(stage::keyTime(sks[i])));
                    }
                    out += QStringLiteral("{ FLOAT %1/%2 -1 %3 #%4 %5 {%6}  {0 0 1 }  } ")
                               .arg(p)
                               .arg(subIndex++)
                               .arg(stage::channelName(subs[j]))
                               .arg(c.id->subs[j].handle)
                               .arg(range(st), sk);
                }
            }
        }
    }
    return out;
}

void Commands::removeChannels(Scene &s, const QSet<QString> &directorPaths)
{
    for (Container *k : m_rt.stageObjects(s)) {
        bool any = false;
        for (const stage::ChannelRef &c : stage::channelsOf(m_rt, s, QString()))
            if (c.container == k && directorPaths.contains(stage::channelDirector(c.channel)))
                any = true;
        if (!any)
            continue;
        ContainerData &d = k->mut();
        for (const QString &owner : model::channelOwners(&d.el)) {
            Element *list = model::channelList(&d.el, owner);
            QList<ChannelId> &ids = d.channels[owner];
            int n = 0;
            for (int i = int(list->children.size()) - 1; i >= 0; --i) {
                (void)n;
                Element &ch = list->children[size_t(i)];
                if (ch.id != 0x02A0)
                    continue;
                // The index among the 02A0 children.
                int idx = 0;
                for (int j = 0; j < i; ++j)
                    if (list->children[size_t(j)].id == 0x02A0)
                        ++idx;
                if (!directorPaths.contains(stage::channelDirector(&ch)))
                    continue;
                if (idx < ids.size()) {
                    m_rt.releaseChannel(ids[idx]);
                    ids.removeAt(idx);
                }
                list->removeChild(i);
            }
            setU32(list, quint32(ids.size()));
            if (ids.isEmpty())
                d.channels.remove(owner);
        }
        model::syncTransformCopy(&d.el);
        m_rt.containerChanged(*k);
    }
}

void Commands::copyChannels(Scene &s, const QString &from, const QString &to)
{
    for (const stage::ChannelRef &c : stage::channelsOf(m_rt, s, from)) {
        Container *k = c.container;
        Element copy = *c.channel;
        setString(kid(&copy, 0x02C0), to);
        ContainerData &d = k->mut();
        Element *list = model::channelList(&d.el, c.owner, true);
        list->appendChild(std::move(copy));
        Element *added = &list->children.back();
        d.channels[c.owner].append(model::channelIds(m_rt, s.handle, added, k->handle, c.owner));
        setU32(list, quint32(d.channels[c.owner].size()));
        model::syncTransformCopy(&d.el);
        m_rt.containerChanged(*k);
    }
}

void Commands::runDirector(Scene &s, Handle d, int direction, std::optional<double> from, bool ignoreStops)
{
    DirectorRun &r = s.runs[d];
    const double now = stage::directorTime(m_rt, s, d);
    r.time = from ? *from : now;
    r.baseNs = m_rt.clock.nsecsElapsed();
    r.direction = direction;
    r.stopAt = std::numeric_limits<double>::quiet_NaN();
    r.actionFrom = direction != 0 ? r.time : std::numeric_limits<double>::quiet_NaN();
    r.actionEntry = direction != 0 ? 1 : 0;
    if (direction != 0) {
        const QList<DirNode> tree = stage::directors(s);
        if (const DirNode *dn = stage::director(tree, d)) {
            bool inf = false;
            const double len = stage::runLength(m_rt, s, tree, *dn, &inf) + stage::offsetChain(tree, *dn);
            if (!inf)
                r.stopAt = direction > 0 ? len : 0;
            if (!ignoreStops)
                if (Element *ev = eventList(dn->dir))
                    for (Element &e : ev->children) {
                        const QString t = eventTypeName(&e);
                        if (t != QLatin1String("STOP") && t != QLatin1String("LOCAL_STOP"))
                            continue;
                        // DIRECTION NORMAL / REVERSE (05B8 2 / 3): a stop only in that run direction.
                        const quint32 only = getU32(kid(&e, 0x05B8), 1);
                        if ((only == 2 && direction < 0) || (only == 3 && direction > 0))
                            continue;
                        const double et = stage::keyTime(&e) + stage::offsetChain(tree, *dn);
                        if (direction > 0 && et > r.time + 1e-9 && (std::isnan(r.stopAt) || et < r.stopAt))
                            r.stopAt = et;
                        if (direction < 0 && et < r.time - 1e-9 && (std::isnan(r.stopAt) || et > r.stopAt))
                            r.stopAt = et;
                    }
        }
    }
    r.evaluatedAt = std::numeric_limits<double>::quiet_NaN();
    if (Runtime::View *view = m_rt.viewShowing(s.handle))
        view->stateDirty = true;
}

void Commands::startAutoDirectors(Scene &s)
{
    if (std::exchange(s.autoStarted, true))
        return;
    const QList<DirNode> tree = stage::directors(s);
    for (const DirNode &d : tree)
        if (getU8(kid(d.dir, 0x043A)))
        {
            runDirector(s, d.handle, 1, 0.0, false);
            s.runs[d.handle].actionEntry = 2;
        }
}

Reply Commands::directorObject(Scene &s, Handle dh, ParsedCommand &c, int first)
{
    const QList<DirNode> tree = stage::directors(s);
    const DirNode *d = stage::director(tree, dh);
    if (!d)
        return fail(why::notInitialized());
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    Element *dir = d->dir;
    // The sub-directors a director drove rest at its time when it stops (their channels were
    // at that time; a view reads their clocks, which must not jump back to an older time).
    auto restBelow = [&](double time) {
        QList<const DirNode *> todo;
        for (int ci : d->children)
            todo.append(&tree[ci]);
        for (int i = 0; i < todo.size(); ++i) {
            for (int ci : todo[i]->children)
                todo.append(&tree[ci]);
            DirectorRun &sub = s.runs[todo[i]->handle];
            if (sub.direction == 0)
                sub.time = time;
        }
    };
    auto settled = [&] {
        // A running director stopped by itself at its end or stop point: its
        // final values are written once (reads during playback evaluate the
        // object they read, stage::evaluateObject).
        DirectorRun &r = s.runs[dh];
        if (r.direction != 0) {
            DirectorClock ck;
            ck.baseTime = r.time;
            ck.baseNs = r.baseNs;
            ck.direction = r.direction;
            ck.stopAt = r.stopAt;
            ck.fieldRate = m_rt.fieldRate;
            if (!ck.runningAt(m_rt.clock.nsecsElapsed())) {
                r.time = ck.timeAt(m_rt.clock.nsecsElapsed());
                r.direction = 0;
                restBelow(r.time);
                stage::evaluate(m_rt, s, dh);
            }
        }
    };
    // A director drives its sub-directors: one of them that runs by itself (AUTO_START, or
    // started alone) ends its own run when the director above is started or stopped, so that
    // Start and Stop act on everything under the director.
    auto endRunsBelow = [&] {
        QList<const DirNode *> todo;
        for (int ci : d->children)
            todo.append(&tree[ci]);
        for (int i = 0; i < todo.size(); ++i) {
            for (int ci : todo[i]->children)
                todo.append(&tree[ci]);
            if (s.runs.value(todo[i]->handle).direction != 0)
                runDirector(s, todo[i]->handle, 0, std::nullopt, false);
        }
    };
    if (steps.isEmpty()) {
        if (v == QLatin1String("START") || v == QLatin1String("START_NOSTOP") || v == QLatin1String("STOP") || v.startsWith(QLatin1String("CONTINUE")))
            endRunsBelow();
        if (v == QLatin1String("START") || v == QLatin1String("START_NOSTOP")) {
            const bool rev = c.args.value(0) == QLatin1String("REVERSE");
            bool inf = false;
            const double len = stage::runLength(m_rt, s, tree, *d, &inf) + stage::offsetChain(tree, *d);
            runDirector(s, dh, rev ? -1 : 1, rev ? len : 0.0, v == QLatin1String("START_NOSTOP"));
            s.runs[dh].reverse = rev;
            s.runs[dh].actionEntry = 2; // a START runs over the key it starts on (A§4.8)
            return ok();
        }
        if (v == QLatin1String("STOP")) {
            settled();
            runDirector(s, dh, 0, std::nullopt, false);
            restBelow(s.runs[dh].time);
            stage::evaluate(m_rt, s, dh);
            return ok();
        }
        if (v.startsWith(QLatin1String("CONTINUE"))) {
            settled();
            int dirn = s.runs[dh].reverse ? -1 : 1;
            std::optional<double> from;
            if (c.args.value(0) == QLatin1String("REVERSE"))
                dirn = -1;
            else if (c.args.value(0) == QLatin1String("NORMAL"))
                dirn = 1;
            if (v == QLatin1String("CONTINUE_AT"))
                from = fmt::time(c.args.value(1), m_rt.fieldRate);
            runDirector(s, dh, dirn, from, v != QLatin1String("CONTINUE") && v != QLatin1String("CONTINUE_AT"));
            return ok();
        }
        if (v == QLatin1String("SHOW") || v == QLatin1String("SHOW_SUB")) {
            // `SHOW $<event>` (TL§1.5, §3.2 [V p20]): the time of the director's first event of that
            // name; nothing fires.
            double at = fmt::time(c.args.value(0), m_rt.fieldRate);
            if (const QString a = c.args.value(0); a.startsWith(u'$')) {
                std::optional<double> found;
                if (Element *ev = eventList(dir))
                    for (Element &e : ev->children)
                        if (getString(kid(&e, 0x05BF)) == a.mid(1)) {
                            found = stage::keyTime(&e) + stage::offsetChain(tree, *d);
                            break;
                        }
                if (!found)
                    return fail(why::invalidParameter());
                at = *found;
            }
            runDirector(s, dh, 0, at, false);
            for (int ci : d->children)
                if (v == QLatin1String("SHOW_SUB"))
                    runDirector(s, tree[ci].handle, 0, at, false);
            stage::evaluate(m_rt, s, dh);
            return ok();
        }
        if (v == QLatin1String("GOTO")) {
            // From stop A to stop B [I]: show A, run to B.
            auto stopTime = [&](const QString &name) -> std::optional<double> {
                if (Element *ev = eventList(dir))
                    for (Element &e : ev->children)
                        if (getString(kid(&e, 0x05BF)) == name)
                            return stage::keyTime(&e) + stage::offsetChain(tree, *d);
                return std::nullopt;
            };
            const auto a = stopTime(c.args.value(0)), b = stopTime(c.args.value(1));
            if (!a || !b)
                return fail(why::invalidParameter());
            runDirector(s, dh, *b >= *a ? 1 : -1, *a, true);
            s.runs[dh].stopAt = *b;
            return ok();
        }
        if (v == QLatin1String("GET_STATUS")) {
            ParsedCommand st = c;
            st.steps = QStringList{loc(dh), QStringLiteral("STATUS")};
            st.verb = QStringLiteral("GET");
            return directorObject(s, dh, st, 1);
        }
        if (v == QLatin1String("ADD")) {
            ParsedCommand ev = ParsedCommand::parse(QStringLiteral("%1*EVENT ADD_AT_TIME %2 \"\" %3").arg(loc(dh), c.args.value(0), c.args.value(1)));
            return directorObject(s, dh, ev, 1);
        }
        if (v == QLatin1String("GOTO_TRIO")) {
            // TL§1.4 [V]: `$A $B`. Over all events (stops, tags, pauses) in time order, the first
            // adjacent pair A, B plays forward from A; else the first pair B, A plays in reverse from
            // A. The run is an ordinary play from that point: it stops at the next stop.
            if (c.args.size() < 2)
                return fail(why::arguments());
            const QString a = c.args.value(0), b = c.args.value(1);
            const double off = stage::offsetChain(tree, *d);
            if (!a.startsWith(u'$') || !b.startsWith(u'$')) {
                // Without `$` the engine answers nothing and plays from 0 to the next stop.
                endRunsBelow();
                runDirector(s, dh, 1, off, false);
                return ok();
            }
            struct Ev {
                QString name;
                double time = 0;
            };
            QList<Ev> events;
            if (Element *ev = eventList(dir))
                for (Element &e : ev->children)
                    if (e.id == 0x05B7)
                        events.append({getString(kid(&e, 0x05BF)), stage::keyTime(&e)});
            std::stable_sort(events.begin(), events.end(), [](const Ev &x, const Ev &y) { return x.time < y.time; });
            for (const QString &n : {a, b})
                if (std::none_of(events.cbegin(), events.cend(), [&](const Ev &e) { return e.name == n.mid(1); }))
                    return fail(QStringLiteral("Event %1 not found in director").arg(n));
            const QString na = a.mid(1), nb = b.mid(1);
            for (int pass = 0; pass < 2; ++pass)
                for (qsizetype i = 0; i + 1 < events.size(); ++i) {
                    const bool forward = pass == 0;
                    if (events[i].name != (forward ? na : nb) || events[i + 1].name != (forward ? nb : na))
                        continue;
                    endRunsBelow();
                    runDirector(s, dh, forward ? 1 : -1, (forward ? events[i].time : events[i + 1].time) + off, false);
                    s.runs[dh].reverse = false;
                    return ok();
                }
            return fail(QStringLiteral("Could not find a valid section for the GOTO request"));
        }
        if (v == QLatin1String("SET_LENGTH") || v == QLatin1String("SCALE") || v == QLatin1String("MOVE") || v == QLatin1String("GOTO_REL"))
            return fail(why::notAvailable());
        return fail(why::invalidCommand(v));
    }

    if (prop == QLatin1String("DATA") && get) {
        settled();
        bool inf = false;
        double len = stage::directorLength(m_rt, s, *d, &inf);
        // MS [V:1136, 1137, 1174]: a merged director reads `1 0` and the length of the
        // directors inside it (so does its host), a director inside one `1 1`; any other `0 0`.
        const QSet<Handle> mergedDirectors = stage::mergedDirectors(m_rt, s);
        QString flags = QStringLiteral("0 0");
        if (mergedDirectors.contains(dh)) {
            flags = QStringLiteral("1 0");
        } else {
            for (int p = d->parent; p > 0; p = tree[p].parent)
                if (mergedDirectors.contains(tree[p].handle))
                    flags = QStringLiteral("1 1");
        }
        len = stage::runLength(m_rt, s, tree, *d, &inf);
        return ok(QStringLiteral("DIRECTOR %1 %2 {%3} %8 %4 %5 0 0 0 0 %6 %7")
                      .arg(fmt::fixed(getF64(kid(dir, 0x0423))), fmt::fixed(stage::directorTime(m_rt, s, dh)), getString(kid(dir, 0x0422)))
                      .arg(getU8(kid(dir, 0x0425)) ? QStringLiteral("REVERSE") : QStringLiteral("NORMAL"))
                      .arg(getU8(kid(dir, 0x043A)))
                      .arg(fmt::fixed(len))
                      .arg(inf ? 1 : 0)
                      .arg(flags));
    }
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(getString(kid(dir, 0x0422)));
        if (set) {
            setString(kid(dir, 0x0422), fmt::containerName(c.raw).value_or(fmt::engineString(c.raw)));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("MASTER_CLIP")) {
        // CL§4.1: GET 0 [V]; SET ROOT|INHERIT [<int>] "sets the master clip channel" (CR) [D], kept as set.
        const QString key = QStringLiteral("DIRECTOR*%1*MASTER_CLIP").arg(dh);
        if (get)
            return ok(s.side.value(key, QStringLiteral("0")));
        if (set) {
            const QString mode = c.args.value(0);
            if (mode != QLatin1String("ROOT") && mode != QLatin1String("INHERIT"))
                return fail(why::arguments());
            s.side.insert(key, c.args.value(1, QStringLiteral("0")));
            return ok();
        }
    }
    if (prop == QLatin1String("OFFSET")) {
        if (get)
            return ok(fmt::shortDouble(getF64(kid(dir, 0x0423))));
        if (set) {
            setF64(kid(dir, 0x0423), fmt::time(c.args.value(0), m_rt.fieldRate));
            m_rt.touch(s);
            m_rt.structureChanged(s, false);
            return ok();
        }
    }
    if (prop == QLatin1String("LENGTH") && get)
        return ok(fmt::shortDouble(stage::directorLength(m_rt, s, *d)));
    if ((prop == QLatin1String("INNER_END_TIME") || prop == QLatin1String("END_TIME") || prop == QLatin1String("START_TIME")
         || prop == QLatin1String("INNER_START_TIME") || prop == QLatin1String("OUTER_END_TIME")) && get) {
        double inner = 0;
        bool inf = false;
        const double len = stage::directorLength(m_rt, s, *d, &inf, &inner);
        const double off = getF64(kid(dir, 0x0423));
        if (prop == QLatin1String("INNER_END_TIME"))
            return ok(fmt::shortFloat(float(inner)));
        if (prop == QLatin1String("START_TIME"))
            return ok(QStringLiteral("0"));
        if (prop == QLatin1String("INNER_START_TIME"))
            return ok(fmt::shortDouble(off));
        if (prop == QLatin1String("OUTER_END_TIME"))
            return ok(fmt::shortDouble(len + off));
        return ok(fmt::shortDouble(inf ? 1e12 : len));
    }
    if (prop == QLatin1String("TIME")) {
        if (get) {
            settled();
            return ok(fmt::shortDouble(stage::directorTime(m_rt, s, stage::drivingDirector(m_rt, tree, s, *d))));
        }
        if (set) {
            runDirector(s, dh, 0, fmt::time(c.args.value(0), m_rt.fieldRate), false);
            stage::evaluate(m_rt, s, dh);
            return ok();
        }
    }
    if (prop == QLatin1String("STATUS") && get) {
        settled();
        // A sub-director without a run of its own is running, at the same time, while a
        // director above it runs.
        const Handle by = stage::drivingDirector(m_rt, tree, s, *d);
        const bool running = s.runs.value(by).direction != 0;
        return ok(QStringLiteral("%1 0 %2").arg(running ? QStringLiteral("RUNNING") : QStringLiteral("STOP"), fmt::shortDouble(stage::directorTime(m_rt, s, by))));
    }
    if (prop == QLatin1String("DIRECTION")) {
        if (get)
            return ok(getU8(kid(dir, 0x0425)) ? QStringLiteral("REVERSE") : QStringLiteral("NORMAL"));
        if (set) {
            setU8(kid(dir, 0x0425), c.args.value(0) == QLatin1String("REVERSE"));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("AUTO_START")) {
        if (get)
            return ok(QString::number(getU8(kid(dir, 0x043A))));
        if (set) {
            setU8(kid(dir, 0x043A), c.args.value(0) != QLatin1String("0"));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("USE_SYSTEM_TIME") || prop == QLatin1String("EXECATSTARTFIELD") || prop == QLatin1String("OPEN")) {
        const QString key = QStringLiteral("DIRECTOR*%1*%2").arg(dh).arg(prop);
        if (get)
            return ok(s.side.value(key, prop == QLatin1String("OPEN") ? QStringLiteral("1") : QStringLiteral("0")));
        if (set) {
            s.side.insert(key, c.args.value(0) == QLatin1String("0") ? QStringLiteral("0") : QStringLiteral("1"));
            m_rt.touch(s);
            return ok();
        }
    }
    // Events (ST-11 … ST-14).
    if (prop == QLatin1String("EVENT")) {
        Element *ev = eventList(dir);
        const QList<Handle> ids = s.directors.value(d->index).events;
        if (get) {
            if (!ev || ev->children.empty())
                return ok(QStringLiteral("{} "));
            QStringList parts;
            int i = 0;
            for (Element &e : ev->children)
                parts << QStringLiteral("%1 %2 %3").arg(ids.value(i++)).arg(fmt::fixedN(stage::keyTime(&e), 14)).arg(eventCode(&e));
            return ok(u'{' + parts.join(u' ') + QStringLiteral(" } "));
        }
        if (v == QLatin1String("ADD_AT_TIME") || v == QLatin1String("ADD")) {
            const bool at = v == QLatin1String("ADD_AT_TIME");
            const double t = at ? fmt::time(c.args.value(0), m_rt.fieldRate) : stage::directorTime(m_rt, s, dh) - stage::offsetChain(tree, *d);
            const QString name = c.args.value(at ? 1 : 0);
            const QString type = c.args.value(at ? 2 : 1, QStringLiteral("STOP"));
            const Element *tpl = eventTemplate(m_rt);
            if (!ev || !tpl)
                return fail(why::notAvailable());
            Element e = *tpl;
            setString(kid(&e, 0x05BF), name);
            setF64(kid(&e, 0x05C6), t);
            const int code = int(eventTypes().indexOf(type));
            setU32(kid(&e, 0x05C7), code < 0 ? 0xFFFFFFFF : quint32(code));
            setU32(kid(&e, 0x05B8), 1);
            setF64(kid(&e, 0x05D2), 0);
            // One event per time (A§7): a second event at the same time replaces it.
            QList<Handle> &evIds = s.directors[d->index].events;
            int pos = 0;
            for (Element &x : ev->children) {
                if (std::abs(stage::keyTime(&x) - t) < 1e-9) {
                    m_rt.release(evIds.value(pos));
                    ev->removeChild(pos);
                    evIds.removeAt(pos);
                    break;
                }
                if (stage::keyTime(&x) > t)
                    break;
                ++pos;
            }
            pos = 0;
            for (Element &x : ev->children) {
                if (stage::keyTime(&x) > t)
                    break;
                ++pos;
            }
            if (pos < int(ev->children.size()))
                ev->insertChild(ev->partOfChild(pos), std::move(e));
            else
                ev->appendChild(std::move(e));
            const Handle h = m_rt.allocate(Obj::Event, s.handle, dh);
            evIds.insert(pos, h);
            setU32(ev, quint32(ev->children.size()));
            stage::touchLength(s, d->path);
            m_rt.touch(s);
            return ok(loc(h));
        }
    }
    if (steps.value(0) == QLatin1String("EVENT_CHANNEL")) {
        Element *ev = eventList(dir);
        if (steps.value(1) == QLatin1String("STOPS")) {
            const QList<Handle> ids = s.directors.value(d->index).events;
            QStringList out;
            int i = 0;
            int count = 0;
            if (ev)
                for (Element &e : ev->children) {
                    const QString t = eventTypeName(&e);
                    if (t == QLatin1String("STOP") || t == QLatin1String("LOCAL_STOP")) {
                        out << loc(ids.value(i));
                        ++count;
                    }
                    ++i;
                }
            if (v == QLatin1String("GET_ALL"))
                return ok(out.isEmpty() ? QString() : out.join(u' ') + u' ');
            if (v == QLatin1String("GET_COUNT"))
                return ok(QString::number(count));
        }
        if (steps.value(1) == QLatin1String("KEYN") && steps.size() >= 4) {
            const int i = steps.value(2).toInt();
            if (!ev || i < 0 || i >= int(ev->children.size()))
                return fail(QStringLiteral("no keyframe at index %1").arg(i));
            ParsedCommand e = c;
            e.steps = QStringList{loc(s.directors[d->index].events.value(i))} + steps.mid(3);
            return eventObject(s, dh, s.directors[d->index].events.value(i), e, 1);
        }
        if (steps.size() == 1 && get)
            return fail(why::invalidCommand(v));
    }
    if (steps.value(0) == QLatin1String("ACTION_CHANNEL") || steps.value(0) == QLatin1String("ACTION") || steps.value(0) == QLatin1String("CHANNEL"))
        return actionPath(s, dh, c, first + 1);
    if ( steps.value(0) == QLatin1String("KEY"))
        return fail(why::notAvailable());
    return fail(why::invalidCommand(v));
}

Reply Commands::eventObject(Scene &s, Handle dh, Handle evh, ParsedCommand &c, int first)
{
    const QList<DirNode> tree = stage::directors(s);
    const DirNode *d = stage::director(tree, dh);
    if (!d)
        return fail(why::notInitialized());
    QList<Handle> &ids = s.directors[d->index].events;
    const int i = int(ids.indexOf(evh));
    Element *ev = eventList(d->dir);
    if (i < 0 || !ev || i >= int(ev->children.size()))
        return fail(why::notInitialized());
    Element *e = &ev->children[size_t(i)];
    const QString prop = c.steps.mid(first).join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    if (prop.isEmpty() && v == QLatin1String("DELETE")) {
        ev->removeChild(i);
        m_rt.release(evh);
        ids.removeAt(i);
        setU32(ev, quint32(ev->children.size()));
        stage::touchLength(s, d->path);
        m_rt.touch(s);
        return ok();
    }
    const quint32 dirCode = getU32(kid(e, 0x05B8), 1);
    const QString direction = dirCode < quint32(eventDirections().size()) && dirCode ? eventDirections()[int(dirCode)] : QStringLiteral("BOTH");
    if (prop == QLatin1String("DATA") && get)
        return ok(QStringLiteral("KEYFRAME CKeyframeEvent {%1} %2  %3   %4   %5")
                      .arg(getString(kid(e, 0x05BF)), fmt::fixedN(stage::keyTime(e), 14), eventTypeName(e), direction,
                           fmt::shortDouble(getF64(kid(e, 0x05D2)))));
    if (prop == QLatin1String("VALUE")) {
        if (get)
            return ok(eventTypeName(e));
        if (set) {
            const int code = int(eventTypes().indexOf(c.args.value(0)));
            setU32(kid(e, 0x05C7), code < 0 ? 0xFFFFFFFF : quint32(code));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(getString(kid(e, 0x05BF)));
        if (set) {
            setString(kid(e, 0x05BF), fmt::engineString(c.raw));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("TIME")) {
        if (get)
            return ok(fmt::shortDouble(stage::keyTime(e)));
        if (set) {
            setF64(kid(e, 0x05C6), std::max(0.0, double(float(fmt::time(c.args.value(0), m_rt.fieldRate)))));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("PAUSE_LENGTH")) {
        if (get)
            return ok(fmt::shortDouble(getF64(kid(e, 0x05D2))));
        if (set) {
            setF64(kid(e, 0x05D2), fmt::time(c.args.value(0), m_rt.fieldRate));
            m_rt.touch(s);
            return ok();
        }
    }
    if (prop == QLatin1String("DIRECTION")) {
        if (get)
            return ok(direction);
        if (set) {
            const int code = int(eventDirections().indexOf(c.args.value(0)));
            setU32(kid(e, 0x05B8), code <= 0 ? 1 : quint32(code));
            m_rt.touch(s);
            return ok();
        }
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
