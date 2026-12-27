// Classic shader plugins in the editor (specs/ui/scene-tree.md §3.5, specs/plugins/shaders.md
// PSH§2.5) against the in-process native backend: the Plugins panel's Shader tab with its
// folders and bundle icons, a shader dragged onto a tree row / the empty tree / chosen in the
// Plug-in Overlay (`#c*SHADER SET BUILT_IN*SHADER*<Name>`), one shader per container (a second
// replaces the first), undo and redo, the row's class icon, the icon's menu and `SHADER DELETE`,
// the property column's item.
#include "DragMime.h"
#include "Theme.h"
#include "docks/PluginOverlay.h"
#include "docks/PluginsDock.h"
#include "docks/SceneTreeDock.h"
#include "docks/TreeIcons.h"
#include "model/PluginCatalog.h"
#include "model/PropertyEditors.h"
#include "model/SceneSession.h"
#include "model/SceneTree.h"
#include "model/TreeCommands.h"
#include "native/testing/NativeBackend.h"

#include <qpa/qplatformdrag.h>
#include <qpa/qwindowsysteminterface.h>

#include <QApplication>
#include <QBuffer>
#include <QPainter>
#include <QSvgRenderer>
#include <QTimer>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QSignalSpy>
#include <QTest>

using namespace obc;

namespace {

bool dragDrop(QWidget *w, QMimeData *mime, QPoint at)
{
    QWindow *win = w->window()->windowHandle();
    if (!win)
        return false;
    const Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction;
    const QPoint p = w->mapTo(w->window(), at);
    const QPlatformDragQtResponse enter = QWindowSystemInterface::handleDrag(win, mime, p, actions, Qt::LeftButton, Qt::NoModifier);
    const QPlatformDragQtResponse move = QWindowSystemInterface::handleDrag(win, mime, p + QPoint(1, 0), actions, Qt::LeftButton, Qt::NoModifier);
    if (!enter.isAccepted() || !move.isAccepted()) {
        QWindowSystemInterface::handleDrag(win, nullptr, QPoint(), Qt::IgnoreAction, Qt::NoButton, Qt::NoModifier);
        return false;
    }
    return QWindowSystemInterface::handleDrop(win, mime, p + QPoint(1, 0), actions, Qt::LeftButton, Qt::NoModifier).isAccepted();
}

// The class icons as obc-renderer's icon service answers them (NB§3.1): the bundle's own SVG
// (`<Name>.obcplugin/icons/<Name>.svg` under OBC_PLUGIN_PATH) drawn at the asked size. The
// in-process backend has no icon service of its own.
class BundleIcons : public IconService
{
public:
    void requestIconPng(const QString &key, int w, int h, QObject *context, IconHandler handler) override
    {
        const QString name = key.section(u'*', -1);
        const QString file = QStringLiteral("%1/%2.obcplugin/icons/%2.svg").arg(qEnvironmentVariable("OBC_PLUGIN_PATH"), name);
        QSvgRenderer svg;
        QByteArray png;
        if (key.startsWith(QLatin1String("BUILT_IN*")) && QFile::exists(file) && svg.load(file)) {
            QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter p(&img);
            svg.render(&p);
            p.end();
            QBuffer buf(&png);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "PNG");
        }
        requested << key;
        QTimer::singleShot(0, context, [handler, png] { handler(png, png.isEmpty() ? QStringLiteral("no icon") : QString()); });
    }
    bool isAvailable() const override { return true; }
    QStringList requested;
};

QListWidget *grid(QWidget &dock)
{
    for (QListWidget *l : dock.findChildren<QListWidget *>())
        if (l->viewMode() == QListView::IconMode)
            return l;
    return nullptr;
}

QStringList names(QListWidget *l)
{
    QStringList out;
    for (int i = 0; i < l->count(); ++i)
        out << l->item(i)->text();
    return out;
}

QListWidgetItem *tile(QListWidget *l, const QString &id)
{
    for (int i = 0; i < l->count(); ++i)
        if (l->item(i)->data(PluginsDock::PluginIdRole).toString() == id)
            return l->item(i);
    return nullptr;
}

} // namespace

class TstShaderEditor : public QObject
{
    Q_OBJECT

    std::unique_ptr<native::NativeBackend> m_b;
    std::unique_ptr<SceneTreeModel> m_model;
    std::unique_ptr<SceneSession> m_session;
    PluginCatalog m_catalog;
    BundleIcons m_icons;
    QString m_scene;

    QString sync(const QString &cmd)
    {
        QString out;
        bool done = false;
        m_b->send(cmd, [&](const EngineReply &r) {
            out = r.ok() ? r.payload : QStringLiteral("ERROR ") + r.errorReason;
            done = true;
        });
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        return out.trimmed();
    }
    void settle()
    {
        QElapsedTimer t;
        t.start();
        do {
            QTest::qWait(20);
        } while ((m_session->busy() || m_b->pendingCount() > 0) && t.elapsed() < 5000);
        QTest::qWait(150); // the debounced re-read after UNDO_REDO UPDATE
        while ((m_session->busy() || m_b->pendingCount() > 0) && t.elapsed() < 5000)
            QTest::qWait(20);
    }
    int container(const QString &name)
    {
        const QString c = sync(m_scene + QStringLiteral("*TREE CREATE TOP"));
        sync(c + QStringLiteral("*NAME SET ") + name);
        sync(c + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        m_session->refresh();
        settle();
        return c.mid(1).toInt();
    }
    QString shaderOf(int h) { return sync(cmd::loc(h) + QStringLiteral("*SHADER GET")); }
    const TreeItem *shaderItem(int h) const
    {
        const SceneTreeRow *r = m_model->row(h);
        if (r)
            for (const TreeItem &i : r->items)
                if (i.isShader())
                    return &i;
        return nullptr;
    }
    static QMimeData *pluginMime(const QString &id, const QString &name)
    {
        auto *m = new QMimeData;
        m->setData(QString::fromLatin1(kPluginMime), encodePlugin({id, int(PluginInfo::Kind::Shader), name}));
        return m;
    }

private slots:
    void initTestCase()
    {
        m_b = std::make_unique<native::NativeBackend>();
        m_b->start();
        for (PluginInfo::Kind k : PluginCatalog::allKinds())
            m_catalog.setPlugins(k, PluginCatalog::parseGroups(k, sync(PluginCatalog::commandFor(k))));
        const QString mocked = sync(QStringLiteral("MAIN GET_MOCKED_PLUGINS"));
        for (PluginInfo::Kind k : {PluginInfo::Kind::BuiltIn, PluginInfo::Kind::MaterialDefinition}) {
            QList<PluginInfo> list;
            for (const PluginInfo &p : PluginCatalog::parseMockedProperties(mocked))
                if (p.kind == k)
                    list << p;
            m_catalog.setPlugins(k, list);
        }
        // A classic scene: classic shaders act (and are listed) in V3 only (PSH intro [V]).
        m_scene = sync(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        QVERIFY2(m_scene.startsWith(u'#'), qPrintable(m_scene));
        sync(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET V3"));
        m_model = std::make_unique<SceneTreeModel>();
        m_session = std::make_unique<SceneSession>(m_b.get(), m_model.get());
        m_session->setRenderEngine(QStringLiteral("V3"));
        m_session->setScene(m_scene, true);
        settle();
    }
    void cleanupTestCase()
    {
        m_session.reset();
        m_model.reset();
        m_b.reset();
    }

    // The pure pieces: the source, its command and label, the tree item.
    void commands()
    {
        const PropertySource s = PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*SoftMask"), QStringLiteral("SoftMask"));
        QVERIFY(s.valid());
        QCOMPARE(int(s.kind), int(PropertySource::Kind::Shader));
        QCOMPARE(cmd::addProperty(7, s), QStringList{QStringLiteral("#7*SHADER SET BUILT_IN*SHADER*SoftMask")});
        QCOMPARE(s.undoLabel(), QStringLiteral("Add SoftMask"));
        QVERIFY(!PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*")).valid());
        // A renderer shader (SKA§34.4) is a container property: the SET makes its material definition.
        const PropertySource rs = PropertySource::fromId(QStringLiteral("BUILT_IN*RENDERER_SHADER*ParticleSystem"));
        QCOMPARE(int(rs.kind), int(PropertySource::Kind::RendererShader));
        QCOMPARE(cmd::addProperty(7, rs), QStringList{QStringLiteral("#7*RENDERER_SHADER_PLUGIN SET BUILT_IN*RENDERER_SHADER*ParticleSystem")});
        QVERIFY(!PropertySource::fromId(QStringLiteral("BUILT_IN*RENDERER_SHADER*")).valid());
        QVERIFY(PluginCatalog::isContainerProperty(PluginInfo::Kind::Shader));
        QVERIFY(PluginCatalog::isContainerProperty(PluginInfo::Kind::RendererShader));

        TreeItem it = TreeItem::fromToken(QStringLiteral("#7*SHADER"));
        QVERIFY(it.isShader() && it.deletable() && it.copyable());
        QCOMPARE(it.propertyPath(), QStringLiteral("SHADER"));
        QCOMPARE(cmd::deleteProperty(7, it.propertyPath()), QStringLiteral("#7*SHADER DELETE"));
        QCOMPARE(EngineIconCache::keyFor(it), QString()); // class not known yet: our own icon
        QCOMPARE(EngineIconCache::fallbackFor(it), QStringLiteral("shader-plugin"));
        QCOMPARE(it.displayName(), QStringLiteral("Shader"));
        it.cls = QStringLiteral("SoftMask");
        QCOMPARE(EngineIconCache::keyFor(it), QStringLiteral("BUILT_IN*SHADER*SoftMask"));
        QCOMPARE(it.displayName(), QStringLiteral("SoftMask"));
        // The instance location form (the answer of `#c*SHADER GET`).
        const TreeItem inst = TreeItem::fromToken(QStringLiteral("#7*SHADER*FilterBlur"));
        QVERIFY(inst.isShader());
        QCOMPARE(inst.cls, QStringLiteral("FilterBlur"));
        QCOMPARE(inst.propertyPath(), QStringLiteral("SHADER"));
        QCOMPARE(cmd::shaderGet(7), QStringLiteral("#7*SHADER GET"));
        QCOMPARE(cmd::shaderClassOf(QStringLiteral("#7*SHADER*SoftMask")), QStringLiteral("SoftMask"));
        QCOMPARE(cmd::shaderClassOf(QString()), QString());

        // The property column's item carries the class from the DATA_EX type id.
        ContainerData::Property p;
        p.typeId = QStringLiteral("BUILT_IN*SHADER*FilterBlur");
        p.kind = QStringLiteral("SHADER");
        p.location = QStringLiteral("#7*SHADER");
        QCOMPARE(EngineIconCache::keyFor(props::iconItemFor(p, {})), QStringLiteral("BUILT_IN*SHADER*FilterBlur"));
        QCOMPARE(EngineIconCache::keyFor(props::iconItemFor(p, {TreeItem::fromToken(QStringLiteral("#7*SHADER"))})), QStringLiteral("BUILT_IN*SHADER*FilterBlur"));
    }

    // Plugins panel: the Shader tab, the folders of the descriptors, the bundles' icons.
    void pluginsPanel()
    {
        PluginsDock dock;
        dock.resize(520, 420);
        dock.setIconSource(&m_icons);
        dock.setCatalog(m_catalog);
        dock.setRenderEngine(QStringLiteral("V3"));
        auto *kind = dock.findChild<QComboBox *>(QStringLiteral("pluginFilterCombo"));
        auto *cats = dock.findChild<QListWidget *>(QStringLiteral("categoryList"));
        QListWidget *g = grid(dock);
        QVERIFY(kind && cats && g);
        const int tab = kind->findData(int(PluginInfo::Kind::Shader));
        QVERIFY(tab >= 0);
        QCOMPARE(kind->itemText(tab), QStringLiteral("Shader"));
        QCOMPARE(kind->findData(int(PluginInfo::Kind::RendererShader)), -1); // reserved kind: not offered
        kind->setCurrentIndex(tab);
        const QStringList all = names(g);
        QVERIFY2(all.contains(QStringLiteral("SoftMask")) && all.contains(QStringLiteral("Blur")) && all.contains(QStringLiteral("Color Balance"))
                     && all.contains(QStringLiteral("Image Mask")) && all.contains(QStringLiteral("Sharpen")),
                 qPrintable(all.join(u',')));
        for (int i = 0; i < g->count(); ++i) {
            QCOMPARE(g->item(i)->data(PluginsDock::PluginKindRole).toInt(), int(PluginInfo::Kind::Shader));
            QVERIFY(PropertySource::fromId(g->item(i)->data(PluginsDock::PluginIdRole).toString()).valid()); // no dead tile
        }
        // The folders (categories) of the descriptors.
        QStringList folders;
        for (int i = 0; i < cats->count(); ++i)
            folders << cats->item(i)->text();
        for (const char *f : {"Effect", "Filter", "Material", "Texture"})
            QVERIFY2(folders.contains(QString::fromLatin1(f)), f);
        cats->setCurrentRow(folders.indexOf(QStringLiteral("Filter")));
        QVERIFY(names(g).contains(QStringLiteral("Blur")) && !names(g).contains(QStringLiteral("SoftMask")));
        cats->setCurrentRow(folders.indexOf(QStringLiteral("Effect")));
        QVERIFY(names(g).contains(QStringLiteral("SoftMask")) && names(g).contains(QStringLiteral("Frame Mask")));
        cats->setCurrentRow(0);

        // The tiles' icons are the bundles' (the icon service), not the kind's fallback.
        QListWidgetItem *soft = tile(g, QStringLiteral("BUILT_IN*SHADER*SoftMask"));
        QListWidgetItem *blur = tile(g, QStringLiteral("BUILT_IN*SHADER*FilterBlur"));
        QVERIFY(soft && blur);
        const QImage fallback = soft->data(Qt::DecorationRole).value<QPixmap>().toImage();
        QTRY_VERIFY_WITH_TIMEOUT(tile(g, QStringLiteral("BUILT_IN*SHADER*SoftMask"))->data(Qt::DecorationRole).value<QPixmap>().toImage() != fallback
                                     && tile(g, QStringLiteral("BUILT_IN*SHADER*FilterBlur"))->data(Qt::DecorationRole).value<QPixmap>().width() == 64,
                                 5000);
        QVERIFY(tile(g, QStringLiteral("BUILT_IN*SHADER*SoftMask"))->data(Qt::DecorationRole).value<QPixmap>().toImage()
                != tile(g, QStringLiteral("BUILT_IN*SHADER*FilterBlur"))->data(Qt::DecorationRole).value<QPixmap>().toImage());
        // What a drag carries.
        const std::unique_ptr<QMimeData> mime(g->model()->mimeData({g->model()->index(g->row(tile(g, QStringLiteral("BUILT_IN*SHADER*SoftMask"))), 0)}));
        QVERIFY(mime && mime->hasFormat(QString::fromLatin1(kPluginMime)));
        QCOMPARE(decodePlugin(mime->data(QString::fromLatin1(kPluginMime))).id, QStringLiteral("BUILT_IN*SHADER*SoftMask"));

        if (qEnvironmentVariableIsSet("OBC_SHADER_GRAB_DIR")) {
            QTest::qWait(300); // the remaining tiles' icons
            dock.grab().save(qEnvironmentVariable("OBC_SHADER_GRAB_DIR") + QStringLiteral("/plugins-dock-shader.png"));
            // A contact sheet of the icons drawn on 2026-12-16, as the editor shows them (64 and 22 px).
            const QStringList sheet{QStringLiteral("SoftMask"), QStringLiteral("FilterBlur"), QStringLiteral("FilterColorBalance"),
                                    QStringLiteral("ImageMask"), QStringLiteral("FrameMask"), QStringLiteral("DataDrawMask")};
            QImage img(40 + 130 * int(sheet.size()), 190, QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(0x2b, 0x30, 0x36));
            QPainter p(&img);
            p.setPen(Qt::white);
            for (int i = 0; i < sheet.size(); ++i) {
                const QString key = (sheet[i] == QLatin1String("DataDrawMask") ? QStringLiteral("BUILT_IN*FUNCTION*") : QStringLiteral("BUILT_IN*SHADER*")) + sheet[i];
                QPixmap big, small;
                bool done = false;
                m_icons.requestIconPng(key, 96, 96, this, [&](const QByteArray &png, const QString &) { big.loadFromData(png, "PNG"); });
                m_icons.requestIconPng(key, 22, 22, this, [&](const QByteArray &png, const QString &) { small.loadFromData(png, "PNG"); done = true; });
                QTRY_VERIFY(done);
                QVERIFY2(!big.isNull() && !small.isNull(), qPrintable(key));
                const int x = 20 + 130 * i;
                p.drawPixmap(x + 12, 16, theme::forDarkTheme(big));
                p.drawPixmap(x + 49, 124, theme::forDarkTheme(small));
                p.drawText(QRect(x, 156, 120, 20), Qt::AlignCenter, sheet[i]);
            }
            p.end();
            img.save(qEnvironmentVariable("OBC_SHADER_GRAB_DIR") + QStringLiteral("/icons-contact-sheet.png"));
        }

        // The catalogue lists the classic shaders for V3 only, and so does the panel (the rule of
        // every kind, ui/property-editors.md §10.1): a V4 scene's panel has only the one the
        // catalogue lists for every engine, and the renderer shaders (V4 materials, SKA§34.4), which the
        // catalogue lists among the shader groups (PLUGINTYPE_SHADER).
        dock.setRenderEngine(QStringLiteral("V4"));
        QVERIFY(names(g).contains(QStringLiteral("Multi Texture")));
        QVERIFY(names(g).contains(QStringLiteral("Particle System")));
        QVERIFY(!names(g).contains(QStringLiteral("SoftMask")));
        for (int i = 0; i < g->count(); ++i)
            QVERIFY2(g->item(i)->text() == QLatin1String("Multi Texture")
                         || g->item(i)->data(PluginsDock::PluginKindRole).toInt() == int(PluginInfo::Kind::RendererShader),
                     qPrintable(g->item(i)->text()));
        dock.setRenderEngine(QString());
        QVERIFY(names(g).contains(QStringLiteral("SoftMask")));
        // "All" lists them between the other kinds; renderer shaders (ParticleSystem) are Modern only.
        kind->setCurrentIndex(0);
        QVERIFY(tile(g, QStringLiteral("BUILT_IN*SHADER*SoftMask")));
        auto hasRendererShader = [&] {
            for (int i = 0; i < g->count(); ++i)
                if (g->item(i)->data(PluginsDock::PluginKindRole).toInt() == int(PluginInfo::Kind::RendererShader))
                    return true;
            return false;
        };
        dock.setRenderEngine(QStringLiteral("V3"));
        QVERIFY(!hasRendererShader());
        dock.setRenderEngine(QString());
    }

    // Session: add, replace, undo / redo, delete; the row's item learns the class.
    void addReplaceUndoDelete()
    {
        const int c = container(QStringLiteral("sh_a"));
        QVERIFY(!shaderItem(c));
        const int undo0 = m_session->undoState().position;
        m_session->addProperty({c}, PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*SoftMask")));
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*SoftMask").arg(c));
        QCOMPARE(sync(cmd::loc(c) + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("1"));
        QVERIFY(shaderItem(c));
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("SoftMask"));
        QCOMPARE(m_model->shaderClass(c), QStringLiteral("SoftMask"));
        QCOMPARE(m_session->undoState().position, undo0 + 1);
        QCOMPARE(m_session->undoState().undoLabel().section(u' ', -2), QStringLiteral("Add SoftMask"));

        // One shader per container: the second replaces the first (PSH§2.5 [V]).
        m_session->addProperty({c}, PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*FilterBlur")));
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*FilterBlur").arg(c));
        int count = 0;
        for (const TreeItem &i : m_model->row(c)->items)
            count += i.isShader();
        QCOMPARE(count, 1);
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("FilterBlur"));

        m_session->undo();
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*SoftMask").arg(c));
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("SoftMask"));
        m_session->undo();
        settle();
        QCOMPARE(shaderOf(c), QString());
        QVERIFY(!shaderItem(c));
        QCOMPARE(m_model->shaderClass(c), QString());
        m_session->redo();
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*SoftMask").arg(c));
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("SoftMask"));
        m_session->redo();
        settle();
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("FilterBlur"));

        // Removal: `#c*SHADER DELETE` (P-14), undoable.
        m_session->deleteProperty(c, *shaderItem(c));
        settle();
        QCOMPARE(shaderOf(c), QString());
        QCOMPARE(sync(cmd::loc(c) + QStringLiteral("*SHADER*ACTIVE GET")), QStringLiteral("0"));
        QVERIFY(!shaderItem(c));
        QCOMPARE(m_session->undoState().undoLabel().section(u' ', -2), QStringLiteral("Delete SHADER"));
        m_session->undo();
        settle();
        QCOMPARE(shaderItem(c) ? shaderItem(c)->cls : QString(), QStringLiteral("FilterBlur"));

        // The icon copies to another container (P-03).
        const int d = container(QStringLiteral("sh_b"));
        m_session->copyProperty(c, *shaderItem(c), d);
        settle();
        QCOMPARE(shaderOf(d), QStringLiteral("#%1*SHADER*FilterBlur").arg(d));
        QCOMPARE(shaderItem(d) ? shaderItem(d)->cls : QString(), QStringLiteral("FilterBlur"));

        // A V4 scene accepts a classic shader as the original does (no effect there, PSH intro).
        sync(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        const int v4 = container(QStringLiteral("sh_v4"));
        m_session->addProperty({v4}, PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*SoftMask")));
        settle();
        QCOMPARE(shaderOf(v4), QStringLiteral("#%1*SHADER*SoftMask").arg(v4));
        QCOMPARE(shaderItem(v4) ? shaderItem(v4)->cls : QString(), QStringLiteral("SoftMask"));
        sync(m_scene + QStringLiteral("*RENDERENGINE_VERSION SET V3"));
    }

    // The tree dock: drops from the panel, the overlay, the row's icon, the icon's menu.
    void treeDock()
    {
        const int c = container(QStringLiteral("sh_tree"));
        EngineIconCache icons(&m_icons);
        SceneTreeDock dock(m_session.get(), m_model.get(), &icons);
        dock.resize(520, 600);
        dock.overlay()->setCatalog(m_catalog);
        dock.overlay()->setRenderEngine(QStringLiteral("V3"));
        dock.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dock));
        SceneTreeView *view = dock.view();
        auto *delegate = qobject_cast<SceneTreeDelegate *>(view->itemDelegate());
        QVERIFY(delegate);
        auto layoutOf = [&](int h) {
            QStyleOptionViewItem opt;
            opt.initFrom(view);
            opt.rect = view->visualRect(m_model->indexForHandle(h));
            opt.fontMetrics = view->fontMetrics();
            return delegate->layout(opt, m_model->indexForHandle(h));
        };

        // A shader tile dropped on the row's name.
        QVERIFY(m_model->indexForHandle(c).isValid());
        std::unique_ptr<QMimeData> mime(pluginMime(QStringLiteral("BUILT_IN*SHADER*SoftMask"), QStringLiteral("SoftMask")));
        QVERIFY(dragDrop(view->viewport(), mime.get(), layoutOf(c).name.center()));
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*SoftMask").arg(c));
        QVERIFY(shaderItem(c));
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("SoftMask"));

        // The row shows the class's bundle icon.
        const QList<TreeItem> shown = m_model->row(c)->shownItems();
        int at = -1;
        for (int i = 0; i < shown.size(); ++i)
            if (shown[i].isShader())
                at = i;
        QVERIFY(at >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(!icons.get(QStringLiteral("BUILT_IN*SHADER*SoftMask")).isNull(), 5000);
        QCOMPARE(delegate->iconFor(shown[at], 22).toImage(), icons.get(QStringLiteral("BUILT_IN*SHADER*SoftMask")).toImage());
        QTRY_VERIFY_WITH_TIMEOUT(!icons.get(QStringLiteral("BUILT_IN*SHADER*FilterBlur")).isNull(), 5000);
        QVERIFY(icons.get(QStringLiteral("BUILT_IN*SHADER*FilterBlur")).toImage() != icons.get(QStringLiteral("BUILT_IN*SHADER*SoftMask")).toImage());

        // A click on the icon asks for its property page; a right click for its menu.
        const QPoint iconPos = layoutOf(c).icons.value(at).center();
        QCOMPARE(int(view->hitTest(iconPos).zone), int(SceneTreeView::Zone::Icon));
        QSignalSpy clicked(&dock, &SceneTreeDock::propertyClicked);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier, iconPos);
        QCOMPARE(clicked.count(), 1);
        QCOMPARE(clicked.first().at(0).toInt(), c);
        QVERIFY(clicked.first().at(1).value<TreeItem>().isShader());
        QSignalSpy menuAsked(view, &SceneTreeView::contextMenuForProperty);
        QSignalSpy rowMenuAsked(view, &SceneTreeView::contextMenuForRow);
        QVERIFY(QObject::disconnect(view, &SceneTreeView::contextMenuForProperty, &dock, nullptr)); // no modal menu in the test
        QVERIFY(QObject::disconnect(view, &SceneTreeView::contextMenuForRow, &dock, nullptr));
        QContextMenuEvent ce(QContextMenuEvent::Mouse, iconPos, view->viewport()->mapToGlobal(iconPos));
        QApplication::sendEvent(view->viewport(), &ce);
        QCOMPARE(menuAsked.count(), 1);
        QCOMPARE(rowMenuAsked.count(), 0);
        QCOMPARE(menuAsked.first().at(1).value<TreeItem>().cls, QStringLiteral("SoftMask"));
        const QPoint namePos = layoutOf(c).name.center();
        QContextMenuEvent ce2(QContextMenuEvent::Mouse, namePos, view->viewport()->mapToGlobal(namePos));
        QApplication::sendEvent(view->viewport(), &ce2);
        QCOMPARE(rowMenuAsked.count(), 1);
        // The transformation icon has no menu of its own: the row's.
        const QPoint trPos = layoutOf(c).icons.value(0).center();
        QContextMenuEvent ce3(QContextMenuEvent::Mouse, trPos, view->viewport()->mapToGlobal(trPos));
        QApplication::sendEvent(view->viewport(), &ce3);
        QCOMPARE(menuAsked.count(), 1);
        QCOMPARE(rowMenuAsked.count(), 2);

        QMenu menu;
        dock.propertyMenu(&menu, c, *shaderItem(c));
        QCOMPARE(menu.actions().size(), 1);
        QCOMPARE(menu.actions().first()->text(), QStringLiteral("Delete SoftMask"));
        QMenu none;
        dock.propertyMenu(&none, c, m_model->row(c)->items.first()); // the transformation
        QVERIFY(none.isEmpty());

        // A second shader dropped on the same row replaces the first.
        mime.reset(pluginMime(QStringLiteral("BUILT_IN*SHADER*FilterBlur"), QStringLiteral("Blur")));
        QVERIFY(dragDrop(view->viewport(), mime.get(), layoutOf(c).name.center()));
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*FilterBlur").arg(c));
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("FilterBlur"));
        QCOMPARE(delegate->iconFor(*shaderItem(c), 22).toImage(), icons.get(QStringLiteral("BUILT_IN*SHADER*FilterBlur")).toImage());
        m_session->undo();
        settle();
        QCOMPARE(shaderItem(c)->cls, QStringLiteral("SoftMask"));

        // The menu's action deletes it.
        menu.actions().first()->trigger();
        settle();
        QCOMPARE(shaderOf(c), QString());
        QVERIFY(!shaderItem(c));

        // The Plug-in Overlay lists the shaders and adds the chosen one to its targets.
        dock.showOverlay({c});
        dock.overlay()->setSearchText(QStringLiteral("softmask"));
        QVERIFY(dock.overlay()->chooseCurrent());
        settle();
        QCOMPARE(shaderOf(c), QStringLiteral("#%1*SHADER*SoftMask").arg(c));

        // Dropped on the empty tree: a new container named after the plugin (OBC rule, ui §3.5).
        const int before = m_model->containerCount();
        mime.reset(pluginMime(QStringLiteral("BUILT_IN*SHADER*FilterColorBalance"), QStringLiteral("Color Balance")));
        QVERIFY(dragDrop(view->viewport(), mime.get(), QPoint(view->viewport()->width() / 2, view->viewport()->height() - 8)));
        settle();
        QCOMPARE(m_model->containerCount(), before + 1);
        const SceneTreeRow last = m_model->rows().last();
        QCOMPARE(last.name, QStringLiteral("Color_Balance")); // a space in a name is stored as `_`
        QCOMPARE(shaderOf(last.handle), QStringLiteral("#%1*SHADER*FilterColorBalance").arg(last.handle));
        QCOMPARE(shaderItem(last.handle) ? shaderItem(last.handle)->cls : QString(), QStringLiteral("FilterColorBalance"));

        if (qEnvironmentVariableIsSet("OBC_SHADER_GRAB_DIR")) {
            m_session->addProperty({c}, PropertySource::fromId(QStringLiteral("BUILT_IN*SHADER*FilterBlur")));
            settle();
            QTRY_VERIFY_WITH_TIMEOUT(!icons.get(QStringLiteral("BUILT_IN*SHADER*FilterColorBalance")).isNull(), 5000);
            QTest::qWait(200);
            dock.grab().save(qEnvironmentVariable("OBC_SHADER_GRAB_DIR") + QStringLiteral("/tree-shader-icons.png"));
        }
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("obc-test"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_shader_editor"));
    TstShaderEditor t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_shader_editor.moc"
