// A renderer-side copy of one native scene: the decoded document, its
// assets and the plugin host (render::LiveScene), built once from a
// SceneSource and then updated from ViewDeltas (NF§2.3). The render thread
// draws from one; the interpreter thread keeps another for the derived reads
// that need generated geometry and world matrices (NR§3.4: BOUNDING_BOX,
// INFO_STATE, STATISTICS, picking, UNPROJECT, DROP; NF§2.4).
#pragma once

#include "ViewFeed.h"

#include "render/Geometry.h"
#include "render/LiveScene.h"
#include "render/RenderMath.h"

#include <QHash>

#include <memory>
#include <optional>

namespace obc::codec {
class SceneDocument;
struct SceneContainer;
} // namespace obc::codec

namespace obc::render {
class AssetLibrary;
class LiveScene;
class LiveNode;
struct CameraParams;
} // namespace obc::render

namespace obc::native {

class SceneMirror
{
public:
    // `seed`: a library whose decoded images are reused (a rebuild of a shown
    // scene: no image is decoded or uploaded again).
    explicit SceneMirror(std::shared_ptr<const SceneSource> source, const render::AssetLibrary *seed = nullptr);
    ~SceneMirror();
    SceneMirror(const SceneMirror &) = delete;
    SceneMirror &operator=(const SceneMirror &) = delete;

    bool isValid() const { return m_doc != nullptr; }
    QString error() const { return m_error; }
    const SceneSource &source() const { return *m_source; }

    // Deltas (ViewDelta kinds Container, Camera, Light, Globals).
    void apply(const ViewDelta &delta);
    void applyContainer(qint64 handle, const codec::Element &element);
    void applyValues(const QList<ContainerValues> &values);
    void applyParams(const QList<ParamValue> &params);
    void applyCamera(int index, const codec::Element &element);
    void applyLight(int index, const codec::Element &element);
    // `globals`: 06B0, or a 0690 wrapper of document children (globalsElement()).
    void applyGlobals(const codec::Element &globals);
    // Around many deltas in one frame (render::LiveScene::beginRefresh).
    void beginDeltas();
    void endDeltas();
    // More images / geometry became available (a load completed).
    void addAssets(const QList<codec::AssetItem> &items);
    // The scene's link list 2 and resolved items grew (an image assigned
    // after the build): the new references and items are added in place, no
    // rebuild; the containers that use them come as container deltas.
    void syncReferences(const QList<codec::AssetId> &references, const QList<codec::AssetItem> &assets);
    // The hub images the scene's Image channels show (image-channels.md IC§4.2): read by the
    // next evaluation.
    void setChannelImages(const QHash<int, codec::AssetId> &images);

    codec::SceneDocument &document() const { return *m_doc; }
    // The scene's V4 settings (SceneSource::v4Settings, then Globals deltas),
    // for render::EvalOptions::v4.
    const render::V4Settings &v4Settings() const { return m_v4; }
    render::AssetLibrary &assets() const { return *m_assets; }
    // The plugin host, built lazily (after a load and new assets); container
    // deltas update it in place, camera / light / globals deltas do not touch it.
    render::LiveScene &live();
    // Where the plugin host's posted commands go (render::LiveScene::setCommandSink), kept across rebuilds.
    void setCommandSink(std::function<bool(const QString &)> sink);
    // The interpreter's services for the plugin host (render::LiveScene::setInterpreterLink), kept across rebuilds.
    void setInterpreterLink(render::LiveScene::InterpreterLink link);
    bool hasLive() const { return m_live && !m_liveDirty; }
    // The engine's DataPool field table (PC4C§10) and this scene's group in it (its handle), kept
    // across rebuilds; unset: the plugin host keeps a private table (a draw-only mirror).
    void setDataTable(std::shared_ptr<render::DataFieldTable> table, quint64 group);

    // Lookups (handle ↔ node).
    render::LiveNode *node(qint64 handle);
    qint64 handleOf(const render::LiveNode *node) const;
    codec::SceneContainer *container(qint64 handle) const;

    // Derived values (NR§3.4).
    render::Mat4d worldMatrix(qint64 handle);
    render::Mat4d localMatrix(qint64 handle);
    // The container's geometry plus its active children, in its own space
    // (the PL§3.3 box); invalid when empty.
    render::BoundingBox subtreeBox(qint64 handle);
    // The box of VO§2.2.1 (BOUNDING_BOX GET, the script members): classic texts without a font left out.
    render::BoundingBox measuredBox(qint64 handle);
    // Containers, vertices and primitives of the subtree (STATISTICS / INFO_STATE).
    struct Stats {
        int containers = 0, vertices = 0, primitives = 0;
    };
    Stats stats(qint64 handle);
    // The scene camera (1-based index) as the view uses it.
    std::optional<render::CameraParams> camera(int index);

private:
    void rebuildLive();
    void indexContainers();

    std::shared_ptr<const SceneSource> m_source;
    std::unique_ptr<codec::SceneDocument> m_doc;
    std::unique_ptr<render::AssetLibrary> m_assets;
    std::unique_ptr<render::LiveScene> m_live;
    std::function<bool(const QString &)> m_commandSink;
    render::LiveScene::InterpreterLink m_link;
    std::shared_ptr<render::DataFieldTable> m_dataTable;
    quint64 m_dataGroup = 0;
    bool m_liveDirty = true;
    render::LiveScene *m_batchLive = nullptr; // the host a beginDeltas() opened a batch on
    QHash<qint64, codec::SceneContainer *> m_containers; // handle → decoded container
    QHash<const codec::SceneContainer *, qint64> m_handles;
    QHash<const codec::SceneContainer *, render::LiveNode *> m_nodes; // of m_live
    QList<SceneSource::FrozenFunction> m_frozen; // the source's and those switched off since
    qsizetype m_syncedAssets = 0; // items of the scene's asset list added so far
    render::V4Settings m_v4;
    QString m_error;
};

// The globals a Globals delta carries: 06B0 and the scene's image zones in a 0690 wrapper.
codec::Element globalsElement(const codec::Element *doc0690);

} // namespace obc::native
