#include "SceneMirror.h"

#include "Elements.h"


#include "codec/SceneData.h"
#include "render/AssetLibrary.h"
#include "render/Camera.h"
#include "render/LiveScene.h"

namespace obc::native {

using codec::Element;
using codec::SceneContainer;

namespace {

void collect(QList<SceneContainer> &list, QList<SceneContainer *> &out)
{
    for (SceneContainer &c : list) {
        out.append(&c);
        collect(c.children, out);
    }
}

} // namespace

SceneMirror::SceneMirror(std::shared_ptr<const SceneSource> source, const render::AssetLibrary *seed)
    : m_source(std::move(source))
    , m_assets(seed ? std::make_unique<render::AssetLibrary>(*seed) : std::make_unique<render::AssetLibrary>())
{
    if (m_source)
        m_v4 = m_source->v4Settings;
    const std::shared_ptr<const codec::Element> root = m_source ? m_source->rootElement() : nullptr;
    if (!root) {
        m_error = QStringLiteral("no scene source");
        return;
    }
    for (const codec::AssetItem &it : m_source->assets)
        m_assets->addItem(it);
    m_syncedAssets = m_source->assets.size();
    auto doc = codec::SceneDocument::fromRoot(*root, m_source->references, &m_error);
    if (!doc)
        return;
    m_doc = std::make_unique<codec::SceneDocument>(std::move(*doc));
    m_doc->channelImages = m_source->channelImages;
    m_doc->vizVersion = m_source->vizVersion;
    m_frozen = m_source->frozen;
    indexContainers();
}

SceneMirror::~SceneMirror() = default;

void SceneMirror::indexContainers()
{
    m_containers.clear();
    m_handles.clear();
    QList<SceneContainer *> all;
    collect(m_doc->containers, all);
    const QList<qint64> &handles = m_source->containerHandles;
    for (qsizetype i = 0; i < all.size() && i < handles.size(); ++i) {
        m_containers.insert(handles[i], all[i]);
        m_handles.insert(all[i], handles[i]);
    }
}

void SceneMirror::apply(const ViewDelta &d)
{
    if (m_doc && d.kind == ViewDelta::Values) {
        applyValues(d.values);
        applyParams(d.params);
        return;
    }
    if (!m_doc || !d.element)
        return;
    switch (d.kind) {
    case ViewDelta::Container:
        syncReferences(d.references, d.assets);
        applyContainer(d.container, *d.element);
        break;
    case ViewDelta::Camera:
        applyCamera(d.index, *d.element);
        break;
    case ViewDelta::Light:
        applyLight(d.index, *d.element);
        break;
    case ViewDelta::Globals:
        syncReferences(d.references, d.assets); // an image zone's new image (GMA§2.6)
        setChannelImages(d.channelImages);      // an Image channel's new image (IC§4.2)
        applyGlobals(*d.element);
        if (d.v4)
            m_v4 = *d.v4;
        break;
    default:
        break;
    }
}

void SceneMirror::applyContainer(qint64 handle, const Element &element)
{
    SceneContainer *c = m_containers.value(handle);
    if (!c || !c->el)
        return;
    QList<SceneSource::FrozenFunction> on; // the plugins that were on, for m_frozen
    for (const codec::ScenePlugin &p : std::as_const(c->functions))
        if (p.el && !(p.active.present() && p.active.value == 0))
            on.append({handle, codec::fieldText(p.name), std::make_shared<const Element>(*p.el)});
    *c->el = element;
    codec::SceneDocument::redecodeContainer(*c); // in place: the node keeps pointing at it
    for (const codec::ScenePlugin &p : std::as_const(c->functions)) {
        if (!p.active.present() || p.active.value != 0)
            continue;
        const QString name = codec::fieldText(p.name);
        for (const SceneSource::FrozenFunction &f : std::as_const(on))
            if (f.name == name) {
                m_frozen.removeIf([&](const SceneSource::FrozenFunction &x) { return x.container == handle && x.name == name; });
                m_frozen.append(f);
            }
    }
    // Incremental (NF§2.3): only this node of the plugin host is re-read.
    if (m_live && !m_liveDirty)
        if (render::LiveNode *n = m_nodes.value(c))
            m_live->refresh(*n);
}

void SceneMirror::applyValues(const QList<ContainerValues> &values)
{
    // Only the decoded values and the live nodes: no re-decode, no plugin refresh.
    for (const ContainerValues &v : values) {
        SceneContainer *c = m_containers.value(v.container);
        if (!c)
            continue;
        c->setPosition(v.position);
        c->setRotation(v.rotation);
        c->setScaling(v.scaling);
        c->transform.center.value = v.center;
        if (c->transformCopy)
            c->transformCopy->center.value = v.center;
        if (c->alpha && v.alpha >= 0)
            c->alpha->value.value = v.alpha;
        if (m_live && !m_liveDirty)
            if (render::LiveNode *n = m_nodes.value(c))
                m_live->refreshValues(*n);
    }
}

void SceneMirror::applyParams(const QList<ParamValue> &params)
{
    for (const ParamValue &v : params) {
        SceneContainer *c = m_containers.value(v.container);
        codec::ScenePluginParam *p = c && c->geometry && c->geometry->plugin ? c->geometry->plugin->param(v.name) : nullptr;
        if (!p)
            continue;
        p->value = v.payload;
        if (p->valueEl)
            p->valueEl->setPayload(v.payload);
        if (m_live && !m_liveDirty)
            if (render::LiveNode *n = m_nodes.value(c)) {
                const QString t = p->typeName();
                const double x = t == QLatin1String("float") ? double(p->toFloat()) : t == QLatin1String("bool") ? double(p->toBool()) : double(p->toInt());
                m_live->setGeometryParam(*n, v.name, x);
            }
    }
}

void SceneMirror::applyCamera(int index, const Element &element)
{
    if (index < 0 || index >= m_doc->cameras.size() || !m_doc->cameras[index].el)
        return;
    *m_doc->cameras[index].el = element;
    codec::SceneDocument::redecodeCamera(m_doc->cameras[index]);
}

void SceneMirror::applyLight(int index, const Element &element)
{
    if (index < 0 || index >= m_doc->lights.size() || !m_doc->lights[index].el)
        return;
    *m_doc->lights[index].el = element;
    codec::SceneDocument::redecodeLight(m_doc->lights[index]);
}

void SceneMirror::applyGlobals(const Element &globals)
{
    Element *doc = m_doc->document();
    if (!doc)
        return;
    if (globals.id == 0x0690) {
        // The globals with the document-level children they carry (globalsElement()).
        for (const Element &c : globals.children) {
            if (c.id == 0x0007) {
                // An entry of the document's key table (the environment image, S§13.5).
                const QByteArray key = c.payload();
                for (Element &d : doc->children)
                    if (d.id == 0x0007 && d.payload() == key)
                        d = c;
            } else if (Element *d = doc->child(c.id)) {
                *d = c;
            }
        }
    } else if (Element *g = doc->child(0x06B0)) {
        *g = globals;
    } else {
        return;
    }
    m_doc->redecodeGlobals();
}

codec::Element globalsElement(const codec::Element *doc)
{
    // 06B0, the image zones 0697 / 069A / 6606 / 06FE (GMA§2.6) and the environment image entry,
    // in a 0690 wrapper.
    Element out(0x0690);
    if (!doc)
        return out;
    for (quint16 id : {quint16(0x06B0), quint16(0x0697), quint16(0x069A), quint16(0x6606), quint16(0x06FE)})
        if (const Element *e = doc->child(id))
            out.appendChild(*e);
    // The environment image slot (document key 0x0C, S§13.5).
    if (const Element *e = el::tableEntry(const_cast<Element *>(doc), 0x0C))
        out.appendChild(*e);
    return out;
}

void SceneMirror::beginDeltas()
{
    if (m_live && !m_liveDirty && !m_batchLive) {
        m_batchLive = m_live.get();
        m_batchLive->beginRefresh();
    }
}

void SceneMirror::endDeltas()
{
    // The batch is closed on the host it was opened on (a rebuilt host has none).
    if (m_batchLive && m_batchLive == m_live.get())
        m_batchLive->endRefresh();
    m_batchLive = nullptr;
}

void SceneMirror::addAssets(const QList<codec::AssetItem> &items)
{
    for (const codec::AssetItem &it : items)
        m_assets->addItem(it);
    m_liveDirty = true;
}

void SceneMirror::syncReferences(const QList<codec::AssetId> &references, const QList<codec::AssetItem> &assets)
{
    // Both lists only grow while a scene is shown (Commands::referenceIndex).
    if (!m_doc)
        return;
    for (qsizetype i = m_doc->references.size(); i < references.size(); ++i)
        m_doc->references.append(references[i]);
    for (; m_syncedAssets < assets.size(); ++m_syncedAssets)
        m_assets->addItem(assets[m_syncedAssets]);
}

void SceneMirror::setChannelImages(const QHash<int, codec::AssetId> &images)
{
    if (m_doc)
        m_doc->channelImages = images;
}

void SceneMirror::rebuildLive()
{
    render::LiveOptions o;
    o.dataTable = m_dataTable;
    o.dataGroup = m_dataGroup;
    m_live.reset();
    m_live = std::make_unique<render::LiveScene>(*m_doc, m_assets.get(), o);
    if (m_commandSink)
        m_live->setCommandSink(m_commandSink);
    m_live->setInterpreterLink(m_link);
    m_live->setTrackResults(bool(m_link.handle)); // the interpreter's mirror: functionResults()
    m_liveDirty = false;
    m_nodes.clear();
    for (render::LiveNode *n : m_live->nodes())
        m_nodes.insert(n->source, n);
    for (const SceneSource::FrozenFunction &f : std::as_const(m_frozen)) {
        SceneContainer *c = m_containers.value(f.container);
        render::LiveNode *n = c ? m_nodes.value(c) : nullptr;
        if (!n)
            continue;
        Element el = *f.plugin;
        m_live->restoreFrozen(*n, codec::decodePluginElement(&el));
    }
}

void SceneMirror::setCommandSink(std::function<bool(const QString &)> sink)
{
    m_commandSink = std::move(sink);
    if (m_live)
        m_live->setCommandSink(m_commandSink);
}

void SceneMirror::setDataTable(std::shared_ptr<render::DataFieldTable> table, quint64 group)
{
    m_dataTable = std::move(table);
    m_dataGroup = group;
}

void SceneMirror::setInterpreterLink(render::LiveScene::InterpreterLink link)
{
    m_link = std::move(link);
    if (m_live) {
        m_live->setInterpreterLink(m_link);
        m_live->setTrackResults(bool(m_link.handle));
    }
}

render::LiveScene &SceneMirror::live()
{
    if (m_liveDirty || !m_live)
        rebuildLive();
    return *m_live;
}

render::LiveNode *SceneMirror::node(qint64 handle)
{
    const SceneContainer *c = m_containers.value(handle);
    if (!c)
        return nullptr;
    live();
    return m_nodes.value(c);
}

qint64 SceneMirror::handleOf(const render::LiveNode *n) const
{
    return n ? m_handles.value(n->source, 0) : 0;
}

SceneContainer *SceneMirror::container(qint64 handle) const
{
    return m_containers.value(handle);
}

render::Mat4d SceneMirror::localMatrix(qint64 handle)
{
    render::LiveNode *n = node(handle);
    return n ? n->localMatrix() : render::Mat4d::identity();
}

render::Mat4d SceneMirror::worldMatrix(qint64 handle)
{
    render::LiveNode *n = node(handle);
    render::Mat4d m = render::Mat4d::identity();
    QList<render::LiveNode *> chain;
    for (; n; n = n->parent)
        chain.prepend(n);
    for (render::LiveNode *k : chain)
        m = m * k->localMatrix();
    return m;
}

// A particle geometry's box is its current set (PRT§11.2 [V]: the Legacy BOUNDING_BOX changes every
// field): the mirror's particle classes run the fields since the last read first (on the wall clock, at
// most 4 per read; nothing when the scene has none).
render::BoundingBox SceneMirror::subtreeBox(qint64 handle)
{
    render::LiveNode *n = node(handle);
    if (n)
        live().tickParticles();
    return n ? live().box(*n) : render::BoundingBox{};
}

render::BoundingBox SceneMirror::measuredBox(qint64 handle)
{
    render::LiveNode *n = node(handle);
    if (n)
        live().tickParticles();
    return n ? live().measuredBox(*n) : render::BoundingBox{};
}

SceneMirror::Stats SceneMirror::stats(qint64 handle)
{
    Stats s;
    render::LiveNode *root = node(handle);
    if (!root)
        return s;
    std::function<void(render::LiveNode *)> walk = [&](render::LiveNode *n) {
        ++s.containers;
        // A merged / imported geometry counts its own tree (AD§3.2: OBJ cube 4 = container + UNIFY + 2).
        for (render::LiveNode *k : n->assetChildren)
            walk(k);
        if (!n->assetChildren.isEmpty()) {
            for (render::LiveNode *k : n->children)
                walk(k);
            return;
        }
        if (n->geometry.source == render::LiveGeometry::ClassicText) {
            // Texture text counts its quads, a drop shadow its own glyphs (TE§2.2, §3.2).
            int vertices = 0, primitives = 0;
            live().textStatistics(*n, &vertices, &primitives);
            s.vertices += vertices;
            s.primitives += primitives;
        } else if (auto mesh = live().geometryMesh(*n)) {
            s.vertices += mesh->vertexCount();
            s.primitives += mesh->primitiveCount();
        }
        for (render::LiveNode *k : n->children)
            walk(k);
    };
    walk(root);
    return s;
}

std::optional<render::CameraParams> SceneMirror::camera(int index)
{
    if (index < 1 || index > m_doc->cameras.size())
        return std::nullopt;
    return render::CameraParams::fromScene(m_doc->cameras[index - 1], m_doc->globals);
}

} // namespace obc::native
