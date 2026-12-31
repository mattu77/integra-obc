// The pictures of the user manual (docs/manual/images): `obc-editor --doc-shots <dir>`,
// run by tools/manual/shots.sh offscreen with the demo content of OBC Database. After the
// automation's steps (the folder and the scene opened) the window, the top bar, the main
// menu and its submenus and every dock are saved as PNGs named after their manual anchors.
#include "MainWindow.h"

#include "EngineController.h"
#include "TopBar.h"
#include "docks/PluginOverlay.h"
#include "docks/PropertyPanels.h"
#include "docks/RendererConsoleDock.h"
#include "docks/TransitionLogicDock.h"
#include "docks/SceneTreeDock.h"
#include "help/HelpIds.h"
#include "engine/CommandBackend.h"
#include "model/SceneSession.h"
#include "model/TreeCommands.h"
#include "model/PluginEditorModel.h"
#include "props/EditorPages.h"
#include "model/StageSession.h"
#include "model/ScriptSession.h"
#include "dialogs/AssetServerDialogs.h"
#include "dialogs/SnapshotDialog.h"
#include "OnAirPage.h"
#include "PostPage.h"
#include "docks/AssetViewDock.h"
#include "m6/FontManagementDock.h"
#include "m6/M6Dialogs.h"
#include "m6/ScriptEditorDock.h"
#include "stage/PlaybackBar.h"
#include "stage/StageDock.h"
#include "stage/StageView.h"

#include <DockAreaWidget.h>
#include <DockManager.h>
#include <DockWidget.h>
#include <FloatingDockContainer.h>

#include <QApplication>
#include <QDir>
#include <QMenu>
#include <QScrollArea>
#include <QStackedWidget>
#include <QComboBox>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QListView>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolButton>
#include <QTreeView>
#include <QTimer>

#include <memory>

namespace obc {

void MainWindow::saveDocShots(const QString &dir, std::function<void()> done)
{
    QDir().mkpath(dir);
    struct Step {
        int delayMs;
        std::function<void()> run;
    };
    auto steps = std::make_shared<QList<Step>>();
    auto save = [dir](const QString &name, const QPixmap &pm) {
        const QString file = QDir(dir).filePath(name + QStringLiteral(".png"));
        const bool ok = !pm.isNull() && pm.save(file);
        qInfo().noquote() << "doc-shots:" << file << (ok ? "saved" : "FAILED");
    };

    // A container selected, so that the property panels show an editor.
    steps->append({0, [this] {
                       SceneTreeModel *tree = m_engine.sceneTree();
                       const QModelIndex first = tree->index(0, 0);
                       const QModelIndex child = tree->index(0, 0, first);
                       const int h = tree->handleAt(child.isValid() ? child : first);
                       if (h > 0)
                           m_engine.session()->select({h});
                   }});
    steps->append({1500, [this, save] {
                       save(QStringLiteral("editor-main-window"), grabWithSurfaces());
                       save(QStringLiteral("editor-top-bar"), m_topBar->grab());
                   }});
    // The main menu (the cog) and its submenus.
    const QPoint at = mapToGlobal(QPoint(40, 30));
    steps->append({0, [this, at] { m_workspaceMenu->popup(at); }});
    steps->append({500, [this, save] {
                       save(QStringLiteral("editor-main-menu"), m_workspaceMenu->grab());
                       m_workspaceMenu->hide();
                   }});
    for (QAction *a : m_workspaceMenu->actions()) {
        QMenu *sub = a->menu();
        if (!sub)
            continue;
        const QString name = QStringLiteral("editor-menu-") + a->text().remove(u'&').toLower().replace(u' ', u'-');
        steps->append({0, [sub, at] { sub->popup(at); }});
        steps->append({500, [sub, save, name] {
                           save(name, sub->grab());
                           sub->hide();
                       }});
    }
    // Every dock, raised in its area; the hidden ones are shown for the picture.
    for (const QString &id : help::editorDockIds()) {
        ads::CDockWidget *d = m_docks.value(id);
        if (!d || id == QLatin1String("TransitionLogic")) // taken with a layer below
            continue;
        steps->append({0, [this, id] { showDockTab(id); }});
        if (id == QLatin1String("RendererConsole") && m_rendererConsole) {
            // A fixed picture: two commands and their answers instead of whatever the
            // renderer logged during the run (paths, timings).
            steps->append({800, [this] {
                               m_rendererConsole->showForPicture({QStringLiteral("MAIN VERSION"),
                                                                  m_engine.sceneHandle() + QStringLiteral("*STAGE GET_ALL_DIRECTORS")});
                           }});
        }
        steps->append({800, [this, d, save, id] {
                           QWidget *area = d->dockAreaWidget() ? static_cast<QWidget *>(d->dockAreaWidget()) : d;
                           save(help::editorDockAnchor(id), grabWidgetWithSurfaces(area));
                       }});
    }
    // --- The scene tree and stage chapters -------------------------------------------
    // A popup menu that a step opens with exec() (it blocks): saved and closed from a timer.
    auto grabPopup = [save](const QString &name) {
        QTimer::singleShot(600, qApp, [save, name] {
            if (QWidget *w = QApplication::activePopupWidget()) {
                save(name, w->grab());
                w->close();
            }
        });
    };
    // A dock floated at a given size (the default layout is narrow for the tree's bar).
    auto floatDock = [this](const QString &id, QSize size) {
        ads::CDockWidget *d = m_docks.value(id);
        if (!d)
            return;
        d->setFloating();
        if (ads::CFloatingDockContainer *f = d->floatingDockContainer())
            f->resize(size);
    };
    auto treeHandle = [this](auto pred) {
        SceneTreeModel *tree = m_engine.sceneTree();
        for (int h : tree->handlesInOrder())
            if (const SceneTreeRow *r = tree->row(h); r && pred(*r))
                return h;
        return 0;
    };
    auto rowCentre = [this](int handle) {
        SceneTreeView *v = m_sceneTree->view();
        const QModelIndex i = m_engine.sceneTree()->indexForHandle(handle);
        const QRect r = v->visualRect(i);
        return v->viewport()->mapToGlobal(QPoint(r.left() + 120, r.center().y()));
    };
    steps->append({0, [floatDock] { floatDock(QStringLiteral("SceneTree"), QSize(470, 640)); }});
    steps->append({300, [this, treeHandle] {
                       m_engine.session()->expandAll();
                       // The first container with children (a group) selected.
                       if (const int h = treeHandle([](const SceneTreeRow &r) { return r.hasChildren(); }))
                           m_engine.session()->select({h});
                   }});
    steps->append({1200, [this, save] { save(QStringLiteral("editor-tree-expanded"), m_docks.value(QStringLiteral("SceneTree"))->grab()); }});
    // The container menu, on a group (merge entries enabled).
    steps->append({0, [this, grabPopup, treeHandle, rowCentre] {
                       grabPopup(QStringLiteral("editor-tree-context-menu"));
                       const int h = treeHandle([](const SceneTreeRow &r) { return r.hasChildren(); });
                       emit m_sceneTree->view()->contextMenuForRow(h, rowCentre(h));
                   }});
    // A property icon's menu (the geometry of the first container that has one).
    steps->append({300, [this, grabPopup, treeHandle, rowCentre] {
                       const int h = treeHandle([](const SceneTreeRow &r) {
                           for (const TreeItem &it : r.items)
                               if (it.kind == TreeItem::Kind::Geometry)
                                   return true;
                           return false;
                       });
                       const SceneTreeRow *r = m_engine.sceneTree()->row(h);
                       if (!r)
                           return;
                       for (const TreeItem &it : r->items)
                           if (it.kind == TreeItem::Kind::Geometry) {
                               grabPopup(QStringLiteral("editor-tree-property-menu"));
                               emit m_sceneTree->view()->contextMenuForProperty(h, it, rowCentre(h));
                               break;
                           }
                   }});
    // The Plug-in Overlay for the selection, with a search typed.
    steps->append({300, [this] {
                       m_sceneTree->showOverlay(m_engine.session()->selection());
                       m_sceneTree->overlay()->setSearchText(QStringLiteral("rect"));
                   }});
    steps->append({1000, [this, save] {
                       save(QStringLiteral("editor-tree-overlay"), m_docks.value(QStringLiteral("SceneTree"))->grab());
                       m_sceneTree->overlay()->hide();
                   }});
    // The search bar with hits.
    steps->append({0, [this] { m_sceneTree->openSearch(QStringLiteral("noname")); }});
    steps->append({1500, [this, save] { save(QStringLiteral("editor-tree-search"), m_docks.value(QStringLiteral("SceneTree"))->grab()); }});
    // The Stage, larger: every row open and the first key with a handle selected.
    steps->append({0, [this, floatDock] {
                       showDockTab(QStringLiteral("Stage"));
                       floatDock(QStringLiteral("Stage"), QSize(1280, 460));
                       m_stageDock->state()->setAllExpanded(true);
                   }});
    auto firstKey = std::make_shared<QPair<QString, QString>>(); // key, channel
    steps->append({800, [this, firstKey] {
                       const anim::StageModel &m = m_engine.stage()->model();
                       for (const QString &ch : m.channelHandles())
                           if (const anim::Channel *c = m.channel(ch); c && !c->isAction() && c->keys.size() > 1
                                                                        && !c->keys[1].handle.isEmpty()) {
                               *firstKey = {c->keys[1].handle, ch};
                               break;
                           }
                       if (!firstKey->first.isEmpty())
                           m_stageDock->state()->selectKeys({firstKey->first});
                   }});
    steps->append({1000, [this, save] { save(QStringLiteral("editor-stage-keys"), m_docks.value(QStringLiteral("Stage"))->grab()); }});
    // The menus of a director row and of a key.
    steps->append({0, [this, grabPopup] {
                       stage::StageViewState *st = m_stageDock->state();
                       for (int r = 0; r < st->rows().size(); ++r)
                           if (st->rows()[r].kind == anim::RowKind::Director) {
                               grabPopup(QStringLiteral("editor-stage-director-menu"));
                               emit m_stageDock->tree()->contextMenuRequested(
                                   r, m_stageDock->tree()->mapToGlobal(QPoint(40, r * st->rowHeight() + 8)));
                               break;
                           }
                   }});
    steps->append({300, [this, grabPopup, firstKey] {
                       if (firstKey->first.isEmpty())
                           return;
                       grabPopup(QStringLiteral("editor-stage-key-menu"));
                       emit m_stageDock->dopesheet()->keyContextMenu(firstKey->first, m_stageDock->dopesheet()->mapToGlobal(QPoint(200, 40)));
                   }});
    // The playback bar (in the Scene Editor, docked again) and the key buttons of an
    // animated container's Transformation page.
    steps->append({300, [this] {
                       m_dm->restoreState(m_startupState, 1);
                       // An animated container (the actor of a channel with keys).
                       const anim::StageModel &m = m_engine.stage()->model();
                       for (const QString &ch : m.channelHandles()) {
                           const anim::Channel *c = m.channel(ch);
                           if (!c || c->actorClass != QLatin1String("CONTAINER") || c->keys.isEmpty())
                               continue;
                           const int h = c->actorHandle.mid(1).toInt();
                           if (h > 0) {
                               m_engine.session()->select({h});
                               break;
                           }
                       }
                   }});
    steps->append({1500, [this, save, floatDock] {
                       if (m_playbackBar)
                           save(QStringLiteral("editor-stage-playback-bar"), m_playbackBar->grab());
                       showDockTab(QStringLiteral("Container"));
                       floatDock(QStringLiteral("Container"), QSize(600, 420));
                       const QList<int> sel = m_engine.session()->selection();
                       if (const SceneTreeRow *r = sel.isEmpty() ? nullptr : m_engine.sceneTree()->row(sel.first()))
                           for (const TreeItem &it : r->items)
                               if (it.kind == TreeItem::Kind::Transformation) {
                                   m_containerPanel->showProperty(sel.first(), it);
                                   break;
                               }
                   }});
    steps->append({1000, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("Container"))) {
                           const QPixmap pm = d->widget()->grab();
                           save(QStringLiteral("editor-stage-key-buttons"), pm.copy(0, 0, pm.width(), std::min(pm.height(), 240)));
                       }
                   }});

    // --- The property editors chapter ------------------------------------------------
    // Containers of our own at the end of the demo scene (never saved: the run quits
    // without saving), each with the built-ins of the pages to show. The panels are floated
    // tall so that a page is laid out whole; each picture is cropped to the page.
    auto made = std::make_shared<QHash<QString, int>>();
    auto before = std::make_shared<QList<int>>();
    auto makeContainer = [this, steps, made, before](const QString &name, const QStringList &adds,
                                                     const QStringList &extra = {}) {
        steps->append({0, [this, before] {
                           *before = m_engine.sceneTree()->handlesInOrder();
                           m_engine.session()->createAtEnd();
                       }});
        steps->append({1500, [this, before, made, name, adds] {
                           int h = 0;
                           for (int x : m_engine.sceneTree()->handlesInOrder())
                               if (!before->contains(x)) {
                                   h = x;
                                   break;
                               }
                           if (!h) {
                               qWarning().noquote() << "doc-shots: no container for" << name;
                               return;
                           }
                           (*made)[name] = h;
                           SceneSession *s = m_engine.session();
                           s->rename({h}, name);
                           for (const QString &id : adds)
                               s->addProperty({h}, PropertySource::fromId(id));
                       }});
        // Commands on the new container ("#c" stands for it), after the built-ins exist.
        steps->append({1500, [this, made, name, extra] {
                           const int h = made->value(name);
                           if (!h)
                               return;
                           for (QString c : extra)
                               m_engine.link()->post(c.replace(QStringLiteral("#c"), QStringLiteral("#%1").arg(h)));
                           m_engine.session()->refresh();
                       }});
    };
    // The picture of `root` down to the end of `content` (its natural height).
    auto cropTo = [](QWidget *root, QWidget *content) {
        const QPixmap pm = root->grab();
        if (!content)
            return pm;
        const int bottom = content->mapTo(root, QPoint(0, 0)).y() + content->sizeHint().height() + 10;
        return pm.copy(0, 0, pm.width(), std::min(pm.height(), bottom));
    };
    // `tab`: a custom page's tab shown for the picture (PluginPageLayout), -1 for none.
    // `values`: parameters set through the page's model before the picture (a Modern renderer
    // shader lives on the material definition, not at the container's location).
    // The uuid of a demo image (the value an image dropped from the Asset View gives a plugin IMAGE slot):
    // `{demoImage}` in shotPage's values.
    auto demoImage = std::make_shared<QString>();
    steps->append({0, [this, demoImage] {
                       m_gh.resolveFolderPath(QStringLiteral("/Demo/images"), this, [this, demoImage](const gh::GhError &e, gh::GhUuid folder) {
                           if (e)
                               return;
                           m_gh.fileId(folder, QStringLiteral("night_city_panorama_river"), gh::ObjectType::Image, this,
                                       [demoImage](const gh::GhError &e2, gh::GhUuid id) {
                                           if (!e2)
                                               *demoImage = id.toEngineString();
                                       });
                       });
                   }});
    auto shotPage = [this, steps, made, save, cropTo, floatDock, demoImage](const QString &shot, const QString &container,
                                                                const QString &path, int tab = -1,
                                                                const QList<QPair<QString, QString>> &values = {}) {
        steps->append({0, [this, made, container, floatDock] {
                           showDockTab(QStringLiteral("Container"));
                           floatDock(QStringLiteral("Container"), QSize(560, 2400));
                           if (const int h = made->value(container))
                               m_engine.session()->select({h});
                       }});
        steps->append({800, [this, path] { m_containerPanel->openProperty(path); }});
        if (tab >= 0 || !values.isEmpty())
            steps->append({800, [this, tab, values, demoImage] {
                               ui::EditorPage *p = m_containerPanel->currentPage();
                               if (!p)
                                   return;
                               if (auto *tabs = tab >= 0 ? p->findChild<QTabWidget *>(QStringLiteral("pluginTabs")) : nullptr)
                                   tabs->setCurrentIndex(tab);
                               // `{firstContainer}`: the tree's first container (as a drop on a container slot).
                               const QList<int> all = m_engine.sceneTree()->handlesInOrder();
                               const QString first = all.isEmpty() ? QString() : QStringLiteral("#%1").arg(all.first());
                               if (props::PluginEditorModel *pm = p->pluginModel())
                                   for (const auto &[name, value] : values)
                                       pm->commit(name, value == QLatin1String("{demoImage}")        ? *demoImage
                                                        : value == QLatin1String("{firstContainer}") ? first
                                                                                                     : value);
                           }});
        steps->append({1800, [this, save, cropTo, shot] {
                           ads::CDockWidget *d = m_docks.value(QStringLiteral("Container"));
                           if (d && m_containerPanel->currentPage())
                               save(shot, cropTo(d->widget(), m_containerPanel->currentPage()));
                       }});
    };
    auto shotScenePage = [this, steps, save, cropTo, floatDock](const QString &shot, int index) {
        steps->append({0, [this, index, floatDock] {
                           showDockTab(QStringLiteral("Scene"));
                           floatDock(QStringLiteral("Scene"), QSize(560, 2600));
                           m_scenePanel->showPanel(index);
                       }});
        steps->append({1800, [this, save, cropTo, shot] {
                           ads::CDockWidget *d = m_docks.value(QStringLiteral("Scene"));
                           auto *stack = m_scenePanel->findChild<QStackedWidget *>();
                           auto *scroll = stack ? qobject_cast<QScrollArea *>(stack->currentWidget()) : nullptr;
                           if (d && scroll && scroll->widget())
                               save(shot, cropTo(d->widget(), scroll->widget()));
                       }});
    };
    // Camera 1 or light 1 opened in its list.
    auto shotListDetail = [this, steps, save, floatDock](const QString &shot, const QString &dock) {
        steps->append({0, [this, dock, floatDock] {
                           showDockTab(dock);
                           floatDock(dock, QSize(560, 1400));
                           if (dock == QLatin1String("Camera"))
                               m_cameraPanel->expand(1);
                           else
                               m_lightPanel->expand(1);
                       }});
        steps->append({1800, [this, save, dock, shot] {
                           ads::CDockWidget *d = m_docks.value(dock);
                           if (!d)
                               return;
                           QWidget *root = d->widget();
                           QWidget *detail = root->findChild<QWidget *>(QStringLiteral("detailHost"));
                           const QPixmap pm = root->grab();
                           const int bottom = detail ? detail->mapTo(root, QPoint(0, detail->height())).y() + 8 : pm.height();
                           save(shot, pm.copy(0, 0, pm.width(), std::min(pm.height(), bottom)));
                       }});
    };
    const QString scene = m_engine.sceneHandle();
    // Modern pages (the demo scene is a Modern one).
    makeContainer(QStringLiteral("doc_text"),
                  {QStringLiteral("BUILT_IN*GEOM*TEXT"), QStringLiteral("MATERIAL_DEFINITION*RenderSystemMaterialPBR"),
                   QStringLiteral("EXPERT"), QStringLiteral("KEY"), QStringLiteral("ALPHA"), QStringLiteral("TEXTURE_SLOT_PLUGIN"),
                   QStringLiteral("MASK_SOURCE"), QStringLiteral("SHADOW_CASTER"), QStringLiteral("WINDOW_MASK"),
                   QStringLiteral("EXTRUSION")},
                  {QStringLiteral("#c*GEOM*UTF8_TEXT SET OBC")});
    makeContainer(QStringLiteral("doc_phong"),
                  {QStringLiteral("BUILT_IN*GEOM*Rectangle"), QStringLiteral("MATERIAL_DEFINITION*RenderSystemMaterialPhong")});
    makeContainer(QStringLiteral("doc_light"), {QStringLiteral("LIGHT")}, {QStringLiteral("#c*LIGHT CREATE SpotLight")});
    shotPage(QStringLiteral("editor-props-transformation"), QStringLiteral("doc_text"), QStringLiteral("TRANSFORMATION"));
    shotPage(QStringLiteral("editor-props-key"), QStringLiteral("doc_text"), QStringLiteral("KEY"));
    shotPage(QStringLiteral("editor-props-expert-modern"), QStringLiteral("doc_text"), QStringLiteral("EXPERT"));
    shotPage(QStringLiteral("editor-props-material-pbr"), QStringLiteral("doc_text"), QStringLiteral("MATERIAL_DEFINITION"));
    shotPage(QStringLiteral("editor-props-material-phong"), QStringLiteral("doc_phong"), QStringLiteral("MATERIAL_DEFINITION"));
    shotPage(QStringLiteral("editor-props-texture-slot"), QStringLiteral("doc_text"), QStringLiteral("TEXTURE_SLOT_PLUGIN"));
    shotPage(QStringLiteral("editor-props-text-modern"), QStringLiteral("doc_text"), QStringLiteral("GEOM"));
    shotPage(QStringLiteral("editor-props-mask-source"), QStringLiteral("doc_text"), QStringLiteral("MASK_SOURCE"));
    shotPage(QStringLiteral("editor-props-shadow-caster"), QStringLiteral("doc_text"), QStringLiteral("SHADOW_CASTER"));
    shotPage(QStringLiteral("editor-props-window-mask"), QStringLiteral("doc_text"), QStringLiteral("WINDOW_MASK"));
    shotPage(QStringLiteral("editor-props-extrusion"), QStringLiteral("doc_text"), QStringLiteral("EXTRUSION"));
    shotPage(QStringLiteral("editor-props-light-modern"), QStringLiteral("doc_light"), QStringLiteral("LIGHT"));
    // Box Transformation: OBC Renderer has none to show, so its page is made for a property
    // of that name on doc_text that does not exist (every field shows its default).
    steps->append({0, [this, made, floatDock] {
                       showDockTab(QStringLiteral("Container"));
                       floatDock(QStringLiteral("Container"), QSize(560, 2400));
                       if (const int h = made->value(QStringLiteral("doc_text")))
                           m_engine.session()->select({h});
                   }});
    steps->append({800, [this] {
                       m_containerPanel->showPageForPicture(QStringLiteral("BOX_TRANSFORMATION"), props::EditorKind::BoxTransformation,
                                                            QStringLiteral("BoxTransformation"));
                   }});
    steps->append({1800, [this, save, cropTo] {
                       ads::CDockWidget *d = m_docks.value(QStringLiteral("Container"));
                       if (d && m_containerPanel->currentPage())
                           save(QStringLiteral("editor-props-box-transformation"), cropTo(d->widget(), m_containerPanel->currentPage()));
                   }});
    shotListDetail(QStringLiteral("editor-props-camera"), QStringLiteral("Camera"));
    shotScenePage(QStringLiteral("editor-props-scene-global"), 0);
    shotScenePage(QStringLiteral("editor-props-scene-rendering"), 1);
    shotScenePage(QStringLiteral("editor-props-scene-media"), 2);

    // --- The plugins chapter --------------------------------------------------------
    // The Plugins panel floated, the Geometry kind and the Default category chosen.
    steps->append({0, [this, floatDock] {
                       showDockTab(QStringLiteral("Plugins"));
                       floatDock(QStringLiteral("Plugins"), QSize(640, 430));
                       ads::CDockWidget *d = m_docks.value(QStringLiteral("Plugins"));
                       if (!d)
                           return;
                       if (auto *kind = d->widget()->findChild<QComboBox *>(QStringLiteral("pluginFilterCombo")))
                           kind->setCurrentIndex(kind->findText(tr("Geometry")));
                       if (auto *cats = d->widget()->findChild<QListWidget *>(QStringLiteral("categoryList")))
                           for (int i = 0; i < cats->count(); ++i)
                               if (cats->item(i)->text() == QLatin1String("Default"))
                                   cats->setCurrentRow(i);
                   }});
    steps->append({1500, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("Plugins")))
                           save(QStringLiteral("editor-plugins-panel"), d->widget()->grab());
                   }});
    // A geometry plugin's page and a container plugin's page (with its Active box).
    makeContainer(QStringLiteral("doc_plugins"),
                  {QStringLiteral("BUILT_IN*GEOM*Noggi"), QStringLiteral("BUILT_IN*FUNCTION*Autofollow")});
    shotPage(QStringLiteral("editor-plugins-page-geometry"), QStringLiteral("doc_plugins"), QStringLiteral("GEOM"));
    shotPage(QStringLiteral("editor-plugins-page-function"), QStringLiteral("doc_plugins"), QStringLiteral("FUNCTION*Autofollow"), -1,
             {{QStringLiteral("WHICH_CONTAINER"), QStringLiteral("2")}, {QStringLiteral("REFER_CONTAINER"), QStringLiteral("{firstContainer}")}});
    // The custom pages: curves and a colour ramp (CFX++), the tabs of Particle System on its Alpha
    // curve, the Wave envelope (particles.md §6.2, b4b.md PB4B§8).
    makeContainer(QStringLiteral("doc_curves"),
                  {QStringLiteral("BUILT_IN*FUNCTION*CFxPlusPlus"), QStringLiteral("BUILT_IN*GEOM*Wave"),
                   QStringLiteral("BUILT_IN*RENDERER_SHADER*ParticleSystem")},
                  {QStringLiteral("#c*FUNCTION*CFxPlusPlus*alpha_curve SET 0 0 0.25 1 0.8 1 1 0"),
                   QStringLiteral("#c*FUNCTION*CFxPlusPlus*color SET 0 1 1 1 0.5 1 0.6 0.1 1 0.8 0.1 0.1")});
    shotPage(QStringLiteral("editor-plugins-page-curves"), QStringLiteral("doc_curves"), QStringLiteral("FUNCTION*CFxPlusPlus"));
    shotPage(QStringLiteral("editor-plugins-page-tabs"), QStringLiteral("doc_curves"), QStringLiteral("RENDERER_SHADER_PLUGIN"), 5,
             {{QStringLiteral("alpha_curve"), QStringLiteral("0 0 0.2 1 0.7 0.6 1 0")}});
    shotPage(QStringLiteral("editor-plugins-page-texture"), QStringLiteral("doc_curves"), QStringLiteral("RENDERER_SHADER_PLUGIN"), 2,
             {{QStringLiteral("texture"), QStringLiteral("{demoImage}")}});
    shotPage(QStringLiteral("editor-plugins-page-envelope"), QStringLiteral("doc_curves"), QStringLiteral("GEOM"));

    // --- The scripts chapter ----------------------------------------------------------
    // A container with a text and a script of our own, typed into the Script Editor and
    // compiled there (Compile and Run), as a user would.
    static const char kSampleScript[] =
        "' Shows a value and its unit as the text of this container.\n"
        "Dim changes As Integer\n"
        "\n"
        "Sub OnInitParameters()\n"
        "    RegisterParameterDouble(\"value\", \"Value\", 42.0, 0.0, 1000.0)\n"
        "    RegisterParameterString(\"unit\", \"Unit\", \"km/h\", 10, 20, \"\")\n"
        "    RegisterParameterBool(\"upper\", \"Upper case\", False)\n"
        "    RegisterPushButton(\"reset\", \"Reset\", 1)\n"
        "End Sub\n"
        "\n"
        "Sub OnInit()\n"
        "    changes = 0\n"
        "End Sub\n"
        "\n"
        "Sub OnParameterChanged(parameterName As String)\n"
        "    Dim s As String = DoubleToString(GetParameterDouble(\"value\"), 1)\n"
        "    s &= \" \" & GetParameterString(\"unit\")\n"
        "    If GetParameterBool(\"upper\") Then s.MakeUpper()\n"
        "    Geometry.Text = s\n"
        "    changes += 1\n"
        "    Println \"changed \" & parameterName & \": \" & s\n"
        "End Sub\n"
        "\n"
        "Sub OnExecAction(buttonId As Integer)\n"
        "    If buttonId = 1 Then ScriptPluginInstance.SetParameterDouble(\"value\", 0.0)\n"
        "End Sub\n";
    makeContainer(QStringLiteral("doc_script"), {QStringLiteral("BUILT_IN*GEOM*TEXT")},
                  {QStringLiteral("#c*GEOM*UTF8_TEXT SET OBC"), script::addScriptMutation(0).replace(QStringLiteral("#0"), QStringLiteral("#c"))});
    steps->append({0, [this, made, floatDock] {
                       const int h = made->value(QStringLiteral("doc_script"));
                       if (!h)
                           return;
                       m_engine.session()->select({h});
                       showDockTab(QStringLiteral("ScriptEditor"));
                       floatDock(QStringLiteral("ScriptEditor"), QSize(1180, 600));
                       m_scriptDock->showContainerScript(h, QStringLiteral("doc_script"));
                   }});
    steps->append({1500, [this] {
                       m_scriptDock->editor()->setPlainText(QString::fromUtf8(kSampleScript));
                       m_scriptDock->compileAndRun();
                   }});
    steps->append({2500, [this] {
                       // The Callbacks tab: the callbacks the script uses are bold.
                       if (auto *side = m_scriptDock->findChild<QTabWidget *>())
                           side->setCurrentIndex(1);
                       m_scriptDock->editor()->goTo(15);
                   }});
    steps->append({800, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("ScriptEditor")))
                           save(QStringLiteral("editor-scripts-editor"), d->widget()->grab());
                   }});
    // A compile error: a line with a mistake, Compile and Run, the red status line.
    steps->append({0, [this] {
                       QTextCursor c(m_scriptDock->editor()->document()->findBlockByNumber(18));
                       c.movePosition(QTextCursor::EndOfBlock);
                       c.insertText(QStringLiteral(" & unit"));
                       m_scriptDock->compileAndRun();
                   }});
    steps->append({1500, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("ScriptEditor"))) {
                           const QPixmap pm = d->widget()->grab();
                           save(QStringLiteral("editor-scripts-error"), pm.copy(0, pm.height() - 260, pm.width(), 260));
                       }
                       m_scriptDock->editor()->setPlainText(QString::fromUtf8(kSampleScript));
                       m_scriptDock->compileAndRun();
                   }});
    steps->append({1500, [this] { m_dm->restoreState(m_startupState, 1); }});
    shotPage(QStringLiteral("editor-scripts-parameters"), QStringLiteral("doc_script"), QStringLiteral("SCRIPT"));

    // --- The database browser and assets chapters ---------------------------------------
    // The Asset View floated, the demo folder shown, the open scene selected with its
    // properties beside it.
    steps->append({0, [this, floatDock] {
                       m_dm->restoreState(m_startupState, 1);
                       showDockTab(QStringLiteral("AssetView"));
                       floatDock(QStringLiteral("AssetView"), QSize(1100, 520));
                       m_assetView->selectFolderPath(QStringLiteral("/Demo"));
                   }});
    steps->append({1500, [this] {
                       m_assetView->revealAsset(gh::GhUuid::parse(m_engine.sceneUuid()));
                       for (QToolButton *b : m_assetView->findChildren<QToolButton *>())
                           if (b->toolTip().startsWith(QLatin1String("Show properties")) && !b->isChecked())
                               b->click();
                   }});
    steps->append({1500, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("AssetView")))
                           save(QStringLiteral("editor-asset-view"), d->widget()->grab());
                   }});
    // The menu of the selected file and the menu of a folder.
    steps->append({0, [this, grabPopup] {
                       QListView *grid = m_assetView->grid();
                       const QModelIndex cur = grid->currentIndex();
                       const QPoint at = cur.isValid() ? grid->visualRect(cur).center() : QPoint(60, 60);
                       grabPopup(QStringLiteral("editor-asset-view-file-menu"));
                       emit grid->customContextMenuRequested(at);
                   }});
    steps->append({300, [this, grabPopup] {
                       auto *tree = m_assetView->findChild<QTreeView *>();
                       if (!tree)
                           return;
                       const QModelIndex cur = tree->currentIndex();
                       const QPoint at = cur.isValid() ? tree->visualRect(cur).center() : QPoint(40, 10);
                       grabPopup(QStringLiteral("editor-asset-view-folder-menu"));
                       emit tree->customContextMenuRequested(at);
                   }});
    // Dialogs that open with open() / show(): made here, grabbed, deleted.
    auto shotDialog = [steps, save](const QString &name, std::function<QDialog *()> make, int waitMs = 1500) {
        auto dlg = std::make_shared<QPointer<QDialog>>();
        steps->append({300, [dlg, make] {
                           *dlg = make();
                           if (*dlg)
                               (*dlg)->show();
                       }});
        steps->append({waitMs, [dlg, save, name] {
                           if (QDialog *d = *dlg) {
                               save(name, d->grab());
                               d->close();
                               d->deleteLater();
                           }
                       }});
    };
    // A modal dialog run with exec(): saved and closed from a timer.
    auto grabModal = [save](const QString &name) {
        QTimer::singleShot(900, qApp, [save, name] {
            if (QWidget *w = QApplication::activeModalWidget()) {
                save(name, w->grab());
                if (auto *d = qobject_cast<QDialog *>(w))
                    d->reject();
                else
                    w->close();
            }
        });
    };
    shotDialog(QStringLiteral("editor-login"), [this]() -> QDialog * {
        return new LoginDialog(&m_gh, AssetServerSettings::load(), this);
    });
    shotDialog(QStringLiteral("editor-open-scene"), [this]() -> QDialog * { return new OpenSceneDialog(&m_gh, QStringLiteral("/Demo"), this); });
    shotDialog(QStringLiteral("editor-save-scene"), [this]() -> QDialog * {
        return new SaveSceneDialog(&m_gh, QStringLiteral("/Demo"), QStringLiteral("simple_vs_copy"), this);
    });
    // The sample files of tools/manual/shots.sh (an image, an OBJ, a font), if given.
    const QString samples = qEnvironmentVariable("OBC_DOC_SHOTS_FILES");
    shotDialog(QStringLiteral("editor-import"), [this, samples]() -> QDialog * {
        auto *d = new ImportDialog(m_engine.link(), QStringLiteral("/Demo"), this);
        d->setType(QStringLiteral("Images"));
        if (!samples.isEmpty())
            QTimer::singleShot(400, d, [d, samples] {
                d->setType(QStringLiteral("Images"));
                // Only the sample folder in the folder tree: no paths of the machine.
                for (QTreeView *tree : d->findChildren<QTreeView *>())
                    if (auto *fs = qobject_cast<QFileSystemModel *>(tree->model()))
                        tree->setRootIndex(fs->index(QFileInfo(samples).absolutePath()));
                d->setDirectory(samples);
            });
        return d;
    }, 2500);
    steps->append({300, [this, grabModal] {
                       grabModal(QStringLiteral("editor-import-fbx"));
                       fileimport::Job job;
                       askFbxOptions(this, QStringLiteral("model.fbx"), &job, hasFbxExtensions(m_engine.link()));
                   }});
    steps->append({300, [this, grabModal] {
                       grabModal(QStringLiteral("editor-asset-export-fbx"));
                       assetexport::Options options;
                       askFbxExportOptions(this, 1, &options);
                   }});
    shotDialog(QStringLiteral("editor-archive"), [this]() -> QDialog * {
        auto *d = new ArchiveDialog(m_engine.link(), &m_gh, ArchiveDialog::Mode::Export, this);
        d->addAssets({{int(gh::ObjectType::Scene), m_engine.sceneUuid()}});
        return d;
    }, 3000);
    // Font Management: a font file waiting for Import, and the fonts of the database.
    steps->append({300, [this, floatDock, samples] {
                       showDockTab(QStringLiteral("FontManagement"));
                       floatDock(QStringLiteral("FontManagement"), QSize(760, 360));
                       if (!samples.isEmpty())
                           for (const QFileInfo &f : QDir(samples).entryInfoList(QDir::Files))
                               if (f.suffix().compare(QLatin1String("ttf"), Qt::CaseInsensitive) == 0)
                                   m_fonts->addFiles({f.absoluteFilePath()});
                   }});
    steps->append({2500, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("FontManagement")))
                           save(QStringLiteral("editor-assets-fonts-import"), d->widget()->grab());
                       // Import the waiting font into the demo database, then show the library.
                       for (QPushButton *b : m_fonts->findChildren<QPushButton *>())
                           if (b->text() == QLatin1String("Import") && b->isEnabled())
                               b->click();
                   }});
    steps->append({4000, [this] {
                       if (auto *tabs = m_fonts->findChild<QTabWidget *>())
                           tabs->setCurrentIndex(1);
                       for (QToolButton *b : m_fonts->findChildren<QToolButton *>())
                           if (b->toolTip() == QLatin1String("Refresh"))
                               b->click();
                   }});
    steps->append({2500, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("FontManagement")))
                           save(QStringLiteral("editor-assets-fonts-browse"), d->widget()->grab());
                       if (auto *tabs = m_fonts->findChild<QTabWidget *>())
                           tabs->setCurrentIndex(0);
                   }});
    steps->append({0, [this] { m_dm->restoreState(m_startupState, 1); }});

    // Legacy pages: the scene switched to the Legacy renderer (not saved).
    steps->append({0, [this, scene] {
                       m_engine.link()->post(scene + QStringLiteral("*RENDERENGINE_VERSION SET V3"));
                       QTimer::singleShot(500, &m_engine, [this] { m_engine.queryRenderEngine(); });
                   }});
    steps->append({1500, [] {}});
    makeContainer(QStringLiteral("doc_legacy"),
                  {QStringLiteral("BUILT_IN*GEOM*CLASSIC_TEXT"), QStringLiteral("MATERIAL"), QStringLiteral("EXPERT"),
                   QStringLiteral("GLOW")},
                  {QStringLiteral("#c*GEOM*TEXT SET OBC")});
    // A Legacy texture: a demo image on a rectangle.
    makeContainer(QStringLiteral("doc_texture"), {QStringLiteral("BUILT_IN*GEOM*Rectangle")},
                  {QStringLiteral("#c*IMAGE SET IMAGE*/Demo/images/night_city_panorama_river")});
    shotPage(QStringLiteral("editor-props-texture"), QStringLiteral("doc_texture"), QStringLiteral("TEXTURE"));
    shotPage(QStringLiteral("editor-props-expert-legacy"), QStringLiteral("doc_legacy"), QStringLiteral("EXPERT"));
    shotPage(QStringLiteral("editor-props-material-legacy"), QStringLiteral("doc_legacy"), QStringLiteral("MATERIAL"));
    shotPage(QStringLiteral("editor-props-text-legacy"), QStringLiteral("doc_legacy"), QStringLiteral("GEOM"));
    shotPage(QStringLiteral("editor-props-glow"), QStringLiteral("doc_legacy"), QStringLiteral("GLOW"));
    shotListDetail(QStringLiteral("editor-props-light-legacy"), QStringLiteral("Light"));
    steps->append({0, [this] { m_dm->restoreState(m_startupState, 1); }}); // kStateVersion of MainWindow.cpp

    // --- The configuration chapter --------------------------------------------------------
    // The Configuration window of the spawned renderer: the whole window once, then every
    // page it lists (named after its manual anchor). Only reads: nothing is changed or set.
    auto config = std::make_shared<QPointer<ConfigDialog>>();
    steps->append({300, [this, config] {
                       auto *d = new ConfigDialog(m_engine.link(), m_gh.config(), this);
                       d->setAttribute(Qt::WA_DeleteOnClose);
                       d->resize(1000, 680);
                       d->show();
                       *config = d;
                   }});
    steps->append({2500, [config, save] {
                       if (ConfigDialog *d = *config)
                           save(QStringLiteral("editor-configuration"), d->grab());
                   }});
    // Paths of this machine (the private folders of the run, the home folder) are shown in
    // their ~ form while a picture is taken; the texts are put back at once (nothing is sent).
    auto neutralGrab = [](QWidget *w, int height) {
        const QList<QPair<QString, QString>> prefixes{
            {qEnvironmentVariable("XDG_CONFIG_HOME"), QStringLiteral("~/.config")},
            {qEnvironmentVariable("XDG_DATA_HOME"), QStringLiteral("~/.local/share")},
            {qEnvironmentVariable("XDG_STATE_HOME"), QStringLiteral("~/.local/state")},
            {qEnvironmentVariable("XDG_CACHE_HOME"), QStringLiteral("~/.cache")},
            {QDir::homePath(), QStringLiteral("~")}};
        QHash<QLineEdit *, QString> kept;
        for (QLineEdit *e : w->findChildren<QLineEdit *>()) {
            QString t = e->text();
            for (const auto &[from, to] : prefixes)
                if (!from.isEmpty())
                    t.replace(from, to);
            if (t != e->text()) {
                kept.insert(e, e->text());
                const QSignalBlocker b(e);
                e->setText(t);
                e->setCursorPosition(0);
            }
        }
        const QPixmap pm = w->grab();
        for (auto it = kept.cbegin(); it != kept.cend(); ++it) {
            const QSignalBlocker b(it.key());
            it.key()->setText(it.value());
        }
        return height > 0 ? pm.copy(0, 0, pm.width(), std::min(pm.height(), height)) : pm;
    };
    for (const QString &label : help::configPageNames()) {
        steps->append({0, [config, label] {
                           if (ConfigDialog *d = *config)
                               d->showSection(label);
                       }});
        steps->append({1800, [config, save, label, neutralGrab] {
                           ConfigDialog *d = *config;
                           if (!d)
                               return;
                           auto *list = d->findChild<QListWidget *>();
                           auto *stack = d->findChild<QStackedWidget *>();
                           if (!list || !stack || !list->currentItem() || list->currentItem()->text() != label || !stack->currentWidget())
                               return; // this renderer has no such page
                           // A form without a table: cropped to its natural height.
                           QWidget *page = stack->currentWidget();
                           QWidget *content = page;
                           if (auto *scroll = qobject_cast<QScrollArea *>(page); scroll && scroll->widget())
                               content = scroll->widget();
                           const int height = page->findChild<QTableWidget *>() ? 0 : std::max(120, content->sizeHint().height() + 12);
                           save(help::configPageAnchor(label), neutralGrab(page, height));
                       }});
    }
    // The options of a Live channel (a dialog of the Live Input page), opened from its button.
    steps->append({0, [config] {
                       if (ConfigDialog *d = *config) {
                           d->showSection(QStringLiteral("Video Input: Live Input"));
                           for (QToolButton *b : d->findChildren<QToolButton *>())
                               if (b->text() == QStringLiteral("Options…") && b->isVisible()) {
                                   b->click();
                                   break;
                               }
                       }
                   }});
    steps->append({1500, [config, save] {
                       ConfigDialog *d = *config;
                       if (!d)
                           return;
                       for (QDialog *o : d->findChildren<QDialog *>())
                           if (o->windowTitle().endsWith(QLatin1String(" options")) && o->isVisible()) {
                               save(QStringLiteral("editor-config-live-options"), o->grab());
                               o->close();
                           }
                       d->close();
                   }});

    // --- The On Air and Post chapter ------------------------------------------------------
    // The On Air page with its four panels. The page is shown without switching the renderer
    // on air (no ON_AIR command): it reads the renderer as it is, and the way back only
    // restores the workspace.
    // The main layer shows the open scene (the private renderer only; taken off again below).
    // The Information panel shows its Clients tab: the Basic tab names the machine. The
    // program monitor is off in the picture (its surface is not composed into a grab
    // reliably offscreen).
    steps->append({500, [this] {
                       if (!m_engine.sceneHandle().isEmpty())
                           m_engine.link()->post(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT %1").arg(m_engine.sceneHandle()));
                       enterOnAirUi();
                       if (m_onAirPage) {
                           for (const char *p : {"directors", "info", "performance"})
                               m_onAirPage->showPanel(QLatin1String(p), true);
                           if (auto *tabs = m_onAirPage->findChild<QTabWidget *>())
                               tabs->setCurrentIndex(1);
                           m_onAirPage->setPreview(QStringLiteral("none"), false);
                       }
                   }});
    steps->append({4000, [this, save] { save(QStringLiteral("editor-onair"), grab()); }});
    steps->append({0, [this] {
                       if (m_onAirPage) {
                           for (const char *p : {"directors", "info", "outputs", "performance"})
                               m_onAirPage->showPanel(QLatin1String(p), false);
                           m_onAirPage->setPreview(QStringLiteral("fill"), false);
                       }
                       exitOnAirUi();
                       m_engine.link()->post(QStringLiteral("RENDERER*MAIN_LAYER SET_OBJECT"));
                   }});
    // The Post page (post mode of the spawned renderer while it is shown).
    steps->append({1000, [this] { enterPostUi(); }});
    steps->append({4000, [this, save] {
                       if (m_postPage)
                           save(QStringLiteral("editor-post"), m_postPage->grab());
                       exitPostUi();
                   }});
    // The Snapshot dialog.
    shotDialog(QStringLiteral("editor-snapshot"), [this]() -> QDialog * {
        return new SnapshotDialog(m_engine.link()->engineInfo().outputSize, QStringLiteral("/Demo"), QStringLiteral("simple_vs"), this);
    });
    steps->append({500, [this] { m_dm->restoreState(m_startupState, 1); }});

    // --- Transition Logic (last: it adds a layer to the scene, not saved) -------------------
    // A layer "Lower" with the states LOWER and FULL, animated to LOWER; the dock, then the
    // Stage with Toggle's button keys on the layer director.
    steps->append({0, [this, floatDock] {
                       showDockTab(QStringLiteral("TransitionLogic"));
                       floatDock(QStringLiteral("TransitionLogic"), QSize(900, 430));
                       tl::Session *s = m_transitionLogic->session();
                       s->addLayer(QStringLiteral("Lower"), [s](bool, const QString &) {
                           s->addState(QStringLiteral("Lower"), QStringLiteral("LOWER"), [s](bool, const QString &) {
                               s->addState(QStringLiteral("Lower"), QStringLiteral("FULL"), [s](bool, const QString &) {
                                   s->animate(QStringLiteral("Lower"), QStringLiteral("LOWER"));
                               });
                           });
                       });
                   }});
    steps->append({3500, [this, save] {
                       m_transitionLogic->selectLayer(QStringLiteral("Lower"));
                       m_transitionLogic->selectState(QStringLiteral("LOWER"));
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("TransitionLogic")))
                           save(help::editorDockAnchor(QStringLiteral("TransitionLogic")), d->widget()->grab());
                   }});
    steps->append({0, [this, floatDock] {
                       showDockTab(QStringLiteral("Stage"));
                       floatDock(QStringLiteral("Stage"), QSize(1100, 420));
                       m_engine.stage()->refresh();
                   }});
    steps->append({2000, [this] {
                       const anim::StageModel &m = m_engine.stage()->model();
                       for (const QString &h : m.channelHandles())
                           if (const anim::Channel *c = m.channel(h); c && c->isButton() && c->name == QLatin1String("out")) {
                               m_stageDock->showChannel(h);
                               break;
                           }
                       // The layer director's two seconds across the time line.
                       if (auto *state = m_stageDock->findChild<stage::StageViewState *>()) {
                           const auto *dope = m_stageDock->findChild<stage::DopesheetPane *>();
                           state->zoomToRange(-0.1, 2.2, dope ? dope->width() : 600);
                       }
                   }});
    steps->append({1500, [this, save] {
                       if (ads::CDockWidget *d = m_docks.value(QStringLiteral("Stage")))
                           save(QStringLiteral("editor-stage-toggle-keys"), d->widget()->grab());
                   }});
    steps->append({500, [this] { m_dm->restoreState(m_startupState, 1); }});

    auto run = std::make_shared<std::function<void(int)>>();
    *run = [this, steps, run, done](int i) {
        if (i >= steps->size()) {
            qInfo().noquote() << "doc-shots: done";
            done();
            return;
        }
        QTimer::singleShot((*steps)[i].delayMs, this, [steps, run, i] {
            (*steps)[i].run();
            (*run)(i + 1);
        });
    };
    (*run)(0);
}

} // namespace obc
