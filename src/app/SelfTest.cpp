#include "SelfTest.h"

#include "PropSelfTest.h"

#include "EngineController.h"
#include "gh/AssetServerClient.h"
#include "gh/GhRecords.h"
#include "platform/EngineHost.h"

#include <QLoggingCategory>
#include <QTimer>

namespace obc {

Q_LOGGING_CATEGORY(lcSelfTest, "obc.selftest")

TreeSelfTest::TreeSelfTest(EngineController *engine, gh::AssetServerClient *gh, EngineHost *host, QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_gh(gh)
    , m_host(host)
{
}

void TreeSelfTest::check(bool ok, const QString &what)
{
    ++m_checks;
    qInfo().noquote() << "selftest:" << (ok ? "OK  " : "FAIL") << what;
    if (!ok)
        m_failures << what;
}

void TreeSelfTest::waitIdle(Next next, int extraMs)
{
    SceneSession *s = m_engine->session();
    if (s->busy() || m_engine->link()->pendingCount() > 0) {
        QTimer::singleShot(50, this, [this, next, extraMs] { waitIdle(next, extraMs); });
        return;
    }
    // Let debounced notifications (UNDO_REDO UPDATE …) settle too.
    QTimer::singleShot(extraMs, this, [this, next] {
        SceneSession *s2 = m_engine->session();
        if (s2->busy() || m_engine->link()->pendingCount() > 0) {
            waitIdle(next, 150);
            return;
        }
        next();
    });
}

int TreeSelfTest::newHandle(const QList<int> &before) const
{
    for (int h : m_engine->sceneTree()->handlesInOrder())
        if (!before.contains(h))
            return h;
    return 0;
}

int TreeSelfTest::findByName(const QString &name) const
{
    for (const SceneTreeRow &r : m_engine->sceneTree()->rows())
        if (r.name == name)
            return r.handle;
    return 0;
}

namespace {
bool hasKind(const SceneTreeRow *r, TreeItem::Kind k, const QString &name = {})
{
    if (!r)
        return false;
    for (const TreeItem &i : r->items)
        if (i.kind == k && (name.isEmpty() || i.name == name))
            return true;
    return false;
}
} // namespace

void TreeSelfTest::run(const QString &imagePath, int holdMs, std::function<void(bool, const QString &)> done)
{
    m_done = std::move(done);
    SceneSession *s = m_engine->session();
    SceneTreeModel *m = m_engine->sceneTree();
    CommandBackend *link = m_engine->link();

    m_steps = {
        {QStringLiteral("environment"),
         [this, s, link](Next next) {
             qInfo().noquote() << "selftest: scene" << m_engine->sceneHandle() << m_engine->sceneName() << "pipeline"
                               << m_engine->renderEngine() << "editor" << m_engine->editorLocation() << "backend"
                               << m_engine->backend()->displayName() << m_engine->backend()->viewDescription();
             check(!m_engine->sceneHandle().isEmpty(), QStringLiteral("a scene is open"));
             check(!m_engine->sceneIsShared(), QStringLiteral("the scene is ours (not shared) – safe to edit"));
             if (m_host)
                 check(m_host->viewMapState() == 2,
                       QStringLiteral("embedded view window is viewable (map state %1, remaps %2)")
                           .arg(m_host->viewMapState())
                           .arg(m_host->remapCount()));
             // EDITED_OBJECTS answers with the camera's object handle ({#8924}),
             // not "#S*CAMERA<n>": accept a camera by its OBJECT_TYPE (M4-I1).
             checkEditedObjectsIsCamera(m_engine, this, [this, next](bool ok, const QString &detail) {
                 qInfo().noquote() << "selftest: EDITED_OBJECTS after load:" << detail;
                 check(ok, QStringLiteral("scene editor looks through the current camera (EDITED_OBJECTS = camera)"));
                 next();
             });
             Q_UNUSED(s);
             Q_UNUSED(link);
         }},
        {QStringLiteral("baseline"),
         [this, s, m](Next next) {
             s->clearSelection();
             s->refresh();
             waitIdle([this, m, next] {
                 m_baseline = m->containerCount();
                 qInfo().noquote() << "selftest: baseline containers:" << m_baseline;
                 check(m_baseline >= 0, QStringLiteral("tree read"));
                 next();
             });
         }},
        {QStringLiteral("create at top"),
         [this, s, m](Next next) {
             m_before = m->handlesInOrder();
             s->createAboveSelection();
             waitIdle([this, m, next] {
                 m_a = newHandle(m_before);
                 const SceneTreeRow *r = m->row(m_a);
                 check(r && r->name == QLatin1String("group") && r->path == QList<int>{1},
                       QStringLiteral("toolbar create: new root container 'group' at 1"));
                 next();
             });
         }},
        {QStringLiteral("rename"),
         [this, s, m](Next next) {
             s->rename({m_a}, QStringLiteral("obc A"));
             waitIdle([this, m, next] {
                 const SceneTreeRow *r = m->row(m_a);
                 check(r && r->name == QLatin1String("obc_A"), QStringLiteral("rename 'obc A' -> engine stores 'obc_A'"));
                 next();
             });
         }},
        {QStringLiteral("create subcontainer"),
         [this, s, m](Next next) {
             m_before = m->handlesInOrder();
             s->createContainer(TreePos::Right, m_a);
             waitIdle([this, s, m, next] {
                 m_child = newHandle(m_before);
                 check(m_child && m->parentHandle(m_child) == m_a, QStringLiteral("Create Subcontainer: first child of obc_A"));
                 s->rename({m_child}, QString::fromUtf8("obc_child_\xc3\xa9"));
                 waitIdle([this, m, next] {
                     const SceneTreeRow *r = m->row(m_child);
                     check(r && r->name == QString::fromUtf8("obc_child_\xc3\xa9"), QStringLiteral("UTF-8 name round trip"));
                     next();
                 });
             });
         }},
        {QStringLiteral("create at end"),
         [this, s, m](Next next) {
             m_before = m->handlesInOrder();
             s->createAtEnd();
             waitIdle([this, s, m, next] {
                 m_b = newHandle(m_before);
                 check(m_b && m->lastRootHandle() == m_b, QStringLiteral("dragged new container to empty space: last root"));
                 s->rename({m_b}, QStringLiteral("obc_B"));
                 waitIdle(next);
             });
         }},
        {QStringLiteral("move / reparent"),
         [this, s, m](Next next) {
             s->moveContainers({m_child}, m_b, TreePos::Right);
             waitIdle([this, s, m, next] {
                 check(m->parentHandle(m_child) == m_b, QStringLiteral("move obc_child into obc_B (RIGHT)"));
                 s->moveContainers({m_b}, m_a, TreePos::Top);
                 waitIdle([this, m, next] {
                     const QList<int> roots = m->rootHandles();
                     check(roots.indexOf(m_b) >= 0 && roots.indexOf(m_b) + 1 == roots.indexOf(m_a),
                           QStringLiteral("move obc_B before obc_A (TOP)"));
                     next();
                 });
             });
         }},
        {QStringLiteral("plugins"),
         [this, s, m](Next next) {
             s->addProperty({m_a}, PropertySource::fromId(QStringLiteral("BUILT_IN*GEOM*Cube")));
             s->addProperty({m_b}, PropertySource::fromId(QStringLiteral("ALPHA")));
             s->addProperty({m_a}, PropertySource::fromId(QStringLiteral("BUILT_IN*FUNCTION*BoundingBox")));
             if (m_engine->renderEngine() != QLatin1String("V3"))
                 s->addProperty({m_a}, PropertySource::fromId(QStringLiteral("MATERIAL_DEFINITION*RenderSystemMaterialPBR")));
             waitIdle([this, m, next] {
                 check(hasKind(m->row(m_a), TreeItem::Kind::Geometry), QStringLiteral("Cube geometry on obc_A"));
                 check(hasKind(m->row(m_b), TreeItem::Kind::BuiltIn, QStringLiteral("ALPHA")), QStringLiteral("Alpha on obc_B"));
                 check(hasKind(m->row(m_a), TreeItem::Kind::Function, QStringLiteral("BoundingBox")),
                       QStringLiteral("BoundingBox function on obc_A"));
                 if (m_engine->renderEngine() != QLatin1String("V3"))
                     check(hasKind(m->row(m_a), TreeItem::Kind::MaterialDefinition), QStringLiteral("PBR material on obc_A"));
                 next();
             });
         }},
        {QStringLiteral("property icon copy / trash"),
         [this, s, m](Next next) {
             const SceneTreeRow *a = m->row(m_a);
             TreeItem geom;
             for (const TreeItem &i : a ? a->items : QList<TreeItem>{})
                 if (i.kind == TreeItem::Kind::Geometry)
                     geom = i;
             s->copyProperty(m_a, geom, m_child);
             waitIdle([this, s, m, next] {
                 check(hasKind(m->row(m_child), TreeItem::Kind::Geometry), QStringLiteral("geometry icon dragged onto obc_child"));
                 const SceneTreeRow *c = m->row(m_child);
                 TreeItem g;
                 for (const TreeItem &i : c ? c->items : QList<TreeItem>{})
                     if (i.kind == TreeItem::Kind::Geometry)
                         g = i;
                 s->deleteProperty(m_child, g);
                 waitIdle([this, m, next] {
                     check(!hasKind(m->row(m_child), TreeItem::Kind::Geometry), QStringLiteral("geometry icon dragged to the trash"));
                     next();
                 });
             });
         }},
        {QStringLiteral("image drops"),
         [this, s, m, imagePath](Next next) {
             if (imagePath.isEmpty() || !m_gh || !m_gh->isLoggedIn()) {
                 qInfo().noquote() << "selftest: (no --selftest-image or not logged in: image drops skipped)";
                 next();
                 return;
             }
             const QString folder = imagePath.section(u'/', 0, -2);
             m_imageName = imagePath.section(u'/', -1);
             m_gh->resolveFolderPath(folder, this, [this, s, m, next](const gh::GhError &e, gh::GhUuid f) {
                 if (e) {
                     check(false, QStringLiteral("image folder found"));
                     next();
                     return;
                 }
                 m_gh->fileId(f, m_imageName, gh::ObjectType::Image, this, [this, s, m, next](const gh::GhError &e2, gh::GhUuid id) {
                     if (e2) {
                         check(false, QStringLiteral("image found on the asset server"));
                         next();
                         return;
                     }
                     m_imageUuid = id.toEngineString();
                     s->dropImage(m_b, m_imageUuid, m_imageName);
                     waitIdle([this, s, m, next] {
                         check(hasKind(m->row(m_b), TreeItem::Kind::MaterialDefinition),
                               QStringLiteral("image dropped on obc_B: image-Phong material"));
                         m_before = m->handlesInOrder();
                         s->dropImage(0, m_imageUuid, m_imageName);
                         waitIdle(
                             [this, m, next] {
                                 m_imageContainer = newHandle(m_before);
                                 const SceneTreeRow *r = m->row(m_imageContainer);
                                 check(r && r->name == m_imageName && hasKind(r, TreeItem::Kind::Geometry)
                                           && hasKind(r, TreeItem::Kind::MaterialDefinition)
                                           && m->lastRootHandle() == m_imageContainer,
                                       QStringLiteral("image dropped on empty space: new container '%1' with Rect + material")
                                           .arg(m_imageName));
                                 next();
                             },
                             800);
                     });
                 });
             });
         }},
        {QStringLiteral("show / hide / lock"),
         [this, s, m](Next next) {
             s->setActive({m_a}, false);
             s->setLocked({m_a}, true);
             waitIdle([this, s, m, next] {
                 s->refresh();
                 waitIdle([this, s, m, next] {
                     const SceneTreeRow *r = m->row(m_a);
                     check(r && !r->active && r->locked, QStringLiteral("hide + lock obc_A (engine state re-read)"));
                     s->setActive({m_a}, true);
                     s->setLocked({m_a}, false);
                     waitIdle(next);
                 });
             });
         }},
        {QStringLiteral("undo / redo"),
         [this, s, m](Next next) {
             m_before = m->handlesInOrder();
             const int count = m->containerCount();
             s->createAtEnd();
             waitIdle([this, s, m, count, next] {
                 m_extra = newHandle(m_before);
                 check(m->containerCount() == count + 1, QStringLiteral("create before undo"));
                 const UndoStackState st = s->undoState();
                 qInfo().noquote() << "selftest: undo stack" << st.position << "/" << st.labels.size() << "last:" << st.undoLabel();
                 check(st.canUndo() && st.undoLabel() == QLatin1String("Create Container"), QStringLiteral("undo stack names the step"));
                 s->undo();
                 waitIdle([this, s, m, count, next] {
                     check(m->containerCount() == count && !m->contains(m_extra), QStringLiteral("undo removes the container"));
                     check(s->undoState().canRedo(), QStringLiteral("redo available"));
                     s->redo();
                     waitIdle([this, m, count, next] {
                         check(m->containerCount() == count + 1, QStringLiteral("redo restores it"));
                         m_undoExtra = newHandle(m_before);
                         next();
                     });
                 });
             });
         }},
        {QStringLiteral("copy / paste / cut"),
         [this, s, m](Next next) {
             const int count = m->containerCount();
             s->copyToClipboard({m_b});
             s->select({m_a});
             waitIdle([this, s, m, count, next] {
                 s->paste();
                 waitIdle([this, m, count, next] {
                     check(m->containerCount() > count, QStringLiteral("paste copy of obc_B as first child of obc_A"));
                     check(m->rowCount(m->indexForHandle(m_a)) >= 1, QStringLiteral("obc_A has children now"));
                     next();
                 });
             });
         }},
        {QStringLiteral("group / ungroup"),
         [this, s, m](Next next) {
             const int count = m->containerCount();
             s->group({m_b, m_a});
             waitIdle([this, s, m, count, next] {
                 const int p = m->parentHandle(m_a);
                 check(m->containerCount() == count + 1 && p && p == m->parentHandle(m_b), QStringLiteral("group obc_B + obc_A"));
                 s->ungroup({p});
                 waitIdle([this, m, p, next] {
                     check(m->parentHandle(m_a) == 0 && m->parentHandle(m_b) == 0, QStringLiteral("ungroup"));
                     m_extra = p; // the emptied group container remains (§4.6)
                     next();
                 });
             });
         }},
        {QStringLiteral("merge / split"),
         [this, s, m](Next next) {
             if (!m_engine->link()->capabilities().canMergeGeometry) {
                 qInfo().noquote() << "selftest: SKIP merge / split (not available on this backend, NC T-29)";
                 return next();
             }
             s->merge(m_b); // obc_B has obc_child
             waitIdle([this, s, m, next] {
                 const SceneTreeRow *r = m->row(m_b);
                 check(r && r->merged(), QStringLiteral("merge obc_B (label -1)"));
                 s->split(m_b);
                 waitIdle([this, m, next] {
                     const SceneTreeRow *r2 = m->row(m_b);
                     check(r2 && !r2->merged(), QStringLiteral("split obc_B"));
                     next();
                 });
             });
         }},
        {QStringLiteral("search"),
         [this, s](Next next) {
             s->clearSelection();
             s->search(QStringLiteral("obc_A"), true, true, false, QStringLiteral("FIRST"));
             waitIdle([this, s, next] {
                 check(s->selection() == QList<int>{m_a}, QStringLiteral("search 'obc_A' selects it"));
                 next();
             });
         }},
        {QStringLiteral("view drop"),
         [this, s](Next next) {
             // Plugin dropped in the middle of the render view (§5.4); logs
             // which container the engine reports under that point.
             const QSize px = m_host ? m_host->viewPixelSize() : (m_viewPixels ? m_viewPixels() : QSize());
             if (px.isEmpty() || m_engine->editorLocation().isEmpty()) {
                 next();
                 return;
             }
             const int x = px.width() / 2, y = px.height() / 2;
             s->viewDropHover(x, y, QStringLiteral("EXPERT"));
             waitIdle([this, s, x, y, next] {
                 const int target = s->viewDropTarget();
                 qInfo().noquote() << "selftest: view DROP at" << x << y << "-> container" << target;
                 s->viewDrop(x, y, PropertySource::fromId(QStringLiteral("EXPERT")));
                 waitIdle([this, target, next] {
                     if (target)
                         check(hasKind(m_engine->sceneTree()->row(target), TreeItem::Kind::BuiltIn, QStringLiteral("EXPERT")),
                               QStringLiteral("Expert dropped on the container under the view centre"));
                     next();
                 });
             });
         }},
        {QStringLiteral("hold"),
         [this, holdMs](Next next) {
             if (holdMs <= 0) {
                 next();
                 return;
             }
             qInfo().noquote() << "selftest: HOLD" << holdMs << "ms - scene" << m_engine->sceneHandle() << "obc_A=#" << m_a
                               << "obc_B=#" << m_b << "child=#" << m_child << "image=#" << m_imageContainer;
             QTimer::singleShot(holdMs, this, next);
         }},
        {QStringLiteral("clean up"),
         [this, s, m](Next next) {
             QList<int> del;
             for (int h : {m_a, m_b, m_imageContainer, m_extra, m_undoExtra})
                 if (h && m->contains(h))
                     del << h;
             s->deleteContainers(del);
             waitIdle([this, m, next] {
                 check(m->containerCount() == m_baseline,
                       QStringLiteral("delete: back to %1 containers (now %2)").arg(m_baseline).arg(m->containerCount()));
                 next();
             });
         }},
    };
    runStep(0);
}

void TreeSelfTest::runStep(int i)
{
    if (i >= m_steps.size()) {
        const bool ok = m_failures.isEmpty();
        const QString summary = ok ? QStringLiteral("all %1 checks passed").arg(m_checks)
                                   : QStringLiteral("%1 of %2 checks FAILED: %3")
                                         .arg(m_failures.size())
                                         .arg(m_checks)
                                         .arg(m_failures.join(QStringLiteral("; ")));
        qInfo().noquote() << "selftest:" << summary;
        if (m_done)
            m_done(ok, summary);
        return;
    }
    qInfo().noquote() << "selftest: --" << m_steps[i].name;
    m_steps[i].run([this, i] { waitIdle([this, i] { runStep(i + 1); }, 100); });
}

} // namespace obc
