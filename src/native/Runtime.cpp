#include "Runtime.h"

#include "codec/LiveChannels.h"

#include "GfxChannels.h"
#include "Interpreter.h"

#include "SceneMirror.h"
#include "V4Scene.h"
#include "Templates.h"

#include "codec/SceneData.h"
#include "codec/VdbFile.h"
#include "render/DataFieldTable.h"

namespace obc::native {
using codec::Element;

Scene::Scene() = default;
Scene::~Scene() = default;

Runtime::Runtime()
    : m_templates(std::make_unique<Templates>())
{
    clock.start();
    dataFields = std::make_shared<render::DataFieldTable>();
    // A scene whose interpreter mirror was retired (a structure change) only holds its fields: an
    // assignment to one of them rebuilds the mirror so that its readers hear it (PC4C§10).
    dataFields->setResolver([this](quint64 group) {
        if (Scene *s = scene(Handle(group)))
            mirror(*s).live();
    });
}

Runtime::~Runtime()
{
    GfxScenes::instance().clearOwner(this); // its GFX channels show nothing any more
    dataFields->setResolver({}); // the mirrors still to be destroyed must not rebuild one
}

Handle Runtime::allocate(Obj kind, Handle scene, Handle container, const QString &slot, int index)
{
    const Handle h = m_next++;
    bind(h, kind, scene, container, slot, index);
    return h;
}

Handle Runtime::liveImageHandle(int channel)
{
    if (Handle h = m_liveImages.value(channel))
        return h;
    const Handle h = m_next++;
    m_liveImages.insert(channel, h);
    m_liveImageChannels.insert(h, channel);
    return h;
}

Handle Runtime::builtInImageHandle(const QString &name)
{
    if (Handle h = m_builtInImages.value(name))
        return h;
    const Handle h = m_next++;
    m_builtInImages.insert(name, h);
    return h;
}

Handle Runtime::mediaChannelHandle(Handle scene, int picture)
{
    if (Handle h = m_mediaChannels.value({scene, picture}))
        return h;
    const Handle h = m_next++;
    m_mediaChannels.insert({scene, picture}, h);
    m_mediaChannelOf.insert(h, {scene, picture});
    return h;
}

void Runtime::bind(Handle h, Obj kind, Handle scene, Handle container, const QString &slot, int index)
{
    HandleRef r;
    r.kind = kind;
    r.scene = scene;
    r.container = container;
    r.slot = slot;
    r.index = index;
    m_handles.insert(h, r);
    if (h >= m_next)
        m_next = h + 1;
}

const HandleRef *Runtime::ref(Handle h) const
{
    auto it = m_handles.find(h);
    return it == m_handles.end() ? nullptr : &*it;
}

Scene *Runtime::scene(Handle h) const
{
    return m_sceneIndex.value(h);
}

Container *Runtime::container(Handle h) const
{
    return m_containers.value(h);
}

QList<Scene *> Runtime::scenes() const
{
    QList<Scene *> out;
    for (const auto &s : m_scenes)
        out.append(s.get());
    return out;
}

Scene *Runtime::addScene(std::unique_ptr<Scene> s)
{
    Scene *p = s.get();
    m_sceneIndex.insert(p->handle, p);
    m_scenes.push_back(std::move(s));
    return p;
}

void Runtime::removeScene(Handle h)
{
    Scene *s = scene(h);
    if (!s)
        return;
    for (Container *a : QList<Container *>(s->actors))
        destroyContainer(a);
    s->actors.clear();
    for (Container *c : QList<Container *>(s->roots))
        destroyContainer(c);
    s->roots.clear();
    for (auto it = m_handles.begin(); it != m_handles.end();) {
        if (it->scene == h)
            it = m_handles.erase(it);
        else
            ++it;
    }
    m_sceneIndex.remove(h);
    for (auto it = m_scenes.begin(); it != m_scenes.end(); ++it)
        if (it->get() == s) {
            m_scenes.erase(it);
            break;
        }
    for (View &v : views)
        if (v.scene == h) {
            v.scene = 0;
            v.stateDirty = true;
        }
    dataFields->closeGroup(quint64(h)); // its readers' and writers' fields go with it (PC4C§10 [V])
}

Container *Runtime::createContainer(Scene &s, std::shared_ptr<ContainerData> data, Handle handle)
{
    auto c = std::make_unique<Container>();
    c->handle = handle ? handle : allocate(Obj::Container, s.handle);
    if (handle)
        bind(handle, Obj::Container, s.handle);
    c->scene = s.handle;
    c->data = std::move(data);
    Container *p = c.get();
    m_containers.insert(p->handle, p);
    m_containerStore.emplace(p->handle, std::move(c));
    registerObjects(*p);
    return p;
}

void Runtime::registerObjects(Container &c)
{
    const ContainerData &d = c.get();
    for (auto it = d.objects.begin(); it != d.objects.end(); ++it) {
        Obj kind = Obj::None;
        const QString &slot = it.key();
        if (slot == QLatin1String("GEOM"))
            kind = Obj::Geometry;
        else if (slot == QLatin1String("GEOM_PLUGIN"))
            kind = Obj::GeometryPlugin;
        else if (slot == QLatin1String("MATERIAL"))
            kind = Obj::Material;
        else if (slot == QLatin1String("MATERIAL_DEFINITION"))
            kind = Obj::MaterialDefinition;
        else if (slot == QLatin1String("TEXTURE"))
            kind = Obj::Texture;
        else if (slot == QLatin1String("IMAGE"))
            kind = Obj::TextureImage;
        else if (slot == QLatin1String("LIGHT"))
            kind = Obj::Light;
        else if (slot == QLatin1String("ALPHA"))
            kind = Obj::Alpha;
        else if (slot == QLatin1String("KEY"))
            kind = Obj::Key;
        else if (slot == QLatin1String("EXPERT"))
            kind = Obj::Expert;
        else if (slot == QLatin1String("GLOBAL_ILLUM_SETTINGS"))
            kind = Obj::GlobalIllum;
        else if (slot == QLatin1String("SCRIPT") || slot.startsWith(QLatin1String("SCRIPT*")))
            kind = Obj::Script;
        else if (slot == QLatin1String("SUBSCENE"))
            kind = Obj::SubsceneWrapper;
        else if (slot.startsWith(QLatin1String("FUNCTION*")))
            kind = Obj::Function;
        else if (slot == QLatin1String("SHADER"))
            kind = Obj::Shader;
        else if (slot == QLatin1String("ANIMATION"))
            kind = Obj::Animation;
        else if (slot.contains(QLatin1String("*SLOTS*")))
            kind = Obj::BuiltInObject;
        bind(it.value(), kind, c.scene, c.handle, slot);
    }
    std::function<void(const ChannelId &, const QString &)> bindChannel = [&](const ChannelId &ch, const QString &owner) {
        bind(ch.handle, Obj::Channel, c.scene, c.handle, owner);
        for (Handle k : ch.keys)
            bind(k, Obj::Keyframe, c.scene, c.handle, QString::number(ch.handle));
        for (const ChannelId &sub : ch.subs)
            bindChannel(sub, owner);
    };
    for (auto it = d.channels.begin(); it != d.channels.end(); ++it)
        for (const ChannelId &ch : it.value())
            bindChannel(ch, it.key());
}

void Runtime::releaseChannel(const ChannelId &id)
{
    release(id.handle);
    for (Handle k : id.keys)
        release(k);
    for (const ChannelId &sub : id.subs)
        releaseChannel(sub);
}

void Runtime::releaseObjects(const Container &c)
{
    const ContainerData &d = c.get();
    for (Handle h : d.objects)
        if (const HandleRef *r = ref(h); r && r->container == c.handle)
            release(h);
    for (const QList<ChannelId> &list : d.channels)
        for (const ChannelId &ch : list)
            releaseChannel(ch);
}

void Runtime::destroyContainer(Container *c)
{
    if (!c)
        return;
    for (Container *k : QList<Container *>(c->inner))
        destroyContainer(k);
    for (Container *k : QList<Container *>(c->children))
        destroyContainer(k);
    if (Scene *s = scene(c->scene)) {
        QList<Container *> &sib = siblings(*s, c);
        sib.removeAll(c);
        s->edited.removeAll(c->handle);
    }
    releaseObjects(*c);
    release(c->handle);
    if (scripts)
        scripts->containerGone(c->handle);
    m_containers.remove(c->handle);
    ++containersRemoved;
    m_containerStore.erase(c->handle);
}

QList<Container *> Runtime::stageObjects(const Scene &s) const
{
    return preorder(s, true) + s.actors;
}

Element *Runtime::actorElement(Scene &s, const QString &name)
{
    if (name == QLatin1String("SCENE"))
        return s.document();
    bool ok = false;
    if (name.startsWith(QLatin1String("CAMERA"))) {
        const int n = name.mid(6).toInt(&ok);
        return ok ? const_cast<Element *>(sceneListItem(s, 0x06A9, 0x0270, n - 1)) : nullptr;
    }
    if (name.startsWith(QLatin1String("LIGHT"))) {
        const int n = name.mid(5).toInt(&ok);
        return ok ? const_cast<Element *>(sceneListItem(s, 0x06A0, 0x05E0, n - 1)) : nullptr;
    }
    // A Live / Clip channel's record (CL§4.4: its stage list sits in the record).
    if (name.startsWith(QLatin1String("VIDEOIN")) || name.startsWith(QLatin1String("CLIPIN"))) {
        const bool clip = name.startsWith(QLatin1String("CLIPIN"));
        const int n = name.mid(clip ? 6 : 7).toInt(&ok);
        return ok ? codec::mediaChannelRecord(s.document(), clip ? codec::MediaKind::Clip : codec::MediaKind::Live, n) : nullptr;
    }
    if (name.startsWith(QLatin1String("GFX"))) { // a GFX channel's record (GFX§2.7)
        const int n = name.mid(3).toInt(&ok);
        return ok ? codec::mediaChannelRecord(s.document(), codec::MediaKind::Gfx, n) : nullptr;
    }
    return nullptr;
}

Container *Runtime::actor(Scene &s, const QString &name, bool create)
{
    for (Container *a : std::as_const(s.actors))
        if (a->actor == name)
            return a;
    Element *e = actorElement(s, name);
    if (!e || (!create && !e->child(0x0223)))
        return nullptr;
    auto d = std::make_shared<ContainerData>();
    d->el = Element(0x0300);
    if (const Element *list = e->child(0x0223))
        d->el.appendChild(*list);
    Container *c = createContainer(s, std::move(d));
    c->actor = name;
    s.actors.append(c);
    return c;
}

void Runtime::syncActor(Scene &s, Container &a)
{
    Element *e = actorElement(s, a.actor);
    if (!e)
        return;
    const Element *list = a.get().el.child(0x0223);
    const int at = e->childIndex(0x0223);
    if (!list) {
        if (at >= 0)
            e->removeChild(at);
        return;
    }
    if (at >= 0)
        e->children[size_t(at)] = *list;
    else if (const int t = e->childIndex(0x2101); t >= 0)
        e->insertChild(e->partOfChild(t), *list); // before an object trailer (CL§3.2: 0223 last before 2101)
    else
        e->appendChild(*list); // a new channel list goes last [I]
}

QList<Container *> Runtime::preorder(const Scene &s, bool withInner) const
{
    QList<Container *> out;
    std::function<void(const QList<Container *> &)> walk = [&](const QList<Container *> &list) {
        for (Container *c : list) {
            out.append(c);
            if (withInner)
                walk(c->inner);
            walk(c->children);
        }
    };
    walk(s.roots);
    return out;
}

QList<Container *> Runtime::innerPreorder(const Container &owner, bool nested) const
{
    QList<Container *> out;
    std::function<void(const QList<Container *> &)> walk = [&](const QList<Container *> &list) {
        for (Container *c : list) {
            out.append(c);
            if (nested)
                walk(c->inner);
            walk(c->children);
        }
    };
    walk(owner.inner);
    return out;
}

Container *Runtime::innerOwner(const Container &c) const
{
    for (const Container *k = &c; k; k = k->parent)
        if (k->innerRoot)
            return k->parent;
    return nullptr;
}

Container *Runtime::geometryOwner(const Container &c) const
{
    Container *top = nullptr;
    for (Container *o = innerOwner(c); o; o = innerOwner(*o))
        top = o;
    return top;
}

Element Runtime::viewElement(const Container &c) const
{
    if (c.inner.isEmpty())
        return c.get().el;
    Element e = c.get().el;
    // S§5 nesting, as assembleRoot builds the scene's tree.
    std::function<Element(const QList<Container *> &)> list = [&](const QList<Container *> &items) {
        Element l(0x07C5);
        for (Container *k : items) {
            Element entry(0x07C4);
            entry.appendChild(viewElement(*k));
            entry.appendPayload(QByteArray(1, char(k->children.isEmpty() ? 0 : 1)));
            l.appendChild(std::move(entry));
            if (!k->children.isEmpty())
                l.appendChild(list(k->children));
        }
        return l;
    };
    Element roots(0x07C3);
    roots.setPayload(QByteArray(1, '\1'));
    roots.appendChild(list(c.inner));
    Element inner(0x07C0);
    inner.appendChild(std::move(roots));
    Element tree(0x07C0);
    tree.appendChild(std::move(inner));
    Element *holder = e.child(0x030D);
    Element *g = holder ? holder->path({0x030D, 0x0581}) : nullptr;
    if (!g && holder) {
        // A reference (MS§7.2): the views get its per-container tree instance as an
        // embedded geometry.
        Element obj(0x0581);
        obj.appendChild(Element::leaf(0x0572, QByteArray(4, '\0')));
        Element in(0x030D);
        in.appendChild(std::move(obj));
        holder->children.clear();
        holder->parts.clear();
        holder->appendChild(std::move(in));
        g = holder->path({0x030D, 0x0581});
    }
    if (!g)
        return e;
    const int at = g->childIndex(0x07C0);
    if (at >= 0)
        g->children[size_t(at)] = std::move(tree);
    else
        g->appendChild(std::move(tree));
    g->appendChild(Element::leaf(0x7F07, QByteArray(1, '\1'))); // live tree: director paths are the scene's
    return e;
}

const Container *Runtime::treeHolder(const Container &c)
{
    for (const Container *x = &c; x; x = x->parent)
        if (x->innerRoot)
            return x->parent;
    return nullptr;
}

Container *Runtime::resolveRef(const Scene &s, const Container *context, const QString &ref) const
{
    QString r = ref.trimmed();
    if (r.startsWith(QLatin1String("CONTAINER|")))
        r = r.mid(10);
    QStringList parts = r.split(u'/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.takeFirst() != QLatin1String("T0"))
        return nullptr;
    auto walk = [&](const QList<Container *> *list) -> Container * {
        Container *found = nullptr;
        for (const QString &part : std::as_const(parts)) {
            bool ok = false;
            const int i = part.toInt(&ok) - 1;
            if (!ok || i < 0 || i >= list->size())
                return nullptr;
            found = (*list)[i];
            list = found->children.isEmpty() && !found->inner.isEmpty() ? &found->inner : &found->children;
        }
        return found;
    };
    if (const Container *h = context ? treeHolder(*context) : nullptr)
        if (Container *n = walk(&h->inner))
            return n;
    return walk(&s.roots);
}

QString Runtime::refOf(const Container *context, const Container &target) const
{
    const Container *h = context ? treeHolder(*context) : nullptr;
    auto build = [&](const Container *stop) -> QString {
        QStringList parts;
        const Container *cur = &target;
        for (; cur && cur != stop; cur = cur->parent) {
            const Scene *sc = scene(cur->scene);
            const QList<Container *> &sib = cur->innerRoot && cur->parent ? cur->parent->inner : cur->parent ? cur->parent->children : sc->roots;
            parts.prepend(QString::number(sib.indexOf(const_cast<Container *>(cur)) + 1));
        }
        if (cur != stop)
            return QString();
        return QStringLiteral("CONTAINER|T0/") + parts.join(u'/');
    };
    if (h)
        if (const QString in = build(h); !in.isEmpty())
            return in;
    return build(nullptr);
}

Container *Runtime::byPath(const Scene &s, const QString &path) const
{
    const QList<Container *> *level = &s.roots;
    Container *found = nullptr;
    for (const QString &part : path.split(u'/', Qt::SkipEmptyParts)) {
        bool ok = false;
        const int i = part.toInt(&ok);
        if (!ok || i < 1 || i > level->size())
            return nullptr;
        found = (*level)[i - 1];
        level = &found->children;
    }
    return found;
}

QString Runtime::pathOf(const Container &c) const
{
    QStringList parts;
    const Container *cur = &c;
    while (cur) {
        const Scene *s = scene(cur->scene);
        const QList<Container *> &sib = cur->innerRoot && cur->parent ? cur->parent->inner : cur->parent ? cur->parent->children : s->roots;
        parts.prepend(QString::number(sib.indexOf(const_cast<Container *>(cur)) + 1));
        if (cur->innerRoot)
            parts.prepend(QStringLiteral("g")); // `<owner path>/g/<inner path>` (MS§3.3)
        cur = cur->parent;
    }
    return parts.join(u'/');
}

QList<Container *> &Runtime::siblings(Scene &s, Container *c)
{
    return c->innerRoot && c->parent ? c->parent->inner : c->parent ? c->parent->children : s.roots;
}

int Runtime::indexOf(Scene &s, const Container *c)
{
    return int(siblings(s, const_cast<Container *>(c)).indexOf(const_cast<Container *>(c)));
}

std::shared_ptr<TreeSnapshot> Runtime::snapshotTree(const Scene &s) const
{
    auto snap = std::make_shared<TreeSnapshot>();
    for (Container *c : preorder(s, true)) {
        TreeSnapshot::Node n;
        n.handle = c->handle;
        n.parent = c->parent ? c->parent->handle : 0;
        n.data = c->data;
        n.open = c->open;
        n.inner = c->innerRoot;
        snap->nodes.append(n);
    }
    return snap;
}

void Runtime::restoreTree(Scene &s, const TreeSnapshot &snap, int *added, int *removed)
{
    QSet<Handle> keep;
    for (const TreeSnapshot::Node &n : snap.nodes)
        keep.insert(n.handle);
    int rem = 0, add = 0;
    // Detach everything, drop containers the snapshot does not have.
    const QList<Container *> before = preorder(s, true);
    QHash<Handle, Container *> existing;
    for (Container *c : before)
        existing.insert(c->handle, c);
    s.roots.clear();
    for (Container *c : before) {
        c->children.clear();
        c->inner.clear();
        c->innerRoot = false;
        c->parent = nullptr;
    }
    for (Container *c : before)
        if (!keep.contains(c->handle)) {
            ++rem;
            releaseObjects(*c);
            release(c->handle);
            if (scripts)
                scripts->containerGone(c->handle);
            m_containers.remove(c->handle);
            ++containersRemoved;
            s.edited.removeAll(c->handle);
            m_containerStore.erase(c->handle);
        }
    // Rebuild in snapshot order (pre-order: a parent comes before its children).
    for (const TreeSnapshot::Node &n : snap.nodes) {
        Container *c = existing.value(n.handle);
        if (!c || !keep.contains(n.handle)) {
            c = createContainer(s, n.data, n.handle);
            ++add;
        } else {
            releaseObjects(*c);
            c->data = n.data;
            registerObjects(*c);
        }
        c->open = n.open;
        Container *parent = n.parent ? container(n.parent) : nullptr;
        c->parent = parent;
        c->innerRoot = n.inner && parent;
        (c->innerRoot ? parent->inner : parent ? parent->children : s.roots).append(c);
    }
    if (added)
        *added = add;
    if (removed)
        *removed = rem;
    structureChanged(s);
}

std::shared_ptr<StageSnapshot> Runtime::snapshotStage(Scene &s) const
{
    auto snap = std::make_shared<StageSnapshot>();
    if (Element *st = s.document()->child(0x0740))
        snap->stage = *st;
    snap->directors = s.directors;
    for (Container *c : stageObjects(s)) {
        TreeSnapshot::Node n;
        n.handle = c->handle;
        n.parent = c->parent ? c->parent->handle : 0;
        n.data = c->data;
        n.open = c->open;
        snap->containers.append(n);
    }
    return snap;
}

void Runtime::restoreStage(Scene &s, const StageSnapshot &snap)
{
    s.markedChannel = 0;
    if (Element *st = s.document()->child(0x0740))
        *st = snap.stage;
    for (const DirectorId &d : s.directors) {
        release(d.handle);
        for (Handle e : d.events)
            release(e);
    }
    s.directors = snap.directors;
    for (const DirectorId &d : s.directors) {
        bind(d.handle, Obj::Director, s.handle);
        for (Handle e : d.events)
            bind(e, Obj::Event, s.handle, d.handle);
        for (const ActionId &a : d.actions) {
            bind(a.handle, Obj::ActionChannel, s.handle, d.handle);
            for (Handle k : a.keys)
                bind(k, Obj::ActionKey, s.handle, d.handle);
        }
        if (!s.runs.contains(d.handle))
            s.runs.insert(d.handle, DirectorRun{}); // a director a merge / split had removed
    }
    s.directorLengths.clear();
    s.directorExtents.clear();
    for (const TreeSnapshot::Node &n : snap.containers) {
        Container *c = container(n.handle);
        if (!c || c->data == n.data)
            continue;
        releaseObjects(*c);
        c->data = n.data;
        registerObjects(*c);
        containerChanged(*c);
    }
    // Actors that got their first channel after the snapshot lose them again.
    for (Container *a : std::as_const(s.actors)) {
        bool known = false;
        for (const TreeSnapshot::Node &n : snap.containers)
            known = known || n.handle == a->handle;
        if (known || a->get().channels.isEmpty())
            continue;
        releaseObjects(*a);
        auto d = std::make_shared<ContainerData>();
        d->el = Element(0x0300);
        a->data = std::move(d);
        containerChanged(*a);
    }
    structureChanged(s);
}

QString Runtime::currentCommand;

void Runtime::touch(Scene &s)
{
    ++s.changeStamp;
    ++s.contentRevision;
    if (s.session && !s.dirty)
        qCDebug(lcNative).noquote() << "scene" << s.handle << "becomes dirty during" << currentCommand.left(120);
    if (s.session)
        s.dirty = true;
}

void Runtime::containerChanged(Container &c, bool dirty)
{
    Scene *s = scene(c.scene);
    if (!s)
        return;
    ++s->changeStamp;
    if (!c.actor.isEmpty()) {
        syncActor(*s, c);
        if (c.actor.startsWith(QLatin1String("CAMERA")))
            cameraChanged(*s, c.actor.mid(6).toInt() - 1, dirty);
        else if (c.actor.startsWith(QLatin1String("LIGHT")))
            lightChanged(*s, c.actor.mid(5).toInt() - 1, dirty);
        else
            globalsChanged(*s, dirty);
        return;
    }
    if (dirty)
        touch(*s);
    // A container inside a merged geometry is drawn as part of its owner (MS§10).
    const Container *shown = geometryOwner(c);
    const Handle h = shown ? shown->handle : c.handle;
    s->mirrorChanges.containers.insert(h);
    s->viewChanges.containers.insert(h);
    s->mirrorStale = true;
}

void Runtime::containerValuesChanged(Container &c, bool dirty)
{
    Scene *s = scene(c.scene);
    if (!s)
        return;
    ++s->changeStamp;
    if (!c.actor.isEmpty() || innerOwner(c)) {
        containerChanged(c, dirty);
        return;
    }
    if (dirty)
        touch(*s);
    if (c.mirrorQueued != s->mirrorChanges.generation) {
        s->mirrorChanges.containers.insert(c.handle);
        c.mirrorQueued = s->mirrorChanges.generation;
    }
    if (c.viewValuesQueued != s->viewChanges.generation) {
        s->viewChanges.values.insert(c.handle);
        c.viewValuesQueued = s->viewChanges.generation;
    }
    s->mirrorStale = true;
}

void Runtime::containerParamChanged(Container &c, const QString &name, bool dirty)
{
    Scene *s = scene(c.scene);
    if (!s)
        return;
    ++s->changeStamp;
    if (!c.actor.isEmpty() || innerOwner(c)) {
        containerChanged(c, dirty);
        return;
    }
    if (dirty)
        touch(*s);
    if (c.mirrorQueued != s->mirrorChanges.generation) {
        s->mirrorChanges.containers.insert(c.handle);
        c.mirrorQueued = s->mirrorChanges.generation;
    }
    if (c.viewParamQueued != s->viewChanges.generation || c.viewParamQueuedName != name) {
        s->viewChanges.geometryParams.append({c.handle, name});
        c.viewParamQueued = s->viewChanges.generation;
        c.viewParamQueuedName = name;
    }
    s->mirrorStale = true;
}

void Runtime::containerAnimated(Container &c)
{
    Scene *s = scene(c.scene);
    if (!s)
        return;
    if (!c.actor.isEmpty()) {
        containerChanged(c, false);
        return;
    }
    if (const Container *o = geometryOwner(c)) {
        s->mirrorChanges.containers.insert(o->handle); // the views animate the tree themselves
        s->mirrorStale = true;
        return;
    }
    if (c.mirrorQueued != s->mirrorChanges.generation) {
        s->mirrorChanges.containers.insert(c.handle);
        c.mirrorQueued = s->mirrorChanges.generation;
    }
    s->mirrorStale = true;
}

void Runtime::structureChanged(Scene &s, bool dirty)
{
    ++s.changeStamp;
    if (dirty)
        touch(s);
    s.structureDirty = true;
    ++s.revision;
    if (pluginCallbacks > 0 && s.mirror)
        retiredMirrors.push_back(std::move(s.mirror)); // in use by a running plugin callback
    s.mirror.reset();
    s.mirrorStale = true;
}

void Runtime::cameraChanged(Scene &s, int index, bool dirty)
{
    ++s.changeStamp;
    if (dirty)
        touch(s);
    s.mirrorChanges.cameras.insert(index);
    s.viewChanges.cameras.insert(index);
    s.mirrorStale = true;
}

void Runtime::lightChanged(Scene &s, int index, bool dirty)
{
    ++s.changeStamp;
    if (dirty)
        touch(s);
    s.mirrorChanges.lights.insert(index);
    s.viewChanges.lights.insert(index);
    s.mirrorStale = true;
}

void Runtime::globalsChanged(Scene &s, bool dirty)
{
    ++s.changeStamp;
    if (dirty)
        touch(s);
    s.mirrorChanges.globals = true;
    s.viewChanges.globals = true;
    s.mirrorStale = true;
}

const Element *sceneListItem(Scene &s, quint16 list, quint16 item, int index)
{
    const Element *l = s.document() ? s.document()->child(list) : nullptr;
    int i = 0;
    if (l)
        for (const Element &e : l->children)
            if (e.id == item && i++ == index)
                return &e;
    return nullptr;
}

Element Runtime::assembleRoot(const Scene &s, QList<Handle> *handles) const
{
    Element root = s.root;
    Element *doc = root.child(0x0690);
    Element *tree = doc ? doc->path({0x07C0, 0x07C0, 0x07C3}) : nullptr;
    if (!tree)
        return root;
    // S§5: <07C3 [has_roots] <07C5 entries>>; an entry is <07C4 <0300> [has_children]>,
    // followed by a 07C5 with the children when the flag is 1.
    tree->parts.clear();
    tree->children.clear();
    tree->setPayload(QByteArray(1, char(s.roots.isEmpty() ? 0 : 1)));
    std::function<Element(const QList<Container *> &)> list = [&](const QList<Container *> &items) {
        Element l(0x07C5);
        for (Container *c : items) {
            if (handles)
                handles->append(c->handle);
            Element entry(0x07C4);
            entry.appendChild(viewElement(*c));
            entry.appendPayload(QByteArray(1, char(c->children.isEmpty() ? 0 : 1)));
            l.appendChild(std::move(entry));
            if (!c->children.isEmpty())
                l.appendChild(list(c->children));
        }
        return l;
    };
    if (!s.roots.isEmpty())
        tree->appendChild(list(s.roots));
    return root;
}

std::shared_ptr<const SceneSource> Runtime::sceneSource(Scene &s) const
{
    auto src = std::make_shared<SceneSource>();
    src->scene = s.handle;
    src->revision = s.revision;
    src->v4 = s.v4;
    src->v4Settings = v4Settings(s);
    if (const codec::AssetUnit *v = s.stored.unit("VERSION"))
        src->vizVersion = codec::VersionUnit::lastVizVersion(v->bytes);
    // The tree is assembled where it is consumed (a view's build worker): here
    // only the document skeleton is copied and the containers' data shared
    // copy-on-write (NF§2.2, §2.5).
    struct Node {
        int depth;
        std::shared_ptr<const ContainerData> data;
        bool children;
    };
    QList<Node> nodes;
    std::function<void(const QList<Container *> &, int)> walk = [&](const QList<Container *> &items, int depth) {
        for (Container *c : items) {
            src->containerHandles.append(c->handle);
            if (c->inner.isEmpty()) {
                nodes.append({depth, c->data, !c->children.isEmpty()});
            } else {
                auto d = std::make_shared<ContainerData>();
                d->el = viewElement(*c);
                nodes.append({depth, d, !c->children.isEmpty()});
            }
            walk(c->children, depth + 1);
        }
    };
    walk(s.roots, 0);
    for (auto it = s.frozenFunctions.cbegin(); it != s.frozenFunctions.cend(); ++it)
        src->frozen.append({it.key().first, it.key().second, it.value()});
    src->assemble = [skeleton = s.root, nodes]() {
        Element root = skeleton;
        Element *doc = root.child(0x0690);
        Element *tree = doc ? doc->path({0x07C0, 0x07C0, 0x07C3}) : nullptr;
        if (!tree)
            return root;
        tree->parts.clear();
        tree->children.clear();
        tree->setPayload(QByteArray(1, char(nodes.isEmpty() ? 0 : 1)));
        // S§5 nesting from the pre-order depths (as assembleRoot builds it).
        qsizetype i = 0;
        std::function<Element(int)> list = [&](int depth) {
            Element l(0x07C5);
            while (i < nodes.size() && nodes[i].depth == depth) {
                const Node &n = nodes[i++];
                Element entry(0x07C4);
                entry.appendChild(n.data->el);
                entry.appendPayload(QByteArray(1, char(n.children ? 1 : 0)));
                l.appendChild(std::move(entry));
                if (n.children)
                    l.appendChild(list(depth + 1));
            }
            return l;
        };
        if (!nodes.isEmpty())
            tree->appendChild(list(0));
        return root;
    };
    src->references = s.references;
    src->assets = s.assets;
    src->channelImages = s.channelImages;
    return src;
}

void Runtime::addAssetClosure(Scene &s, const codec::AssetId &id) const
{
    QSet<codec::AssetId> have;
    for (const codec::AssetItem &it : s.assets)
        have.insert(it.id);
    QList<codec::AssetId> pending{id};
    while (!pending.isEmpty()) {
        const codec::AssetId next = pending.takeLast();
        const auto e = assets.constFind(next);
        if (have.contains(next) || e == assets.cend() || !e->item)
            continue;
        have.insert(next);
        s.assets.append(*e->item);
        pending += e->item->referenceIds();
    }
}

SceneMirror &Runtime::mirror(Scene &s)
{
    if (!s.mirror) {
        s.mirror = std::make_unique<SceneMirror>(sceneSource(s));
        s.mirror->setDataTable(dataFields, quint64(s.handle));
        // The plugin host's posted commands go to this interpreter, on its thread (SK-Q21, PTS§6).
        const QString scene = QStringLiteral("SCENE*#") + QString::number(s.handle);
        s.mirror->setCommandSink([this, scene](const QString &c) {
            QString t = c.trimmed();
            if (t.startsWith(QLatin1String("THIS_SCENE"), Qt::CaseInsensitive))
                t = scene + t.mid(10);
            pluginCommands << t;
            return true;
        });
        SceneMirror *m = s.mirror.get();
        render::LiveScene::InterpreterLink link;
        link.execute = [this, scene](const QString &c) {
            QString t = c; // not trimmed: a SET value keeps its trailing spaces
            if (t.startsWith(QLatin1String("THIS_SCENE"), Qt::CaseInsensitive))
                t = scene + t.mid(10);
            return pluginExecute ? pluginExecute(t) : QStringLiteral("ERROR <%1 > : not available").arg(t);
        };
        link.handle = [m](const render::LiveNode &n) { return m->handleOf(&n); };
        link.instance = [this, m](const render::LiveNode &n, const QString &cls) -> qint64 {
            const Container *k = container(m->handleOf(&n));
            return k ? k->get().objects.value(QStringLiteral("FUNCTION*") + cls) : 0; // its function handle (SKA§23)
        };
        link.error = [this](const QString &e) { pluginError = e; };
        link.image = [this](const QString &reference) { return pluginImage ? pluginImage(reference) : QImage(); };
        s.mirror->setInterpreterLink(std::move(link));
        s.mirrorChanges.clear();
        s.mirrorStale = false;
        return *s.mirror;
    }
    if (s.mirrorStale) {
        s.mirror->syncReferences(s.references, s.assets);
        for (Handle h : std::as_const(s.mirrorChanges.containers))
            if (Container *c = container(h))
                s.mirror->applyContainer(h, c->inner.isEmpty() ? c->get().el : viewElement(*c));
        for (int i : std::as_const(s.mirrorChanges.cameras))
            if (const Element *e = sceneListItem(s, 0x06A9, 0x0270, i))
                s.mirror->applyCamera(i, *e);
        for (int i : std::as_const(s.mirrorChanges.lights))
            if (const Element *e = sceneListItem(s, 0x06A0, 0x05E0, i))
                s.mirror->applyLight(i, *e);
        if (s.mirrorChanges.globals && s.document() && s.document()->child(0x06B0)) {
            s.mirror->setChannelImages(s.channelImages);
            s.mirror->applyGlobals(globalsElement(s.document()));
        }
        s.mirrorChanges.clear();
        s.mirrorStale = false;
    }
    return *s.mirror;
}

Runtime::View *Runtime::view(int number)
{
    for (View &v : views)
        if (v.number == number)
            return &v;
    return nullptr;
}

Runtime::View *Runtime::viewShowing(Handle scene)
{
    for (View &v : views)
        if (v.scene == scene && scene)
            return &v;
    return nullptr;
}


} // namespace obc::native
