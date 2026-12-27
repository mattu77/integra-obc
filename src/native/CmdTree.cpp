// NC§5 (tree reading), §6 (tree editing, selection, search) and the general
// container properties (T-05 … T-18, T-31 … T-35).
#include "Commands.h"
#include "Stage.h"
#include "Elements.h"
#include "Merged.h"
#include "Model.h"
#include "Persistence.h"
#include "Props.h"
#include "SceneMirror.h"
#include "Templates.h"

#include "codec/AssetId.h"
#include "render/LiveScene.h"

#include <QRegularExpression>

#include <cmath>
#include <tuple>

namespace obc::native {

using namespace el;

namespace {

QString geometryTypeId(Element *c, const QList<codec::AssetId> &refs, bool mergedReference)
{
    Q_UNUSED(refs);
    if (Element *g = kid(c, 0x030D); g && kid(g, 0x030F))
        return mergedReference ? QStringLiteral("BUILT_IN*GEOM*REFERENCE") // MS§7.2
                               : QStringLiteral("BUILT_IN*GEOM*IMPORT");
    switch (model::geometryKind(c)) {
    case 0:
        return QStringLiteral("BUILT_IN*GEOM*DEFAULT");
    case 2:
        return QStringLiteral("BUILT_IN*GEOM*CLASSIC_TEXT");
    case 3:
        return QStringLiteral("BUILT_IN*GEOM*IMAGE");
    case 9:
        return QStringLiteral("BUILT_IN*GEOM*TEXT");
    case 11:
        return QStringLiteral("BUILT_IN*GEOM*QUAD");
    case 12:
        return QStringLiteral("BUILT_IN*GEOM*RECT");
    default:
        break;
    }
    const QString p = model::geometryPluginName(c);
    return QStringLiteral("BUILT_IN*GEOM*") + (p.isEmpty() ? QStringLiteral("DEFAULT") : p);
}

// The property kinds of a container in the engine's display order (T§1.3).
struct Item {
    QString token;  // GET_EX / DATA token
    QString typeId; // DATA_EX type id
    QString kind;   // DATA_EX kind
    QString loc;    // DATA_EX location
    QString icon;   // {ICON …} object, empty when none
    bool glueIcon = false; // GET_EX: the icon group goes right after the token, glued to the next one
    bool function = false; // GET_EX: two spaces after the token
};

QList<Item> itemsOf(Runtime &rt, const Container &k)
{
    QList<Item> out;
    Element *c = const_cast<Element *>(&k.get().el);
    const ContainerData &d = k.get();
    const QString C = Commands::loc(k.handle);
    const Scene *s = rt.scene(k.scene);
    auto obj = [&](const QString &slot) { return Commands::loc(d.objects.value(slot)); };
    out.append({C + QStringLiteral("*TRANSFORMATION"), QStringLiteral("TRANSFORMATION"), QStringLiteral("TRANSFORMATION"),
                C + QStringLiteral("*TRANSFORMATION"), {}});
    if (model::hasSubscene(c)) {
        const int ref = model::subsceneRef(c);
        const QString uuid = ref >= 0 && s && ref < s->references.size() ? s->references[ref].toEngineString(true) : fmt::nullUuid();
        Item it{QStringLiteral("SCENE*") + uuid, QStringLiteral("SUBSCENE"), QStringLiteral("SUBSCENE"), C + QStringLiteral("*SUBSCENE"),
                ref >= 0 ? QStringLiteral("SCENE*") + uuid : QStringLiteral("SUBSCENE")};
        it.glueIcon = ref < 0;
        out.append(it);
    } else if (model::hasGeometry(c)) {
        bool mergedReference = false;
        if (const codec::AssetId id = geometryReference(rt, k); !id.isNull())
            if (const auto info = geometryInfo(rt, id))
                mergedReference = info->tree && info->kind == 0;
        out.append({QStringLiteral("GEOM*") + obj(QStringLiteral("GEOM")), geometryTypeId(c, s ? s->references : QList<codec::AssetId>{}, mergedReference),
                    QStringLiteral("GEOM"), C + QStringLiteral("*GEOM"), QStringLiteral("GEOM*") + obj(QStringLiteral("GEOM"))});
    }
    if (model::has(c, 0x0314))
        out.append({QStringLiteral("MATERIAL*") + obj(QStringLiteral("MATERIAL")), QStringLiteral("MATERIAL"), QStringLiteral("MATERIAL"),
                    C + QStringLiteral("*MATERIAL"), QStringLiteral("MATERIAL*") + obj(QStringLiteral("MATERIAL"))});
    if (model::has(c, 0x0322))
        out.append({QStringLiteral("IMAGE*") + obj(QStringLiteral("IMAGE")), QStringLiteral("TEXTURE"), QStringLiteral("TEXTURE"),
                    C + QStringLiteral("*TEXTURE"), QStringLiteral("IMAGE*") + obj(QStringLiteral("IMAGE"))});
    for (const auto &[id, name] : {std::pair<quint16, const char *>{0x0302, "ALPHA"}, {0x0311, "KEY"}, {0x0308, "EXPERT"}, {0x030A, "EXTRUSION"},
                                   {0x0304, "MASK_SOURCE"}, {0x0306, "MASK_TARGET"}, {0x031E, "SHADOW_CASTER"}, {0x0320, "SHADOW_RECEIVER"},
                                   // B4f (PB4F§0): the classic global built-ins.
                                   {0x0345, "GLOW"}, {0x032F, "CLIPPER_TARGET"}, {0x0328, "LOOK_AT"}, {0x0319, "PRIORITY"},
                                   {0x0331, "WINDOW_MASK"}, {0x031C, "PROJECTOR"}, {0x0327, "PROJECTION_TARGET"}})
        if (model::has(c, id)) {
            const QString n = QString::fromLatin1(name);
            out.append({C + u'*' + n, n, n, C + u'*' + n, {}});
        }
    for (const QString &f : model::functionNames(c)) {
        Item it{C + QStringLiteral("*FUNCTION*") + f, QStringLiteral("BUILT_IN*FUNCTION*") + f, QStringLiteral("FUNCTION"),
                C + QStringLiteral("*FUNCTION*") + f, {}};
        it.function = true;
        out.append(it);
    }
    if (model::has(c, 0x0335)) {
        const QString n = getString(path(c, {0x0335, 0x0A80, 0x0623}));
        out.append({C + QStringLiteral("*SHADER"), QStringLiteral("BUILT_IN*SHADER*") + n, QStringLiteral("SHADER"), C + QStringLiteral("*SHADER"), {}});
    }
    if (model::hasV4Light(c))
        out.append({C + QStringLiteral("*LIGHT"), QStringLiteral("LIGHT"), QStringLiteral("LIGHT"), C + QStringLiteral("*LIGHT"), {}});
    if (model::hasScript(c)) {
        Item it{C + QStringLiteral("*SCRIPT"), QStringLiteral("SCRIPT"), QStringLiteral("SCRIPT"), C + QStringLiteral("*SCRIPT"),
                QStringLiteral("SCRIPT*") + (rt.scripts ? rt.scripts->statusWord(k.handle) : QStringLiteral("EDITING"))};
        out.append(it);
    }
    if (const codec::Element *rs = model::rendererShaderPlugin(c)) {
        // A renderer shader material (SKA§34.4): listed by its plugin class so that the editor opens the
        // plugin's page at `#m*RENDERER_SHADER_PLUGIN` (OBC's form; the original's tree entry is not measured).
        const QString m = obj(QStringLiteral("MATERIAL_DEFINITION"));
        out.append({QStringLiteral("MATERIAL_DEFINITION*") + m, QStringLiteral("BUILT_IN*RENDERER_SHADER*") + getString(kid(rs, 0x0623)),
                    QStringLiteral("RENDERER_SHADER_PLUGIN"), m + QStringLiteral("*RENDERER_SHADER_PLUGIN"), QStringLiteral("MATERIAL_DEFINITION*") + m});
    } else if (model::hasMaterialDefinition(c)) {
        const QString cls = model::materialDefinitionClassName(model::slotObjectClass(c, 1));
        out.append({QStringLiteral("MATERIAL_DEFINITION*") + obj(QStringLiteral("MATERIAL_DEFINITION")),
                    QStringLiteral("MATERIAL_DEFINITION*") + cls, QStringLiteral("MATERIAL_DEFINITION"), C + QStringLiteral("*MATERIAL_DEFINITION"),
                    QStringLiteral("MATERIAL_DEFINITION*") + obj(QStringLiteral("MATERIAL_DEFINITION"))});
    }
    // The V4 slot plugins (R4H§8–10): slot 0x0D / 0x0F / 0x1B with their class.
    for (const auto &[key, cls, name] : {std::tuple<quint32, quint32, const char *>{0x0D, 0x0132, "LIGHT_LAYER_PLUGIN"},
                                         {0x0F, 0x0133, "MASKING_PLUGIN"}, {0x1B, 0x016A, "TEXTURE_SLOT_PLUGIN"},
                                         {0x13, 0x0152, "INSTANCING_PLUGIN"}, {0x15, 0x0151, "INSTANCING_PRODUCER_PLUGIN"},
                                         {0x1F, 0x017A, "VIRTUAL_WINDOW"}})
        if (model::slotObjectClass(c, key) == cls) {
            const QString n = QString::fromLatin1(name);
            out.append({C + u'*' + n, n, n, C + u'*' + n, {}});
        }
    if (model::hasGiSettings(c))
        out.append({C + QStringLiteral("*GLOBAL_ILLUM_SETTINGS"), QStringLiteral("GLOBAL_ILLUM_SETTINGS"), QStringLiteral("GLOBAL_ILLUM_SETTINGS"),
                    C + QStringLiteral("*GLOBAL_ILLUM_SETTINGS"), {}});
    bool animated = false;
    for (const QList<ChannelId> &l : d.channels)
        animated = animated || !l.isEmpty();
    // MS§3.3: a merged container has the property exactly when a merged director exists.
    if (animated || d.mergedDirector)
        out.append({C + QStringLiteral("*ANIMATION"), {}, {}, {}, {}});
    return out;
}

// The details group's item list (GET_EX, DATA GET).
QString itemTokens(const QList<Item> &items, bool icons)
{
    QString out;
    for (int i = 0; i < items.size(); ++i) {
        const Item &it = items[i];
        if (i > 0 && !out.endsWith(u'}'))
            out += u' ';
        else if (i > 0 && !items[i - 1].glueIcon)
            out += u' ';
        out += it.token;
        if (icons && it.kind == QLatin1String("SCRIPT"))
            out += QStringLiteral(" {ICON ") + it.icon + u'}';
        if (icons && it.glueIcon)
            out += QStringLiteral(" {ICON SUBSCENE}");
        if (it.function && i + 1 < items.size())
            out += u' ';
    }
    return out;
}

QString nameOf(const Container &k)
{
    return getString(kid(&k.get().el, 0x0317));
}

int labelOf(Runtime &rt, const Container &k)
{
    Element *c = const_cast<Element *>(&k.get().el);
    if (model::hasGeometry(c) && model::geometryKind(c) == 0 && kid(model::geometryObject(c), 0x07C0))
        return -1; // merged compound object (T§4.8)
    // A merged or imported geometry asset (AD§3.3): shown as one object with
    // the merged icon [I: the original's label for a referenced tree, R2i].
    if (const codec::AssetId id = geometryReference(rt, k); !id.isNull())
        if (const auto info = geometryInfo(rt, id); info && info->tree)
            return -1;
    return getU8(kid(c, 0x0330));
}

// The template of a new container (NP§4.3): the parts scene's `func` with
// its function plugin removed.
std::shared_ptr<ContainerData> newContainerData(Runtime &rt)
{
    auto d = std::make_shared<ContainerData>();
    if (const Element *t = rt.templates().partsContainer(QStringLiteral("parts_v4"), QStringLiteral("func")))
        d->el = *t;
    removeChildren(&d->el, 0x030C);
    setString(kid(&d->el, 0x0317), QStringLiteral("noname"));
    setString(kid(&d->el, 0x0349), codec::AssetId::createRandom().toEngineString());
    return d;
}

} // namespace

std::shared_ptr<ContainerData> freshContainer(Runtime &rt)
{
    return newContainerData(rt);
}

// A deep copy of a container's subtree with new handles and uuids (T-23). The copy joins the
// tree when it is complete: the place may be inside the copied subtree itself.
Container *copySubtree(Runtime &rt, Scene &dst, const Container &src, Container *parent, int index)
{
    auto d = std::make_shared<ContainerData>(src.get());
    d->objects.clear();
    d->channels.clear();
    d->mergedDirector = 0; // the copy's tree stays with the source's directors (MS implementation notes)
    setString(kid(&d->el, 0x0349), codec::AssetId::createRandom().toEngineString());
    if (src.scene != dst.handle) {
        // From another scene (E§2.2): the references by their index in this scene's list.
        const Scene *from = rt.scene(src.scene);
        const QList<codec::AssetId> refs = from ? from->references : QList<codec::AssetId>{};
        persist::remapReferences(d->el, [&](quint32 i) {
            if (i >= quint32(refs.size()))
                return i;
            const codec::AssetId id = refs[int(i)];
            if (!dst.references.contains(id))
                dst.references.append(id);
            rt.addAssetClosure(dst, id);
            return quint32(dst.references.indexOf(id));
        });
    }
    model::allocateObjects(rt, dst.handle, *d);
    model::allocateChannels(rt, dst.handle, *d);
    Container *c = rt.createContainer(dst, d);
    c->open = src.open;
    c->parent = parent;
    // The tree of a merged geometry is copied with its container.
    for (int i = 0; i < src.inner.size(); ++i) {
        Container *x = copySubtree(rt, dst, *src.inner[i], c, int(c->children.size()));
        c->children.removeAll(x);
        x->innerRoot = true;
        c->inner.append(x);
    }
    for (int i = 0; i < src.children.size(); ++i)
        copySubtree(rt, dst, *src.children[i], c, i);
    QList<Container *> &sib = parent ? parent->children : dst.roots;
    sib.insert(qBound(0, index, int(sib.size())), c);
    return c;
}

QString treeRows(Runtime &rt, const Scene &s, const QList<Container *> &roots, bool all, bool details, bool label, bool openAlways)
{
    QString out;
    std::function<void(const QList<Container *> &, const QString &)> walk = [&](const QList<Container *> &list, const QString &prefix) {
        for (int i = 0; i < list.size(); ++i) {
            Container *k = list[i];
            const QString p = prefix.isEmpty() ? QString::number(i + 1) : prefix + u'/' + QString::number(i + 1);
            const QString openField = k->children.isEmpty() ? QStringLiteral("-1") : (k->open ? QStringLiteral("1") : QStringLiteral("0"));
            out += QStringLiteral(" {%1 %2 %3").arg(p).arg(k->handle).arg(nameOf(*k));
            if (openAlways || !k->children.isEmpty())
                out += u' ' + (openAlways ? openField : (k->open ? QStringLiteral("1") : QStringLiteral("0")));
            if (label)
                out += u' ' + QString::number(labelOf(rt, *k));
            if (details) {
                if (k->detailsOf != k->data.get() || k->detailsVersion != k->data->version) {
                    const Element *c = &k->get().el; // a read: never clone shared data
                    k->details = QStringLiteral(" {%1 %2 %3}")
                                     .arg(getU8(kid(c, 0x0301), 1))
                                     .arg(getU8(kid(c, 0x0313)))
                                     .arg(itemTokens(itemsOf(rt, *k), true));
                    k->detailsOf = k->data.get();
                    k->detailsVersion = k->data->version;
                }
                out += k->details;
            }
            out += u'}';
            if (all || k->open)
                walk(k->children, p);
        }
    };
    Q_UNUSED(s);
    walk(roots, {});
    return out;
}

Reply Commands::treeObject(Scene &s, ParsedCommand &c, int first)
{
    const QStringList steps = c.steps.mid(first);
    const QString &v = c.verb;
    // TREE*SELECTION*TRANSFORMATION*… (ST§2.3): the selection object's screen forms.
    if (steps.value(0) == QLatin1String("SELECTION")) {
        if (steps.size() < 3 || steps[1] != QLatin1String("TRANSFORMATION"))
            return fail(why::notAvailable());
        QList<Container *> sel;
        for (Handle h : std::as_const(s.edited))
            if (Container *k = m_rt.container(h); k && k->scene == s.handle)
                sel << k;
        return screenTransform(s, sel, c, steps.mid(2), true);
    }
    // TREE*/<path>*… and TREE*$name*… address a container.
    if (!steps.isEmpty()) {
        Container *k = nullptr;
        if (steps.first().startsWith(u'/'))
            k = m_rt.byPath(s, steps.first().mid(1));
        else if (steps.first().startsWith(u'$')) {
            const QStringList names = steps.first().mid(1).split(u'$');
            const QList<Container *> *level = &s.roots;
            for (const QString &n : names) {
                k = nullptr;
                std::function<Container *(const QList<Container *> &)> find = [&](const QList<Container *> &l) -> Container * {
                    for (Container *x : l) {
                        if (nameOf(*x) == n)
                            return x;
                        if (Container *f = find(x->children))
                            return f;
                    }
                    return nullptr;
                };
                k = find(*level);
                if (!k)
                    break;
                level = &k->children;
            }
        }
        if (!k)
            return fail(why::invalidLocation());
        ParsedCommand d = c;
        d.steps = QStringList{loc(k->handle)} + steps.mid(1);
        return containerObject(*k, d, 1);
    }

    auto target = [&](int i) { return containerOf(c.args.value(i)); };
    auto insertAt = [&](Container *k, Container *ref, const QString &pos) -> bool {
        // T§4.1 positions relative to `ref`.
        const QString p = pos.toUpper();
        if (!ref) {
            if (p == QLatin1String("TOP") || p == QLatin1String("PREVIOUS") || p == QLatin1String("2")) {
                k->parent = nullptr;
                s.roots.prepend(k);
                return true;
            }
            return false;
        }
        QList<Container *> &sib = m_rt.siblings(s, ref);
        const int i = int(sib.indexOf(ref));
        if (p == QLatin1String("TOP") || p == QLatin1String("PREVIOUS") || p == QLatin1String("2")) {
            k->parent = ref->parent;
            sib.insert(i, k);
        } else if (p == QLatin1String("BOTTOM") || p == QLatin1String("NEXT") || p == QLatin1String("1")) {
            k->parent = ref->parent;
            sib.insert(i + 1, k);
        } else if (p == QLatin1String("RIGHT") || p == QLatin1String("DOWN") || p == QLatin1String("3")) {
            k->parent = ref;
            ref->children.prepend(k);
            ref->open = true;
        } else if (p == QLatin1String("LEFT") || p == QLatin1String("UP") || p == QLatin1String("4")) {
            k->parent = ref->parent;
            sib.replace(i, k);
            ref->parent = k;
            k->children.append(ref);
        } else {
            return false;
        }
        return true;
    };
    auto detach = [&](Container *k) {
        if (Scene *from = m_rt.scene(k->scene))
            m_rt.siblings(*from, k).removeAll(k);
        k->parent = nullptr;
    };

    if (v == QLatin1String("CREATE") || v == QLatin1String("ADD")) {
        const QString pos = c.args.value(0);
        Container *ref = c.args.size() > 1 ? target(1) : nullptr;
        if (c.args.size() > 1 && !ref)
            return fail(why::invalidLocation());
        if (!ref && pos.compare(QLatin1String("BOTTOM"), Qt::CaseInsensitive) != 0 && pos.compare(QLatin1String("TOP"), Qt::CaseInsensitive) != 0
            && pos != QLatin1String("2") && pos != QLatin1String("1") && pos.compare(QLatin1String("PREVIOUS"), Qt::CaseInsensitive) != 0
            && pos.compare(QLatin1String("NEXT"), Qt::CaseInsensitive) != 0)
            return fail(QStringLiteral("need container location"));
        Container *k = m_rt.createContainer(s, newContainerData(m_rt));
        bool placed = insertAt(k, ref, pos);
        if (!placed && v == QLatin1String("ADD") && !ref) {
            s.roots.append(k);
            placed = true;
        }
        if (!placed) {
            m_rt.destroyContainer(k);
            return fail(QStringLiteral("need container location"));
        }
        m_rt.structureChanged(s);
        return ok(v == QLatin1String("ADD") ? m_rt.pathOf(*k) : loc(k->handle));
    }
    if (v == QLatin1String("MOVE") || v == QLatin1String("ACCUM_TRANS_MOVE")) {
        Container *src = target(0), *dst = target(1);
        if (!src || !dst)
            return fail(why::invalidLocation());
        for (Container *p = dst; p; p = p->parent)
            if (p == src)
                return fail(why::invalidParameter());
        Scene *from = m_rt.scene(src->scene);
        render::Mat4d world;
        if (v == QLatin1String("ACCUM_TRANS_MOVE"))
            world = worldMatrixOf(*src);
        detach(src);
        if (src->scene != s.handle) {
            // E§2.2: the container leaves the other scene, its handles stay.
            std::function<void(Container *)> rebind = [&](Container *x) {
                x->scene = s.handle;
                m_rt.bind(x->handle, Obj::Container, s.handle);
                m_rt.registerObjects(*x);
                for (Container *k : x->children)
                    rebind(k);
            };
            rebind(src);
            if (from)
                m_rt.structureChanged(*from);
        }
        if (!insertAt(src, dst, c.args.value(2)))
            insertAt(src, dst, QStringLiteral("BOTTOM"));
        if (v == QLatin1String("ACCUM_TRANS_MOVE")) {
            keepWorld(*src, world);
            command(QStringLiteral("CONTAINER_EDITOR TRANSFORMATION ") + loc(src->handle));
            command(QStringLiteral("GUI_REBUILD_CONTAINER ") + loc(src->handle));
        }
        m_rt.structureChanged(s);
        return ok();
    }
    if (v == QLatin1String("COPY")) {
        if (c.args.size() < 3)
            return fail(why::arguments());
        Container *src = target(0), *dst = target(1);
        if (!src || !dst)
            return fail(why::invalidLocation());
        Container *probe = m_rt.createContainer(s, std::make_shared<ContainerData>());
        if (!insertAt(probe, dst, c.args.value(2))) {
            m_rt.destroyContainer(probe);
            return fail(why::arguments());
        }
        Container *parent = probe->parent;
        const int index = m_rt.indexOf(s, probe);
        // A LEFT insert made the target a child of the probe: undo that first.
        if (!probe->children.isEmpty()) {
            for (Container *k : probe->children) {
                k->parent = parent;
                m_rt.siblings(s, probe).insert(index + 1, k);
            }
            probe->children.clear();
        }
        m_rt.siblings(s, probe).removeAll(probe);
        m_rt.destroyContainer(probe);
        Container *copy = copySubtree(m_rt, s, *src, parent, index);
        m_rt.structureChanged(s);
        return ok(loc(copy->handle));
    }
    if (v == QLatin1String("DELETE_CONTAINERS")) {
        for (const QString &t : fmt::engineString(c.raw).split(u' ', Qt::SkipEmptyParts))
            if (Container *k = containerOf(t); k && k->scene == s.handle)
                m_rt.destroyContainer(k);
        m_rt.structureChanged(s);
        return ok();
    }
    if (v == QLatin1String("GROUP")) {
        QList<Container *> items;
        for (const QString &t : c.args)
            if (Container *k = containerOf(t); k && k->scene == s.handle && !items.contains(k))
                items << k;
        if (items.isEmpty())
            return fail(why::arguments());
        Container *g = m_rt.createContainer(s, newContainerData(m_rt));
        Container *first = items.first();
        QList<Container *> &sib = m_rt.siblings(s, first);
        g->parent = first->parent;
        sib.insert(sib.indexOf(first), g);
        for (Container *k : items) {
            detach(k);
            k->parent = g;
            g->children.append(k);
        }
        m_rt.structureChanged(s);
        return ok();
    }
    if (v == QLatin1String("UNGROUP")) {
        Container *g = target(0);
        if (!g)
            return fail(why::invalidLocation());
        QList<Container *> &sib = m_rt.siblings(s, g);
        int at = int(sib.indexOf(g)) + 1;
        const QList<Container *> kids = g->children;
        g->children.clear();
        for (Container *k : kids) {
            k->parent = g->parent;
            sib.insert(at++, k);
        }
        m_rt.structureChanged(s);
        return ok();
    }
    if (v == QLatin1String("OPEN") || v == QLatin1String("COLLAPSE")) {
        for (Container *k : m_rt.preorder(s))
            k->open = v == QLatin1String("OPEN");
        return ok();
    }
    if (v == QLatin1String("OPEN_ALL")) {
        Container *k = target(0);
        if (!k)
            return fail(why::invalidLocation());
        std::function<void(Container *)> open = [&](Container *x) {
            x->open = true;
            for (Container *y : x->children)
                open(y);
        };
        open(k);
        return ok();
    }
    if (v == QLatin1String("GET_EX")) {
        const bool all = c.args.value(0, QStringLiteral("1")) != QLatin1String("0");
        const bool details = c.args.value(1, QStringLiteral("1")) != QLatin1String("0");
        return ok(treeRows(m_rt, s, s.roots, all, details, true, true));
    }
    if (v == QLatin1String("GET"))
        return ok(treeRows(m_rt, s, s.roots, true, false, false, false));
    if (v == QLatin1String("SEARCH_RESET")) {
        s.searchHits.clear();
        s.searchCursor = -1;
        return ok();
    }
    if (v == QLatin1String("SEARCH_REGEX")) {
        const QString mode = c.args.value(0).toUpper();
        QRegularExpression re(QRegularExpression::anchoredPattern(c.args.value(1)),
                              c.args.value(2) == QLatin1String("1") ? QRegularExpression::CaseInsensitiveOption : QRegularExpression::NoPatternOption);
        if (!re.isValid())
            return fail(why::invalidParameter());
        QList<Handle> hits;
        for (Container *k : m_rt.preorder(s))
            if (re.match(nameOf(*k)).hasMatch())
                hits << k->handle;
        s.searchHits = hits;
        s.searchCount = int(hits.size());
        if (hits.isEmpty())
            return ok(QStringLiteral("{ }"));
        QList<Handle> sel;
        if (mode == QLatin1String("ALL")) {
            sel = hits;
        } else {
            int i = 0;
            if (mode == QLatin1String("FIRST"))
                i = 0;
            else if (mode == QLatin1String("LAST"))
                i = int(hits.size()) - 1;
            else if (mode == QLatin1String("NEXT"))
                i = s.searchCursor + 1 >= hits.size() ? 0 : s.searchCursor + 1;
            else if (mode == QLatin1String("PREVIOUS"))
                i = s.searchCursor - 1 < 0 ? int(hits.size()) - 1 : s.searchCursor - 1;
            s.searchCursor = i;
            sel = {hits[i]};
        }
        s.edited = sel;
        s.editedCamera = 0;
        if (Runtime::View *view = m_rt.viewShowing(s.handle))
            view->stateDirty = true;
        QStringList hs;
        for (Handle h : sel)
            hs << loc(h);
        viewCommand(QStringLiteral("EDIT_CONTAINER {%1}").arg(hs.join(u' ')));
        command(QStringLiteral("NO_DELAY ANIMATOR SELECT_CHANGED"));
        command(QStringLiteral("NO_DELAY ANIMATOR SELECT_CHANGED"));
        return ok(QStringLiteral("{ %1 }").arg(hs.join(u' ')));
    }
    if (v == QLatin1String("GET_SEARCH_RESULT"))
        return ok(QString::number(s.searchCount));
    return fail(why::notAvailable());
}

Reply Commands::containerObject(Container &k, ParsedCommand &c, int first)
{
    // Transformation writes first (script SendCommand every field): nothing
    // below applies to them but the scene check.
    if (c.steps.size() > first && c.steps[first] == QLatin1String("TRANSFORMATION") && !c.verb.startsWith(QLatin1String("GET"))) {
        if (!m_rt.scene(k.scene))
            return fail(why::notInitialized());
        return transformation(k, c, first + 1);
    }
    const QStringList steps = c.steps.mid(first);
    const QString prop = steps.join(u'*');
    const QString &v = c.verb;
    const bool get = v == QLatin1String("GET");
    const bool set = v == QLatin1String("SET");
    if (v.startsWith(QLatin1String("GET")) && !k.get().channels.isEmpty())
        if (Scene *s = m_rt.scene(k.scene)) {
            // Its animated values at the running directors' time, for the owner read.
            static const QStringList owners{QStringLiteral("TRANSFORMATION"), QStringLiteral("ALPHA"), QStringLiteral("GEOM"),
                                            QStringLiteral("FUNCTION"), QStringLiteral("TEXTURE"), QStringLiteral("WINDOW_MASK")};
            const QString first = steps.value(0);
            QString owner; // null: a read of several owners (DATA_EX, the tree)
            if (owners.contains(first))
                owner = first;
            else if (first == QLatin1String("ACTIVE"))
                owner = QLatin1String("");
            else if (!first.isEmpty() && first != QLatin1String("ANIMATION"))
                owner = QStringLiteral("-"); // nothing animated is read
            stage::evaluateObject(m_rt, *s, k, owner);
        }
    Scene *s = m_rt.scene(k.scene);
    if (!s)
        return fail(why::notInitialized());
    const QString C = loc(k.handle);

    if (steps.isEmpty()) {
        if (v == QLatin1String("DELETE")) {
            // T-26: only the container; its children move up into its place.
            QList<Container *> &sib = m_rt.siblings(*s, &k);
            int at = int(sib.indexOf(&k));
            const QList<Container *> kids = k.children;
            k.children.clear();
            for (Container *x : kids) {
                x->parent = k.parent;
                sib.insert(++at, x);
            }
            m_rt.destroyContainer(&k);
            m_rt.structureChanged(*s);
            return ok();
        }
        if (v == QLatin1String("CREATE_ANIMATION_CHANNEL"))
            return animationOf(k, QString(), c, first);
        if (get) {
            // T-04: the subtree with absolute paths.
            const QString p = m_rt.pathOf(k);
            const QString prefix = p.contains(u'/') ? p.section(u'/', 0, -2) : QString();
            const bool details = c.args.value(0, QStringLiteral("1")) != QLatin1String("0");
            QString rows = treeRows(m_rt, *s, {&k}, true, details, false, false);
            // treeRows numbered from 1 relative to `k`: rewrite to absolute paths.
            if (!prefix.isEmpty() || p != QLatin1String("1")) {
                static const QRegularExpression row(QStringLiteral("\\{1((?:/\\d+)*) (?=\\d{5,} )"));
                QString fixed;
                qsizetype last = 0;
                auto it = row.globalMatch(rows);
                while (it.hasNext()) {
                    const auto m = it.next();
                    fixed += rows.mid(last, m.capturedStart() - last);
                    fixed += u'{' + p + m.captured(1) + u' ';
                    last = m.capturedEnd();
                }
                rows = fixed + rows.mid(last);
            }
            return ok(rows);
        }
        return fail(why::invalidCommand(v));
    }

    if (steps.join(u'*') == QLatin1String("ANIM_CHANNELS*ALL") && v == QLatin1String("MOVE_TO_DIRECTOR")) {
        // ST-29 (A§4.7): the container's own and plugin channels move to #d,
        // replacing same-named channels already there → `1`.
        Scene *s = m_rt.scene(k.scene);
        const QList<stage::DirNode> tree = s ? stage::directors(*s) : QList<stage::DirNode>{};
        const stage::DirNode *d = stage::director(tree, handleOf(c.args.value(0)));
        if (!s || !d || d->depth == 0)
            return fail(why::invalidParameter());
        ContainerData &data = k.mut();
        for (const QString &owner : model::channelOwners(&data.el)) {
            Element *list = model::channelList(&data.el, owner);
            if (!list)
                continue;
            QList<ChannelId> &ids = data.channels[owner];
            // Same-named channels already in the target go first.
            QSet<QString> moving;
            for (Element &ch : list->children)
                if (ch.id == 0x02A0 && stage::channelDirector(&ch) != d->path)
                    moving.insert(stage::channelName(&ch));
            int idx = 0;
            for (int i = 0; i < int(list->children.size()); ++i) {
                Element &ch = list->children[size_t(i)];
                if (ch.id != 0x02A0)
                    continue;
                if (stage::channelDirector(&ch) == d->path && moving.contains(stage::channelName(&ch)) && idx < ids.size()) {
                    m_rt.releaseChannel(ids[idx]);
                    ids.removeAt(idx);
                    list->removeChild(i--);
                    continue;
                }
                ++idx;
            }
            setU32(list, quint32(ids.size()));
            for (Element &ch : list->children)
                if (ch.id == 0x02A0)
                    setString(kid(&ch, 0x02C0), d->path);
        }
        model::syncTransformCopy(&data.el);
        m_rt.containerChanged(k);
        stage::touchLength(*s, QString());
        m_rt.structureChanged(*s);
        return ok(QStringLiteral("1"));
    }
    const QString head = steps.first();
    // Transformation commands clone (or not) by themselves: value writes keep
    // the container's version (its derived caches).
    if (head == QLatin1String("TRANSFORMATION"))
        return transformation(k, c, first + 1);
    // Merge / split (MS§3, §4) before anything touches the container: a refused one changes
    // nothing (no undo step).
    if (head == QLatin1String("GEOM") && steps.size() == 1) {
        if (v == QLatin1String("MERGE") || v == QLatin1String("GROUP"))
            return mergeContainer(k, c);
        if (v == QLatin1String("SPLIT") || v == QLatin1String("UNGROUP"))
            return splitContainer(k, c);
    }
    // Reads must not clone a shared container (undo snapshots, view deltas hold it).
    Element *el = v.startsWith(QLatin1String("GET")) ? const_cast<Element *>(&k.get().el) : &k.mut().el;

    if (prop == QLatin1String("NAME")) {
        if (get)
            return ok(nameOf(k));
        if (set) {
            const auto n = fmt::containerName(c.raw);
            if (!n)
                return fail(why::invalidParameter());
            setString(kid(&k.mut().el, 0x0317), n->isEmpty() ? QStringLiteral("noname") : *n); // an empty name: `noname` [V PC4C p3b]
            m_rt.containerChanged(k);
            // MS§7.2: the merged director of a reference is renamed with its container.
            if (k.get().mergedDirector && merged::isReference(k)) {
                const QList<stage::DirNode> tree = stage::directors(*s); // d points into it
                if (const stage::DirNode *d = stage::director(tree, k.get().mergedDirector)) {
                    setString(kid(d->dir, 0x0422), nameOf(k));
                    m_rt.touch(*s);
                }
            }
            return ok();
        }
    }
    struct Flag {
        const char *name;
        quint16 id;
        quint8 def;
    };
    static const Flag flags[] = {{"ACTIVE", 0x0301, 1}, {"LOCK", 0x0313, 0}, {"GUI_COLOR_INDEX", 0x0330, 0}};
    for (const Flag &f : flags)
        if (prop == QLatin1String(f.name)) {
            if (get)
                return ok(QString::number(getU8(kid(el, f.id), f.def)));
            if (set) {
                QString r;
                const auto n = parseFloat(c.args, &r);
                if (!n)
                    return fail(r);
                const int val = f.id == 0x0330 ? int(*n) : (*n != 0 ? 1 : 0);
                setU8(kid(&k.mut().el, f.id), quint8(val));
                m_rt.containerChanged(k);
                return ok();
            }
            return fail(why::invalidCommand(v));
        }
    if (prop == QLatin1String("OPEN")) {
        if (get)
            return ok(k.open ? QStringLiteral("1") : QStringLiteral("0"));
        if (set) {
            k.open = c.args.value(0) != QLatin1String("0");
            return ok(); // T-35: not dirty, not undoable
        }
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get)
        return ok(QStringLiteral("CONTAINER"));
    if (prop == QLatin1String("ABSOLUTE_PATH") && get)
        return ok(m_rt.pathOf(k));
    if (prop == QLatin1String("UUID") && get)
        return ok(u'<' + getString(kid(el, 0x0349)) + u'>');
    if (prop == QLatin1String("PROPERTIES") && get) {
        QStringList kinds;
        for (const Item &it : itemsOf(m_rt, k))
            if (!it.kind.isEmpty())
                kinds << it.kind;
        return ok(kinds.join(u' '));
    }
    if ((prop == QLatin1String("DATA_EX") || prop == QLatin1String("DATA")) && get) {
        const QList<Item> items = itemsOf(m_rt, k);
        const QString base = QStringLiteral("%1 %2 %3").arg(nameOf(k)).arg(getU8(kid(el, 0x0301), 1)).arg(getU8(kid(el, 0x0313)));
        if (prop == QLatin1String("DATA"))
            return ok(base + u' ' + itemTokens(items, false));
        QString out = base;
        if (c.args.value(0, QStringLiteral("1")) != QLatin1String("0"))
            out += u' ' + QString::number(labelOf(m_rt, k));
        for (const Item &it : items) {
            if (it.typeId.isEmpty())
                continue;
            out += QStringLiteral(" {%1 %2 %3").arg(it.typeId, it.kind, it.loc);
            if (!it.icon.isEmpty())
                out += QStringLiteral(" {ICON %1}").arg(it.icon);
            out += QStringLiteral("} ");
        }
        // MS§3.3 [V:1102]: the animation of a merged geometry is listed.
        if (k.get().mergedDirector)
            out += QStringLiteral(" {ANIMATION ANIMATION %1*ANIMATION} ").arg(C);
        return ok(out);
    }
    if (prop == QLatin1String("MATERIAL_ADVANCED") && v == QLatin1String("GET_ENABLED"))
        return ok(QStringLiteral("NONE"));
    if (prop == QLatin1String("ROTATION_ORDER")) {
        static const QStringList names{QStringLiteral("XYZ"), QStringLiteral("ZYX"), QStringLiteral("ZXY"),
                                       QStringLiteral("YXZ"), QStringLiteral("YZX"), QStringLiteral("XZY")};
        Element *e = kid(el, 0x034E);
        if (get) {
            const quint32 i = getU32(e, 0);
            return ok(i < 6 ? names[int(i)] : QStringLiteral("-1"));
        }
        if (set) {
            const int i = names.indexOf(c.args.value(0));
            setU32(kid(&k.mut().el, 0x034E), i < 0 ? 0xFFFFFFFF : quint32(i));
            m_rt.containerChanged(k);
            return ok();
        }
    }
    if (prop == QLatin1String("STATISTICS") && get) {
        const SceneMirror::Stats st = m_rt.mirror(*s).stats(k.handle);
        return ok(QStringLiteral("%1 %2 %3").arg(st.containers).arg(st.vertices).arg(st.primitives));
    }
    if (prop == QLatin1String("INFO_STATE") && get) {
        SceneMirror &m = m_rt.mirror(*s);
        const SceneMirror::Stats st = m.stats(k.handle);
        const render::BoundingBox b = m.subtreeBox(k.handle);
        double w = 0, h = 0, d = 0;
        if (b.valid) {
            const render::Mat4d wm = m.worldMatrix(k.handle);
            const render::Vec3d sx = wm.mapVector({1, 0, 0}), sy = wm.mapVector({0, 1, 0}), sz = wm.mapVector({0, 0, 1});
            w = (b.max[0] - b.min[0]) * sx.length();
            h = (b.max[1] - b.min[1]) * sy.length();
            d = (b.max[2] - b.min[2]) * sz.length();
        }
        return ok(QStringLiteral("Width:  %1\nHeight: %2\nDepth:  %3\n\nContainers: %4\nVertices:   %5\nPrimitives: %6\n")
                      .arg(fmt::fixedN(w, 2), fmt::fixedN(h, 2), fmt::fixedN(d, 2))
                      .arg(st.containers)
                      .arg(st.vertices)
                      .arg(st.primitives));
    }
    if (prop == QLatin1String("BOUNDING_BOX") && get) {
        // §4.1 [V m01_bbox]: local min, local max, (max − min) ⊙ Π (VO§2.2.1).
        const ContainerFrame f = containerFrame(m_rt, *s, k);
        const render::BoundingBox &b = f.box;
        if (!b.valid)
            return ok(fmt::fixedList({0, 0, 0, 0, 0, 0, 0, 0, 0}));
        return ok(fmt::fixedList({b.min[0], b.min[1], b.min[2], b.max[0], b.max[1], b.max[2], (b.max[0] - b.min[0]) * f.scaling.x,
                                  (b.max[1] - b.min[1]) * f.scaling.y, (b.max[2] - b.min[2]) * f.scaling.z}));
    }

    // `#c*ANIMATION GET` → the property's location, for a container that has it [V:1138, 1141].
    if (head == QLatin1String("ANIMATION") && steps.size() == 1 && get) {
        bool animated = k.get().mergedDirector != 0;
        for (const QList<ChannelId> &l : k.get().channels)
            animated = animated || !l.isEmpty();
        if (animated)
            return ok(C + QStringLiteral("*ANIMATION"));
    }
    // OBC command (Toggle, TL§1.6): a Transition Logic object loaded into this container; GET: the
    // location it was loaded from ("" for any other container).
    if (head == QLatin1String("OBC_TL_OBJECT") && steps.size() == 1) {
        if (get)
            return ok(k.get().side.value(QStringLiteral("OBC_TL_OBJECT")));
        if (set)
            return loadTlObject(k, c.raw);
        return fail(why::invalidCommand(v));
    }
    // MS§2: the director of an animated merged geometry, empty when there is none.
    if (head == QLatin1String("MERGED_DIRECTOR")) {
        if (steps.size() == 1 && get) {
            const Handle m = k.get().mergedDirector;
            return ok(m && stage::director(stage::directors(*s), m) ? loc(m) : QString());
        }
        return fail(why::invalidCommand(v));
    }
    // Property kinds.
    if (head == QLatin1String("TRANSFORMATION"))
        return transformation(k, c, first + 1);
    if (head == QLatin1String("ANIMATION"))
        return animationOf(k, QString(), c, first);
    return propertySlot(k, head, c, first);
}

} // namespace obc::native
