// NC§8: undo and redo (scene-runtime.md NR§4).
#include "Commands.h"
#include "Elements.h"
#include "Merged.h"
#include "Model.h"

#include <QRegularExpression>

namespace obc::native {

using namespace el;

namespace {

bool sameTree(const TreeSnapshot &a, const TreeSnapshot &b)
{
    if (a.nodes.size() != b.nodes.size())
        return false;
    for (qsizetype i = 0; i < a.nodes.size(); ++i) {
        const TreeSnapshot::Node &x = a.nodes[i], &y = b.nodes[i];
        if (x.handle != y.handle || x.parent != y.parent || x.data != y.data || x.inner != y.inner)
            return false;
    }
    return true;
}

} // namespace

QString channelClassOf(Runtime &rt, Handle ch);
QString keyClassOf(Runtime &rt, Handle key);

UndoInstance &instanceFor(Runtime &rt, ClientContext &client)
{
    const QString name = client.undoInstances.isEmpty() ? QString() : client.undoInstances.last();
    UndoInstance &inst = rt.instances[client.name + u'\x1f' + name];
    inst.name = name;
    return inst;
}

// A unit for one remembered location with its before-state (NR§4.2).
static std::optional<RestoreUnit> unitFor(Commands &cmd, const QString &location)
{
    Runtime &rt = cmd.rt();
    RestoreUnit u;
    u.location = location;
    u.remembered = {location};
    const QStringList steps = location.split(u'*');
    bool okh = false;
    const Handle h = Commands::handleOf(steps.value(0), &okh);
    const HandleRef *r = okh ? rt.ref(h) : nullptr;
    if (!r)
        return std::nullopt;
    if (r->kind == Obj::Container) {
        Container *k = rt.container(h);
        if (!k)
            return std::nullopt;
        u.kind = RestoreUnit::ContainerState;
        u.scene = k->scene;
        u.container = h;
        u.before = k->data;
        const QString p = steps.mid(1).join(u'*');
        const QString head = steps.value(1);
        if (steps.size() == 1)
            u.cls = QStringLiteral("CONTAINER");
        else if (p == QLatin1String("TRANSFORMATION"))
            u.cls = QStringLiteral("TRANSFORMATION");
        else if (p.startsWith(QLatin1String("TRANSFORMATION*POSITION")))
            u.cls = QStringLiteral("POSXYZ");
        else if (p.startsWith(QLatin1String("TRANSFORMATION*ROTATION")))
            u.cls = QStringLiteral("ROTXYZ");
        else if (p.startsWith(QLatin1String("TRANSFORMATION*SCALING")))
            u.cls = QStringLiteral("SCALEXYZ");
        else if (head == QLatin1String("TRANSFORMATION"))
            u.cls = QStringLiteral("TRANSFORMATION");
        else if (head == QLatin1String("GEOM")) {
            u.cls = QStringLiteral("GEOMETRY");
            u.location = Commands::loc(h) + QStringLiteral("*GEOM");
        } else if (head == QLatin1String("FUNCTION") || head == QLatin1String("SCRIPT")) {
            u.cls = QStringLiteral("FUNC_PLUGIN");
            u.location = steps.mid(0, head == QLatin1String("FUNCTION") ? 3 : 3).join(u'*');
        } else if (head == QLatin1String("MATERIAL_DEFINITION")) {
            u.cls = model::materialDefinitionClassName(model::slotObjectClass(&k->mut().el, 1));
            if (u.cls.isEmpty())
                u.cls = QStringLiteral("RenderSystemMaterialPhong");
            u.location = Commands::loc(k->get().objects.value(QStringLiteral("MATERIAL_DEFINITION")));
        } else if (head == QLatin1String("MATERIAL")) {
            u.cls = QStringLiteral("MATERIAL");
            u.location = Commands::loc(k->get().objects.value(QStringLiteral("MATERIAL")));
        } else if (head == QLatin1String("LIGHT")) {
            u.cls = k->get().side.value(QStringLiteral("LIGHT*OBJECT_TYPE"), QStringLiteral("SpotLight"));
            u.location = Commands::loc(h) + QStringLiteral("*LIGHT");
        } else {
            u.cls = head;
            u.location = Commands::loc(h) + u'*' + head;
        }
        return u;
    }
    if (r->kind == Obj::Channel || r->kind == Obj::Keyframe) {
        Container *k = rt.container(r->container);
        if (!k)
            return std::nullopt;
        u.kind = RestoreUnit::ContainerState;
        u.scene = k->scene;
        u.container = k->handle;
        u.before = k->data;
        u.cls = r->kind == Obj::Channel ? channelClassOf(rt, h) : keyClassOf(rt, h);
        return u;
    }
    Scene *s = rt.scene(r->scene ? r->scene : h);
    if (!s)
        return std::nullopt;
    u.scene = s->handle;
    if (r->kind == Obj::ActionChannel || r->kind == Obj::ActionKey) {
        u.kind = RestoreUnit::Stage;
        u.stageBefore = rt.snapshotStage(*s);
        u.cls = r->kind == Obj::ActionChannel ? QStringLiteral("CChannelAction") : QStringLiteral("CKeyframeAction");
        return u;
    }
    if (r->kind == Obj::Director || (r->kind == Obj::Scene && steps.value(1) == QLatin1String("STAGE")) || r->kind == Obj::Stage) {
        u.kind = RestoreUnit::Stage;
        u.stageBefore = rt.snapshotStage(*s);
        u.cls = r->kind == Obj::Director ? QStringLiteral("CDirectorTree") : QStringLiteral("CStage");
        return u;
    }
    if (r->kind == Obj::Scene && steps.value(1) == QLatin1String("RENDERENGINE_VERSION")) {
        // S-15 (UI §10.1): the pipeline switch, three template fields.
        u.kind = RestoreUnit::RenderEngine;
        u.cls = QStringLiteral("RENDERENGINE_VERSION");
        u.engineBefore = s->v4 ? 4 : 3;
        return u;
    }
    if (r->kind == Obj::Scene) {
        const QString head = steps.value(1);
        u.kind = RestoreUnit::SceneElement;
        u.sideBefore = s->side;
        if (head.startsWith(QLatin1String("CAMERA"))) {
            u.elementPath = {0x06A9};
            u.elementIndex = head.mid(6).toInt() - 1;
            u.cls = QStringLiteral("Rendercamera");
        } else if (head.startsWith(QLatin1String("LIGHT"))) {
            u.elementPath = {0x06A0};
            u.elementIndex = head.mid(5).toInt() - 1;
            u.cls = QStringLiteral("LIGHT");
        } else if (head == QLatin1String("GLOBALS")) {
            u.elementPath = {0x06B0};
            u.elementIndex = -1;
            u.cls = QStringLiteral("CVSceneGlobals");
            u.location = Commands::loc(s->globals);
        } else if ((head == QLatin1String("BACKGROUND") || head == QLatin1String("FOREGROUND") || head == QLatin1String("AUX")
                    || head == QLatin1String("DEPTH"))
                   && steps.value(2) == QLatin1String("IMAGE")) {
            // An image zone (GMA§2.6): the slot 0697 / 069A / 6606 / 06FE and the Active flags of 06B0.
            static const QStringList zones{QStringLiteral("BACKGROUND"), QStringLiteral("FOREGROUND"), QStringLiteral("AUX"), QStringLiteral("DEPTH")};
            u.elementPath = {0x06B0};
            u.elementIndex = -1;
            u.cls = QStringLiteral("TEXTURE");
            u.docIds = {codec::imageZoneSlot(codec::ImageZone(zones.indexOf(head)))};
        } else if (head == QLatin1String("RESET_CLIP_CHANNELS_ON_SET_SCENE")) {
            u.elementPath = {0x06B0};
            u.elementIndex = -1;
            u.cls = head;
            u.docIds = {0x06F8};
        } else if (head == QLatin1String("BACKGROUND")) {
            u.elementPath = {0x06B0};
            u.elementIndex = -1;
            u.cls = QStringLiteral("MATERIAL");
            u.location = Commands::loc(s->background);
        } else {
            u.elementPath = {0x06B0};
            u.elementIndex = -1;
            u.cls = head;
        }
        // Capture the element.
        Element *parent = path(s->document(), {u.elementPath.first()});
        Element *e = parent;
        if (u.elementIndex >= 0 && parent) {
            int i = 0;
            e = nullptr;
            for (Element &x : parent->children)
                if ((x.id == 0x0270 || x.id == 0x05E0) && i++ == u.elementIndex) {
                    e = &x;
                    break;
                }
        }
        if (!e)
            return std::nullopt;
        u.elBefore = std::make_shared<Element>(*e);
        for (quint16 id : std::as_const(u.docIds)) {
            const Element *d = kid(s->document(), id);
            u.docBefore << (d ? std::make_shared<Element>(*d) : nullptr);
        }
        return u;
    }
    return std::nullopt;
}

static Element *sceneElementOf(Scene &s, const RestoreUnit &u)
{
    Element *parent = path(s.document(), {u.elementPath.value(0)});
    if (u.elementIndex < 0 || !parent)
        return parent;
    int i = 0;
    for (Element &x : parent->children)
        if ((x.id == 0x0270 || x.id == 0x05E0) && i++ == u.elementIndex)
            return &x;
    return nullptr;
}

static void captureAfter(Runtime &rt, RestoreUnit &u)
{
    switch (u.kind) {
    case RestoreUnit::ContainerState:
        if (Container *k = rt.container(u.container))
            u.after = k->data;
        else
            u.after = u.before;
        break;
    case RestoreUnit::Stage:
        if (Scene *s = rt.scene(u.scene))
            u.stageAfter = rt.snapshotStage(*s);
        break;
    case RestoreUnit::SceneElement:
    case RestoreUnit::SceneSide:
        if (Scene *s = rt.scene(u.scene)) {
            if (Element *e = sceneElementOf(*s, u))
                u.elAfter = std::make_shared<Element>(*e);
            u.sideAfter = s->side;
            u.docAfter.clear();
            for (quint16 id : std::as_const(u.docIds)) {
                const Element *d = kid(s->document(), id);
                u.docAfter << (d ? std::make_shared<Element>(*d) : nullptr);
            }
        }
        break;
    case RestoreUnit::SceneTree:
        if (Scene *s = rt.scene(u.scene))
            u.treeAfter = rt.snapshotTree(*s);
        break;
    case RestoreUnit::RenderEngine:
        if (Scene *s = rt.scene(u.scene))
            u.engineAfter = s->v4 ? 4 : 3;
        break;
    }
}

void Commands::rememberStart(const QStringList &locations, const QString &label)
{
    Bracket &b = bracket();
    if (b.rememberDepth == 0) {
        b.pending.clear();
        b.rememberLocations.clear();
        b.firstName.clear();
    }
    ++b.rememberDepth;
    b.rememberLabel = label; // the inner label wins (P§2.2)
    for (const QString &l : locations) {
        if (b.rememberLocations.contains(l))
            continue;
        b.rememberLocations << l;
        if (auto u = unitFor(*this, l)) {
            if (b.pending.isEmpty() && u->kind == RestoreUnit::ContainerState && l.split(u'*').size() >= 1
                && m_rt.ref(u->container) && m_rt.ref(u->container)->kind == Obj::Container && l.startsWith(loc(u->container))) {
                if (Container *k = m_rt.container(u->container))
                    b.firstName = getString(kid(&k->get().el, 0x0317));
            }
            b.pending.append(*u);
        }
    }
}

void Commands::rememberEnd()
{
    Bracket &b = bracket();
    if (b.rememberDepth == 0)
        return;
    if (--b.rememberDepth > 0)
        return;
    UndoStep step;
    step.label = b.rememberLabel;
    step.text = b.firstName.isEmpty() ? b.rememberLabel : b.firstName + u' ' + b.rememberLabel;
    for (RestoreUnit &u : b.pending) {
        captureAfter(m_rt, u);
        step.units.append(u);
    }
    UndoInstance &inst = instanceFor(m_rt, m_client);
    while (inst.steps.size() > inst.position)
        inst.steps.removeLast();
    inst.steps.append(step);
    inst.position = int(inst.steps.size());
    b.pending.clear();
    b.rememberLocations.clear();
}

// Applies one unit's before (undo) or after (redo) state; returns the reply group.
static QString applyUnit(Commands &cmd, const RestoreUnit &u, bool redo)
{
    Runtime &rt = cmd.rt();
    const QString group = QStringLiteral("{%1 %2 {%3}}").arg(u.cls, u.location, u.remembered.join(u' '));
    Scene *s = rt.scene(u.scene);
    if (!s)
        return group;
    switch (u.kind) {
    case RestoreUnit::ContainerState: {
        Container *k = rt.container(u.container);
        const auto &state = redo ? u.after : u.before;
        if (k && state && k->data != state) {
            // A reference to a merged asset has a tree instance and a director of its own
            // (MS§7.2): they go and come with the slot (the undo / redo of `Add Geom`, MS§9.1).
            const auto slot = [](const ContainerData &d) {
                QByteArray out;
                if (const Element *g = d.el.child(0x030D))
                    codec::ElementStream::serializeElement(*g, out);
                return out;
            };
            const bool slotChanges = slot(*k->data) != slot(*state);
            if (slotChanges && !k->inner.isEmpty() && merged::isReference(*k)) {
                merged::dropTree(rt, *s, *k);
                rt.structureChanged(*s);
            }
            rt.releaseObjects(*k);
            k->data = state;
            rt.registerObjects(*k);
            rt.containerChanged(*k);
            if (slotChanges && k->inner.isEmpty() && merged::isReference(*k))
                cmd.instantiateGeometryReference(*k);
        }
        break;
    }
    case RestoreUnit::SceneTree: {
        const auto &snap = redo ? u.treeAfter : u.treeBefore;
        if (!snap)
            break;
        int added = 0, removed = 0;
        rt.restoreTree(*s, *snap, &added, &removed);
        // B-03 / B-04: one notice per container that came back or went away.
        for (int i = 0; i < added + removed; ++i) {
            if (s->edited.isEmpty()) {
                cmd.viewCommand(QStringLiteral("EDIT_NONE"));
            } else {
                QStringList hs;
                for (Handle h : s->edited)
                    hs << Commands::loc(h);
                cmd.viewCommand(QStringLiteral("EDIT_CONTAINER {%1}").arg(hs.join(u' ')));
            }
        }
        break;
    }
    case RestoreUnit::Stage: {
        const auto &snap = redo ? u.stageAfter : u.stageBefore;
        if (snap)
            rt.restoreStage(*s, *snap);
        break;
    }
    case RestoreUnit::RenderEngine: {
        const int e = redo ? u.engineAfter : u.engineBefore;
        if (e > 0)
            cmd.setRenderEngine(*s, e >= 4);
        break;
    }
    case RestoreUnit::SceneElement:
    case RestoreUnit::SceneSide: {
        const auto &el = redo ? u.elAfter : u.elBefore;
        if (Element *e = sceneElementOf(*s, u); e && el)
            *e = *el;
        const auto &docs = redo ? u.docAfter : u.docBefore;
        for (int i = 0; i < u.docIds.size() && i < docs.size(); ++i)
            if (Element *d = kid(s->document(), u.docIds[i]); d && docs[i])
                *d = *docs[i];
        s->side = redo ? u.sideAfter : u.sideBefore;
        if (u.elementPath.value(0) == 0x06A9)
            rt.cameraChanged(*s, u.elementIndex);
        else if (u.elementPath.value(0) == 0x06A0)
            rt.lightChanged(*s, u.elementIndex);
        else
            rt.globalsChanged(*s);
        cmd.syncImageChannels(*s); // a restored Image channel record's image (image-channels.md IC§4.2)
        break;
    }
    }
    rt.touch(*s);
    return group;
}

Reply Commands::undoGroup(ParsedCommand &c)
{
    const QString loc = c.location;
    const QString &v = c.verb;
    Bracket &b = bracket();
    if (loc == QLatin1String("UNDOREDO")) {
        if (v == QLatin1String("REMEMBER_START")) {
            // `<loc> [<loc> …]  &<label>` (P§2.1).
            const qsizetype amp = c.raw.indexOf(QLatin1String("&<"));
            const QString label = amp >= 0 ? c.raw.mid(amp + 2) : QString();
            const QString locs = amp >= 0 ? c.raw.left(amp) : c.raw;
            rememberStart(locs.split(u' ', Qt::SkipEmptyParts), label);
            return ok();
        }
        if (v == QLatin1String("REMEMBER_END")) {
            rememberEnd();
            return ok();
        }
        if (v == QLatin1String("BEGIN_TREE_OPERATION")) {
            if (b.treeDepth++ == 0) {
                b.treeLabel = fmt::engineString(c.raw);
                b.treeScenes.clear();
                b.treeStages.clear();
                b.treeContainer = 0;
                for (Scene *s : m_rt.scenes())
                    if (s->session)
                        b.treeScenes.insert(s->handle, m_rt.snapshotTree(*s));
            }
            return ok();
        }
        if (v == QLatin1String("END_TREE_OPERATION")) {
            if (b.treeDepth > 0 && --b.treeDepth == 0) {
                UndoStep step;
                step.label = b.treeLabel;
                step.text = b.treeLabel;
                for (auto it = b.treeScenes.begin(); it != b.treeScenes.end(); ++it) {
                    Scene *s = m_rt.scene(it.key());
                    if (!s)
                        continue;
                    auto now = m_rt.snapshotTree(*s);
                    if (sameTree(*it.value(), *now))
                        continue;
                    RestoreUnit u;
                    u.kind = RestoreUnit::SceneTree;
                    u.cls = QStringLiteral("SCENETREE");
                    u.location = Commands::loc(s->handle) + QStringLiteral("*TREE");
                    u.scene = s->handle;
                    u.treeBefore = it.value();
                    u.treeAfter = now;
                    if (const auto stageBefore = b.treeStages.value(s->handle)) {
                        // A merge / split (MS§5): the stage is part of the step. Undo and redo
                        // answer {CStage …} {SCENETREE …} {CVControlTree #n {}} {CONTAINER #c {}}.
                        RestoreUnit k;
                        k.kind = RestoreUnit::ContainerState;
                        k.cls = QStringLiteral("CONTAINER");
                        k.location = Commands::loc(b.treeContainer);
                        k.scene = s->handle;
                        k.container = b.treeContainer;
                        step.units.append(k);
                        if (!s->controlTree)
                            s->controlTree = m_rt.allocate(Obj::None, s->handle);
                        RestoreUnit ct = k; // no state of its own: the control objects follow the tree
                        ct.cls = QStringLiteral("CVControlTree");
                        ct.location = Commands::loc(s->controlTree);
                        ct.container = 0;
                        step.units.append(ct);
                        step.units.append(u);
                        RestoreUnit st;
                        st.kind = RestoreUnit::Stage;
                        st.cls = QStringLiteral("CStage");
                        st.location = Commands::loc(s->handle) + QStringLiteral("*STAGE");
                        st.scene = s->handle;
                        st.stageBefore = stageBefore;
                        st.stageAfter = m_rt.snapshotStage(*s);
                        step.units.append(st);
                        step.sameOrder = true;
                        continue;
                    }
                    step.units.append(u);
                }
                b.treeScenes.clear();
                b.treeStages.clear();
                if (!step.units.isEmpty()) {
                    UndoInstance &inst = instanceFor(m_rt, m_client);
                    while (inst.steps.size() > inst.position)
                        inst.steps.removeLast();
                    inst.steps.append(step);
                    inst.position = int(inst.steps.size());
                }
            }
            command(QStringLiteral("UNDO_REDO UPDATE"));
            return ok();
        }
        if (v == QLatin1String("UNDO") || v == QLatin1String("REDO")) {
            UndoInstance &inst = instanceFor(m_rt, m_client);
            QStringList groups;
            if (v == QLatin1String("UNDO") && inst.position > 0) {
                const UndoStep &st = inst.steps[inst.position - 1];
                for (qsizetype i = st.units.size() - 1; i >= 0; --i)
                    groups << applyUnit(*this, st.units[i], false);
                --inst.position;
            } else if (v == QLatin1String("REDO") && inst.position < inst.steps.size()) {
                const UndoStep &st = inst.steps[inst.position];
                if (st.sameOrder) {
                    for (qsizetype i = st.units.size() - 1; i >= 0; --i)
                        groups << applyUnit(*this, st.units[i], true);
                } else {
                    for (const RestoreUnit &u : st.units)
                        groups << applyUnit(*this, u, true);
                }
                ++inst.position;
            }
            return ok(groups.join(u' '));
        }
        return fail(why::invalidCommand(v));
    }
    if (loc == QLatin1String("UNDOREDO*STACK")) {
        UndoInstance &inst = instanceFor(m_rt, m_client);
        if (v == QLatin1String("GET")) {
            QString out = QString::number(inst.position);
            for (const UndoStep &st : inst.steps)
                out += QStringLiteral(" {%1}").arg(st.label);
            return ok(out);
        }
        if (v == QLatin1String("GOTO")) {
            bool okn = false;
            const int n = c.args.value(0).toInt(&okn);
            if (!okn || n < 0 || n > inst.steps.size())
                return ok();
            QStringList groups;
            QList<RestoreUnit> applied;
            while (inst.position > n) {
                const UndoStep &st = inst.steps[inst.position - 1];
                for (qsizetype i = st.units.size() - 1; i >= 0; --i) {
                    groups << applyUnit(*this, st.units[i], false);
                    applied << st.units[i];
                }
                --inst.position;
            }
            while (inst.position < n) {
                const UndoStep &st = inst.steps[inst.position];
                for (const RestoreUnit &u : st.units) {
                    groups << applyUnit(*this, u, true);
                    applied << u;
                }
                ++inst.position;
            }
            // V:03: one group per restored object, objects that no longer exist
            // left out, the tree first, then by location.
            QList<int> order;
            QSet<QString> seen;
            for (int i = 0; i < applied.size(); ++i) {
                const RestoreUnit &u = applied[i];
                if (u.kind == RestoreUnit::ContainerState && !m_rt.container(u.container))
                    continue;
                if (seen.contains(groups[i]))
                    continue;
                seen.insert(groups[i]);
                order << i;
            }
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                const bool ta = applied[a].kind == RestoreUnit::SceneTree, tb = applied[b].kind == RestoreUnit::SceneTree;
                if (ta != tb)
                    return ta;
                if (ta)
                    return false;
                return applied[a].location < applied[b].location;
            });
            QStringList out;
            for (int i : order)
                out << groups[i];
            return ok(out.join(u' '));
        }
        return fail(why::invalidCommand(v));
    }
    if (loc == QLatin1String("UNDOREDO*STATE") && v == QLatin1String("GET")) {
        UndoInstance &inst = instanceFor(m_rt, m_client);
        const bool canUndo = inst.position > 0, canRedo = inst.position < inst.steps.size();
        const QString u = canUndo ? QStringLiteral("{ %1 }").arg(inst.steps[inst.position - 1].text) : QStringLiteral("{}");
        const QString r = canRedo ? QStringLiteral("{ %1 }").arg(inst.steps[inst.position].label) : QStringLiteral("{}");
        return ok(QStringLiteral("%1 %2  %3  %4").arg(canUndo ? 1 : 0).arg(canRedo ? 1 : 0).arg(u, r));
    }
    if (loc == QLatin1String("UNDOREDO*INSTANCE")) {
        const QString name = c.args.value(0);
        const QString key = m_client.name + u'\x1f' + name;
        if (v == QLatin1String("PUSH")) {
            m_client.undoInstances.removeAll(name);
            m_client.undoInstances.append(name);
            UndoInstance &inst = m_rt.instances[key];
            inst.name = name;
            return ok();
        }
        if (v == QLatin1String("POP")) {
            if (!m_rt.instances.contains(key))
                return fail(QStringLiteral("undo/redo instance %1 not found").arg(name));
            m_rt.instances.remove(key);
            m_client.undoInstances.removeAll(name);
            return ok();
        }
        return fail(why::invalidCommand(v));
    }
    return fail(why::invalidCommand(v));
}

} // namespace obc::native
