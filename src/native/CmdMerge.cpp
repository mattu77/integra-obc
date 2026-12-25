// Merge / split of containers and the geometry asset save and load
// (specs/protocol/merge-split-geometry.md, cited MS§n; command-coverage T-29, T-30):
// `#c*GEOM MERGE a b`, `#c*GEOM SPLIT a`, `GEOM SAVE_TO_DATABASE|SAVE_AS "#g" "/f/n"`,
// and the tree instance of `#c*GEOM SET <merged asset>`.
#include "AssetStore.h"
#include "Catalog.h"
#include "Commands.h"
#include "Elements.h"
#include "Merged.h"
#include "Model.h"
#include "Persistence.h"
#include "SceneMirror.h"
#include "Stage.h"
#include "Templates.h"
#include "Thumbnails.h"
#include "V4Text.h"

#include "render/LiveScene.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPainter>

#include <algorithm>
#include <functional>

namespace obc::native {

using namespace el;
using stage::DirNode;

namespace {

// MS§3.2 [V]: true is exactly 1, TRUE or ON; everything else is false.
bool engineBool(const QString &t)
{
    return t == QLatin1String("1") || t == QLatin1String("TRUE") || t == QLatin1String("ON");
}

// Every container below `k`: the rows and the trees of merged geometries, in tree order.
QList<Container *> below(const Container &k)
{
    QList<Container *> out;
    std::function<void(const QList<Container *> &)> walk = [&](const QList<Container *> &list) {
        for (Container *c : list) {
            out.append(c);
            walk(c->inner);
            walk(c->children);
        }
    };
    walk(k.inner);
    walk(k.children);
    return out;
}

// The director paths (02C0) of the channels of an element, in element order.
void channelPaths(const Element &e, QStringList &out)
{
    for (const Element &k : e.children) {
        if (k.id == 0x02A0) {
            if (const Element *p = k.child(0x02C0))
                out.append(getString(p));
            continue;
        }
        channelPaths(k, out);
    }
}

void stripEventsAndActions(Element &entry)
{
    Element *dir = kid(&entry, 0x0429);
    if (Element *ev = eventList(dir)) {
        ev->children.clear();
        ev->parts.clear();
        ev->setPayload(u32Bytes(0));
    }
    if (Element *actions = kid(dir, 0x042B)) {
        for (int i = int(actions->children.size()) - 1; i >= 0; --i)
            if (actions->children[size_t(i)].id == 0x02CB)
                actions->removeChild(i);
        setU32(actions, 0);
    }
}

// The container parameters (S§8.5 type 16) stored in the records of `members`, with the
// container each one names now. After the tree moves they are written again in the form of
// their new place: relative to a merged geometry's tree inside one (MS-6), else from the scene.
struct ContainerRef {
    Container *owner = nullptr;
    Element *value = nullptr;
    Container *target = nullptr;
};

QList<ContainerRef> containerRefs(Runtime &rt, const Scene &s, const QList<Container *> &members)
{
    QList<ContainerRef> out;
    std::function<void(Container *, Element &)> walk = [&](Container *owner, Element &e) {
        for (size_t i = 0; i + 2 < e.children.size(); ++i) {
            if (e.children[i].id != 0x062E || e.children[i + 1].id != 0x0631 || getU32(&e.children[i + 1]) != 16)
                continue;
            Element *v = &e.children[i + 2];
            const QString ref = getString(v);
            if (!ref.startsWith(QLatin1String("CONTAINER|")))
                continue;
            if (Container *t = rt.resolveRef(s, owner, ref))
                out.append({owner, v, t});
        }
        for (Element &k : e.children)
            walk(owner, k);
    };
    for (Container *m : members)
        walk(m, m->mut().el);
    return out;
}

void rewriteContainerRefs(Runtime &rt, const QList<ContainerRef> &refs)
{
    for (const ContainerRef &r : refs) {
        const QString now = rt.refOf(r.owner, *r.target);
        if (!now.isEmpty() && now != getString(r.value)) {
            setString(r.value, now);
            rt.containerChanged(*r.owner);
        }
    }
}

QString directorName(const Element &entry)
{
    return getString(path(&entry, {0x0429, 0x0422}));
}

// MS§4.3 `SPLIT 1`: the events and action channels of `src` go into `dst` — an event at a
// time that has one is dropped (A§7), an action channel whose name exists too.
void mergeDirector(Runtime &rt, Scene &s, stage::EditTree::Node &dst, const stage::EditTree::Node &src)
{
    Element *ddir = kid(&dst.entry, 0x0429);
    const Element *sdir = kid(&src.entry, 0x0429);
    Element *de = eventList(ddir);
    if (const Element *se = eventList(const_cast<Element *>(sdir)); se && de) {
        for (const Element &e : se->children) {
            const double t = stage::keyTime(&e);
            bool taken = false;
            int pos = 0;
            for (const Element &x : de->children) {
                taken = taken || std::abs(stage::keyTime(&x) - t) < 1e-9;
                if (stage::keyTime(&x) <= t)
                    ++pos;
            }
            if (taken)
                continue;
            if (pos < int(de->children.size()))
                de->insertChild(de->partOfChild(pos), e);
            else
                de->appendChild(e);
            dst.id.events.insert(std::min<qsizetype>(pos, dst.id.events.size()), rt.allocate(Obj::Event, s.handle, dst.id.handle));
            setU32(de, quint32(de->children.size()));
        }
    }
    if (const Element *sa = kid(sdir, 0x042B)) {
        for (const Element &a : sa->children) {
            if (a.id != 0x02CB)
                continue;
            Element *da = kid(ddir, 0x042B);
            if (!da) {
                int at = 0;
                for (int i = 0; i < int(ddir->children.size()); ++i)
                    if (ddir->children[size_t(i)].id == 0x042A)
                        at = i + 1;
                ddir->insertChild(at < int(ddir->children.size()) ? ddir->partOfChild(at) : -1, Element::leaf(0x042B, u32Bytes(0)));
                da = kid(ddir, 0x042B);
            }
            bool taken = false;
            for (const Element &x : da->children)
                taken = taken || (x.id == 0x02CB && getString(kid(&x, 0x02B1)) == getString(kid(&a, 0x02B1)));
            if (taken)
                continue;
            da->appendChild(a);
            setU32(da, getU32(da) + 1);
        }
    }
}

// "/folder/name" → folder, name; spaces become '_' (MS§7.1).
bool splitTarget(const QString &raw, QString *folder, QString *name)
{
    QString t = fmt::engineString(raw);
    if (!t.startsWith(u'/'))
        t.prepend(u'/');
    *name = t.section(u'/', -1).replace(u' ', u'_');
    *folder = t.section(u'/', 0, -2);
    if (folder->isEmpty())
        *folder = QStringLiteral("/");
    return !name->isEmpty() && !name->contains(u'*');
}

// The icon of a geometry (AD§3.6, as GEOM IMPORT draws it): the container's drawn meshes
// on black, flat colours, seen from +x, fitted with a margin.
QImage treeIcon(Runtime &rt, Scene &s, const Container &k, int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::black);
    SceneMirror &mirror = rt.mirror(s);
    render::LiveNode *root = mirror.node(k.handle);
    if (!root)
        return img;
    struct Tri {
        QPolygonF poly;
        double depth = 0;
    };
    QList<Tri> tris;
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    std::function<void(render::LiveNode *, const render::Mat4d &)> walk = [&](render::LiveNode *n, const render::Mat4d &m) {
        if (!n->active)
            return;
        if (n->assetChildren.isEmpty()) {
            if (const auto mesh = mirror.live().geometryMesh(*n)) {
                auto corner = [&](int i) {
                    const render::MeshVertex &v = mesh->vertices[i];
                    return m.mapPoint({v.px, v.py, v.pz});
                };
                auto add = [&](int a, int b, int c) {
                    if (a >= mesh->vertices.size() || b >= mesh->vertices.size() || c >= mesh->vertices.size())
                        return;
                    Tri t;
                    for (int i : {a, b, c}) {
                        const render::Vec3d p = corner(i);
                        t.poly << QPointF(-p.z, -p.y);
                        t.depth += p.x;
                        minX = std::min(minX, -p.z);
                        maxX = std::max(maxX, -p.z);
                        minY = std::min(minY, -p.y);
                        maxY = std::max(maxY, -p.y);
                    }
                    tris.append(t);
                };
                for (const render::MeshPrimitive &p : mesh->primitives) {
                    if (tris.size() > 200000)
                        break;
                    if (p.type == render::MeshPrimitive::Triangles)
                        for (int i = 0; i + 2 < p.count; i += 3)
                            add(p.first + i, p.first + i + 1, p.first + i + 2);
                    else if (p.type == render::MeshPrimitive::TriangleStrip)
                        for (int i = 0; i + 2 < p.count; ++i)
                            add(p.first + i, p.first + i + 1, p.first + i + 2);
                    else
                        for (int i = 1; i + 1 < p.count; ++i)
                            add(p.first, p.first + i, p.first + i + 1);
                }
            }
        }
        for (render::LiveNode *c : std::as_const(n->assetChildren))
            walk(c, m * c->localMatrix());
        for (render::LiveNode *c : std::as_const(n->children))
            walk(c, m * c->localMatrix());
    };
    walk(root, render::Mat4d::identity());
    if (tris.isEmpty())
        return img;
    std::stable_sort(tris.begin(), tris.end(), [](const Tri &a, const Tri &b) { return a.depth < b.depth; });
    const double ew = std::max(maxX - minX, 1e-9), eh = std::max(maxY - minY, 1e-9);
    const double scale = std::min(w * 0.9 / ew, h * 0.9 / eh);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(w / 2.0, h / 2.0);
    p.scale(scale, scale);
    p.translate(-(minX + maxX) / 2, -(minY + maxY) / 2);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(200, 200, 200));
    for (const Tri &t : std::as_const(tris))
        p.drawPolygon(t.poly);
    return img;
}

} // namespace

void Commands::noteTreeStage(Scene &s, const QString &label, Handle container)
{
    Bracket &b = bracket();
    if (b.treeDepth <= 0)
        return; // MS§3.7: outside a bracket the operation is not recorded
    if (!b.treeStages.contains(s.handle))
        b.treeStages.insert(s.handle, m_rt.snapshotStage(s));
    b.treeLabel = label; // the engine's label, not the bracket's word (MS§5)
    b.treeContainer = container;
}

// `#c*GEOM MERGE <include_actions_and_events> <create_new_director>` (MS§3).
Reply Commands::mergeContainer(Container &k, ParsedCommand &c)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    const QStringList tok = c.raw.split(u' ', Qt::SkipEmptyParts);
    const bool include = tok.size() < 1 || engineBool(tok[0]);
    const bool newDirector = tok.size() < 2 || engineBool(tok[1]);
    if (model::hasGeometry(&k.get().el))
        return fail(QStringLiteral("can not group with GEOMETRY assigned to the CONTAINER"));
    if (k.children.isEmpty())
        return fail(QStringLiteral("no containers for GROUP available"));
    noteTreeStage(*s, QStringLiteral("Merge geometry"), k.handle);
    const QString name = getString(kid(&k.get().el, 0x0317));
    const QList<Container *> members = below(k);

    // MS§3.4: the source directors hold a channel of a merged child at any depth.
    QStringList used;
    for (Container *m : members)
        channelPaths(m->get().el, used);
    const QSet<QString> sources(used.cbegin(), used.cend());
    Handle merged = 0;
    const QList<DirNode> tree = stage::directors(*s);
    QSet<int> need; // the source directors and their ancestors
    for (const DirNode &d : tree)
        if (d.depth > 0 && sources.contains(d.path))
            for (int i = d.index; i > 0; i = tree[i].parent)
                need.insert(i);
    if (!need.isEmpty()) {
        QSet<Handle> mergedInside; // the merged directors of members that are merged themselves
        for (Container *m : members)
            if (const Handle h = m->get().mergedDirector)
                mergedInside.insert(h);
        stage::EditTree t = stage::editTree(*s);
        stage::EditTree::Node mn;
        mn.entry = newDirectorEntry(m_rt, name);
        mn.id.handle = m_rt.allocate(Obj::Director, s->handle);
        merged = mn.id.handle;
        t.nodes.append(mn);
        const int mi = int(t.nodes.size()) - 1;
        // Rule 2: each source director again under the same name at the same relative path.
        QHash<int, int> copyOf;
        for (int i = 1; i < tree.size(); ++i) {
            if (!need.contains(i))
                continue;
            stage::EditTree::Node n;
            n.entry = t.nodes[i].entry;
            n.id.handle = m_rt.allocate(Obj::Director, s->handle);
            // MS§3.5: events and action channels go with the copy, or not at all. The merged
            // director of a merged child keeps what it has.
            if (include || mergedInside.contains(tree[i].handle)) {
                for (qsizetype e = 0; e < t.nodes[i].id.events.size(); ++e)
                    n.id.events.append(m_rt.allocate(Obj::Event, s->handle, n.id.handle));
            } else {
                stripEventsAndActions(n.entry);
            }
            t.nodes.append(n);
            const int ni = int(t.nodes.size()) - 1;
            copyOf.insert(i, ni);
            const int p = tree[i].parent;
            t.nodes[p <= 0 ? mi : copyOf.value(p)].children.append(ni);
        }
        // Rules 4, 5: top level, or the last child of the director of the first animated child.
        const DirNode *host = newDirector ? nullptr : stage::directorByPath(tree, used.first());
        t.nodes[host ? host->index : 0].children.append(mi);
        stage::commitTree(m_rt, *s, t);

        QHash<Handle, QString> pathNow;
        for (const DirNode &d : stage::directors(*s))
            pathNow.insert(d.handle, d.path);
        QHash<QString, QString> moved;
        QHash<Handle, Handle> copyHandle;
        for (auto it = copyOf.cbegin(); it != copyOf.cend(); ++it) {
            moved.insert(tree[it.key()].path, pathNow.value(t.nodes[it.value()].id.handle));
            copyHandle.insert(tree[it.key()].handle, t.nodes[it.value()].id.handle);
            if (s->side.value(QStringLiteral("DIRECTOR*%1*OPEN").arg(tree[it.key()].handle)) == QLatin1String("0"))
                s->side.insert(QStringLiteral("DIRECTOR*%1*OPEN").arg(t.nodes[it.value()].id.handle), QStringLiteral("0"));
        }
        for (Container *m : members) {
            merged::rewriteChannelPaths(m_rt, *m, moved);
            if (const Handle h = m->get().mergedDirector; copyHandle.contains(h))
                m->mut().mergedDirector = copyHandle.value(h);
        }
        // Rule 6: a source director left without channels and sub-directors goes (the host of
        // the merged director has it as a sub-director and stays).
        const QList<DirNode> now = stage::directors(*s);
        QSet<Handle> candidates, doomed;
        for (int i : std::as_const(need))
            if (sources.contains(tree[i].path) || mergedInside.contains(tree[i].handle))
                candidates.insert(tree[i].handle);
        for (qsizetype i = now.size() - 1; i > 0; --i) {
            const DirNode &d = now[i];
            if (!candidates.contains(d.handle) || !stage::channelsOf(m_rt, *s, d.path).isEmpty())
                continue;
            bool empty = true;
            for (int ci : d.children)
                empty = empty && doomed.contains(now[ci].handle);
            if (empty)
                doomed.insert(d.handle);
        }
        merged::removeDirectors(m_rt, *s, doomed);
        s->side.insert(QStringLiteral("DIRECTOR*%1*OPEN").arg(merged), QStringLiteral("0")); // created collapsed
    }

    // MS§3.3: the children become the geometry's tree, unchanged, with their handles.
    const QList<ContainerRef> refs = containerRefs(m_rt, *s, members);
    for (Container *ch : std::as_const(k.children))
        ch->innerRoot = true;
    k.inner = k.children;
    k.children.clear();
    rewriteContainerRefs(m_rt, refs);
    Element obj = merged::geometryHeader(QString(), 0);
    obj.appendChild(merged::emptyTree());
    obj.appendChild(Element::leaf(0x1820, u32Bytes(merged::contentFlags(m_rt, k))));
    Element in(0x030D);
    in.appendChild(merged::withTrailer(std::move(obj)));
    Element holder(0x030D);
    holder.appendChild(std::move(in));
    Element *w = &k.mut().el;
    removeChildren(w, 0x030D);
    const int f = w->childIndex(0x030E);
    if (f >= 0 && f + 1 < int(w->children.size()))
        w->insertChild(w->partOfChild(f + 1), std::move(holder));
    else
        w->appendChild(std::move(holder));
    setU8(kid(w, 0x030E), 1);
    setU8(kid(w, 0x0318), 0); // MS§6.1 [V]: 1 → 0 in the merged container's record ([I] the row's open flag)
    renewObject(m_rt, k, QStringLiteral("GEOM"), Obj::Geometry);
    k.mut().mergedDirector = merged;
    for (Container *m : members)
        s->edited.removeAll(m->handle);
    m_rt.containerChanged(k);
    m_rt.structureChanged(*s);
    return ok();
}

// `#c*GEOM SPLIT <merge_with_existing_directors>` (MS§4).
Reply Commands::splitContainer(Container &k, ParsedCommand &c)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    const QStringList tok = c.raw.split(u' ', Qt::SkipEmptyParts);
    const bool existing = tok.size() >= 1 && engineBool(tok[0]);
    if (!merged::hasTree(k))
        return fail(QStringLiteral("need merged GEOMETRY for UNGROUP"));
    noteTreeStage(*s, QStringLiteral("Split Geometry"), k.handle);
    if (merged::isReference(k)) {
        // MS§5: undoing the split of a reference restores it deactivated.
        Bracket &b = bracket();
        if (b.treeDepth > 0)
            if (const auto snap = b.treeScenes.value(s->handle))
                for (TreeSnapshot::Node &n : snap->nodes)
                    if (n.handle == k.handle && n.data && !n.data->referenceDeactivated) {
                        auto d = std::make_shared<ContainerData>(*n.data);
                        d->referenceDeactivated = true;
                        d->version = Container::nextVersion();
                        n.data = d;
                    }
    }

    // MS§4.3: the merged director is dissolved into the stage.
    const QList<DirNode> tree = stage::directors(*s);
    if (const DirNode *md = stage::director(tree, k.get().mergedDirector)) {
        stage::EditTree t = stage::editTree(*s);
        const int mi = md->index, pi = md->parent < 0 ? 0 : md->parent;
        int at = int(t.nodes[pi].children.indexOf(mi));
        t.nodes[pi].children.removeAt(at);
        QSet<int> gone{mi};
        QHash<QString, QString> retarget;
        for (int ci : md->children) {
            int target = -1;
            if (existing) {
                // Into the existing top-level director of that name, or into the host itself.
                const QString n = directorName(t.nodes[ci].entry);
                if (pi == 0) {
                    for (int x : tree[0].children)
                        if (x != mi && directorName(t.nodes[x].entry) == n) {
                            target = x;
                            break;
                        }
                } else if (directorName(t.nodes[pi].entry) == n) {
                    target = pi;
                }
            }
            if (target < 0) {
                t.nodes[pi].children.insert(at++, ci); // the place where the merged director was
                continue;
            }
            retarget.insert(tree[ci].path, tree[target].path);
            mergeDirector(m_rt, *s, t.nodes[target], t.nodes[ci]);
            t.nodes[target].children += t.nodes[ci].children; // sub-directors are moved, never merged
            gone.insert(ci);
        }
        for (Container *m : below(k))
            merged::rewriteChannelPaths(m_rt, *m, retarget);
        for (int i : std::as_const(gone))
            merged::releaseDirector(m_rt, *s, t.nodes[i].id);
        QList<stage::EditTree::Node> kept;
        QHash<int, int> remap;
        for (int i = 0; i < t.nodes.size(); ++i)
            if (!gone.contains(i)) {
                remap.insert(i, int(kept.size()));
                kept.append(t.nodes[i]);
            }
        for (stage::EditTree::Node &n : kept) {
            QList<int> ch;
            for (int x : std::as_const(n.children))
                if (remap.contains(x))
                    ch << remap.value(x);
            n.children = ch;
        }
        t.nodes = kept;
        stage::commitTree(m_rt, *s, t);
    }

    // MS§4.2: the children are rows again, every descendant locked, the container collapsed,
    // the geometry slot empty.
    std::function<void(const QList<Container *> &)> lock = [&](const QList<Container *> &list) {
        for (Container *x : list) {
            setU8(kid(&x->mut().el, 0x0313), 1);
            m_rt.containerChanged(*x);
            lock(x->children);
        }
    };
    lock(k.inner);
    const QList<ContainerRef> refs = containerRefs(m_rt, *s, below(k));
    for (Container *ch : std::as_const(k.inner))
        ch->innerRoot = false;
    k.children = k.inner;
    k.inner.clear();
    rewriteContainerRefs(m_rt, refs);
    k.open = false;
    Element *w = &k.mut().el;
    removeChildren(w, 0x030D);
    setU8(kid(w, 0x030E), 0);
    setU8(kid(w, 0x0318), 0); // collapsed (MS§4.2)
    dropChannels(m_rt, k, QStringLiteral("GEOM"));
    dropObject(m_rt, k, QStringLiteral("GEOM"));
    dropObject(m_rt, k, QStringLiteral("GEOM_PLUGIN"));
    k.mut().mergedDirector = 0;
    k.mut().referenceDeactivated = false;
    m_rt.containerChanged(k);
    m_rt.structureChanged(*s);
    return ok();
}

// --- references to merged assets (MS§7.2) ------------------------------------------------

bool Commands::instantiateGeometryReference(Container &k)
{
    Scene *s = m_rt.scene(k.scene);
    const codec::AssetId id = geometryReference(m_rt, k);
    const AssetEntry e = m_rt.assets.value(id);
    if (!s || id.isNull() || !e.item || !k.inner.isEmpty())
        return false;
    const codec::AssetUnit *u = e.item->unit("Data");
    codec::ParseResult pr = u ? codec::ElementStream::parse(u->decoded().raw) : codec::ParseResult{};
    Element *g = pr.ok ? pr.root.child(0x0581) : nullptr;
    if (!g || !path(g, {0x07C0, 0x07C0, 0x07C3, 0x07C5}))
        return false;
    // The tree's reference indices name the asset's link list (R2i-6): the scene's from here on.
    const QList<codec::AssetId> refs = e.item->referenceIds();
    persist::remapReferences(pr.root, [&](quint32 i) {
        return i < quint32(refs.size()) ? quint32(referenceIndex(*s, refs[int(i)])) : i;
    });
    const QString name = getString(kid(&k.get().el, 0x0317));
    const Handle kh = k.handle;
    if (!merged::instantiate(m_rt, *s, k, *g, name))
        return false;
    // The holder of a tree with control plugins gets a ControlObject (MS§7.2, T§5.1).
    Container *owner = m_rt.container(kh);
    static const QString co = QStringLiteral("ControlObject");
    if (owner && !model::functionItem(const_cast<Element *>(&owner->get().el), co)) {
        bool fields = false;
        for (Container *x : m_rt.innerPreorder(*owner))
            for (const QString &fn : model::functionNames(&x->get().el))
                if (const PluginClass *cls = catalog().plugin(QStringLiteral("FUNCTION"), fn))
                    fields = fields || (fn != co && std::any_of(cls->params.cbegin(), cls->params.cend(), [](const ParamDescriptor &d) {
                                            return d.name == QLatin1String("field_id");
                                        }));
        if (fields) {
            ParsedCommand add = ParsedCommand::parse(loc(kh) + QStringLiteral("*FUNCTION SET BUILT_IN*FUNCTION*ControlObject"));
            dispatch(add);
        }
    }
    m_rt.structureChanged(*s);
    return true;
}

Reply Commands::loadTlObject(Container &k, const QString &location)
{
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    if (!k.inner.isEmpty() || !k.children.isEmpty() || model::hasGeometry(&k.get().el))
        return fail(QStringLiteral("container is not empty"));
    const QString loc0 = location.trimmed();
    std::optional<codec::AssetId> id;
    if (loc0.startsWith(QLatin1String("SCENE*"))) {
        // A scene by its path (or SCENE*<uuid>), found in the asset store as assetIdOf() finds a geometry.
        const QString rest = loc0.mid(6);
        if (rest.startsWith(u'<')) {
            id = assetIdOf(rest);
        } else if (AssetStore *store = m_in.assetStore()) {
            bool done = false;
            store->findFile(rest.startsWith(u'/') ? rest : u'/' + rest, 48, [&](std::optional<codec::AssetId> found) {
                id = found;
                done = true;
            });
            QElapsedTimer wait;
            wait.start();
            while (!done && wait.elapsed() < 10000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    } else {
        id = assetIdOf(loc0); // GEOM*<path>, GEOM*<uuid>, <uuid>
    }
    if (!id)
        return fail(QStringLiteral("object not found"));
    const Handle kh = k.handle;
    const codec::AssetId target = *id;
    return withAssets({target}, [kh, target, loc0](Commands &cmd) -> Reply {
        const AssetEntry e = cmd.m_rt.assets.value(target);
        if (!e.item)
            return fail(QStringLiteral("object not found"));
        Reply r = e.item->type == 48 ? cmd.instanceTlScene(kh, target, loc0) : cmd.assignGeometry(kh, target);
        if (!r.error)
            if (Container *c = cmd.m_rt.container(kh))
                c->mut().side.insert(QStringLiteral("OBC_TL_OBJECT"), loc0);
        return r;
    });
}

// OBC rule (user decision 2026-12-25, an OBC deviation from TL§1.6, where Viz loads the whole
// scene): a Toggle loads only the object scene's container with the ControlObject (the first in
// pre-order) and everything below it; the rest of the scene's tree stays out. The scene's
// directors all stay (channels live on the containers and only name directors). A scene without a
// ControlObject loads whole.
static void keepControlObjectBranch(Element *roots)
{
    if (!roots)
        return;
    static const QString co = QStringLiteral("ControlObject");
    // The 07C4 entry holding the ControlObject container, and the list that follows it (its
    // children), searched in pre-order through the nested 07C5 lists.
    std::function<bool(Element *, Element *, Element *)> find;
    Element *entry = nullptr, *kids = nullptr;
    find = [&](Element *list, Element *, Element *) {
        for (size_t i = 0; i < list->children.size(); ++i) {
            Element &x = list->children[i];
            if (x.id == 0x07C4) {
                if (const Element *c = x.child(0x0300); c && model::functionNames(c).contains(co)) {
                    entry = &x;
                    kids = i + 1 < list->children.size() && list->children[i + 1].id == 0x07C5 ? &list->children[i + 1] : nullptr;
                    return true;
                }
            } else if (x.id == 0x07C5 && find(&x, nullptr, nullptr)) {
                return true;
            }
        }
        return false;
    };
    if (!find(roots, nullptr, nullptr) || !entry)
        return;
    Element only(0x07C5);
    only.appendChild(*entry);
    if (kids)
        only.appendChild(*kids);
    *roots = std::move(only);
}

// A scene as a tree instance in `container` (TL§1.6, [I] the merged-geometry form for every object):
// its stored tree becomes the container's inner tree, its stage the merged director below which the
// scene's directors are (channel paths relative to it, as in a geometry's 0587, MS§6.2).
Reply Commands::instanceTlScene(Handle kh, const codec::AssetId &id, const QString &location)
{
    Q_UNUSED(location);
    Container *k = m_rt.container(kh);
    Scene *s = k ? m_rt.scene(k->scene) : nullptr;
    const AssetEntry e = m_rt.assets.value(id);
    if (!k || !s || !e.item || e.item->type != 48)
        return fail(QStringLiteral("could not load scene"));
    const codec::AssetUnit *u = e.item->unit("Data");
    const codec::UnframeResult raw = u ? u->decoded() : codec::UnframeResult{};
    codec::ParseResult pr = raw.ok ? codec::ElementStream::parse(raw.raw) : codec::ParseResult{};
    Element *doc = pr.ok ? pr.root.child(0x0690) : nullptr;
    Element *tree = doc ? doc->child(0x07C0) : nullptr;
    if (!tree || !path(doc, {0x07C0, 0x07C0, 0x07C3, 0x07C5}))
        return fail(QStringLiteral("could not load scene"));
    const QList<codec::AssetId> refs = e.item->referenceIds();
    persist::remapReferences(pr.root, [&](quint32 i) { return i < quint32(refs.size()) ? quint32(referenceIndex(*s, refs[int(i)])) : i; });
    keepControlObjectBranch(path(tree, {0x07C0, 0x07C3, 0x07C5}));
    Element g = merged::geometryHeader(QString(), 0);
    Element d(0x0587);
    Element list(0x042D);
    if (const Element *stage = path(doc, {0x0740, 0x0740, 0x0744}))
        for (const Element &x : stage->children)
            if (x.id == 0x042F || x.id == 0x0430 || x.id == 0x0431)
                list.appendChild(x);
    if (list.children.empty()) { // a scene without a stage: an empty merged director
        list.appendChild(newDirectorEntry(m_rt, QString()));
        list.appendChild(Element::leaf(0x0430, u32Bytes(0)));
    }
    d.appendChild(std::move(list));
    d.appendChild(Element::leaf(0x042E, stringBytes(QString())));
    d.appendChild(Element::leaf(0x0432, f64Bytes(0)));
    g.appendChild(std::move(d));
    g.appendChild(*tree);
    // The container holds an embedded geometry, as a merged container does (MS§3.3): the views draw
    // its inner tree.
    Element obj = merged::geometryHeader(QString(), 0);
    obj.appendChild(merged::emptyTree());
    obj.appendChild(Element::leaf(0x1820, u32Bytes(0)));
    Element in(0x030D);
    in.appendChild(merged::withTrailer(std::move(obj)));
    Element holder(0x030D);
    holder.appendChild(std::move(in));
    Element *w = &k->mut().el;
    removeChildren(w, 0x030D);
    const int f = w->childIndex(0x030E);
    if (f >= 0 && f + 1 < int(w->children.size()))
        w->insertChild(w->partOfChild(f + 1), std::move(holder));
    else
        w->appendChild(std::move(holder));
    setU8(kid(w, 0x030E), 1);
    renewObject(m_rt, *k, QStringLiteral("GEOM"), Obj::Geometry);
    const QString name = getString(kid(&k->get().el, 0x0317));
    if (!merged::instantiate(m_rt, *s, *k, std::move(g), name))
        return fail(QStringLiteral("could not load scene"));
    if (Container *again = m_rt.container(kh))
        m_rt.containerChanged(*again);
    m_rt.structureChanged(*s);
    return ok();
}

void Commands::expandGeometryReferences(Scene &s)
{
    const bool dirty = s.dirty;
    for (Container *k : m_rt.preorder(s, true))
        if (merged::isReference(*k) && k->inner.isEmpty())
            instantiateGeometryReference(*k);
    s.dirty = dirty;
}

// --- GEOM SAVE_TO_DATABASE / SAVE_AS "#g" "/folder/name" (MS§7.1, §6.4) ------------------------

Reply Commands::poolGeometrySave(ParsedCommand &c)
{
    const bool toDatabase = c.verb == QLatin1String("SAVE_TO_DATABASE");
    QString where = fmt::engineString(c.args.value(0));
    if (where.startsWith(QLatin1String("GEOM*")))
        where = where.mid(5);
    bool okH = false;
    const Handle h = handleOf(where, &okH);
    const HandleRef *r = okH ? m_rt.ref(h) : nullptr;
    Container *k = r ? m_rt.container(r->container) : nullptr;
    // Never an object of another pool type (MS§7.1 [I], MA-3).
    if (!r || !k || r->kind != Obj::Geometry || k->get().objects.value(QStringLiteral("GEOM")) != h)
        return fail(QStringLiteral("invalid location "));
    Scene *s = m_rt.scene(k->scene);
    AssetStore *store = m_in.assetStore();
    if (!s)
        return fail(QStringLiteral("invalid location "));
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    QString folder, name;
    if (!splitTarget(c.args.value(1), &folder, &name))
        return fail(why::invalidParameter());
    const codec::AssetItem &tpl = m_rt.templates().image();
    if (tpl.units.isEmpty())
        return fail(why::notAvailable());

    // Data: the geometry object as a scene embeds it (MS§6.4), its references in a link
    // list of its own.
    Element root(0);
    root.appendChild(merged::storedGeometry(m_rt, *s, *k, !toDatabase));
    if (root.children.front().children.empty())
        return fail(why::internal());
    v4text::completeAll(&root); // TV§2.1: texts are written with every key of their schema
    QList<codec::AssetId> refs;
    persist::remapReferences(root, [&](quint32 i) {
        if (i >= quint32(s->references.size()))
            return i;
        const codec::AssetId id = s->references[int(i)];
        int at = int(refs.indexOf(id));
        if (at < 0) {
            refs.append(id);
            at = int(refs.size()) - 1;
        }
        return quint32(at);
    });
    codec::AssetItem item = tpl;
    item.id = codec::AssetId();
    item.name = name.toUtf8();
    item.type = 50;
    item.references.clear();
    for (const codec::AssetId &id : std::as_const(refs)) {
        codec::AssetItem::Reference ref;
        ref.id = id;
        if (m_rt.assets.contains(id) && m_rt.assets[id].item) {
            ref.type = m_rt.assets[id].item->type;
            ref.checksum = m_rt.assets[id].item->checksum;
        }
        item.references.append(ref);
    }
    item.units.removeIf([](const codec::AssetUnit &u) { return u.name() == "Original"; });
    for (int i = 0; i < item.units.size(); ++i)
        item.units[i].index = quint16(i);
    item.setUnitStream("Data", codec::ElementStream::serialize(root));
    if (codec::AssetUnit *u = item.unit("Data"))
        u->attributes = {QByteArrayLiteral("Data"), QByteArrayLiteral("-1")};
    if (item.unit("Dependencies")) {
        // <0581 <0004 <200C <200D [u32 0, u32 0]>>>>: no entries (MS§6.4).
        Element counts = Element::leaf(0x200D, QByteArray(8, '\0'));
        Element list(0x200C);
        list.appendChild(std::move(counts));
        Element four(0x0004);
        four.appendChild(std::move(list));
        Element dep(0x0581);
        dep.appendChild(std::move(four));
        Element stream(0);
        stream.appendChild(std::move(dep));
        item.setUnitStream("Dependencies", codec::ElementStream::serialize(stream));
    }
    const QImage large = treeIcon(m_rt, *s, *k, 640, 360), small = thumbs::letterbox(large, 64, 64, qRgb(0, 0, 0));
    for (const char *unit : {"IconSmall", "Icon", "IconLarge"})
        if (codec::AssetUnit *u = item.unit(unit))
            item.setUnitStream(unit, iconStreamWith(u->decoded().raw, qstrcmp(unit, "IconLarge") == 0 ? large : small));

    const QString target = folder == QLatin1String("/") ? u'/' + name : folder + u'/' + name;
    Interpreter *in = &m_in;
    const Handle scene = k->scene;
    const QString C = loc(k->handle);
    // MS§7.1: SAVE_TO_DATABASE names the same object; SAVE_AS a new pool object (the saved
    // asset as loaded), then the control object list.
    auto saved = [in, toDatabase, scene, C, h]() {
        Runtime &rt = in->runtime();
        const Handle icon = toDatabase ? h : rt.allocate(Obj::None, scene);
        emit in->broadcast(QStringLiteral("COMMAND ICON_CHANGED #%1 GEOM*#%1 %2*GEOM").arg(icon).arg(C));
        if (!toDatabase)
            emit in->broadcast(QStringLiteral("COMMAND GUI_REBUILD_CONTROL_OBJECT_LIST"));
    };
    return later([store, folder, name, item, target, saved](std::function<void(Reply)> done) {
        store->ensureFolder(folder, [store, folder, name, item, target, saved, done](const QString &ferr) {
            if (!ferr.isEmpty())
                return done(fail(ferr));
            store->findFile(target, 50, [store, folder, name, item, saved, done](std::optional<codec::AssetId> existing) {
                if (existing) {
                    // An existing name is overwritten silently, same uuid (MS§7.1).
                    const codec::AssetId id = *existing;
                    store->overwrite(id, item, [id, saved, done](const QString &err) {
                        if (err.isEmpty())
                            saved();
                        done(err.isEmpty() ? ok(id.toEngineString(true)) : fail(err));
                    });
                    return;
                }
                store->create(folder, name, item, {}, [saved, done](codec::AssetId id, QString err) {
                    if (err.isEmpty())
                        saved();
                    done(err.isEmpty() ? ok(id.toEngineString(true)) : fail(err));
                });
            });
        });
    });
}

} // namespace obc::native
