#include "PropertyPanels.h"

#include "EngineController.h"
#include "Theme.h"
#include "TreeIcons.h"
#include "DragMime.h"
#include "Widgets.h"
#include "assets/ServerTreeModel.h"
#include "engine/CommandBackend.h"
#include "gh/GhRecords.h"
#include "model/MediaAssets.h"
#include "props/EditorForm.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"
#include "model/TreeCommands.h"
#include "props/PropWidgets.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDragEnterEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QLineEdit>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc {

using namespace obc::props;

namespace {

bool panelActive(QWidget *w)
{
    return w->isVisible() && w->window() && w->window()->isActiveWindow();
}

void repolish(QWidget *w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
}

QScrollArea *makeScroll(QWidget *parent)
{
    auto *s = new QScrollArea(parent);
    s->setObjectName(QStringLiteral("propertyScroll"));
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return s;
}

QToolButton *rowButton(QWidget *parent, const QString &icon, const QString &tip, bool checkable = true)
{
    QToolButton *b = ui::toolButton(parent, icon, tip, checkable, 14);
    b->setObjectName(QStringLiteral("rowButton"));
    return b;
}

// An image zone of Global Settings (ui/global-media-assets.md GMA§2.6): images from the
// Asset View as any image slot, and the Live / Clip / GFX channels of the Plugins panel
// (`BUILT_IN*IMAGE*LIVE1` …).
class ZoneSlot : public ui::AssetSlot
{
public:
    using ui::AssetSlot::AssetSlot;
    std::function<void(const QString &id)> onMediaAsset;
    // The zone shows a GFX channel (gfx-channels.md GFX§8.6): a scene from the Asset View dropped
    // here becomes that channel's scene.
    std::function<bool()> showsGfx;
    std::function<void(const QString &uuid)> onScene;

protected:
    static QString mediaAsset(const QMimeData *m) { return mediaChannel(m, true); }
    QString scene(const QMimeData *m) const
    {
        if (!showsGfx || !showsGfx() || !m || !m->hasFormat(QString::fromLatin1(kAssetMimeType)))
            return {};
        for (const DraggedAsset &a : decodeDraggedAssets(m->data(QString::fromLatin1(kAssetMimeType))))
            if (a.type == gh::ObjectType::Scene)
                return a.id.toEngineString();
        return {};
    }
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        if (!mediaAsset(e->mimeData()).isEmpty() || !scene(e->mimeData()).isEmpty()) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            return;
        }
        ui::AssetSlot::dragEnterEvent(e);
    }
    void dragMoveEvent(QDragMoveEvent *e) override
    {
        if (!mediaAsset(e->mimeData()).isEmpty() || !scene(e->mimeData()).isEmpty()) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            return;
        }
        ui::AssetSlot::dragMoveEvent(e);
    }
    void dropEvent(QDropEvent *e) override
    {
        if (const QString uuid = scene(e->mimeData()); !uuid.isEmpty()) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            if (onScene)
                onScene(uuid);
            return;
        }
        const QString id = mediaAsset(e->mimeData());
        if (!id.isEmpty()) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            if (onMediaAsset)
                onMediaAsset(id);
            return;
        }
        ui::AssetSlot::dropEvent(e);
    }
};

// One zone row: the drop zone with the image's or channel's name, an Active check box and a
// clear button; every edit one undo step on the property location (GMA§6.7).
void addImageZone(ui::EditorForm *f, const QString &zone, const QString &label)
{
    PropertyModel *m = f->model();
    const QString imageKey = zone + QStringLiteral("*IMAGE*IMAGE"), nameKey = zone + QStringLiteral("*IMAGE*NAME"),
                  activeKey = zone + QStringLiteral("*IMAGE*ACTIVE");
    auto *row = new QWidget(f);
    row->setObjectName(QStringLiteral("imageZone_") + zone);
    auto *hl = new QHBoxLayout(row);
    hl->setContentsMargins(0, 0, 0, 0);
    auto *slot = new ZoneSlot(ui::AssetSlot::Accept::Image, row);
    slot->setObjectName(QStringLiteral("zoneSlot"));
    slot->setToolTip(QObject::tr("Drop an image from the Asset View or a Live, Clip or GFX channel from the Plugins panel; "
                                 "while it shows a GFX channel, a scene from the Asset View becomes that channel's scene"));
    hl->addWidget(slot);
    auto *col = new QVBoxLayout;
    auto *active = new QCheckBox(QObject::tr("Active"), row);
    active->setObjectName(QStringLiteral("zoneActive"));
    active->setToolTip(QObject::tr("Show the %1 image full screen").arg(label));
    col->addWidget(active);
    QToolButton *clear = ui::toolButton(row, QStringLiteral("trash"), QObject::tr("Remove the image"), false, 14);
    clear->setObjectName(QStringLiteral("zoneClear"));
    col->addWidget(clear);
    col->addStretch(1);
    hl->addLayout(col);
    hl->addStretch(1);
    QObject::connect(slot, &ui::AssetSlot::assetDropped, row, [m, imageKey](const QString &uuid, const QString &name) {
        AssetRef a;
        a.uuid = uuid;
        a.name = name;
        m->commit(imageKey, QVariant::fromValue(a));
    });
    slot->onMediaAsset = [m, imageKey](const QString &id) { m->commit(imageKey, id); };
    // A GFX channel in the zone (GFX§8.6): its scene is set by dropping a scene on the zone and
    // shown under the channel's name.
    auto gfxOfZone = [m, nameKey]() -> int {
        const int n = media::liveChannelOf(m->value(nameKey).value.toString().trimmed());
        return media::isGfx(n) ? n : 0;
    };
    slot->showsGfx = [gfxOfZone] { return gfxOfZone() > 0; };
    slot->onScene = [m, gfxOfZone](const QString &uuid) {
        const QString S = m->targets().value(0).scene;
        if (const int n = gfxOfZone(); n && !S.isEmpty()) {
            const QString loc = media::channelLocation(S, n);
            m->runBracket(QObject::tr("Scene"), {loc}, {loc + QStringLiteral(" SET_OBJECT ") + uuid});
        }
    };
    auto remove = [m, imageKey] { m->commit(imageKey, QVariant::fromValue(AssetRef{})); };
    QObject::connect(slot, &ui::AssetSlot::clearRequested, row, remove);
    QObject::connect(clear, &QToolButton::clicked, row, remove);
    QObject::connect(active, &QCheckBox::clicked, row, [m, activeKey](bool on) { m->commit(activeKey, on); });
    f->addWidgetRow(label, row);
    f->onUpdate([m, slot, active, clear, imageKey, nameKey, activeKey, gfxOfZone] {
        const AssetRef a = m->value(imageKey).value.value<AssetRef>();
        const QString name = m->value(nameKey).value.toString().trimmed();
        const bool empty = a.isEmpty() || name == QLatin1String("<texture>");
        const bool media = !empty && a.object.contains(QLatin1String("*#"));
        slot->setContent(empty ? QString() : name.isEmpty() ? a.object : name, media ? QObject::tr("Media asset") : QString());
        const int gfx = empty ? 0 : gfxOfZone();
        const QString S = m->targets().value(0).scene;
        if (gfx && !S.isEmpty() && m->link()) {
            // The GFX channel's scene under its name (GET_OBJECT, then the scene's NAME).
            QPointer<ZoneSlot> guard(slot);
            const QString channelName = name;
            m->link()->send(media::channelLocation(S, gfx) + QStringLiteral(" GET_OBJECT"), slot, [m, guard, channelName](const EngineReply &r) {
                const QString h = r.ok() ? r.payload.trimmed() : QString();
                if (!guard)
                    return;
                if (!h.startsWith(u'#')) {
                    guard->setContent(channelName, QObject::tr("No scene: drop one from the Asset View"));
                    return;
                }
                m->link()->send(h + QStringLiteral("*NAME GET"), guard, [guard, channelName](const EngineReply &n) {
                    if (guard)
                        guard->setContent(channelName, QObject::tr("Scene: %1").arg(n.ok() ? n.payload.trimmed() : QString()));
                });
            });
        }
        if (!empty)
            slot->setThumbnailKey(a.object);
        slot->setAssetRef(empty ? QString() : a.uuid.isEmpty() ? a.object : a.uuid);
        clear->setEnabled(!empty);
        const QSignalBlocker block(active);
        active->setChecked(m->value(activeKey).value.toBool());
    });
}

QList<FieldDef> sceneFieldsFor(const QStringList &keys)
{
    QList<FieldDef> out;
    for (const FieldDef &f : sceneSettingsFields())
        if (keys.contains(f.key))
            out << f;
    return out;
}

// Sends one REMEMBER bracket (property-commands.md §2.1) and refreshes the
// undo stack display.
void bracket(EngineController *e, const QStringList &locs, const QString &label, const QStringList &cmds)
{
    CommandBackend *link = e->link();
    link->send(cmd::rememberStart(locs, label));
    for (const QString &c : cmds)
        link->post(c);
    link->post(cmd::rememberEnd());
    e->session()->refreshUndoStack();
}

} // namespace

// ===========================================================================
// Container tab

ContainerPanel::ContainerPanel(ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    auto *column = new QWidget(this);
    column->setObjectName(QStringLiteral("propertyColumn"));
    column->setAttribute(Qt::WA_StyledBackground, true);
    column->setFixedWidth(80);
    auto *cl = new QVBoxLayout(column);
    cl->setContentsMargins(4, 6, 4, 6);
    cl->setSpacing(4);
    m_sel = new QLabel(tr("0 sel."), column);
    m_sel->setObjectName(QStringLiteral("selectionCount"));
    m_sel->setAlignment(Qt::AlignCenter);
    cl->addWidget(m_sel);
    auto *toggles = new QHBoxLayout;
    toggles->setContentsMargins(0, 0, 0, 0);
    m_eye = ui::toolButton(column, QStringLiteral("eye"), tr("Show / hide the selected containers"));
    m_lock = ui::toolButton(column, QStringLiteral("lock-open"), tr("Lock / unlock the selected containers"));
    toggles->addStretch(1);
    toggles->addWidget(m_eye);
    toggles->addWidget(m_lock);
    toggles->addStretch(1);
    cl->addLayout(toggles);
    m_eye->hide();
    m_lock->hide();
    connect(m_eye, &QToolButton::clicked, this, [this] { emit visibilityToggled(!m_active); });
    connect(m_lock, &QToolButton::clicked, this, [this] { emit lockToggled(!m_locked); });
    m_iconHost = new QWidget(column);
    m_iconLayout = new QVBoxLayout(m_iconHost);
    m_iconLayout->setContentsMargins(0, 8, 0, 0);
    m_iconLayout->setSpacing(4);
    cl->addWidget(m_iconHost);
    cl->addStretch(1);
    lay->addWidget(column);

    auto *body = new QWidget(this);
    body->setObjectName(QStringLiteral("propertyBody"));
    body->setAttribute(Qt::WA_StyledBackground, true);
    auto *bl = new QVBoxLayout(body);
    bl->setContentsMargins(8, 6, 6, 6);
    m_placeholder = ui::placeholder(tr("Select a container in the Scene Tree to edit its properties."), body);
    m_placeholder->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    bl->addWidget(m_placeholder);
    m_scroll = makeScroll(body);
    m_scroll->hide();
    bl->addWidget(m_scroll, 1);
    lay->addWidget(body, 1);

    m_refresher = new PropertyRefresher(ctx.engine->link(), this);
    m_refresher->setCanPoll([this] { return panelActive(this) && m_page && !m_page->isBusy(); });
    connect(m_refresher, &PropertyRefresher::refreshRequested, this, &ContainerPanel::onRefresh);
    if (ctx.icons)
        connect(ctx.icons, &EngineIconCache::updated, this, &ContainerPanel::rebuildColumn);
}

void ContainerPanel::setSelectionCount(int n)
{
    m_sel->setText(tr("%1 sel.").arg(n));
}

void ContainerPanel::setSelectionToggles(bool visible, bool allActive, bool allLocked)
{
    m_active = allActive;
    m_locked = allLocked;
    m_eye->setVisible(visible);
    m_lock->setVisible(visible);
    m_eye->setIcon(theme::icon(allActive ? QStringLiteral("eye") : QStringLiteral("eye-off")));
    m_lock->setIcon(theme::icon(allLocked ? QStringLiteral("lock") : QStringLiteral("lock-open")));
}

void ContainerPanel::setSelection(const QList<int> &handles)
{
    if (handles == m_selection && !m_data.isEmpty())
        return;
    m_selection = handles;
    m_refresher->setPolling(!handles.isEmpty());
    readSelection();
}

void ContainerPanel::treeRefreshed()
{
    // Properties may have been added or removed (no broadcast for that).
    if (!m_selection.isEmpty())
        readSelection();
}

void ContainerPanel::notifyUndoRedo(const QString &payload)
{
    m_refresher->notifyUndoRedo(payload);
}

QString ContainerPanel::suffixOf(const ContainerData::Property &p) const
{
    const qsizetype star = p.location.indexOf(u'*');
    return star < 0 ? QString() : p.location.mid(star + 1);
}

const ContainerData::Property *ContainerPanel::primaryProperty(const QString &suffix) const
{
    if (m_selection.isEmpty())
        return nullptr;
    auto it = m_data.constFind(m_selection.first());
    if (it == m_data.constEnd())
        return nullptr;
    for (const ContainerData::Property &p : it->properties)
        if (suffixOf(p) == suffix)
            return &p;
    return nullptr;
}

QList<ContainerData::Property> ContainerPanel::properties() const
{
    if (m_selection.isEmpty())
        return {};
    QList<ContainerData::Property> out;
    for (const ContainerData::Property &p : m_data.value(m_selection.first()).properties)
        if (!ContainerData::hiddenInEditor(p))
            out.append(p);
    return out;
}

props::EditorKind ContainerPanel::currentKind() const
{
    return m_page ? m_page->kind() : EditorKind::None;
}

void ContainerPanel::readSelection()
{
    const int gen = ++m_gen;
    CommandBackend *link = m_ctx.engine->link();
    if (m_selection.isEmpty()) {
        m_data.clear();
        m_dots.clear();
        m_loading = false;
        rebuildColumn();
        if (m_page)
            m_page->deleteLater();
        m_scroll->hide();
        m_placeholder->show();
        m_pageKey.clear();
        m_refresher->setWatched({}, {});
        emit editorChanged();
        return;
    }
    m_loading = true;
    auto pending = std::make_shared<int>(int(m_selection.size()));
    auto data = std::make_shared<QHash<int, ContainerData>>();
    for (int h : std::as_const(m_selection)) {
        // `DATA_EX GET 0`: the property list that drives the icon column (P§4.1).
        link->send(cmd::loc(h) + QStringLiteral("*DATA_EX GET 0"), this, [this, gen, h, pending, data](const EngineReply &r) {
            if (gen != m_gen)
                return;
            if (r.ok()) {
                ContainerData d = parseDataEx(r.payload, false);
                if (d.valid)
                    data->insert(h, d);
            }
            if (--*pending > 0)
                return;
            m_data = *data;
            m_loading = false;
            rebuildColumn();
            choosePage();
            readDots();
        });
    }
}

void ContainerPanel::rebuildColumn()
{
    while (QLayoutItem *it = m_iconLayout->takeAt(0)) {
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }
    m_dotWidgets.clear();
    m_iconButtons.clear();
    if (m_selection.isEmpty())
        return;
    const SceneTreeRow *row = m_ctx.engine->sceneTree()->row(m_selection.first());
    const QList<TreeItem> rowItems = row ? row->items : QList<TreeItem>{};
    for (const ContainerData::Property &p : properties()) {
        const QString suffix = suffixOf(p);
        auto *w = new QWidget(m_iconHost);
        auto *h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(2);
        if (p.kind == QLatin1String("TRANSFORMATION")) {
            h->addSpacing(14);
        } else {
            auto *dot = new ui::OnOffDot(w);
            dot->setOn(m_dots.value(suffix, true));
            dot->setVisible(m_dots.contains(suffix));
            m_dotWidgets.insert(suffix, dot);
            connect(dot, &ui::OnOffDot::toggled, this, [this, suffix](bool on) { toggleDot(suffix, on); });
            h->addWidget(dot);
        }
        auto *b = new QToolButton(w);
        b->setObjectName(QStringLiteral("propertyIcon"));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setIconSize(QSize(36, 36));
        b->setFixedSize(44, 44);
        const TreeItem item = iconItemFor(p, rowItems);
        QIcon icon;
        if (p.kind == QLatin1String("TRANSFORMATION")) {
            icon = theme::icon(p.typeId == QLatin1String("BoxTransformation") ? QStringLiteral("bounding-box")
                                                                             : QStringLiteral("axes"));
        } else {
            const QPixmap pm = m_ctx.icons ? m_ctx.icons->get(EngineIconCache::keyFor(item)) : QPixmap();
            icon = pm.isNull() ? theme::icon(EngineIconCache::fallbackFor(item)) : QIcon(pm);
        }
        b->setIcon(icon);
        const EditorKind k = classify(p);
        QString tip = k == EditorKind::GeometryPlugin || k == EditorKind::FunctionPlugin || k == EditorKind::ShaderPlugin ? p.typeId.section(u'*', -1)
                                                                                        : editorKindName(k);
        if (k == EditorKind::None)
            tip = p.typeId;
        b->setToolTip(tip);
        b->setChecked(suffix == m_suffix);
        connect(b, &QToolButton::clicked, this, [this, suffix] {
            m_suffix = suffix;
            choosePage();
        });
        m_iconButtons.insert(suffix, b);
        h->addWidget(b);
        h->addStretch(1);
        m_iconLayout->addWidget(w);
    }
}

void ContainerPanel::readDots()
{
    const int gen = m_gen;
    CommandBackend *link = m_ctx.engine->link();
    for (const ContainerData::Property &p : properties()) {
        if (p.kind == QLatin1String("TRANSFORMATION"))
            continue;
        const QString suffix = suffixOf(p);
        const bool alpha = p.kind == QLatin1String("ALPHA");
        link->send(p.location + QStringLiteral("*ACTIVE GET"), this, [this, gen, suffix, alpha](const EngineReply &r) {
            if (gen != m_gen)
                return;
            ui::OnOffDot *dot = m_dotWidgets.value(suffix);
            if (!r.ok()) {
                m_dots.remove(suffix); // e.g. the classic material has no ACTIVE
                if (dot)
                    dot->hide();
                return;
            }
            bool on = r.trimmed() != QLatin1String("0");
            if (alpha)
                on = !on; // ALPHA*ACTIVE reads back inverted (P§4.2, M4-G4)
            m_dots.insert(suffix, on);
            if (dot) {
                dot->setOn(on);
                dot->show();
            }
        });
    }
}

bool ContainerPanel::dotState(const QString &path, bool *known) const
{
    if (known)
        *known = m_dots.contains(path);
    return m_dots.value(path, false);
}

void ContainerPanel::toggleDot(const QString &path, bool on)
{
    const ContainerData::Property *p = primaryProperty(path);
    if (!p)
        return;
    // SET 1 switches on for every kind, ALPHA included (only its read is inverted).
    bracket(m_ctx.engine, {p->location}, activationLabel(*p, on),
            {p->location + QStringLiteral("*ACTIVE SET ") + (on ? u'1' : u'0')});
    m_dots.insert(path, on);
    if (auto *dot = m_dotWidgets.value(path))
        dot->setOn(on);
    readDots();
}

void ContainerPanel::showProperty(int handle, const TreeItem &item)
{
    QString suffix = item.propertyPath();
    if (item.kind == TreeItem::Kind::Transformation || suffix.isEmpty())
        suffix = QStringLiteral("TRANSFORMATION");
    m_suffix = suffix;
    if (!m_selection.isEmpty() && m_selection.first() == handle && !m_loading)
        choosePage();
    // Otherwise the selection change that follows the click picks it up.
}

bool ContainerPanel::openProperty(const QString &path)
{
    if (!primaryProperty(path))
        return false;
    m_suffix = path;
    choosePage();
    return true;
}

bool ContainerPanel::showPageForPicture(const QString &path, EditorKind kind, const QString &typeId)
{
    if (m_selection.isEmpty())
        return false;
    releaseSubscenePage();
    const QString c = cmd::loc(m_selection.first());
    const QList<Target> targets{{m_ctx.engine->sceneHandle(), c, c + u'*' + path}};
    ui::EditorPage *page = ui::createEditorPage(m_ctx, kind, targets, typeId);
    if (page->model()) {
        page->model()->setPictureMode(true);
        if (page->form())
            page->form()->updateFromModel();
    }
    m_placeholder->hide();
    m_scroll->show();
    m_scroll->setWidget(page); // deletes the previous page
    m_page = page;
    m_pageKey.clear(); // the next buildPage() makes the real page again
    emit editorChanged();
    return true;
}

void ContainerPanel::choosePage()
{
    // Keep the editor kind when the new primary has it, else Transformation (ui §1.2).
    if (!primaryProperty(m_suffix))
        m_suffix = QStringLiteral("TRANSFORMATION");
    for (auto it = m_iconButtons.constBegin(); it != m_iconButtons.constEnd(); ++it)
        it.value()->setChecked(it.key() == m_suffix);
    buildPage();
}

void ContainerPanel::buildPage()
{
    const ContainerData::Property *pp = primaryProperty(m_suffix);
    if (!pp) {
        releaseSubscenePage();
        if (m_page)
            m_page->deleteLater();
        m_pageKey.clear();
        return;
    }
    const ContainerData::Property primary = *pp;
    const EditorKind kind = classify(primary);
    const QString scene = m_ctx.engine->sceneHandle();
    QList<Target> targets;
    QStringList containers;
    for (int h : std::as_const(m_selection)) {
        for (const ContainerData::Property &p : m_data.value(h).properties) {
            if (suffixOf(p) != m_suffix)
                continue;
            // Several containers: only those with the same kind of object.
            if (p.typeId != primary.typeId && kind != EditorKind::Transformation)
                continue;
            targets.append({scene, cmd::loc(h), p.location});
            containers << cmd::loc(h);
        }
    }
    QStringList objs;
    for (const Target &t : targets)
        objs << t.object;
    const QString key = m_suffix + u'|' + primary.typeId + u'|' + objs.join(u' ');
    m_placeholder->hide();
    m_scroll->show();
    if (key == m_pageKey && m_page) {
        m_page->refresh(false);
        return;
    }
    m_pageKey = key;
    ui::EditorPage *page = nullptr;
    const bool plugin = kind == EditorKind::GeometryPlugin || kind == EditorKind::FunctionPlugin || kind == EditorKind::ShaderPlugin;
    if (primary.kind == QLatin1String("SUBSCENE") && m_subscenePage && targets.size() == 1) {
        // The shared Subscene page (ui/editor-m6.md §4.2), pointed at this container.
        if (m_subsceneHost)
            m_subsceneHost(m_selection.first());
        if (m_scroll->widget() != m_subscenePage)
            m_scroll->setWidget(m_subscenePage); // deletes the previous page
        m_subscenePage->show();
        m_page = nullptr;
        m_refresher->setWatched(containers, objs);
        emit editorChanged();
        return;
    }
    releaseSubscenePage();
    if ((plugin || kind == EditorKind::Script) && targets.size() > 1) {
        // Not offered with several containers (ui §1.3).
        auto *w = new QWidget;
        auto *l = new QVBoxLayout(w);
        l->addWidget(ui::placeholder(tr("Select a single container to edit %1.").arg(primary.typeId.section(u'*', -1)), w));
        l->addStretch(1);
        m_scroll->setWidget(w);
        m_page = nullptr;
        m_refresher->setWatched(containers, objs);
        emit editorChanged();
        return;
    }
    page = ui::createEditorPage(m_ctx, kind, targets, plugin ? pluginIdOf(primary) : primary.typeId);
    if (plugin)
        help::setHelpId(page, help::pluginAnchor(pluginIdOf(primary))); // its entry of the plugin reference
    else if (const QString anchor = help::propertyPageAnchor(editorKindName(kind)); !anchor.isEmpty())
        help::setHelpId(page, anchor); // F1 on the page opens its section of the manual
    connect(page, &ui::EditorPage::statusMessage, this, &ContainerPanel::statusMessage);
    m_scroll->setWidget(page); // deletes the previous page
    m_page = page;
    m_refresher->setWatched(containers, page->watchedObjects());
    emit editorChanged();
}

void ContainerPanel::setSubscenePage(QWidget *page, std::function<void(int)> setHost)
{
    m_subscenePage = page;
    m_subsceneHost = std::move(setHost);
    page->hide();
    page->setParent(this);
}

void ContainerPanel::releaseSubscenePage()
{
    if (m_subscenePage && m_scroll->widget() == m_subscenePage) {
        m_scroll->takeWidget();
        m_subscenePage->hide();
        m_subscenePage->setParent(this);
        m_pageKey.clear();
    }
}

void ContainerPanel::onRefresh(bool poll)
{
    if (m_page)
        m_page->refresh(poll);
    if (!poll || (++m_pollCount % 4) == 0)
        readDots();
}

// ===========================================================================
// Camera tab

CameraPanel::CameraPanel(ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    setObjectName(QStringLiteral("propertyBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    help::setHelpId(this, help::id::EditorPropsCamera);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    auto *scroll = makeScroll(this);
    auto *host = new QWidget(scroll);
    m_list = new QVBoxLayout(host);
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(2);
    scroll->setWidget(host);
    lay->addWidget(scroll, 1);
    buildRows();
    m_list->addStretch(1);
    m_refresher = new PropertyRefresher(ctx.engine->link(), this);
    m_refresher->setCanPoll([this] {
        return panelActive(this) && !(m_detailForm && m_detailForm->isUserEditing())
               && !(m_detailModel && m_detailModel->isRefreshing());
    });
    connect(m_refresher, &PropertyRefresher::refreshRequested, this, &CameraPanel::refreshAll);
}

void CameraPanel::buildRows()
{
    for (int n = 1; n <= 16; ++n) {
        Row r;
        r.w = new QFrame(this);
        r.w->setObjectName(QStringLiteral("listRow"));
        r.w->setProperty("current", false);
        r.w->setAttribute(Qt::WA_StyledBackground, true);
        r.w->installEventFilter(this);
        auto *h = new QHBoxLayout(r.w);
        h->setContentsMargins(2, 1, 2, 1);
        h->setSpacing(2);
        r.chevron = rowButton(r.w, QStringLiteral("arrow-right"), tr("Show the camera's parameters"), false);
        h->addWidget(r.chevron);
        auto *num = new QLabel(QString::number(n), r.w);
        num->setObjectName(QStringLiteral("rowNumber"));
        num->setFixedWidth(18);
        h->addWidget(num);
        r.name = new QLineEdit(r.w);
        r.name->setPlaceholderText(tr("Name"));
        h->addWidget(r.name, 1);
        r.lock = rowButton(r.w, QStringLiteral("lock-open"), tr("Lock"));
        r.control = new QToolButton(r.w);
        r.control->setObjectName(QStringLiteral("rowButton"));
        r.control->setCheckable(true);
        r.control->setToolTip(tr("Control: Remote / Editor"));
        r.control->setFixedSize(46, 22);
        r.vis = rowButton(r.w, QStringLiteral("eye"), tr("Visible"));
        r.view = new QToolButton(r.w);
        r.view->setObjectName(QStringLiteral("rowButton"));
        r.view->setFixedSize(30, 22);
        r.view->setIconSize(QSize(14, 14));
        r.view->setToolTip(tr("View: Perspective / Orthogonal / Window"));
        auto *copy = rowButton(r.w, QStringLiteral("all"), tr("Copy camera"), false);
        r.paste = rowButton(r.w, QStringLiteral("import"), tr("Paste camera"), false);
        r.paste->setEnabled(false);
        for (QWidget *w : {static_cast<QWidget *>(r.lock), static_cast<QWidget *>(r.control),
                           static_cast<QWidget *>(r.vis), static_cast<QWidget *>(r.view), static_cast<QWidget *>(copy),
                           static_cast<QWidget *>(r.paste)})
            h->addWidget(w);
        auto *model = new PropertyModel(m_ctx.engine->link(), this);
        model->setFields(cameraRowFields());
        SceneSession *session = m_ctx.engine->session();
        model->setUndoStackRefresher([session] { session->refreshUndoStack(); });
        connect(model, &PropertyModel::refreshed, this, [this, n] { updateRow(n); });
        // A row edit (View toggle, name, flags) shows in the open parameters at once: the
        // View decides which of them are shown (ui §8).
        connect(model, &PropertyModel::bracketClosed, this, [this, n] {
            if (m_expanded == n && m_detailModel)
                m_detailModel->refresh();
        });
        connect(r.name, &QLineEdit::editingFinished, this, [model, r] {
            if (r.name->text() != model->value(QStringLiteral("CAMERA_NAME")).value.toString())
                model->commit(QStringLiteral("CAMERA_NAME"), r.name->text());
        });
        connect(r.lock, &QToolButton::clicked, this, [model](bool on) { model->commit(QStringLiteral("LOCK"), on); });
        connect(r.control, &QToolButton::clicked, this, [model](bool on) { model->commit(QStringLiteral("EXTERNAL"), on); });
        connect(r.vis, &QToolButton::clicked, this, [model](bool on) { model->commit(QStringLiteral("VISIBLE"), on); });
        connect(r.view, &QToolButton::clicked, this, [model] {
            const pv::EnumItems v = enums::cameraView();
            const int i = pv::enumIndex(v, model->value(QStringLiteral("VIEW")).value.toString());
            model->commit(QStringLiteral("VIEW"), v.value((i + 1) % v.size()).name);
        });
        connect(copy, &QToolButton::clicked, this, [this, n] {
            m_copied = n;
            for (Row &x : m_rows)
                x.paste->setEnabled(true);
        });
        connect(r.paste, &QToolButton::clicked, this, [this, n] { pasteCamera(n); });
        connect(r.chevron, &QToolButton::clicked, this, [this, n] { expand(m_expanded == n ? 0 : n); });
        m_list->addWidget(r.w);
        m_rows.append(r);
        m_rowModels.append(model);
    }
}

bool CameraPanel::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::MouseButtonPress) {
        for (int i = 0; i < m_rows.size(); ++i)
            if (m_rows[i].w == o) {
                // Clicking a row makes that camera current (ui §8).
                selectCamera(i + 1);
                break;
            }
    }
    return QWidget::eventFilter(o, e);
}

void CameraPanel::setScene(const QString &scene)
{
    m_scene = scene;
    for (int n = 1; n <= 16; ++n)
        m_rowModels[n - 1]->setTargets({{scene, QString(), QStringLiteral("%1*CAMERA%2").arg(scene).arg(n)}});
    const int keep = m_expanded;
    expand(0);
    if (!scene.isEmpty() && keep)
        expand(keep);
    m_refresher->setWatched({}, scene.isEmpty() ? QStringList{} : QStringList{scene});
    m_refresher->setPolling(!scene.isEmpty());
    if (!scene.isEmpty())
        refreshAll(false);
    else
        emit currentCameraChanged(0);
}

void CameraPanel::notifyUndoRedo(const QString &payload)
{
    m_refresher->notifyUndoRedo(payload);
}

void CameraPanel::updateRow(int n)
{
    Row &r = m_rows[n - 1];
    PropertyModel *m = m_rowModels[n - 1];
    if (!r.name->hasFocus())
        r.name->setText(m->value(QStringLiteral("CAMERA_NAME")).value.toString());
    const bool locked = m->value(QStringLiteral("LOCK")).value.toBool();
    r.lock->setChecked(locked);
    r.lock->setIcon(theme::icon(locked ? QStringLiteral("lock") : QStringLiteral("lock-open")));
    const bool remote = m->value(QStringLiteral("EXTERNAL")).value.toBool();
    r.control->setChecked(remote);
    r.control->setText(remote ? tr("Remote") : tr("Editor"));
    const bool vis = m->value(QStringLiteral("VISIBLE")).value.toBool();
    r.vis->setChecked(vis);
    r.vis->setIcon(theme::icon(vis ? QStringLiteral("eye") : QStringLiteral("eye-off")));
    const QString view = m->value(QStringLiteral("VIEW")).value.toString();
    // Perspective / Orthogonal / Window as icons (our own artwork, ui §8); unknown: a dash.
    const QString viewIcon = view == QLatin1String("PERSPECTIVE") ? QStringLiteral("camera-view-perspective")
                           : view == QLatin1String("ORTHOGONAL")  ? QStringLiteral("camera-view-orthogonal")
                           : view == QLatin1String("WINDOW")      ? QStringLiteral("camera-view-window")
                                                                  : QString();
    r.view->setIcon(viewIcon.isEmpty() ? QIcon() : theme::icon(viewIcon));
    r.view->setText(viewIcon.isEmpty() ? QStringLiteral("-") : QString());
    r.view->setProperty("viewIcon", viewIcon);
    r.view->setToolTip(tr("View: %1 (click to change)").arg(view.isEmpty() ? QStringLiteral("-") : view.toLower()));
}

void CameraPanel::readCurrent()
{
    if (m_scene.isEmpty())
        return;
    const QString scene = m_scene;
    m_ctx.engine->link()->send(scene + QStringLiteral("*CURRENT_CAMERA GET"), this, [this, scene](const EngineReply &r) {
        if (scene != m_scene)
            return;
        const auto n = reply::toInt(r);
        m_current = n.value_or(0);
        for (int i = 0; i < m_rows.size(); ++i) {
            m_rows[i].w->setProperty("current", i + 1 == m_current);
            repolish(m_rows[i].w);
        }
        emit currentCameraChanged(m_current);
    });
}

void CameraPanel::selectCamera(int camera)
{
    if (m_scene.isEmpty() || camera < 1 || camera > 16)
        return;
    // View state, no undo bracket ([I] ui §8); the scene editor then looks
    // through it like after a load (EDITED_OBJECTS = camera).
    m_ctx.engine->link()->post(QStringLiteral("%1*CURRENT_CAMERA SET %2").arg(m_scene).arg(camera));
    m_ctx.engine->session()->editCamera(camera);
    readCurrent();
}

void CameraPanel::pasteCamera(int camera)
{
    if (m_scene.isEmpty() || !m_copied || m_copied == camera)
        return;
    const QString dst = QStringLiteral("%1*CAMERA%2").arg(m_scene).arg(camera);
    // "copy camera data" class command [D] (P§7).
    bracket(m_ctx.engine, {dst}, tr("Paste Camera"), {dst + QStringLiteral(" SET %1*CAMERA%2").arg(m_scene).arg(m_copied)});
    refreshAll(false);
}

void CameraPanel::refreshAll(bool poll)
{
    if (m_scene.isEmpty())
        return;
    // The 16 rows (80 GETs) and the current camera every 4th poll; the
    // expanded camera every time.
    if (!poll || (m_pollCount++ % 4) == 0) {
        for (PropertyModel *m : std::as_const(m_rowModels))
            m->refresh();
        readCurrent();
    }
    if (m_detailModel && !(poll && m_detailForm && m_detailForm->isUserEditing()))
        m_detailModel->refresh();
}

void CameraPanel::expand(int camera)
{
    if (m_detailHost) {
        m_detailHost->deleteLater();
        m_detailHost = nullptr;
    }
    if (m_detailModel) {
        m_detailModel->deleteLater();
        m_detailModel = nullptr;
    }
    for (int i = 0; i < m_rows.size(); ++i)
        m_rows[i].chevron->setIcon(theme::icon(i + 1 == camera ? QStringLiteral("arrow-down") : QStringLiteral("arrow-right")));
    m_expanded = camera;
    if (!camera || m_scene.isEmpty())
        return;
    m_detailModel = new PropertyModel(m_ctx.engine->link(), this);
    m_detailModel->setFields(cameraFields());
    m_detailModel->setTargets({{m_scene, QString(), QStringLiteral("%1*CAMERA%2").arg(m_scene).arg(camera)}});
    SceneSession *session = m_ctx.engine->session();
    m_detailModel->setUndoStackRefresher([session] { session->refreshUndoStack(); });
    // A name or flag edited in the detail also shows in the row.
    PropertyModel *rowModel = m_rowModels.value(camera - 1);
    connect(m_detailModel, &PropertyModel::bracketClosed, rowModel, [rowModel] { rowModel->refresh(); });

    m_detailHost = new QWidget(this);
    m_detailHost->setObjectName(QStringLiteral("detailHost"));
    m_detailHost->setAttribute(Qt::WA_StyledBackground, true);
    auto *dl = new QVBoxLayout(m_detailHost);
    dl->setContentsMargins(18, 2, 2, 6);
    auto *form = new ui::EditorForm(m_detailModel, QStringLiteral("Camera"), m_detailHost);
    m_detailForm = form;
    dl->addWidget(form);
    PropertyModel *m = m_detailModel;
    auto view = [m] { return m->value(QStringLiteral("VIEW")).value.toString(); };
    // Window view: no parameters are shown (the original's Window parameters are not in OBC;
    // OBC: removed, user decision 2026-11-20).
    ui::Section *transform = form->beginSection(tr("Transform"));
    const QStringList xyz{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    QWidget *pos3 = form->addNumberRow(tr("Position"), {QStringLiteral("POSITION*X"), QStringLiteral("POSITION*Y"),
                                                         QStringLiteral("POSITION*Z")},
                                       xyz);
    // Orthogonal: Position X/Y only (ui §8).
    QWidget *pos2 = form->addNumberRow(tr("Position"), {QStringLiteral("POSITION*X"), QStringLiteral("POSITION*Y")},
                                       {QStringLiteral("X"), QStringLiteral("Y")});
    form->showWhen(pos3, [view] { return view() != QLatin1String("ORTHOGONAL"); });
    form->showWhen(pos2, [view] { return view() == QLatin1String("ORTHOGONAL"); });
    form->addSlot(QStringLiteral("POSITION*TRACK*OBJECT"), ui::AssetSlot::Accept::Container, tr("Position Tracking"));
    form->addBool(QStringLiteral("POSITION*TRACK*ACTIVE"), tr("Active"));
    QWidget *dir = form->addNumberRow(tr("Direction"), {QStringLiteral("PAN"), QStringLiteral("TILT"), QStringLiteral("TWIST")},
                                      {tr("Pan"), tr("Tilt"), tr("Twist")});
    QWidget *dts = form->addSlot(QStringLiteral("ROTATION*TRACK*OBJECT"), ui::AssetSlot::Accept::Container,
                                 tr("Direction Tracking"));
    QWidget *dta = form->addBool(QStringLiteral("ROTATION*TRACK*ACTIVE"), tr("Active"));
    QWidget *ots = form->addSlot(QStringLiteral("ORIENTATION*TRACK*OBJECT"), ui::AssetSlot::Accept::Container,
                                 tr("Orientation Tracking"));
    QWidget *ota = form->addBool(QStringLiteral("ORIENTATION*TRACK*ACTIVE"), tr("Active"));
    for (QWidget *w : {dir, dts, dta, ots, ota})
        form->showWhen(w, [view] { return view() != QLatin1String("ORTHOGONAL"); });
    form->endSection();
    ui::Section *lens = form->beginSection(tr("Lens"));
    form->addNumber(QStringLiteral("ZOOM"));
    form->addNumberRow(tr("Center Shift"), {QStringLiteral("CENTER_SHIFT_X"), QStringLiteral("CENTER_SHIFT_Y")},
                       {QStringLiteral("X"), QStringLiteral("Y")});
    form->addBool(QStringLiteral("LOCAL_CLIPPING"));
    auto local = [m] { return m->value(QStringLiteral("LOCAL_CLIPPING")).value.toBool(); };
    form->enableWhen(form->addNumber(QStringLiteral("CLIPPING_NEAR")), local);
    form->enableWhen(form->addNumber(QStringLiteral("CLIPPING_FAR")), local);
    // Depth of field (render/v4/r2h.md R4H§6): used with the scene's DEFOCUS_MODE ACTIVE.
    form->addNote(tr("Depth of Field"));
    form->addNumber(QStringLiteral("FOCAL_PLANE_INTERNAL"));
    form->addNumber(QStringLiteral("DEFOCUS*FOCUS_OFFSET"));
    form->addNumber(QStringLiteral("DEFOCUS*FOCUS_RANGE"));
    form->addCombo(QStringLiteral("DEFOCUS*BLUR_KERNEL"));
    form->addNumber(QStringLiteral("DEFOCUS*COC_SCALE_NEAR"));
    form->addNumber(QStringLiteral("DEFOCUS*COC_SCALE_FAR"));
    form->addNumber(QStringLiteral("FOCAL_F_STOP"));
    form->addBool(QStringLiteral("DEFOCUS*FSTOP_OVERRIDE"));
    form->enableWhen(form->addNumber(QStringLiteral("DEFOCUS*FSTOP")),
                     [m] { return m->value(QStringLiteral("DEFOCUS*FSTOP_OVERRIDE")).value.toBool(); });
    form->addBool(QStringLiteral("DEFOCUS*FOCAL_LENGTH_OVERRIDE"));
    form->enableWhen(form->addNumber(QStringLiteral("DEFOCUS*FOCAL_LENGTH"), {}, QStringLiteral("mm")),
                     [m] { return m->value(QStringLiteral("DEFOCUS*FOCAL_LENGTH_OVERRIDE")).value.toBool(); });
    form->endSection();
    form->onUpdate([view, transform, lens] {
        const bool window = view() == QLatin1String("WINDOW");
        transform->setVisible(!window);
        // Orthogonal: the original shows Transform only (Position X/Y and its tracking, ui §8);
        // the frustum is sized in the scene editor (Z / X, wheel, U drag, Q / W rubberband).
        lens->setVisible(!window && view() != QLatin1String("ORTHOGONAL"));
    });
    m_list->insertWidget(camera, m_detailHost); // right after the row
    form->updateFromModel();
    m_detailModel->refresh();
}

// ===========================================================================
// Light tab

LightPanel::LightPanel(ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    setObjectName(QStringLiteral("propertyBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    help::setHelpId(this, help::id::EditorPropsLight);
    m_note = new QLabel(tr("Modern scenes use Light plugins on containers."), this);
    m_note->setObjectName(QStringLiteral("editorNote"));
    m_note->setWordWrap(true);
    m_note->hide();
    lay->addWidget(m_note);
    auto *scroll = makeScroll(this);
    auto *host = new QWidget(scroll);
    m_list = new QVBoxLayout(host);
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(2);
    scroll->setWidget(host);
    lay->addWidget(scroll, 1);
    buildRows();
    m_list->addStretch(1);
    m_refresher = new PropertyRefresher(ctx.engine->link(), this);
    m_refresher->setCanPoll([this] {
        return panelActive(this) && !(m_detailForm && m_detailForm->isUserEditing())
               && !(m_detailModel && m_detailModel->isRefreshing()) && !m_listInFlight;
    });
    connect(m_refresher, &PropertyRefresher::refreshRequested, this, &LightPanel::refreshAll);
}

void LightPanel::buildRows()
{
    for (int n = 1; n <= 8; ++n) {
        Row r;
        r.w = new QFrame(this);
        r.w->setObjectName(QStringLiteral("listRow"));
        r.w->setAttribute(Qt::WA_StyledBackground, true);
        auto *h = new QHBoxLayout(r.w);
        h->setContentsMargins(2, 1, 2, 1);
        h->setSpacing(2);
        r.chevron = rowButton(r.w, QStringLiteral("arrow-right"), tr("Show the light's parameters"), false);
        h->addWidget(r.chevron);
        auto *num = new QLabel(QString::number(n), r.w);
        num->setObjectName(QStringLiteral("rowNumber"));
        num->setFixedWidth(18);
        h->addWidget(num);
        r.state = rowButton(r.w, QStringLiteral("select-all"), tr("State (on / off)"));
        r.vis = rowButton(r.w, QStringLiteral("eye"), tr("Visible"));
        r.type = new QLabel(r.w);
        r.type->setObjectName(QStringLiteral("lightType"));
        h->addWidget(r.state);
        h->addWidget(r.vis);
        h->addWidget(r.type, 1);
        auto *copy = rowButton(r.w, QStringLiteral("all"), tr("Copy light"), false);
        r.paste = rowButton(r.w, QStringLiteral("import"), tr("Paste light"), false);
        r.paste->setEnabled(false);
        h->addWidget(copy);
        h->addWidget(r.paste);
        connect(r.state, &QToolButton::clicked, this, [this, n](bool on) { setLightFlag(n, QStringLiteral("ACTIVE"), on); });
        connect(r.vis, &QToolButton::clicked, this, [this, n](bool on) { setLightFlag(n, QStringLiteral("VISIBLE"), on); });
        connect(r.chevron, &QToolButton::clicked, this, [this, n] { expand(m_expanded == n ? 0 : n); });
        connect(copy, &QToolButton::clicked, this, [this, n] {
            m_copied = n;
            for (Row &x : m_rows)
                x.paste->setEnabled(true);
        });
        connect(r.paste, &QToolButton::clicked, this, [this, n] { pasteLight(n); });
        m_list->addWidget(r.w);
        m_rows.append(r);
    }
}

void LightPanel::setScene(const QString &scene, const QString &renderEngine)
{
    m_scene = scene;
    m_note->setVisible(renderEngine == QLatin1String("V4"));
    const int keep = m_expanded;
    expand(0);
    if (!scene.isEmpty() && keep)
        expand(keep);
    m_refresher->setWatched({}, scene.isEmpty() ? QStringList{} : QStringList{scene});
    m_refresher->setPolling(!scene.isEmpty());
    if (!scene.isEmpty())
        readList();
}

void LightPanel::notifyUndoRedo(const QString &payload)
{
    m_refresher->notifyUndoRedo(payload);
}

void LightPanel::readList()
{
    if (m_scene.isEmpty())
        return;
    if (m_listInFlight) {
        m_listAgain = true; // a change after the read in flight: read once more when it lands
        return;
    }
    m_listInFlight = true;
    const QString scene = m_scene;
    // One read for the list: `{ INFINITE 1 0 } …` = type, active, visible (P§8.1).
    m_ctx.engine->link()->send(scene + QStringLiteral("*LIGHT*DATA GET"), this, [this, scene](const EngineReply &r) {
        m_listInFlight = false;
        if (m_listAgain) {
            m_listAgain = false;
            readList();
            return;
        }
        if (scene != m_scene || !r.ok())
            return;
        m_info.clear();
        for (const ReplyValue &g : ReplyParser::parse(r.payload)) {
            if (!g.isList())
                continue;
            LightInfo li;
            li.type = g.at(0).toString();
            li.active = g.at(1).toString() == QLatin1String("1");
            li.visible = g.at(2).toString() == QLatin1String("1");
            m_info << li;
        }
        for (int i = 0; i < m_rows.size(); ++i) {
            const LightInfo li = m_info.value(i);
            Row &row = m_rows[i];
            row.state->setChecked(li.active);
            row.vis->setChecked(li.visible);
            row.vis->setIcon(theme::icon(li.visible ? QStringLiteral("eye") : QStringLiteral("eye-off")));
            const QString t = li.type.left(1) + li.type.mid(1).toLower();
            row.type->setText(t);
        }
    });
}

void LightPanel::setLightFlag(int light, const QString &property, bool on)
{
    if (m_scene.isEmpty())
        return;
    const QString loc = QStringLiteral("%1*LIGHT%2").arg(m_scene).arg(light);
    bracket(m_ctx.engine, {loc},
            property == QLatin1String("ACTIVE") ? tr("Light State") : tr("Light Visibility"),
            {loc + u'*' + property + QStringLiteral(" SET ") + (on ? u'1' : u'0')});
    readList();
    if (m_detailModel && m_expanded == light)
        m_detailModel->refresh();
}

void LightPanel::pasteLight(int light)
{
    if (m_scene.isEmpty() || !m_copied || m_copied == light)
        return;
    const QString dst = QStringLiteral("%1*LIGHT%2").arg(m_scene).arg(light);
    bracket(m_ctx.engine, {dst}, tr("Paste Light"), {dst + QStringLiteral(" SET %1*LIGHT%2").arg(m_scene).arg(m_copied)});
    readList();
}

void LightPanel::refreshAll(bool poll)
{
    readList();
    if (m_detailModel && !(poll && m_detailForm && m_detailForm->isUserEditing()))
        m_detailModel->refresh();
}

void LightPanel::expand(int light)
{
    if (m_detailHost) {
        m_detailHost->deleteLater();
        m_detailHost = nullptr;
    }
    if (m_detailModel) {
        m_detailModel->deleteLater();
        m_detailModel = nullptr;
    }
    for (int i = 0; i < m_rows.size(); ++i)
        m_rows[i].chevron->setIcon(theme::icon(i + 1 == light ? QStringLiteral("arrow-down") : QStringLiteral("arrow-right")));
    m_expanded = light;
    if (!light || m_scene.isEmpty())
        return;
    m_detailModel = new PropertyModel(m_ctx.engine->link(), this);
    m_detailModel->setFields(sceneLightFields());
    m_detailModel->setTargets({{m_scene, QString(), QStringLiteral("%1*LIGHT%2").arg(m_scene).arg(light)}});
    SceneSession *session = m_ctx.engine->session();
    m_detailModel->setUndoStackRefresher([session] { session->refreshUndoStack(); });
    connect(m_detailModel, &PropertyModel::bracketClosed, this, [this] { readList(); });
    m_detailHost = new QWidget(this);
    m_detailHost->setObjectName(QStringLiteral("detailHost"));
    m_detailHost->setAttribute(Qt::WA_StyledBackground, true);
    auto *dl = new QVBoxLayout(m_detailHost);
    dl->setContentsMargins(18, 2, 2, 6);
    auto *form = new ui::EditorForm(m_detailModel, QStringLiteral("Light"), m_detailHost);
    m_detailForm = form;
    dl->addWidget(form);
    PropertyModel *m = m_detailModel;
    form->addLine(QStringLiteral("NAME"), tr("Name"));
    form->addColor(QStringLiteral("COLOR*COLOR"), tr("Color"));
    form->beginSection(tr("Transformation"));
    const QStringList xyz{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    form->addFloats(QStringLiteral("POSITION"), xyz, tr("Position"));
    form->addSlot(QStringLiteral("POSITION*TRACK*OBJECT"), ui::AssetSlot::Accept::Container, tr("Position Tracking"));
    form->addBool(QStringLiteral("POSITION*TRACK*ACTIVE"), tr("Active"));
    form->addSegmented(QStringLiteral("TYPE"), tr("Type"));
    form->addSegmented(QStringLiteral("ROTATION_MODE"), tr("Rotation Mode"));
    QWidget *rot = form->addFloats(QStringLiteral("ROTATION"), xyz, tr("Direction"));
    // In DIRECTION mode a direction vector, in ROTATION mode Euler angles;
    // switching converts the stored value (the bracket re-reads, P§8.1).
    form->onUpdate([m, rot] {
        if (auto *l = rot->findChild<ui::FieldLabel *>())
            l->setFullText(m->value(QStringLiteral("ROTATION_MODE")).value.toString() == QLatin1String("ROTATION")
                           ? QObject::tr("Rotation")
                           : QObject::tr("Direction"));
    });
    form->endSection();
    // The original's Global Illumination section (Intensity, Radiosity) is left out: OBC has no
    // GI (user decision 2026-11-20); the values stay stored with the light.
    form->beginSwitchSection(tr("Shadow"), QStringLiteral("SHADOW*ACTIVE"));
    form->addNumber(QStringLiteral("SHADOW*INTENSITY"), tr("Intensity"), QStringLiteral("%"));
    form->addNumber(QStringLiteral("SHADOW*SMOOTHNESS"));
    form->addBool(QStringLiteral("SHADOW*SHOWDISTANCES"));
    form->addFloats(QStringLiteral("SHADOW*DISTANCES"), {tr("Near"), tr("Mid"), tr("Far")}, tr("Distances"));
    form->endSection();
    ui::Section *spot = form->beginSection(tr("Spot"));
    form->addNumber(QStringLiteral("EXPONENT"));
    form->addNumber(QStringLiteral("CUTOFF"));
    form->endSection();
    form->onUpdate([m, spot] { spot->setVisible(m->value(QStringLiteral("TYPE")).value.toString() == QLatin1String("SPOT")); });
    m_list->insertWidget(light, m_detailHost);
    form->updateFromModel();
    m_detailModel->refresh();
}

// ===========================================================================
// Scene tab

ScenePanel::ScenePanel(ui::PanelContext ctx, QWidget *parent)
    : QWidget(parent)
    , m_ctx(ctx)
{
    setObjectName(QStringLiteral("propertyBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(4);
    help::setHelpId(this, help::id::EditorPropsScene);
    // The former scene information, as a small header (ui §10).
    m_name = new QLabel(QStringLiteral("–"), this);
    m_name->setObjectName(QStringLiteral("sceneTitle"));
    m_info = new QLabel(this);
    m_info->setObjectName(QStringLiteral("sceneInfo"));
    m_info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lay->addWidget(m_name);
    lay->addWidget(m_info);
    auto *row = new QHBoxLayout;
    row->setSpacing(4);
    m_strip = new QWidget(this);
    m_strip->setObjectName(QStringLiteral("sceneStrip"));
    m_strip->setAttribute(Qt::WA_StyledBackground, true);
    auto *sl = new QVBoxLayout(m_strip);
    sl->setContentsMargins(2, 2, 2, 2);
    sl->setSpacing(2);
    // The original's Real Time GI, Plug-in, Clipper, HDR, Classic SSAO, Virtual Studio, Formats and
    // Unreal pages are left out (OBC: removed, user decision 2026-11-20; property-editors.md §10).
    struct Entry {
        const char *icon;
        const char *tip;
    };
    const Entry entries[] = {{"gear", "Global Settings"}, {"shading", "Rendering"}, {"film", "Global Media Assets"}, {"script", "Scene Script"}};
    for (const Entry &e : entries) {
        QToolButton *b = ui::toolButton(m_strip, QString::fromLatin1(e.icon), tr(e.tip), true, 18);
        sl->addWidget(b);
        const int i = int(m_stripButtons.size());
        m_stripButtons << b;
        connect(b, &QToolButton::clicked, this, [this, i] { showPanel(i); });
    }
    sl->addStretch(1);
    row->addWidget(m_strip);
    m_stack = new QStackedWidget(this);
    row->addWidget(m_stack, 1);
    lay->addLayout(row, 1);
    buildPanels();
    showPanel(0);
    m_refresher = new PropertyRefresher(ctx.engine->link(), this);
    m_refresher->setWatchAnyMaterialIcon(true); // the background colour is a Material
    m_refresher->setCanPoll([this] {
        const int i = currentPanel();
        if (i == kScriptPanel)
            return panelActive(this) && m_scriptPage && !m_scriptPage->isBusy();
        return panelActive(this) && m_forms.value(i) && !m_forms[i]->isUserEditing()
               && !m_models.value(i)->isRefreshing();
    });
    connect(m_refresher, &PropertyRefresher::refreshRequested, this, &ScenePanel::refreshVisible);
}

void ScenePanel::rebuildScriptPage()
{
    // Scene settings → Scene Script: the scene script's name and parameters
    // (sg.md VSG§3.7 [G]); the same page as a container's script tab.
    m_scriptPage = nullptr; // setWidget deletes the previous page
    if (m_scene.isEmpty()) {
        m_scriptScroll->setWidget(ui::placeholder(tr("No scene."), m_scriptScroll));
        return;
    }
    m_scriptPage = new ui::PluginPage(m_ctx, ui::PluginPage::ScriptParameters{true}, m_scene);
    help::setHelpId(m_scriptPage, help::id::EditorScriptsParameters);
    m_scriptScroll->setWidget(m_scriptPage); // deletes the previous widget
}

void ScenePanel::buildPanels()
{
    auto add = [this](const QStringList &keys, const QString &kind) {
        auto *scroll = makeScroll(m_stack);
        auto *model = new PropertyModel(m_ctx.engine->link(), this);
        model->setFields(sceneFieldsFor(keys));
        SceneSession *session = m_ctx.engine->session();
        model->setUndoStackRefresher([session] { session->refreshUndoStack(); });
        auto *page = new QWidget(scroll);
        auto *pl = new QVBoxLayout(page);
        pl->setContentsMargins(4, 2, 4, 2);
        auto *form = new ui::EditorForm(model, kind, page);
        pl->addWidget(form);
        pl->addStretch(1);
        scroll->setWidget(page);
        m_stack->addWidget(scroll);
        m_models << model;
        m_forms << form;
        return form;
    };
    // Global Settings
    {
        ui::EditorForm *f = add({QStringLiteral("RENDERENGINE_VERSION"), QStringLiteral("BACKGROUND*ALPHA"),
                                 QStringLiteral("KEY_RENDERMODE"), QStringLiteral("BACKGROUND*COLOR*COLOR"),
                                 QStringLiteral("ENVIRONMENT_MAP"),
                                 QStringLiteral("ENVIRONMENT_MAP*RENDER"), QStringLiteral("ENVIRONMENT_MAP*USE_DEFAULT"),
                                 QStringLiteral("ENVIRONMENT_MAP*INTENSITY"), QStringLiteral("ENVIRONMENT_MAP*ROTATION"),
                                 QStringLiteral("ENABLE_SHADOWS"), QStringLiteral("MASK_INVERT"), QStringLiteral("SHADOW_TYPE"),
                                 QStringLiteral("GLOBALS*SHADOW_COLOR"), QStringLiteral("BACKGROUND*IMAGE*IMAGE"),
                                 QStringLiteral("BACKGROUND*IMAGE*NAME"), QStringLiteral("BACKGROUND*IMAGE*ACTIVE"),
                                 QStringLiteral("BACKGROUND*IMAGE*STEREO_MODE"), QStringLiteral("FOREGROUND*IMAGE*IMAGE"),
                                 QStringLiteral("FOREGROUND*IMAGE*NAME"), QStringLiteral("FOREGROUND*IMAGE*ACTIVE"),
                                 QStringLiteral("FOREGROUND*IMAGE*STEREO_MODE"), QStringLiteral("AUX*IMAGE*IMAGE"),
                                 QStringLiteral("AUX*IMAGE*NAME"), QStringLiteral("AUX*IMAGE*ACTIVE")},
                                QStringLiteral("Scene Global"));
        PropertyModel *m = f->model();
        f->beginSection(tr("Compositing"));
        f->addCombo(QStringLiteral("BACKGROUND*ALPHA"));
        QWidget *krm = f->addCombo(QStringLiteral("KEY_RENDERMODE"));
        f->showWhen(krm, [m] { return m->value(QStringLiteral("RENDERENGINE_VERSION")).value.toString().trimmed() == QLatin1String("V3"); });
        f->addColor(QStringLiteral("BACKGROUND*COLOR*COLOR"));
        f->endSection();
        f->beginSection(tr("Asset Placement"));
        f->addNote(tr("Environment"));
        f->addBool(QStringLiteral("ENVIRONMENT_MAP*RENDER"), tr("Render"));
        f->addBool(QStringLiteral("ENVIRONMENT_MAP*USE_DEFAULT"), tr("Use Default"));
        f->addNumber(QStringLiteral("ENVIRONMENT_MAP*INTENSITY"), tr("Intensity"));
        f->addNumber(QStringLiteral("ENVIRONMENT_MAP*ROTATION"), tr("Rotation"));
        // The environment image (render/v4/ibl.md R4E§1): with one set, Use Default is ignored.
        if (auto *slot = f->addSlot(QStringLiteral("ENVIRONMENT_MAP"), ui::AssetSlot::Accept::Image, tr("Map"))->findChild<ui::AssetSlot *>())
            slot->setAcceptMediaChannels(false);
        f->addNote(tr("Image and Media Asset Placement"));
        // The image zones (ui/global-media-assets.md GMA§2.6): drop an image from the Asset View
        // or a Live / Clip / GFX channel from the Plugins panel; Active shows it full screen.
        addImageZone(f, QStringLiteral("BACKGROUND"), tr("Background"));
        f->addCombo(QStringLiteral("BACKGROUND*IMAGE*STEREO_MODE"), tr("Background Stereo Mode"));
        addImageZone(f, QStringLiteral("FOREGROUND"), tr("Foreground"));
        f->addCombo(QStringLiteral("FOREGROUND*IMAGE*STEREO_MODE"), tr("Foreground Stereo Mode"));
        addImageZone(f, QStringLiteral("AUX"), tr("Aux"));
        // The original's Preview zone and Set Default button are left out: no engine command is
        // known for them (GMA-Q1; OBC: removed, user decision 2026-11-20).
        f->endSection();
        // Shadows (render/v4/r2h.md R4H§1): V4 draws shadow maps for both types (R4H§4.3).
        f->beginSwitchSection(tr("Shadows"), QStringLiteral("ENABLE_SHADOWS"));
        f->addCombo(QStringLiteral("SHADOW_TYPE"), tr("Type"));
        f->addBool(QStringLiteral("GLOBALS*SHADOW_COLOR"), tr("Shadow Color"));
        f->endSection();
        // Masking (render/masks.md RK§3, §5): one toggle per layer.
        f->beginSection(tr("Masking"));
        f->addLayerSet(QStringLiteral("MASK_INVERT"), tr("Invert Layers"));
        f->endSection();
    }
    // Rendering
    {
        QStringList keys;
        for (const FieldDef &fd : sceneSettingsFields())
            if (fd.path.startsWith(QLatin1String("GLOBALS*")))
                keys << fd.key;
        keys << QStringLiteral("RENDERENGINE_VERSION") << QStringLiteral("CAMERA_ASPECT") << QStringLiteral("USER_ASPECT")
             << QStringLiteral("CAMERA_NEAR") << QStringLiteral("CAMERA_FAR") << QStringLiteral("CULLING")
             << QStringLiteral("BACKFACE_CULLING") << QStringLiteral("AO*MODE") << QStringLiteral("DEFOCUS_MODE");
        ui::EditorForm *f = add(keys, QStringLiteral("Scene Rendering"));
        PropertyModel *m = f->model();
        // Renderer Version/Conversion (ui/property-editors.md §10.1): the pipeline switch. The
        // original's Convert Classic Features buttons are left out (OBC: removed, user decision 2026-11-20).
        f->beginSection(tr("Renderer Version/Conversion"));
        f->addSegmented(QStringLiteral("RENDERENGINE_VERSION"), tr("Renderer")); // the undo step keeps the field's name, Render Engine
        f->endSection();
        f->onUpdate([this, m] {
            const QString v = m->value(QStringLiteral("RENDERENGINE_VERSION")).value.toString().trimmed();
            if ((v == QLatin1String("V3") || v == QLatin1String("V4")) && v != m_renderEngine)
                emit renderEngineChanged(v);
        });
        // Anti-aliasing (render/v4/r2h.md R4H§7 [D]): Override MSAA, MSAA
        // Samples, Software AA; the TAA page; Resolve Filter (requires MSAA).
        f->beginSection(tr("Anti-aliasing"));
        f->addBool(QStringLiteral("GLOBALS*MSAA"));
        auto msaa = [m] { return m->value(QStringLiteral("GLOBALS*MSAA")).value.toBool(); };
        f->enableWhen(f->addCombo(QStringLiteral("GLOBALS*MSAA_SAMPLES")), msaa);
        f->enableWhen(f->addCombo(QStringLiteral("GLOBALS*RESOLVE*FILTER")), msaa);
        f->addNumber(QStringLiteral("GLOBALS*SHADING_RATE"), {}, QStringLiteral("%"));
        f->addCombo(QStringLiteral("GLOBALS*ANTIALIASING_MODE"));
        auto taa = [m] { return m->value(QStringLiteral("GLOBALS*ANTIALIASING_MODE")).value.toString() == QLatin1String("TAA"); };
        f->showWhen(f->addNumber(QStringLiteral("GLOBALS*TAA*CONTRIBUTION"), {}, QStringLiteral("%")), taa);
        f->showWhen(f->addNumber(QStringLiteral("GLOBALS*TAA*CLIP_BOX_SCALE"), {}, QStringLiteral("%")), taa);
        f->showWhen(f->addBool(QStringLiteral("GLOBALS*JITTER")), taa);
        f->endSection();
        f->beginSection(tr("Shadow Mapping"));
        f->addCombo(QStringLiteral("GLOBALS*SHADOWMAPS*RESOLUTION"), tr("Resolution"));
        f->addNumber(QStringLiteral("GLOBALS*SHADOWMAPS*PCF_SAMPLES"));
        f->addNumber(QStringLiteral("GLOBALS*SHADOWMAPS*ALPHA_DISCARD_THRESHOLD"), tr("Alpha Discard Threshold"));
        f->endSection();
        f->beginSection(tr("Post Processing"));
        f->beginSwitchSection(tr("Bloom"), QStringLiteral("GLOBALS*BLOOM"));
        f->addNumber(QStringLiteral("GLOBALS*BLOOM*INTENSITY"), tr("Intensity"));
        f->addNumber(QStringLiteral("GLOBALS*BLOOM*THRESHOLD"), tr("Threshold"));
        f->addNumber(QStringLiteral("GLOBALS*BLOOM*SOFT_THRESHOLD"), tr("Soft Threshold"));
        f->addNumber(QStringLiteral("GLOBALS*BLOOM*ITERATIONS"), tr("Iterations"));
        f->endSection();
        // Fog page (R4H§5 [D]): Length only with Linear, Density only with the exponential modes.
        f->beginSwitchSection(tr("Fog"), QStringLiteral("GLOBALS*FOG"), true);
        f->addCombo(QStringLiteral("GLOBALS*FOG*MODE"), tr("Mode"));
        f->addColor(QStringLiteral("GLOBALS*FOG*COLOR"), tr("Color"));
        f->addNumber(QStringLiteral("GLOBALS*FOG*INTENSITY"), tr("Intensity"));
        f->addNumber(QStringLiteral("GLOBALS*FOG*START"), tr("Start"));
        auto linear = [m] { return m->value(QStringLiteral("GLOBALS*FOG*MODE")).value.toString() == QLatin1String("LINEAR"); };
        f->enableWhen(f->addNumber(QStringLiteral("GLOBALS*FOG*LENGTH"), tr("Length")), linear);
        f->enableWhen(f->addNumber(QStringLiteral("GLOBALS*FOG*DENSITY"), tr("Density")), [linear] { return !linear(); });
        f->endSection();
        f->beginSwitchSection(tr("Depth of Field"), QStringLiteral("DEFOCUS_MODE"), QStringLiteral("ACTIVE"),
                              QStringLiteral("INACTIVE"), true);
        f->addNote(tr("The lens parameters are the camera's (Camera editor, Depth of Field)."));
        f->endSection();
        f->beginSwitchSection(tr("Reflections"), QStringLiteral("GLOBALS*SSR"), true);
        f->addNumber(QStringLiteral("GLOBALS*SSR*STRENGTH"), tr("Intensity"));
        f->endSection();
        // AO*MODE as the section's header switch (ui/property-editors.md §10): on = SSAO.
        f->beginSwitchSection(tr("Ambient Occlusion"), QStringLiteral("AO*MODE"), QStringLiteral("SSAO"),
                              QStringLiteral("INACTIVE"), true);
        f->addNumber(QStringLiteral("GLOBALS*SSAO*FACTOR"), tr("Factor"));
        f->addNumber(QStringLiteral("GLOBALS*SSAO*SAMPLES"), tr("Samples"));
        f->endSection();
        f->beginSwitchSection(tr("Tonemapping"), QStringLiteral("GLOBALS*TONEMAPPING"), true);
        f->addNumber(QStringLiteral("GLOBALS*TONEMAPPING*WHITE_POINT"));
        f->endSection();
        f->beginSwitchSection(tr("Light Glares"), QStringLiteral("GLOBALS*LIGHT_GLARES"), true);
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*INTENSITY"), tr("Intensity"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*THRESHOLD"), tr("Threshold"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*SOFT_THRESHOLD"), tr("Soft Threshold"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*SAMPLES"), tr("Samples"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*STREAK_COUNT"), tr("Streaks"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*ANGLE_OFFSET"), tr("Angle Offset"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*ANGLE_STEP"), tr("Angle Step"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*LENGTH"), tr("Length"));
        f->addNumber(QStringLiteral("GLOBALS*LIGHT_GLARES*SPREAD"), tr("Spread"));
        f->addBool(QStringLiteral("GLOBALS*LIGHT_GLARES*SWIRL"), tr("Swirl"));
        f->endSection();
        f->beginSwitchSection(tr("Chromatic Aberration"), QStringLiteral("GLOBALS*CHROMATIC_ABERRATION"), true);
        for (const auto &[key, label] : {std::pair{"GLOBALS*CHROMATIC_ABERRATION*OFFSET_R", tr("Red Offset")},
                                         std::pair{"GLOBALS*CHROMATIC_ABERRATION*OFFSET_G", tr("Green Offset")},
                                         std::pair{"GLOBALS*CHROMATIC_ABERRATION*OFFSET_B", tr("Blue Offset")}})
            f->addFloats(QLatin1String(key), {QStringLiteral("X"), QStringLiteral("Y")}, label);
        f->endSection();
        f->beginSwitchSection(tr("DLSS"), QStringLiteral("GLOBALS*DLSS"), true);
        f->addCombo(QStringLiteral("GLOBALS*DLSS*QUALITY"), tr("Quality"));
        f->endSection();
        f->endSection();
        f->beginSection(tr("Color Space"));
        f->addBool(QStringLiteral("GLOBALS*GAMMA_CORRECTION"));
        // The Gamma number of the engine (GLOBALS*GAMMA) is not shown: it changes nothing in the
        // rendered frame (render/v4/tonemapping.md R4T§5); the value stays in the scene.
        // Color Correction (R4T§1, §2, §4): exposure, saturation and contrast before the tone
        // curve, then gain, lift and gamma per channel. The engine keeps these values under
        // TONEMAPPING*, but they act only with this switch on.
        f->beginSwitchSection(tr("Color Correction"), QStringLiteral("GLOBALS*COLOR_CORRECTION"));
        f->addNumber(QStringLiteral("GLOBALS*TONEMAPPING*EXPOSURE"));
        f->addNumber(QStringLiteral("GLOBALS*TONEMAPPING*SATURATION"));
        f->addNumber(QStringLiteral("GLOBALS*TONEMAPPING*CONTRAST"));
        for (const char *key : {"GLOBALS*TONEMAPPING*LIFT", "GLOBALS*TONEMAPPING*GAMMA", "GLOBALS*TONEMAPPING*GAIN"})
            f->addFloats(QLatin1String(key), {QStringLiteral("R"), QStringLiteral("G"), QStringLiteral("B")});
        f->endSection();
        // Color Limits (R4T§6): the encoded output is clamped between the two limits.
        f->beginSwitchSection(tr("Color Limits"), QStringLiteral("GLOBALS*COLOR_LIMITS*LIMIT_OUTPUT"));
        f->addNumber(QStringLiteral("GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MIN"));
        f->addNumber(QStringLiteral("GLOBALS*COLOR_LIMITS*OUTPUT_LIMIT_MAX"));
        f->endSection();
        f->endSection();
        f->beginSection(tr("Camera"));
        f->addCombo(QStringLiteral("CAMERA_ASPECT"));
        QWidget *user = f->addNumber(QStringLiteral("USER_ASPECT"));
        f->enableWhen(user, [m] { return m->value(QStringLiteral("CAMERA_ASPECT")).value.toString() == QLatin1String("ASPECT_USER"); });
        f->addNumber(QStringLiteral("CAMERA_NEAR"));
        f->addNumber(QStringLiteral("CAMERA_FAR"));
        f->addBool(QStringLiteral("CULLING"));
        f->endSection();
        f->beginSection(tr("Misc"));
        f->addBool(QStringLiteral("BACKFACE_CULLING"));
        f->addSegmented(QStringLiteral("GLOBALS*DEPTH_FUNCTION"));
        f->addCombo(QStringLiteral("GLOBALS*TEXT_BB_STYLE"));
        f->endSection();
    }
    // Global Media Assets (index kMediaAssetsPanel; ui/global-media-assets.md GMA§1): the
    // four rows of the original panel in its order.
    {
        ui::EditorForm *f = add({QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL"), QStringLiteral("VIDEO*GLOBAL*SHOW_INPUT_CHANNELS"),
                                 QStringLiteral("RESET_CLIP_CHANNELS_ON_SET_SCENE"), QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL"),
                                 QStringLiteral("GMA*VBI_RAW"), QStringLiteral("GMA*GFX_RAW")},
                                QStringLiteral("Scene Media Assets"));
        PropertyModel *m = f->model();
        f->beginSection(tr("Media Assets"));
        f->addCombo(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL"), tr("VBI Source"))->setToolTip(tr("Selected channel is used for VBI output"));
        QLabel *vbiStored = f->addNote(QString());
        vbiStored->setObjectName(QStringLiteral("gmaVbiStored"));
        f->addBool(QStringLiteral("VIDEO*GLOBAL*SHOW_INPUT_CHANNELS"), tr("Show DVE Channels"))->setToolTip(tr("Draws a DVE placeholder boundingbox"));
        f->addSegmented(QStringLiteral("RESET_CLIP_CHANNELS_ON_SET_SCENE"), tr("Clip channel on set"))
            ->setToolTip(tr("Clip will play on as soon this scene will be set into renderer - or will start from the beginning"));
        f->addCombo(QStringLiteral("VIDEO*GLOBAL*GFX_OUT_CHANNEL"), tr("GFX Video Output"))
            ->setToolTip(tr("Selected GFX channel will be used as video output source"));
        QLabel *gfxWarning = f->addNote(QString());
        gfxWarning->setObjectName(QStringLiteral("gmaGfxWarning"));
        gfxWarning->setProperty("warning", true);
        f->addNote(tr("VBI Source and GFX Video Output choose what a video board puts on its output. OBC has no VBI or GFX "
                      "output: both are kept with the scene and answered as set."));
        f->endSection();
        f->onUpdate([m, vbiStored, gfxWarning] {
            // An unlisted VBI value (INVALID, LIVE999) is shown as stored (GMA§2.1, GMA-Q5).
            const QString vbi = m->value(QStringLiteral("GMA*VBI_RAW")).value.toString().trimmed();
            const bool listed = !m->value(QStringLiteral("VIDEO*GLOBAL*VBI_CHANNEL")).value.toString().isEmpty();
            vbiStored->setText(tr("Stored value: %1").arg(vbi));
            vbiStored->setVisible(!vbi.isEmpty() && !listed);
            // The GFX warning `GFX2 { ERROR {Channel not set to Texture}}` under the row (GMA§2.4, §6.3).
            static const QRegularExpression re(QStringLiteral(".* \\{ .* \\{([^}]*)\\}\\}"));
            const auto w = re.match(m->value(QStringLiteral("GMA*GFX_RAW")).value.toString());
            gfxWarning->setText(w.hasMatch() ? w.captured(1) : QString());
            gfxWarning->setVisible(w.hasMatch());
        });
    }
    // Scene Script (index kScriptPanel): a PluginPage, built per scene.
    m_scriptScroll = makeScroll(m_stack);
    m_stack->addWidget(m_scriptScroll);
}

// The pipeline as the GUI names it (Legacy / Modern).
static QString pipelineName(const QString &renderEngine)
{
    if (renderEngine == QLatin1String("V3"))
        return QObject::tr("Legacy");
    if (renderEngine == QLatin1String("V4"))
        return QObject::tr("Modern");
    return renderEngine.isEmpty() ? QStringLiteral("–") : renderEngine;
}

void ScenePanel::setScene(const QString &handle, const QString &name, const QString &renderEngine, const QString &editor)
{
    m_name->setText(name.isEmpty() ? QStringLiteral("–") : name);
    m_info->setText(handle.isEmpty() ? QString()
                                     : tr("%1  ·  %2  ·  %3").arg(handle, pipelineName(renderEngine),
                                                                  editor.isEmpty() ? QStringLiteral("–") : editor));
    m_renderEngine = renderEngine;
    m_editor = editor;
    if (handle == m_scene)
        return;
    m_scene = handle;
    rebuildScriptPage();
    QList<Target> targets;
    if (!handle.isEmpty())
        targets.append(Target{handle, QString(), handle});
    for (PropertyModel *m : std::as_const(m_models))
        m->setTargets(targets);
    // The hidden pages must not keep the previous scene's values (a V3 scene
    // showed "Modern" from the V4 scene before): clear them now; showPanel()
    // reads a page when it is opened.
    for (ui::EditorForm *f : std::as_const(m_forms))
        f->updateFromModel();
    m_refresher->setWatched({}, handle.isEmpty() ? QStringList{} : QStringList{handle});
    m_refresher->setPolling(!handle.isEmpty());
    if (!handle.isEmpty())
        refreshVisible(false);
}

void ScenePanel::setRenderEngine(const QString &renderEngine)
{
    if (renderEngine == m_renderEngine)
        return;
    m_renderEngine = renderEngine;
    if (!m_scene.isEmpty())
        m_info->setText(tr("%1  ·  %2  ·  %3").arg(m_scene, pipelineName(renderEngine), m_editor.isEmpty() ? QStringLiteral("–") : m_editor));
    // The pipeline-dependent rows (Key Render Mode, …) follow the new value.
    if (!m_scene.isEmpty())
        refreshVisible(false);
}

void ScenePanel::notifyUndoRedo(const QString &payload)
{
    m_refresher->notifyUndoRedo(payload);
}

void ScenePanel::showPanel(int index)
{
    m_stack->setCurrentIndex(index);
    for (int i = 0; i < m_stripButtons.size(); ++i)
        m_stripButtons[i]->setChecked(i == index);
    if (!m_scene.isEmpty())
        refreshVisible(false);
}

int ScenePanel::currentPanel() const
{
    return m_stack->currentIndex();
}

void ScenePanel::refreshVisible(bool poll)
{
    if (m_scene.isEmpty())
        return;
    if (currentPanel() == kScriptPanel) {
        if (m_scriptPage)
            m_scriptPage->refresh(poll);
        return;
    }
    if (PropertyModel *m = m_models.value(currentPanel()))
        m->refresh();
}

// ===========================================================================
// Media tab

} // namespace obc
