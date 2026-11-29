// Custom geometry (milestone R2i; specs/format/asset-data.md §3, cited AD§3;
// editor-commands-m6.md §6.2): GEOM IMPORT of OBJ files into the hub, a
// geometry asset assigned to a container (`GEOM SET <uuid>` / `GEOM*<path>`,
// AD§3.5), and the read-backs of a referenced or embedded geometry
// (TYPE, OBJECT_TYPE, POOL_LOCATION_PATH, DETAIL, TREE).
#include "AssetStore.h"
#include "Commands.h"
#include "Elements.h"
#include "Model.h"
#include "Templates.h"
#include "Thumbnails.h"

#include "codec/GeometryData.h"
#include "codec/SceneData.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace obc::native {

using namespace el;

namespace {

Element trailerInto(Element e) // ES§6.6: the empty lists every object ends with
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

// The header of a geometry object 0581 (S§8.2): name, 051D 999, 0528 1,
// 0584 1, 0585 60, kind, the LOD table 0521.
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

// A kind 0 geometry with the base mesh and level 0 (AD§3.1).
Element meshGeometry(const codec::GeomMesh &base, const codec::GeomMesh &level0)
{
    Element g = geometryHeader(QString(), codec::GeomObject::KindMerged);
    Element inner(0x0580);
    Element b(0x051E);
    b.appendChild(base.encode());
    inner.appendChild(std::move(b));
    Element lod(0x0527);
    Element l0 = Element::leaf(0x0001, u32Bytes(0));
    l0.appendChild(level0.encode());
    lod.appendChild(std::move(l0));
    inner.appendChild(std::move(lod));
    Element outer(0x0580);
    outer.appendChild(std::move(inner));
    g.appendChild(std::move(outer));
    g.appendChild(Element::leaf(0x1820, u32Bytes(0)));
    return trailerInto(std::move(g));
}

} // namespace

// FBX import (CmdFbxImport.cpp): the inline kind 0 geometry of a mesh (AD§3.1).
Element inlineMeshGeometry(const codec::GeomMesh &base, const codec::GeomMesh &level0)
{
    return meshGeometry(base, level0);
}

namespace {

void setTransform(Element *c, const std::array<double, 3> &position, const std::array<double, 3> &scaling)
{
    Element *t = model::transformation(c);
    const float p[3] = {float(position[0]), float(position[1]), float(position[2])};
    const float s[3] = {float(scaling[0]), float(scaling[1]), float(scaling[2])};
    setVec(boxed(t, 0x0650, 0x0650), p, 3);
    setVec(path(t, {0x0680, 0x0680, 0x0410}), s, 3);
    model::syncTransformCopy(c);
}

void setColor(Element *m, quint16 id, const std::array<float, 4> &c)
{
    setVec(boxedColor(m, id), c.data(), 4);
}

// A container of the imported tree: the parts scene's plain container (the
// template of a new container, NP§4.3) with its name, a new uuid and the
// transformation.
std::optional<Element> treeContainer(Runtime &rt, const QString &name, const std::array<double, 3> &position,
                                     const std::array<double, 3> &scaling)
{
    const Element *tpl = rt.templates().partsContainer(QStringLiteral("parts_v4"), QStringLiteral("func"));
    if (!tpl)
        return std::nullopt;
    Element c = *tpl;
    removeChildren(&c, 0x030C);
    setString(kid(&c, 0x0317), name);
    setString(kid(&c, 0x0349), codec::AssetId::createRandom().toEngineString());
    setTransform(&c, position, scaling);
    return c;
}

// The leaf of a group: classic material (AD§3.3) and the kind 0 mesh.
bool fillLeaf(Runtime &rt, Element &c, const codec::ImportGroup &g, int textureRef = -1)
{
    const Element *tex = rt.templates().partsContainer(QStringLiteral("parts_v3"), QStringLiteral("tex"));
    const Element *mat = tex ? tex->child(0x0314) : nullptr;
    if (!mat)
        return false;
    const int t = c.childIndex(0x07B0);
    if (t >= 0 && t + 1 < int(c.children.size()))
        c.insertChild(c.partOfChild(t + 1), *mat);
    else
        c.appendChild(*mat);
    Element *m = path(&c, {0x0314, 0x0600});
    setColor(m, 0x0602, g.material.ambient);
    setColor(m, 0x0604, g.material.diffuse);
    setColor(m, 0x0605, g.material.emission);
    setColor(m, 0x0608, g.material.specular);
    setColor(m, 0x0603, g.material.diffuse);
    setF32(kid(m, 0x0607), g.material.shininess);
    setF32(kid(m, 0x0601), g.material.alpha);
    setU8(kid(m, 0x0606), g.material.lit ? 1 : 0);

    Element holder(0x030D);
    Element inner(0x030D);
    inner.appendChild(meshGeometry(g.base, g.level0));
    holder.appendChild(std::move(inner));
    removeChildren(&c, 0x030D);
    const int f = c.childIndex(0x030E);
    if (f >= 0 && f + 1 < int(c.children.size()))
        c.insertChild(c.partOfChild(f + 1), std::move(holder));
    else
        c.appendChild(std::move(holder));
    setU8(kid(&c, 0x030E), 1);
    if (textureRef >= 0) {
        // OBC extension (GEOM OBC_IMPORT … TEXTURES 1): the map_Kd image as a classic texture of
        // the leaf, mapping VERTEX, modulate, mipmap, repeat; the index names the asset's link list.
        const Element *tpl = rt.templates().partsContainer(QStringLiteral("parts_v3b"), QStringLiteral("tex"));
        const Element *src = tpl ? tpl->child(0x0322) : nullptr;
        const int flag = c.childIndex(0x0323);
        if (src && flag >= 0) {
            removeChildren(&c, 0x0322);
            c.insertChild(c.partOfChild(c.childIndex(0x0323) + 1), *src);
            setU8(kid(&c, 0x0323), 1);
            Element *t = path(&c, {0x0322, 0x0770});
            setU32(kid(t, 0x077F), 2);
            setU32(kid(t, 0x0776), 8448);
            setU32(kid(t, 0x077B), 3);
            setU32(kid(t, 0x0780), 10497);
            const float zero[2] = {0, 0}, one[2] = {1, 1};
            setVec(kid(t, 0x077D), one, 2);
            setVec(kid(t, 0x077A), zero, 2);
            setVec(kid(t, 0x0772), zero, 2);
            setU32(path(t, {0x078B, 0x0004}), quint32(textureRef));
        }
    }
    return true;
}

// The Data of an imported geometry (AD§3.3): kind 1, UNIFY with one child per group.
std::optional<Element> importedData(Runtime &rt, const QString &name, const codec::ImportResult &r, const QList<int> &textureRefs = {})
{
    auto unify = treeContainer(rt, QStringLiteral("UNIFY"), r.unifyPosition, r.unifyScaling);
    if (!unify)
        return std::nullopt;
    Element children(0x07C5);
    for (qsizetype gi = 0; gi < r.groups.size(); ++gi) {
        const codec::ImportGroup &g = r.groups[gi];
        auto c = treeContainer(rt, g.name, g.position, g.scaling);
        if (!c || !fillLeaf(rt, *c, g, textureRefs.value(gi, -1)))
            return std::nullopt;
        Element entry(0x07C4);
        entry.appendChild(std::move(*c));
        entry.appendPayload(QByteArray(1, '\0'));
        children.appendChild(std::move(entry));
    }
    Element top(0x07C5);
    Element entry(0x07C4);
    entry.appendChild(std::move(*unify));
    entry.appendPayload(QByteArray(1, '\1'));
    top.appendChild(std::move(entry));
    top.appendChild(std::move(children));
    Element roots(0x07C3);
    roots.setPayload(QByteArray(1, '\1'));
    roots.appendChild(std::move(top));
    Element tree(0x07C0);
    Element tree2(0x07C0);
    tree2.appendChild(std::move(roots));
    tree.appendChild(std::move(tree2));

    Element g = geometryHeader(name, codec::GeomObject::KindImported);
    Element body(0x0500); // kind 1: an empty body (the store's imports)
    body.appendChild(trailerInto(Element(0x0001)));
    g.appendChild(std::move(body));
    g.appendChild(std::move(tree));
    g.appendChild(Element::leaf(0x1820, u32Bytes(0)));
    Element root(0);
    root.appendChild(trailerInto(std::move(g)));
    return root;
}

// The icon (AD§3.6): the model on black, flat material colours, seen from +x
// (screen right = −z, up = +y), fitted with a margin [I: the framing].
QImage geometryIcon(const codec::ImportResult &r, int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::black);
    struct Tri {
        QPolygonF poly;
        double depth;
        QColor color;
    };
    QList<Tri> tris;
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (const codec::ImportGroup &g : r.groups) {
        const codec::GeomMesh &m = g.base;
        auto world = [&](quint32 i) {
            std::array<double, 3> p;
            for (int k = 0; k < 3; ++k)
                p[size_t(k)] = (m.positions[3 * i + k] * g.scaling[size_t(k)] + g.position[size_t(k)]) * r.unifyScaling[size_t(k)]
                             + r.unifyPosition[size_t(k)];
            return p;
        };
        const QColor col = QColor::fromRgbF(std::clamp(g.material.diffuse[0], 0.0f, 1.0f), std::clamp(g.material.diffuse[1], 0.0f, 1.0f),
                                            std::clamp(g.material.diffuse[2], 0.0f, 1.0f));
        for (qsizetype t = 0; t + 2 < m.indices.size(); t += 3) {
            Tri tri;
            tri.depth = 0;
            tri.color = col;
            for (int k = 0; k < 3; ++k) {
                const auto p = world(m.indices[t + k]);
                tri.poly << QPointF(-p[2], -p[1]);
                tri.depth += p[0];
                minX = std::min(minX, -p[2]);
                maxX = std::max(maxX, -p[2]);
                minY = std::min(minY, -p[1]);
                maxY = std::max(maxY, -p[1]);
            }
            tris.append(tri);
        }
    }
    if (tris.isEmpty())
        return img;
    std::stable_sort(tris.begin(), tris.end(), [](const Tri &a, const Tri &b) { return a.depth < b.depth; });
    const double ew = std::max(maxX - minX, 1e-9), eh = std::max(maxY - minY, 1e-9);
    const double k = std::min(w * 0.9 / ew, h * 0.9 / eh);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(w / 2.0, h / 2.0);
    p.scale(k, k);
    p.translate(-(minX + maxX) / 2, -(minY + maxY) / 2);
    p.setPen(Qt::NoPen);
    for (const Tri &t : tris) {
        p.setBrush(t.color);
        p.drawPolygon(t.poly);
    }
    return img;
}

// The geometry asset item: the image template's unit layout (icons, Data,
// Dependencies, VERSION) without `Original` (the store's geometry blobs).
std::optional<codec::AssetItem> geometryItem(Runtime &rt, const QString &name, const codec::ImportResult &r, const QList<codec::AssetId> &groupImages = {})
{
    const codec::AssetItem &tpl = rt.templates().image();
    if (tpl.units.isEmpty())
        return std::nullopt;
    // The images of the groups (OBC extension): one link-list entry per image.
    QList<codec::AssetId> refs;
    QList<int> textureRefs;
    for (const codec::AssetId &id : groupImages) {
        if (id.isNull()) {
            textureRefs.append(-1);
            continue;
        }
        if (!refs.contains(id))
            refs.append(id);
        textureRefs.append(int(refs.indexOf(id)));
    }
    auto data = importedData(rt, name, r, textureRefs);
    if (!data)
        return std::nullopt;
    codec::AssetItem item = tpl;
    item.id = codec::AssetId();
    item.name = name.toUtf8();
    item.type = 50;
    item.references.clear();
    for (const codec::AssetId &id : std::as_const(refs))
        item.references.append({id, {}, 49});
    item.units.removeIf([](const codec::AssetUnit &u) { return u.name() == "Original"; });
    for (int i = 0; i < item.units.size(); ++i)
        item.units[i].index = quint16(i);
    item.setUnitStream("Data", codec::ElementStream::serialize(*data));
    if (codec::AssetUnit *u = item.unit("Data"))
        u->attributes = {QByteArrayLiteral("Data"), QByteArrayLiteral("-1")}; // [I] no parameter seen for geometry
    // L§ "Thumbnails": Icon = the IconLarge view letterboxed in 64×64.
    const QImage large = geometryIcon(r, 640, 360), small = thumbs::letterbox(large, 64, 64, qRgb(0, 0, 0));
    for (const char *unit : {"IconSmall", "Icon", "IconLarge"})
        if (codec::AssetUnit *u = item.unit(unit))
            item.setUnitStream(unit, iconStreamWith(u->decoded().raw, qstrcmp(unit, "IconLarge") == 0 ? large : small));
    return item;
}

QString poolPath(const QString &dest, const QString &name)
{
    return QStringLiteral("GEOM*") + (dest.mid(1).isEmpty() ? QString() : dest.mid(1) + u'/') + name;
}

} // namespace

// --- the geometry of an asset, by uuid (AD§3) ----------------------------------------

std::shared_ptr<const GeometryInfo> geometryInfo(Runtime &rt, const codec::AssetId &id)
{
    if (auto it = rt.geometryInfo.constFind(id); it != rt.geometryInfo.cend())
        return *it;
    const AssetEntry e = rt.assets.value(id);
    if (!e.item)
        return {};
    auto info = std::make_shared<GeometryInfo>();
    if (const codec::AssetUnit *u = e.item->unit("Data")) {
        codec::ParseResult pr = codec::ElementStream::parse(u->decoded().raw);
        if (const codec::Element *g = pr.ok ? pr.root.child(0x0581) : nullptr)
            if (auto o = codec::GeomObject::decode(g)) {
                info->kind = o->kind;
                info->plugin = o->kind == codec::GeomObject::KindPlugin;
                if (o->tree) {
                    info->tree = true;
                    const QList<codec::SceneContainer> list = codec::decodeContainerTree(const_cast<codec::Element *>(o->tree));
                    std::function<void(const QList<codec::SceneContainer> &, const QString &)> walk =
                        [&](const QList<codec::SceneContainer> &l, const QString &prefix) {
                            for (int i = 0; i < l.size(); ++i) {
                                const QString p = prefix.isEmpty() ? QString::number(i + 1) : prefix + u'/' + QString::number(i + 1);
                                info->rows.append({p, l[i].nameText(), !l[i].children.isEmpty()});
                                walk(l[i].children, p);
                            }
                        };
                    walk(list, {});
                }
            }
    }
    rt.geometryInfo.insert(id, info);
    return info;
}

// The asset a container's geometry references (AD§3.5), or a null id.
codec::AssetId geometryReference(Runtime &rt, const Container &k)
{
    Element *c = const_cast<Element *>(&k.get().el);
    Element *ref = path(c, {0x030D, 0x030F, 0x0004});
    const Scene *s = rt.scene(k.scene);
    if (!ref || !s)
        return {};
    const quint32 i = getU32(ref);
    return i < quint32(s->references.size()) ? s->references[int(i)] : codec::AssetId();
}

Reply Commands::assignGeometry(Handle kh, const codec::AssetId &id)
{
    Container *k = m_rt.container(kh);
    Scene *s = k ? m_rt.scene(k->scene) : nullptr;
    const AssetEntry e = m_rt.assets.value(id);
    if (!k || !s || !e.item || e.item->type != 50)
        return fail(QStringLiteral("could not load geometry"));
    // <030D <030F <0004 [i]>>> (S§8.1): the asset is referenced, not copied.
    Element holder(0x030D);
    Element ref(0x030F);
    ref.appendChild(Element::leaf(0x0004, u32Bytes(quint32(referenceIndex(*s, id)))));
    holder.appendChild(std::move(ref));
    Element *c = &k->mut().el;
    removeChildren(c, 0x030D);
    const int f = c->childIndex(0x030E);
    if (f >= 0 && f + 1 < int(c->children.size()))
        c->insertChild(c->partOfChild(f + 1), std::move(holder));
    else
        c->appendChild(std::move(holder));
    setU8(kid(c, 0x030E), 1);
    dropChannels(m_rt, *k, QStringLiteral("GEOM"));
    dropObject(m_rt, *k, QStringLiteral("GEOM_PLUGIN"));
    renewObject(m_rt, *k, QStringLiteral("GEOM"), Obj::Geometry);
    k->mut().referenceDeactivated = false;
    loadingInformation(id, "GEOM");
    m_rt.containerChanged(*k);
    m_rt.structureChanged(*s);
    // MS§7.2: a merged / imported asset gets a tree instance and a merged director of its
    // own in this container.
    const bool tree = instantiateGeometryReference(*k);
    command(QStringLiteral("GUI_REBUILD_CONTAINER ") + loc(kh));
    if (tree)
        command(QStringLiteral("GUI_REBUILD_CONTROL_OBJECT_LIST"));
    return ok();
}

// Reads of a referenced or embedded custom geometry (AD§3.5, MS§3.3, §7.2); nullopt: not one.
std::optional<Reply> Commands::customGeometry(Container &k, ParsedCommand &c, int first)
{
    const QString prop = c.steps.mid(first).join(u'*');
    const bool get = c.verb == QLatin1String("GET");
    Element *rd = const_cast<Element *>(&k.get().el);
    const codec::AssetId id = geometryReference(m_rt, k);
    const quint32 kind = model::geometryKind(rd);
    const bool embedded = !path(rd, {0x030D, 0x030F}) && (kind == 0 || kind == 1) && model::geometryObject(rd);
    if (id.isNull() && !embedded)
        return std::nullopt;
    const auto info = id.isNull() ? nullptr : geometryInfo(m_rt, id);
    const bool reference = !id.isNull();
    const bool deactivated = reference && k.get().referenceDeactivated; // MS§5
    // A merged geometry: its tree embedded (kind 0) or the kind 0 asset referenced.
    const bool mergedTree = embedded ? (kind == 0 && kid(model::geometryObject(rd), 0x07C0)) : (info && info->tree && info->kind == 0);
    // FX§4 [V]: the inline kind 0 mesh of an FBX-imported container (no tree) reads like a merged geometry.
    const bool inlineMesh = embedded && kind == 0 && !mergedTree && kid(model::geometryObject(rd), 0x0580) && k.scene && !m_rt.geometryOwner(k);
    if (prop == QLatin1String("TYPE") && get) {
        if (reference)
            return ok(QStringLiteral("REFERENCE"));
        if (mergedTree || inlineMesh)
            return ok(QStringLiteral("DEFAULT"));
    }
    if (prop == QLatin1String("OBJECT_TYPE") && get) {
        // MS§7.2: GEOMETRY for a merged geometry; GEOM_IMPORTED belongs to imported (kind 1)
        // assets and the inline meshes inside them (R2i-5).
        if (mergedTree || inlineMesh)
            return ok(QStringLiteral("GEOMETRY"));
        return ok(info && info->plugin ? QStringLiteral("GEOM_PLUGIN") : QStringLiteral("GEOM_IMPORTED"));
    }
    if (prop == QLatin1String("POOL_LOCATION_PATH") && get) {
        // `<active 0|1> <pool path>`; plain 0 for an embedded geometry (MS§5).
        if (reference)
            return ok((deactivated ? QStringLiteral("0 GEOM*") : QStringLiteral("1 GEOM*")) + m_rt.assets.value(id).path);
        if (mergedTree)
            return ok(QStringLiteral("0"));
    }
    if (prop == QLatin1String("UUID") && get) {
        if (reference && !deactivated)
            return ok(id.toEngineString(true));
        if (reference || mergedTree)
            return ok(fmt::nullUuid());
    }
    if (prop == QLatin1String("NAME") && get) {
        if (reference)
            return ok(m_rt.assets.value(id).name);
        if (mergedTree)
            return ok(loc(k.get().objects.value(QStringLiteral("GEOM")))); // the object id as text
    }
    if (prop == QLatin1String("ACTIVE") && get && (reference || mergedTree))
        return ok(getU8(kid(rd, 0x030E), 1) ? QStringLiteral("1") : QStringLiteral("0"));
    if (prop == QLatin1String("DETAIL") && get)
        return ok(QStringLiteral("AUTO"));
    if (prop == QLatin1String("TREE") && get) {
        // ` {1/g/1 <id> UNIFY 1} {1/g/1/1 <id> front} …` (AD§3.3, MS§3.3): the owner's
        // path, `g`, the inner path; the open flag on rows with children.
        const QString owner = m_rt.pathOf(k);
        QString out;
        if (!k.inner.isEmpty()) {
            // The tree's containers live in the model: their own handles.
            std::function<void(const QList<Container *> &, const QString &)> walk = [&](const QList<Container *> &l, const QString &prefix) {
                for (int i = 0; i < l.size(); ++i) {
                    const QString p = prefix.isEmpty() ? QString::number(i + 1) : prefix + u'/' + QString::number(i + 1);
                    out += QStringLiteral(" {%1/g/%2 %3 %4").arg(owner, p).arg(l[i]->handle).arg(getString(kid(&l[i]->get().el, 0x0317)));
                    if (!l[i]->children.isEmpty())
                        out += QStringLiteral(" 1");
                    out += u'}';
                    walk(l[i]->children, p);
                }
            };
            walk(k.inner, {});
            return ok(out);
        }
        QList<GeometryInfo::Row> rows;
        if (info)
            rows = info->rows;
        else if (embedded) {
            if (Element *tree = kid(model::geometryObject(rd), 0x07C0)) {
                const QList<codec::SceneContainer> list = codec::decodeContainerTree(tree);
                std::function<void(const QList<codec::SceneContainer> &, const QString &)> walk =
                    [&](const QList<codec::SceneContainer> &l, const QString &prefix) {
                        for (int i = 0; i < l.size(); ++i) {
                            const QString p = prefix.isEmpty() ? QString::number(i + 1) : prefix + u'/' + QString::number(i + 1);
                            rows.append({p, l[i].nameText(), !l[i].children.isEmpty()});
                            walk(l[i].children, p);
                        }
                    };
                walk(list, {});
            }
        }
        for (const GeometryInfo::Row &r : rows) {
            const QString key = QString::number(k.handle) + u'/' + r.path;
            Handle h = m_rt.geometryTreeHandles.value(key);
            if (!h) {
                h = m_rt.allocate(Obj::None, k.scene, k.handle, QStringLiteral("GEOM_TREE"));
                m_rt.geometryTreeHandles.insert(key, h);
            }
            out += QStringLiteral(" {%1/g/%2 %3 %4").arg(owner, r.path).arg(h).arg(r.name);
            if (r.children)
                out += QStringLiteral(" 1");
            out += u'}';
        }
        return ok(out);
    }
    return std::nullopt;
}

// GEOM IMPORT "<dest folder>" <name> "<file>" (M6 §6.2; AD§3.3, §3.4).
Reply Commands::geometryImport(ParsedCommand &c, const QString &file, bool obcTextures)
{
    AssetStore *store = m_in.assetStore();
    if (c.args.size() < 3)
        return fail(why::arguments());
    if (!store || !store->isOnline())
        return fail(QStringLiteral("not logged in to the asset server"));
    QString dest = fmt::engineString(c.args.value(0));
    if (!dest.startsWith(u'/'))
        dest.prepend(u'/');
    while (dest.size() > 1 && dest.endsWith(u'/'))
        dest.chop(1);
    const QString name = fmt::engineString(c.args.value(1));
    if (name.isEmpty() || name.contains(u' ') || name.contains(u'/'))
        return fail(why::invalidParameter());
    if (QFileInfo(file).suffix().compare(QLatin1String("obj"), Qt::CaseInsensitive) != 0)
        return fail(QStringLiteral("import of %1 files is not available in OBC native backend (OBJ only)").arg(QFileInfo(file).suffix()));
    broadcast(QStringLiteral("MESSAGE Loading Geometry File"));
    QString err;
    const auto result = codec::importObj(file, &err);
    broadcast(QStringLiteral("MESSAGE Calculating normals "));
    broadcast(QStringLiteral("MESSAGE_END "));
    if (!result)
        return fail(QStringLiteral("could not import %1: %2").arg(file, err));
    if (obcTextures) {
        // OBC extension: the map_Kd images go next to the geometry (named by the file's base name,
        // an image of that name is replaced), then the geometry with them as leaf textures. A
        // missing or unreadable file is skipped silently.
        struct Work {
            QStringList files;               // distinct image files
            QList<codec::AssetItem> items;   // aligned
            QList<codec::AssetId> ids;       // aligned
            QList<int> groupFile;            // per group: index into files, or −1
            int next = 0;
            std::function<void()> step;
        };
        auto w = std::make_shared<Work>();
        const QDir base = QFileInfo(file).absoluteDir();
        for (const codec::ImportGroup &g : result->groups) {
            int index = -1;
            if (!g.material.diffuseMap.isEmpty()) {
                QString p = g.material.diffuseMap;
                p.replace(u'\\', u'/');
                const QString abs = QFileInfo(p).isAbsolute() ? p : base.filePath(p);
                if (QFileInfo(abs).isFile()) {
                    index = int(w->files.indexOf(abs));
                    if (index < 0) {
                        QImageReader reader(abs);
                        reader.setAutoTransform(true);
                        const QImage image = reader.read();
                        QString imageName = QFileInfo(abs).completeBaseName();
                        imageName.replace(u'.', u'_');
                        auto imageItem = image.isNull() ? std::nullopt : importImageItem(m_rt, image.convertToFormat(QImage::Format_RGB888), imageName);
                        if (imageItem) {
                            w->files.append(abs);
                            w->items.append(*imageItem);
                            w->ids.append(codec::AssetId());
                            index = int(w->files.size()) - 1;
                        }
                    }
                }
            }
            w->groupFile.append(index);
        }
        Interpreter *in = &m_in;
        ClientContext *client = &m_client;
        const codec::ImportResult res = *result;
        const QString reply = poolPath(dest, name);
        return later([=](std::function<void(Reply)> done) {
            auto finish = [=] {
                Commands cmd(*in, *client);
                QList<codec::AssetId> groupImages;
                for (int gf : std::as_const(w->groupFile))
                    groupImages.append(gf >= 0 ? w->ids.value(gf) : codec::AssetId());
                auto item = geometryItem(cmd.rt(), name, res, groupImages);
                if (!item)
                    return done(fail(why::internal()));
                const codec::AssetItem it = *item;
                store->findFile(dest + u'/' + name, 50, [=](std::optional<codec::AssetId> existing) {
                    if (existing)
                        return store->overwrite(*existing, it, [=](const QString &e) { done(e.isEmpty() ? ok(reply) : fail(e)); });
                    store->create(dest, name, it, {}, [=](codec::AssetId, QString e) { done(e.isEmpty() ? ok(reply) : fail(e)); });
                });
            };
            w->step = [=] {
                if (w->next >= w->items.size()) {
                    const auto go = finish;
                    const auto keep = w;
                    keep->step = nullptr;
                    return go();
                }
                const int i = w->next++;
                const QString imageName = QString::fromUtf8(w->items[i].name);
                store->findFile(dest + u'/' + imageName, 49, [=](std::optional<codec::AssetId> existing) {
                    auto stored = [=](const codec::AssetId &id, const QString &e) {
                        if (e.isEmpty()) {
                            w->ids[i] = id;
                            codec::AssetItem cached = w->items[i];
                            cached.id = id;
                            cached.path = (dest + u'/' + imageName).mid(1);
                            cacheItem(in->runtime(), cached);
                        }
                        w->step();
                    };
                    if (existing)
                        return store->overwrite(*existing, w->items[i], [=](const QString &e) { stored(*existing, e); });
                    store->create(dest, imageName, w->items[i], {}, [=](codec::AssetId id, QString e) { stored(id, e); });
                });
            };
            store->ensureFolder(dest, [=](const QString &e) {
                if (!e.isEmpty())
                    return done(fail(e));
                w->step();
            });
        });
    }
    auto item = geometryItem(m_rt, name, *result);
    if (!item)
        return fail(why::internal());
    const QString reply = poolPath(dest, name);
    const codec::AssetItem it = *item;
    return later([store, dest, name, it, reply](std::function<void(Reply)> done) {
        store->findFile(dest + u'/' + name, 50, [store, dest, name, it, reply, done](std::optional<codec::AssetId> existing) {
            if (existing) {
                // The original replaces silently (M6 §6.4).
                store->overwrite(*existing, it, [reply, done](const QString &e) { done(e.isEmpty() ? ok(reply) : fail(e)); });
                return;
            }
            store->create(dest, name, it, {}, [reply, done](codec::AssetId, QString e) { done(e.isEmpty() ? ok(reply) : fail(e)); });
        });
    });
}

} // namespace obc::native
