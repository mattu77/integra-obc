// Merged geometries: stored form ↔ live model (merge-split-geometry.md MS§6, §7.2).
#include "Merged.h"

#include "Elements.h"
#include "Model.h"
#include "Stage.h"

#include "codec/AssetId.h"

namespace obc::native::merged {

using namespace el;

Element emptyTree()
{
    Element roots(0x07C3);
    roots.setPayload(QByteArray(1, '\0'));
    Element inner(0x07C0);
    inner.appendChild(std::move(roots));
    Element tree(0x07C0);
    tree.appendChild(std::move(inner));
    return tree;
}

// Releases a director's handles and run state.
void releaseDirector(Runtime &rt, Scene &s, const DirectorId &id)
{
    rt.release(id.handle);
    for (Handle e : id.events)
        rt.release(e);
    for (const ActionId &a : id.actions) {
        rt.release(a.handle);
        for (Handle k : a.keys)
            rt.release(k);
    }
    s.runs.remove(id.handle);
    for (const char *p : {"OPEN", "USE_SYSTEM_TIME", "EXECATSTARTFIELD"})
        s.side.remove(QStringLiteral("DIRECTOR*%1*%2").arg(id.handle).arg(QLatin1String(p)));
    if (s.currentDirector == id.handle)
        s.currentDirector = 0;
}

namespace {

// --- director lists (S§12.1: pre-order entries 042F with child counts 0430; MS§6.1: a
// place-holder 0431 stands for a director that lives in a merged geometry) -------------------

struct DNode {
    Element entry{0x042F};
    DirectorId id;
    QList<int> kids;
    bool placeholder = false;
    bool fresh = false;   // made by this expansion (its run state and bindings are new)
    Handle context = 0;   // the owner whose 0587 it came from; 0: the scene's stage
    QString stored;       // its index path inside that context, as the file's channels name it
};

struct DTree {
    QList<DNode> nodes; // [0] = the root ($root, or the merged director of a 0587)
    QList<Element> tail; // other children of the list (kept after the entries)
};

// `ids`: the handles of the entries in list order (the live stage); null: new ones.
DTree parseList(Runtime &rt, Scene &s, const Element &list, const QList<DirectorId> *ids, Handle context)
{
    DTree t;
    QList<int> stack;
    QList<quint32> remaining;
    int entries = 0;
    auto attach = [&](DNode n) {
        while (!remaining.isEmpty() && remaining.last() == 0) {
            remaining.removeLast();
            stack.removeLast();
        }
        const int index = int(t.nodes.size());
        if (!stack.isEmpty()) {
            DNode &p = t.nodes[stack.last()];
            const QString sib = QString::number(p.kids.size());
            n.stored = stack.size() == 1 ? sib : p.stored + u'/' + sib;
            p.kids.append(index);
            --remaining.last();
        }
        t.nodes.append(std::move(n));
        return index;
    };
    // Viz writes the place-holder 0431 without a close token, so the parser nests whatever
    // follows it (the next place-holders) inside it: flattened back into one sequence.
    std::vector<const Element *> seq;
    std::function<void(const Element &)> flat = [&](const Element &e) {
        seq.push_back(&e);
        if (e.id == 0x0431)
            for (const Element &k : e.children)
                flat(k);
    };
    for (const Element &e : list.children)
        flat(e);
    for (size_t i = 0; i < seq.size(); ++i) {
        const Element &e = *seq[i];
        if (e.id == 0x042F) {
            DNode n;
            n.entry = e;
            n.context = context;
            if (ids) {
                n.id = ids->value(entries);
            } else {
                n.fresh = true;
                n.id.handle = rt.allocate(Obj::Director, s.handle);
                if (const Element *keys = path(kid(&e, 0x0429), {0x042A, 0x02CE, 0x02AE}))
                    for (size_t k = 0; k < keys->children.size(); ++k)
                        n.id.events.append(rt.allocate(Obj::Event, s.handle, n.id.handle));
            }
            ++entries;
            quint32 count = 0;
            if (i + 1 < seq.size() && seq[i + 1]->id == 0x0430)
                count = getU32(seq[i + 1]);
            const int index = attach(std::move(n));
            stack.append(index);
            remaining.append(count);
        } else if (e.id == 0x0431) {
            DNode n;
            n.placeholder = true;
            n.context = context;
            if (!stack.isEmpty())
                attach(std::move(n));
        } else if (e.id != 0x0430) {
            t.tail.append(e);
        }
    }
    return t;
}

void emitList(Element *list, const DTree &t, QList<DirectorId> *ids)
{
    list->children.clear();
    list->parts.clear();
    std::function<void(int)> put = [&](int i) {
        const DNode &n = t.nodes[i];
        list->appendChild(n.entry);
        list->appendChild(Element::leaf(0x0430, u32Bytes(quint32(n.kids.size()))));
        if (ids)
            ids->append(n.id);
        for (int k : n.kids)
            put(k);
    };
    if (!t.nodes.isEmpty())
        put(0);
    for (const Element &e : t.tail)
        list->appendChild(e);
}

// Every 02C0 of the channels (02A0) below `e`, through `map`.
bool remapPaths(Element &e, const QHash<QString, QString> &map)
{
    bool changed = false;
    for (Element &k : e.children) {
        if (k.id == 0x02A0) {
            if (Element *p = k.child(0x02C0)) {
                const auto it = map.constFind(getString(p));
                if (it != map.cend() && *it != getString(p)) {
                    setString(p, *it);
                    changed = true;
                }
            }
            continue;
        }
        changed = remapPaths(k, map) || changed;
    }
    return changed;
}

bool usesPaths(const Element &e, const QHash<QString, QString> &map)
{
    for (const Element &k : e.children) {
        if (k.id == 0x02A0) {
            if (const Element *p = k.child(0x02C0); p && map.contains(getString(p)) && map.value(getString(p)) != getString(p))
                return true;
            continue;
        }
        if (usesPaths(k, map))
            return true;
    }
    return false;
}

// The rows of a stored tree <07C3 … <07C5 entries>> (S§5) in pre-order.
void forEachEntry(Element *roots, const std::function<void(Element *container, int depth)> &f)
{
    std::function<void(Element *, int)> walk = [&](Element *list, int depth) {
        if (!list)
            return;
        for (Element &e : list->children) {
            if (e.id == 0x07C4) {
                if (Element *c = kid(&e, 0x0300))
                    f(c, depth);
            } else if (e.id == 0x07C5) {
                walk(&e, depth + 1);
            }
        }
    };
    walk(kid(roots, 0x07C5), 0);
}

bool hasEntries(const Element *roots07C3)
{
    const Element *l = kid(roots07C3, 0x07C5);
    return l && !l->children.empty();
}

// The expansion of stored trees into the live model, over one edit of the stage list.
class Expander
{
public:
    Expander(Runtime &rt, Scene &s)
        : m_rt(rt)
        , m_s(s)
    {
        m_list = path(s.document(), {0x0740, 0x0740, 0x0744});
        if (m_list)
            m_t = parseList(rt, s, *m_list, &s.directors, 0);
    }

    // The embedded tree of `owner` (and of the containers inside it).
    void embedded(Container &owner, int ctx)
    {
        const Element *g0 = model::geometryObject(const_cast<Element *>(&owner.get().el));
        if (!g0 || !hasEntries(path(g0, {0x07C0, 0x07C0, 0x07C3})))
            return;
        Element *g = model::geometryObject(&owner.mut().el);
        build(owner, g, ctx, QString(), false);
    }

    // The tree of a geometry object that is not the owner's own (a reference's asset).
    bool reference(Container &owner, Element &g, const QString &name)
    {
        if (!hasEntries(path(&g, {0x07C0, 0x07C0, 0x07C3})))
            return false;
        build(owner, &g, 0, name, true);
        return true;
    }

    void finish()
    {
        if (!m_list)
            return;
        // Place-holders nothing filled (a reference whose asset is not loaded yet) go; the
        // directors after them move up, their channels follow below.
        for (DNode &n : m_t.nodes)
            n.kids.removeIf([&](int k) { return m_t.nodes[k].placeholder; });
        m_s.directors.clear();
        emitList(m_list, m_t, &m_s.directors);
        for (const DNode &n : std::as_const(m_t.nodes)) {
            if (n.placeholder || !n.fresh)
                continue;
            m_rt.bind(n.id.handle, Obj::Director, m_s.handle);
            if (!m_s.runs.contains(n.id.handle))
                m_s.runs.insert(n.id.handle, DirectorRun{});
        }
        // Live paths, and what the stored paths of each context become.
        QHash<Handle, QString> live;
        for (const stage::DirNode &d : stage::directors(m_s))
            live.insert(d.handle, d.path);
        QHash<Handle, QHash<QString, QString>> maps; // context → stored → live
        for (int i = 1; i < m_t.nodes.size(); ++i) {
            const DNode &n = m_t.nodes[i];
            if (n.placeholder || m_roots.contains(i))
                continue;
            maps[n.context].insert(n.stored, live.value(n.id.handle));
        }
        // The containers that were there before name the stage's directors (rows, actors and
        // the trees of other merged geometries): they follow directors that moved.
        if (const auto scene = maps.value(0); !scene.isEmpty())
            for (Container *k : m_rt.preorder(m_s, true) + m_s.actors)
                if (!m_fresh.contains(k->handle))
                    rewriteChannelPaths(m_rt, *k, scene);
        for (Handle oh : std::as_const(m_owners))
            if (Container *owner = m_rt.container(oh))
                for (Container *k : m_rt.innerPreorder(*owner, false))
                    rewriteChannelPaths(m_rt, *k, maps.value(oh));
        m_s.directorLengths.clear();
        m_s.directorExtents.clear();
    }

private:
    int firstPlaceholder(int from) const
    {
        for (int k : m_t.nodes[from].kids) {
            if (m_t.nodes[k].placeholder)
                return k;
            if (const int found = firstPlaceholder(k); found >= 0)
                return found;
        }
        return -1;
    }

    void build(Container &owner, Element *g, int ctx, const QString &name, bool reference)
    {
        int inner = ctx;
        if (Element *dirs = path(g, {0x0587, 0x042D}); dirs && dirs->child(0x042F) && m_list) {
            DTree sub = parseList(m_rt, m_s, *dirs, nullptr, owner.handle);
            if (!name.isEmpty())
                setString(path(&sub.nodes[0].entry, {0x0429, 0x0422}), name);
            // Graft: the first open place-holder of the enclosing director tree in pre-order
            // (MS-5 [I]), else the end of its top level.
            const int offset = int(m_t.nodes.size());
            for (DNode &n : sub.nodes) {
                for (int &k : n.kids)
                    k += offset;
                m_t.nodes.append(std::move(n));
            }
            const int at = firstPlaceholder(ctx);
            if (at >= 0) {
                for (DNode &n : m_t.nodes)
                    for (int &k : n.kids)
                        if (k == at)
                            k = offset;
                m_t.nodes[at].kids.clear(); // detached
            } else if (reference && ctx == 0) {
                // MS§7.2 [V:2606, 2626]: the director of a loaded reference becomes the second
                // top-level director (MS-12: the rule behind it is not known).
                QList<int> &top = m_t.nodes[0].kids;
                top.insert(std::min<qsizetype>(1, top.size()), offset);
            } else {
                m_t.nodes[ctx].kids.append(offset);
            }
            m_roots.insert(offset);
            inner = offset;
            const Handle m = m_t.nodes[offset].id.handle;
            owner.mut().mergedDirector = m;
            m_s.side.insert(QStringLiteral("DIRECTOR*%1*OPEN").arg(m), QStringLiteral("0")); // MS§3.4: collapsed
            if (!reference) {
                dirs->children.clear();
                dirs->parts.clear();
            }
        }
        m_owners.append(owner.handle);
        // The containers (S§5), moved out of the geometry.
        Element *roots = path(g, {0x07C0, 0x07C0, 0x07C3});
        QList<Container *> stack, made;
        forEachEntry(roots, [&](Element *el, int depth) {
            auto d = std::make_shared<ContainerData>();
            d->el = std::move(*el);
            if (reference)
                setString(kid(&d->el, 0x0349), codec::AssetId::createRandom().toEngineString());
            model::allocateObjects(m_rt, m_s.handle, *d);
            model::allocateChannels(m_rt, m_s.handle, *d);
            Container *c = m_rt.createContainer(m_s, d);
            while (stack.size() > depth)
                stack.removeLast();
            if (stack.isEmpty()) {
                c->parent = &owner;
                c->innerRoot = true;
                owner.inner.append(c);
            } else {
                c->parent = stack.last();
                c->parent->children.append(c);
            }
            stack.append(c);
            made.append(c);
            m_fresh.insert(c->handle);
        });
        if (!reference) {
            Element *holder = model::geometryObject(&owner.mut().el);
            const int ti = holder ? holder->childIndex(0x07C0) : -1;
            if (ti >= 0)
                holder->children[size_t(ti)] = emptyTree();
        }
        for (Container *c : std::as_const(made))
            embedded(*c, inner);
    }

    Runtime &m_rt;
    Scene &m_s;
    Element *m_list = nullptr;
    DTree m_t;
    QSet<int> m_roots;     // merged directors grafted here
    QList<Handle> m_owners;
    QSet<Handle> m_fresh;  // containers made here: their channel paths are still the stored ones
};

// --- the stored form ------------------------------------------------------------------------

struct StoredStage {
    QList<stage::DirNode> tree;
    QHash<Handle, Handle> embedded; // merged director → its owner (embedded trees)
    QSet<Handle> referenced;        // merged directors of reference instances: not stored
    QHash<QString, QString> paths;  // live director path → the path its channels are stored with
    QHash<Handle, QString> position; // merged director → 042E
    bool any = false;
};

StoredStage storedStage(Runtime &rt, Scene &s, const Container *asEmbedded = nullptr)
{
    StoredStage st;
    st.tree = stage::directors(s);
    for (Container *k : rt.preorder(s, true))
        if (const Handle m = k->get().mergedDirector) {
            if ((isReference(*k) || isTransient(*k)) && k != asEmbedded)
                st.referenced.insert(m);
            else
                st.embedded.insert(m, k->handle);
        }
    st.any = !st.embedded.isEmpty() || !st.referenced.isEmpty();
    // `prefix`: the stored path of the context's parent node ("" at a context's top).
    std::function<void(int, const QString &, bool)> walk = [&](int i, const QString &prefix, bool top) {
        int slot = 0;
        for (int ci : st.tree[i].children) {
            const stage::DirNode &c = st.tree[ci];
            if (st.referenced.contains(c.handle))
                continue;
            const QString here = top ? QString::number(slot) : prefix + u'/' + QString::number(slot);
            ++slot;
            if (st.embedded.contains(c.handle)) {
                st.position.insert(c.handle, here);
                walk(ci, QString(), true); // a context of its own: its children are "0", "1", …
                continue;
            }
            st.paths.insert(c.path, here);
            walk(ci, here, false);
        }
    };
    if (!st.tree.isEmpty())
        walk(0, QString(), true);
    return st;
}

// <042D entries> of the merged director `m`: its subtree in pre-order, a place-holder for
// every merged director inside it.
Element directorEntries(const StoredStage &st, Handle m)
{
    Element out(0x042D);
    const stage::DirNode *root = stage::director(st.tree, m);
    if (!root)
        return out;
    std::function<void(const stage::DirNode &)> put = [&](const stage::DirNode &d) {
        out.appendChild(*d.entry);
        quint32 count = 0;
        for (int ci : d.children)
            count += st.referenced.contains(st.tree[ci].handle) ? 0 : 1;
        out.appendChild(Element::leaf(0x0430, u32Bytes(count)));
        for (int ci : d.children) {
            const stage::DirNode &c = st.tree[ci];
            if (st.referenced.contains(c.handle))
                continue;
            if (st.embedded.contains(c.handle))
                out.appendChild(Element::leaf(0x0431, u32Bytes(0)));
            else
                put(c);
        }
    };
    put(*root);
    return out;
}

Element treeElement(const QList<Container *> &rootsIn, const std::function<Element(const Container &)> &elementOf)
{
    // A Transition Logic object a Toggle loaded is not stored (TL§1.6 "save").
    const auto kept = [](const QList<Container *> &items) {
        QList<Container *> out;
        for (Container *k : items)
            if (!isTransient(*k))
                out.append(k);
        return out;
    };
    std::function<Element(const QList<Container *> &)> list = [&](const QList<Container *> &items) {
        Element l(0x07C5);
        for (Container *k : items) {
            const QList<Container *> children = kept(k->children);
            Element entry(0x07C4);
            entry.appendChild(elementOf(*k));
            entry.appendPayload(QByteArray(1, char(children.isEmpty() ? 0 : 1)));
            l.appendChild(std::move(entry));
            if (!children.isEmpty())
                l.appendChild(list(children));
        }
        return l;
    };
    const QList<Container *> roots = kept(rootsIn);
    Element r(0x07C3);
    r.setPayload(QByteArray(1, char(roots.isEmpty() ? 0 : 1)));
    if (!roots.isEmpty())
        r.appendChild(list(roots));
    Element inner(0x07C0);
    inner.appendChild(std::move(r));
    Element tree(0x07C0);
    tree.appendChild(std::move(inner));
    return tree;
}

// The 0300 of `c` as stored: its tree and 0587 filled in (channel paths still live).
Element storedElement(Runtime &rt, const StoredStage &st, const Container &c, const Container *asEmbedded, bool freshIds)
{
    Element e = c.get().el;
    if (freshIds && rt.innerOwner(c))
        setString(kid(&e, 0x0349), codec::AssetId::createRandom().toEngineString()); // MS§6.4
    if (c.inner.isEmpty())
        return e;
    Element *g = model::geometryObject(&e);
    if (!g) {
        if (&c != asEmbedded)
            return e; // a reference stays one (AD§3.5, MS-1)
        // The instance of a reference saved as an asset of its own: an embedded kind 0 object.
        Element *holder = kid(&e, 0x030D);
        if (!holder)
            return e;
        Element obj = geometryHeader(QString(), 0);
        obj.appendChild(emptyTree());
        obj.appendChild(Element::leaf(0x1820, u32Bytes(contentFlags(rt, c))));
        Element in(0x030D);
        in.appendChild(withTrailer(std::move(obj)));
        holder->children.clear();
        holder->parts.clear();
        holder->appendChild(std::move(in));
        g = model::geometryObject(&e);
    }
    const auto inner = [&](const Container &k) { return storedElement(rt, st, k, asEmbedded, freshIds); };
    const int ti = g->childIndex(0x07C0);
    if (ti >= 0)
        g->children[size_t(ti)] = treeElement(c.inner, inner);
    // 0587 (MS§6.2): before the tree.
    const Handle m = c.get().mergedDirector;
    int di = g->childIndex(0x0587);
    if (!m || !st.embedded.contains(m)) {
        if (di >= 0)
            g->removeChild(di);
        return e;
    }
    if (di < 0) {
        Element d(0x0587);
        d.appendChild(Element(0x042D));
        d.appendChild(Element::leaf(0x042E, stringBytes(QString())));
        d.appendChild(Element::leaf(0x0432, f64Bytes(0)));
        const int before = g->childIndex(0x07C0);
        if (before >= 0)
            g->insertChild(g->partOfChild(before), std::move(d));
        else
            g->appendChild(std::move(d));
        di = g->childIndex(0x0587);
    }
    Element *d = &g->children[size_t(di)];
    const int ei = d->childIndex(0x042D);
    if (ei >= 0)
        d->children[size_t(ei)] = directorEntries(st, m);
    else
        d->insertChild(d->children.empty() ? -1 : d->partOfChild(0), directorEntries(st, m));
    if (Element *pos = kid(d, 0x042E))
        setString(pos, st.position.value(m));
    return e;
}

} // namespace

bool isTransient(const Container &k)
{
    return k.get().side.contains(QStringLiteral("OBC_TL_OBJECT"));
}

bool isReference(const Container &k)
{
    return path(&k.get().el, {0x030D, 0x030F}) != nullptr;
}

bool hasTree(const Container &k)
{
    return !k.inner.isEmpty();
}

Element withTrailer(Element e) // ES§6.6: the empty lists every object ends with
{
    Element t(0x2101);
    t.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    e.appendChild(std::move(t));
    e.appendChild(Element::leaf(0x3FFB, QByteArray(1, '\0')));
    Element tail(0x3FFC);
    Element list(0x2003);
    list.appendChild(Element::leaf(0x2004, QByteArray(8, '\0')));
    tail.appendChild(std::move(list));
    e.appendChild(std::move(tail));
    return e;
}

Element geometryHeader(const QString &name, quint32 kind)
{
    Element g(0x0581);
    g.appendChild(Element::leaf(0x0522, stringBytes(name)));
    g.appendChild(Element::leaf(0x051D, u32Bytes(999)));
    g.appendChild(Element::leaf(0x0528, f32Bytes({1.0f})));
    g.appendChild(Element::leaf(0x0584, u32Bytes(1)));
    g.appendChild(Element::leaf(0x0585, f32Bytes({60.0f})));
    g.appendChild(Element::leaf(0x0572, u32Bytes(kind)));
    Element lod = Element::leaf(0x0521, u32Bytes(1));
    static const float pairs[6][2] = {{100, 350}, {80, 250}, {60, 170}, {40, 100}, {20, 50}, {10, 20}};
    for (int i = 0; i < 6; ++i) {
        lod.appendChild(Element::leaf(0x0001, u32Bytes(quint32(i))));
        lod.appendChild(Element::leaf(0x051F, f32Bytes({pairs[i][0]})));
        lod.appendChild(Element::leaf(0x0520, f32Bytes({pairs[i][1]})));
    }
    g.appendChild(std::move(lod));
    return g;
}

void rewriteChannelPaths(Runtime &rt, Container &k, const QHash<QString, QString> &map)
{
    if (map.isEmpty() || !usesPaths(k.get().el, map))
        return;
    Element *e = &k.mut().el;
    remapPaths(*e, map);
    rt.containerChanged(k, false);
}

void expandLoaded(Runtime &rt, Scene &s)
{
    Expander x(rt, s);
    for (Container *k : rt.preorder(s))
        x.embedded(*k, 0);
    x.finish();
}

bool instantiate(Runtime &rt, Scene &s, Container &owner, Element g, const QString &name)
{
    Expander x(rt, s);
    if (!x.reference(owner, g, name))
        return false;
    x.finish();
    return true;
}

void removeDirectors(Runtime &rt, Scene &s, const QSet<Handle> &roots)
{
    if (roots.isEmpty())
        return;
    const QList<stage::DirNode> tree = stage::directors(s);
    QList<int> doomed;
    for (const stage::DirNode &d : tree)
        if (d.depth > 0 && roots.contains(d.handle) && !doomed.contains(d.index))
            doomed.append(d.index);
    for (int i = 0; i < doomed.size(); ++i)
        for (int c : tree[doomed[i]].children)
            if (!doomed.contains(c))
                doomed.append(c);
    if (doomed.isEmpty())
        return;
    stage::EditTree t = stage::editTree(s);
    for (int i : std::as_const(doomed))
        releaseDirector(rt, s, t.nodes[i].id);
    QList<stage::EditTree::Node> kept;
    QHash<int, int> remap;
    for (int i = 0; i < t.nodes.size(); ++i)
        if (!doomed.contains(i)) {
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
    stage::commitTree(rt, s, t);
}

void dropTree(Runtime &rt, Scene &s, Container &owner)
{
    QSet<Handle> directors;
    if (const Handle m = owner.get().mergedDirector)
        directors.insert(m);
    for (Container *k : rt.innerPreorder(owner))
        if (const Handle m = k->get().mergedDirector)
            directors.insert(m);
    for (Container *k : QList<Container *>(owner.inner))
        rt.destroyContainer(k);
    owner.inner.clear();
    if (owner.get().mergedDirector)
        owner.mut().mergedDirector = 0;
    removeDirectors(rt, s, directors);
}

quint32 contentFlags(Runtime &rt, const Container &owner)
{
    // MS§6.3 [C][I]: 0x40 a script holder, 0x10 a texture, 0x01 function plugins,
    // 0x100 a reference to a geometry asset, 0x04 any geometry.
    quint32 f = 0;
    for (Container *k : rt.innerPreorder(owner)) {
        Element *c = const_cast<Element *>(&k->get().el);
        if (model::hasScript(c))
            f |= 0x40;
        if (model::has(c, 0x0322) || el::find(c, 0x0770))
            f |= 0x10;
        if (!model::functionNames(c).isEmpty())
            f |= 0x01;
        if (isReference(*k))
            f |= 0x100;
        if (model::hasGeometry(c))
            f |= 0x04;
    }
    return f;
}

Element storedRoot(Runtime &rt, Scene &s, QList<Handle> *order)
{
    const StoredStage st = storedStage(rt, s);
    Element root = s.root;
    Element *doc = root.child(0x0690);
    Element *tree = doc ? doc->path({0x07C0, 0x07C0, 0x07C3}) : nullptr;
    if (!tree)
        return root;
    if (order)
        *order = [&] {
            QList<Handle> l;
            for (Container *k : rt.preorder(s)) {
                bool skipped = false;
                for (const Container *a = k; a && !skipped; a = a->parent)
                    skipped = isTransient(*a);
                if (!skipped)
                    l.append(k->handle);
            }
            return l;
        }();
    const auto elementOf = [&](const Container &k) { return storedElement(rt, st, k, nullptr, false); };
    Element built = treeElement(s.roots, elementOf);
    *tree = std::move(*built.path({0x07C0, 0x07C3}));
    if (!st.any)
        return root;
    // Channel paths as stored: relative to the merged director inside a tree, and without
    // the directors that are not written (MS§6.1).
    remapPaths(root, st.paths);
    // The stage: a place-holder where a merged director is (MS§6.1), nothing for the
    // per-container director of a reference (MS-1 [I]).
    if (Element *list = path(doc, {0x0740, 0x0740, 0x0744})) {
        QList<Element> tail;
        for (const Element &e : list->children)
            if (e.id != 0x042F && e.id != 0x0430 && e.id != 0x0431)
                tail.append(e);
        list->children.clear();
        list->parts.clear();
        std::function<void(const stage::DirNode &)> put = [&](const stage::DirNode &d) {
            list->appendChild(*d.entry);
            quint32 count = 0;
            for (int ci : d.children)
                count += st.referenced.contains(st.tree[ci].handle) ? 0 : 1;
            list->appendChild(Element::leaf(0x0430, u32Bytes(count)));
            for (int ci : d.children) {
                const stage::DirNode &c = st.tree[ci];
                if (st.referenced.contains(c.handle))
                    continue;
                if (st.embedded.contains(c.handle))
                    list->appendChild(Element::leaf(0x0431, u32Bytes(0)));
                else
                    put(c);
            }
        };
        if (!st.tree.isEmpty())
            put(st.tree.first());
        for (const Element &e : tail)
            list->appendChild(e);
    }
    return root;
}

Element storedGeometry(Runtime &rt, Scene &s, const Container &k, bool position)
{
    const StoredStage st = storedStage(rt, s, &k);
    Element e = storedElement(rt, st, k, &k, true);
    Element *g = model::geometryObject(&e);
    if (!g)
        return Element(0x0581);
    remapPaths(*g, st.paths);
    if (!position)
        if (Element *d = kid(g, 0x0587)) {
            removeChildren(d, 0x042E);
            removeChildren(d, 0x0432);
        }
    return *g;
}

} // namespace obc::native::merged
