#include "AssetViewDock.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"

#include "Theme.h"
#include "Widgets.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace obc {

using namespace gh;

// --- properties side panel --------------------------------------------------------------

class AssetPropertiesPanel : public QWidget
{
public:
    explicit AssetPropertiesPanel(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("propertyBody"));
        setAttribute(Qt::WA_StyledBackground, true);
        auto *l = new QVBoxLayout(this);
        l->setContentsMargins(8, 8, 8, 8);
        m_preview = new QLabel(this);
        m_preview->setAlignment(Qt::AlignCenter);
        m_preview->setMinimumHeight(140);
        m_preview->setStyleSheet(QStringLiteral("background: #14161a;"));
        l->addWidget(m_preview);
        auto *form = new QFormLayout;
        form->setLabelAlignment(Qt::AlignRight);
        form->setHorizontalSpacing(8);
        for (const char *key : {"Name", "Type", "Path", "Owner", "Size", "Created", "Modified", "Locked by",
                                "Checked out by", "Links", "UUID"}) {
            auto *v = new QLabel(this);
            v->setTextInteractionFlags(Qt::TextSelectableByMouse);
            v->setWordWrap(true);
            form->addRow(tr(key) + u':', v);
            m_values.insert(QString::fromLatin1(key), v);
        }
        l->addLayout(form);
        auto *copy = new QPushButton(tr("Copy UUID"), this);
        connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(m_values[QStringLiteral("UUID")]->text()); });
        l->addWidget(copy, 0, Qt::AlignLeft);
        l->addStretch(1);
        setMinimumWidth(220);
    }

    void set(const QString &key, const QString &value) { m_values.value(key)->setText(value); }
    void setPreview(const QPixmap &pm)
    {
        if (pm.isNull())
            m_preview->setPixmap({});
        else
            m_preview->setPixmap(pm.scaled(QSize(200, 150), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    void clearAll()
    {
        for (QLabel *v : std::as_const(m_values))
            v->clear();
        setPreview({});
    }

    QHash<QString, QLabel *> m_values;
    QLabel *m_preview = nullptr;
    GhUuid shown;
};

namespace {

QString fmtTime(quint32 t)
{
    return t ? QDateTime::fromSecsSinceEpoch(t).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QStringLiteral("—");
}

QString fmtSize(quint64 b)
{
    return QLocale().formattedDataSize(qint64(b));
}

} // namespace

// --- dock ---------------------------------------------------------------------------------

AssetViewDock::AssetViewDock(AssetServerClient *client, QWidget *parent)
    : QWidget(parent)
    , m_client(client)
{
    help::setHelpId(this, help::id::EditorAssetView); // F1: the database browser chapter
    m_treeModel = new ServerTreeModel(client, this);
    m_items = new AssetItemsModel(client, this);
    m_proxy = new AssetFilterProxy(this);
    m_proxy->setSourceModel(m_items);
    m_proxy->setDynamicSortFilter(true);
    m_proxy->setSort(AssetFilterProxy::SortKey::Name, Qt::AscendingOrder);
    m_reloadTimer = new QTimer(this);
    m_reloadTimer->setSingleShot(true);
    m_reloadTimer->setInterval(150);
    connect(m_reloadTimer, &QTimer::timeout, this, &AssetViewDock::reloadFiles);

    buildUi();
    loadSearches();

    connect(client, &AssetServerClient::loggedIn, this, &AssetViewDock::onLoggedIn);
    connect(client, &AssetServerClient::stateChanged, this, [this](AssetServerClient::State s) {
        if (s != AssetServerClient::State::LoggedIn)
            onLoggedOut();
    });
    connect(client, &AssetServerClient::folderChanged, this, &AssetViewDock::handleFolderChanged);
    connect(client, &AssetServerClient::fileChanged, this, &AssetViewDock::handleFileChanged);
    connect(client, &AssetServerClient::dbEvent, this, &AssetViewDock::handleDbEvent);
    connect(m_treeModel, &ServerTreeModel::loadError, this, &AssetViewDock::errorMessage);
    connect(m_treeModel, &ServerTreeModel::renameRequested, this, [this](const GhUuid &folder, const QString &name) {
        QString why;
        if (!AssetServerClient::isValidName(name, &why))
            return emit errorMessage(why);
        m_client->renameFolder(folder, name, this, [this, folder](const GhError &e) {
            if (e)
                return emit errorMessage(tr("Rename failed: %1").arg(e.message()));
            m_treeModel->refresh(m_treeModel->parentIdOf(folder));
        });
    });
    connect(m_treeModel, &ServerTreeModel::assetsDropped, this, &AssetViewDock::onAssetsDropped);
    connect(m_treeModel, &ServerTreeModel::materialSaveRequested, this, &AssetViewDock::materialSaveRequested);
    connect(m_treeModel, &ServerTreeModel::filesDropped, this, &AssetViewDock::filesDropped);
    connect(m_treeModel, &ServerTreeModel::geometrySaveRequested, this, &AssetViewDock::geometrySaveRequested);
    connect(m_items, &AssetItemsModel::renameRequested, this,
            [this](const GhUuid &folder, const GhUuid &file, const QString &name) {
                QString why;
                if (!AssetServerClient::isValidName(name, &why))
                    return emit errorMessage(why);
                m_client->renameFile(folder, file, name, this, [this](const GhError &e) {
                    if (e)
                        return emit errorMessage(tr("Rename failed: %1").arg(e.message()));
                    scheduleReload();
                });
            });
    connect(m_proxy, &QAbstractItemModel::modelReset, this, &AssetViewDock::updateStatus);
    connect(m_proxy, &QAbstractItemModel::rowsInserted, this, &AssetViewDock::updateStatus);
    connect(m_proxy, &QAbstractItemModel::rowsRemoved, this, &AssetViewDock::updateStatus);
    connect(m_proxy, &QAbstractItemModel::layoutChanged, this, &AssetViewDock::updateStatus);
    if (client->isLoggedIn())
        onLoggedIn();
    else
        onLoggedOut();
}

AssetViewDock::~AssetViewDock() = default;

void AssetViewDock::buildUi()
{
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter(Qt::Horizontal, this);
    split->setHandleWidth(6);
    lay->addWidget(split);
    split->addWidget(buildLeft(split));
    split->addWidget(buildRight(split));
    split->setSizes({240, 820});
    split->setStretchFactor(1, 1);

    auto shortcut = [this](const QKeySequence &k, auto fn) {
        auto *s = new QShortcut(k, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    shortcut(QKeySequence(Qt::Key_F2), [this] {
        if (m_tree->hasFocus() && m_tree->currentIndex().isValid())
            m_tree->edit(m_tree->currentIndex());
        else
            renameSelected();
    });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_F), [this] {
        m_search->setFocus();
        m_search->selectAll();
    });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_U), [this] { copySelectedIds(false); });
    shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_U), [this] { copySelectedIds(true); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_I), [this] { checkOutSelected(false); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_O), [this] { checkOutSelected(true); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_P), [this] { m_propsButton->click(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_E), [this] { exportSelected(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Plus), [this] { m_slider->setValue(m_slider->value() + 16); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Equal), [this] { m_slider->setValue(m_slider->value() + 16); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus), [this] { m_slider->setValue(m_slider->value() - 16); });
    shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_1), [this] { setListMode(false); });
    shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_2), [this] { setListMode(true); });
    shortcut(QKeySequence(Qt::Key_F5), [this] {
        m_treeModel->refresh(m_folder);
        reloadFiles();
    });
}

QWidget *AssetViewDock::buildLeft(QWidget *parent)
{
    auto *left = new QWidget(parent);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(0);
    QWidget *serverBar = ui::bar(QStringLiteral("dockToolbar"), left, 26);
    auto *sbl = static_cast<QHBoxLayout *>(serverBar->layout());
    sbl->addWidget(new QLabel(tr("Server"), serverBar));
    sbl->addStretch(1);
    m_history = ui::toolButton(serverBar, QStringLiteral("history"), tr("Recently used folders"));
    m_historyMenu = new QMenu(m_history);
    m_history->setMenu(m_historyMenu);
    m_history->setPopupMode(QToolButton::InstantPopup);
    connect(m_historyMenu, &QMenu::aboutToShow, this, &AssetViewDock::rebuildHistoryMenu);
    sbl->addWidget(m_history);
    m_bookmarks = ui::toolButton(serverBar, QStringLiteral("bookmark"), tr("Bookmarks"));
    m_bookmarkMenu = new QMenu(m_bookmarks);
    m_bookmarks->setMenu(m_bookmarkMenu);
    m_bookmarks->setPopupMode(QToolButton::InstantPopup);
    connect(m_bookmarkMenu, &QMenu::aboutToShow, this, &AssetViewDock::rebuildBookmarkMenu);
    sbl->addWidget(m_bookmarks);
    ll->addWidget(serverBar);

    auto *vsplit = new QSplitter(Qt::Vertical, left);
    m_tree = new QTreeView(vsplit);
    m_tree->setModel(m_treeModel);
    m_tree->setHeaderHidden(true);
    m_tree->setIconSize(QSize(16, 16));
    m_tree->setIndentation(16);
    m_tree->setUniformRowHeights(true);
    m_tree->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setAcceptDrops(true);
    m_tree->setDragDropMode(QAbstractItemView::DropOnly);
    m_tree->setDefaultDropAction(Qt::CopyAction);
    m_tree->setDropIndicatorShown(true);
    m_tree->setStyleSheet(QStringLiteral("QTreeView::item { padding: 2px 1px; }"));
    connect(m_tree, &QWidget::customContextMenuRequested, this, &AssetViewDock::treeContextMenu);
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &cur) {
        if (cur.isValid())
            showFolder(m_treeModel->idAt(cur), m_treeModel->pathOf(cur));
    });

    auto *saved = new QWidget(vsplit);
    auto *svl = new QVBoxLayout(saved);
    svl->setContentsMargins(0, 0, 0, 0);
    svl->setSpacing(0);
    auto *savedHdr = new QLabel(tr("Saved searches"), saved);
    savedHdr->setObjectName(QStringLiteral("sectionHeader"));
    svl->addWidget(savedHdr);
    m_saved = new QListWidget(saved);
    m_saved->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_saved, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        m_search->setText(it->text());
        runSearch(it->text());
    });
    connect(m_saved, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_saved->itemAt(pos);
        if (!it)
            return;
        QMenu menu;
        menu.addAction(theme::icon(QStringLiteral("trash")), tr("Remove saved search"), this, [this, it] {
            m_savedSearches.removeAll(it->text());
            saveSearches();
        });
        menu.exec(m_saved->viewport()->mapToGlobal(pos));
    });
    svl->addWidget(m_saved, 1);
    vsplit->addWidget(m_tree);
    vsplit->addWidget(saved);
    vsplit->setSizes({300, 140});
    ll->addWidget(vsplit, 1);
    return left;
}

QWidget *AssetViewDock::buildRight(QWidget *parent)
{
    auto *right = new QWidget(parent);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(0);

    // Header: type tabs (content switcher), sort, properties, search.
    QWidget *header = ui::bar(QStringLiteral("dockToolbar"), right, 26);
    auto *hl = static_cast<QHBoxLayout *>(header->layout());
    const QList<AssetTypeTab> &tabs = assetTypeTabs();
    for (int i = 0; i < tabs.size(); ++i) {
        auto *b = new QToolButton(header);
        b->setObjectName(QStringLiteral("typeTab"));
        b->setText(tabs[i].letter);
        b->setCheckable(true);
        b->setMinimumWidth(20);
        b->setEnabled(false);
        b->setToolTip(tabs[i].typeIds.isEmpty() && tabs[i].typeNames.isEmpty()
                          ? tr("%1 — type id not known on this server").arg(tabs[i].title)
                          : tr("Show only %1 (Ctrl+click to combine; click again to show all)").arg(tabs[i].title));
        connect(b, &QToolButton::clicked, this, [this, i] { onTypeTabClicked(i); });
        hl->addWidget(b);
        m_typeButtons.append(b);
    }
    hl->addWidget(ui::separator(header));
    m_sortButton = ui::toolButton(header, QStringLiteral("sort"), tr("Sort items"));
    m_sortButton->setPopupMode(QToolButton::InstantPopup);
    auto *sortMenu = new QMenu(m_sortButton);
    auto *keys = new QActionGroup(sortMenu);
    auto *orders = new QActionGroup(sortMenu);
    const struct {
        const char *text;
        AssetFilterProxy::SortKey key;
    } sortKeys[] = {{"Name", AssetFilterProxy::SortKey::Name},
                    {"Modification Date", AssetFilterProxy::SortKey::Modified},
                    {"Creation Date", AssetFilterProxy::SortKey::Created},
                    {"Size", AssetFilterProxy::SortKey::Size}};
    for (const auto &k : sortKeys) {
        QAction *a = sortMenu->addAction(tr(k.text));
        a->setCheckable(true);
        a->setData(int(k.key));
        a->setChecked(k.key == AssetFilterProxy::SortKey::Name);
        keys->addAction(a);
    }
    sortMenu->addSeparator();
    QAction *asc = sortMenu->addAction(tr("Ascending"));
    QAction *desc = sortMenu->addAction(tr("Descending"));
    for (QAction *a : {asc, desc}) {
        a->setCheckable(true);
        orders->addAction(a);
    }
    asc->setChecked(true);
    auto applySort = [this, keys, desc] {
        const auto key = AssetFilterProxy::SortKey(keys->checkedAction()->data().toInt());
        m_proxy->setSort(key, desc->isChecked() ? Qt::DescendingOrder : Qt::AscendingOrder);
    };
    connect(keys, &QActionGroup::triggered, this, applySort);
    connect(orders, &QActionGroup::triggered, this, applySort);
    m_sortButton->setMenu(sortMenu);
    hl->addWidget(m_sortButton);
    hl->addWidget(ui::separator(header));
    m_propsButton = ui::toolButton(header, QStringLiteral("properties"), tr("Show properties (Ctrl+P)"), true);
    connect(m_propsButton, &QToolButton::toggled, this, &AssetViewDock::showProperties);
    hl->addWidget(m_propsButton);
    hl->addStretch(1);
    m_search = new QLineEdit(header);
    m_search->setPlaceholderText(tr("Type string or drop reference…"));
    help::setHelpId(m_search, help::id::EditorAssetSearch);
    m_search->addAction(theme::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(260);
    m_search->setMinimumWidth(160);
    m_search->setAcceptDrops(true);
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::returnPressed, this, [this] { runSearch(m_search->text().trimmed()); });
    hl->addWidget(m_search);
    auto *gear = ui::toolButton(header, QStringLiteral("gear"), tr("Search options"));
    gear->setPopupMode(QToolButton::InstantPopup);
    auto *gearMenu = new QMenu(gear);
    gearMenu->addAction(theme::icon(QStringLiteral("saved-search")), tr("Save current search"), this, [this] {
        const QString q = m_search->text().trimmed();
        if (q.isEmpty() || m_savedSearches.contains(q))
            return;
        m_savedSearches.append(q);
        saveSearches();
    });
    gearMenu->addAction(tr("Clear saved searches"), this, [this] {
        m_savedSearches.clear();
        saveSearches();
    });
    gear->setMenu(gearMenu);
    hl->addWidget(gear);
    m_lastResults = ui::toolButton(header, QStringLiteral("search-results"), tr("Show last search results"));
    m_lastResults->setEnabled(false);
    connect(m_lastResults, &QToolButton::clicked, this, [this] {
        if (m_lastSearch.isEmpty())
            return;
        m_items->setSearchResults(m_lastHits);
        checkUnknownTypes();
        m_resultLabel->setText(tr("Freetext: %1").arg(m_lastSearch));
        m_resultBar->show();
        updateStatus();
    });
    hl->addWidget(m_lastResults);
    rl->addWidget(header);

    // Search result bar.
    m_resultBar = ui::bar(QStringLiteral("dockToolbar"), right, 24);
    auto *rbl = static_cast<QHBoxLayout *>(m_resultBar->layout());
    auto *back = ui::toolButton(m_resultBar, QStringLiteral("back"), tr("Back to the folder view"));
    connect(back, &QToolButton::clicked, this, &AssetViewDock::leaveSearch);
    rbl->addWidget(back);
    m_resultLabel = new QLabel(m_resultBar);
    rbl->addWidget(m_resultLabel, 1);
    m_resultBar->hide();
    rl->addWidget(m_resultBar);

    // Content: offline page / grid + properties.
    m_stack = new QStackedWidget(right);
    auto *offline = new QWidget(m_stack);
    offline->setAutoFillBackground(true);
    {
        QPalette p = offline->palette();
        p.setColor(QPalette::Window, theme::kBase);
        offline->setPalette(p);
        auto *ol = new QVBoxLayout(offline);
        ol->addStretch(1);
        m_offlineLabel = ui::placeholder(tr("Not connected to the asset server."), offline);
        ol->addWidget(m_offlineLabel);
        auto *loginBtn = new QPushButton(tr("Log in…"), offline);
        connect(loginBtn, &QPushButton::clicked, this, &AssetViewDock::loginRequested);
        ol->addWidget(loginBtn, 0, Qt::AlignHCenter);
        ol->addStretch(1);
    }
    m_stack->addWidget(offline);

    auto *contentSplit = new QSplitter(Qt::Horizontal, m_stack);
    m_grid = new QListView(contentSplit);
    m_grid->setModel(m_proxy);
    m_delegate = new AssetTileDelegate(m_grid);
    m_grid->setItemDelegate(m_delegate);
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setMovement(QListView::Static);
    m_grid->setUniformItemSizes(true);
    m_grid->setSpacing(2);
    m_grid->setWordWrap(false);
    m_grid->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_grid->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_grid->setDragEnabled(true);
    m_grid->setDragDropMode(QAbstractItemView::DragOnly);
    m_grid->setDefaultDropAction(Qt::CopyAction);
    m_grid->setMouseTracking(true);
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);
    m_grid->viewport()->installEventFilter(this);
    // Scene Tree material icons dropped on the file list are saved into the shown folder.
    m_grid->setAcceptDrops(true);
    m_grid->viewport()->setAcceptDrops(true);
    m_grid->installEventFilter(this);
    m_grid->setStyleSheet(QStringLiteral("QListView { padding: 4px; }"));
    connect(m_grid, &QListView::doubleClicked, this, &AssetViewDock::onActivated);
    connect(m_grid, &QWidget::customContextMenuRequested, this, &AssetViewDock::gridContextMenu);
    connect(m_grid->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        updateStatus();
        updateProperties();
    });
    m_props = new AssetPropertiesPanel(contentSplit);
    m_props->hide();
    contentSplit->addWidget(m_grid);
    contentSplit->addWidget(m_props);
    contentSplit->setStretchFactor(0, 1);
    m_stack->addWidget(contentSplit);
    rl->addWidget(m_stack, 1);

    // Footer: view mode, icon size, filter, count.
    QWidget *footer = ui::bar(QStringLiteral("dockBottomBar"), right, 26);
    auto *ftl = static_cast<QHBoxLayout *>(footer->layout());
    m_viewButton = ui::toolButton(footer, QStringLiteral("grid-view"), tr("Icon view / list view (Ctrl+Shift+1/2)"), true);
    m_viewButton->setChecked(false);
    connect(m_viewButton, &QToolButton::toggled, this, &AssetViewDock::setListMode);
    ftl->addWidget(m_viewButton);
    m_slider = new QSlider(Qt::Horizontal, footer);
    m_slider->setRange(40, 256);
    m_slider->setFixedWidth(80);
    m_slider->setToolTip(tr("Icon size (Ctrl+wheel, Ctrl++ / Ctrl+-)"));
    connect(m_slider, &QSlider::valueChanged, this, &AssetViewDock::setIconSize);
    ftl->addWidget(m_slider);
    m_filter = new QLineEdit(footer);
    m_filter->setPlaceholderText(tr("Filter…"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setMaximumWidth(460);
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &t) {
        m_proxy->setTextFilter(t);
        updateStatus();
    });
    ftl->addWidget(m_filter, 1);
    ftl->addStretch(1);
    m_count = new QLabel(footer);
    ftl->addWidget(m_count);
    rl->addWidget(footer);

    QSettings s;
    const int size = s.value(QStringLiteral("assetView/iconSize"), 80).toInt();
    m_slider->setValue(size);
    setIconSize(size);
    if (s.value(QStringLiteral("assetView/listMode"), false).toBool())
        m_viewButton->setChecked(true);
    return right;
}

bool AssetViewDock::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_grid->viewport()
        && (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove || e->type() == QEvent::Drop)) {
        auto *de = static_cast<QDropEvent *>(e);
        const auto m = ServerTreeModel::materialDrag(de->mimeData());
        if (const QStringList files = ServerTreeModel::localFiles(de->mimeData()); !m && !files.isEmpty()) {
            // ui/editor-m6.md §7.5: files from the file manager go into the shown folder.
            if (m_folder.isNull() || m_items->isSearch()) {
                de->ignore();
                return true;
            }
            de->setDropAction(Qt::CopyAction);
            de->accept();
            if (e->type() == QEvent::Drop)
                emit filesDropped(m_folder, m_folderPath, files);
            return true;
        }
        if (!m)
            return e->type() != QEvent::Drop ? (de->ignore(), true) : true;
        if (m_folder.isNull() || m_items->isSearch()) {
            de->ignore();
            return true;
        }
        de->setDropAction(Qt::CopyAction);
        de->accept();
        if (e->type() == QEvent::Drop) {
            if (m->geometry)
                emit geometrySaveRequested(m_folder, m_folderPath, m->scene, m->handle);
            else
                emit materialSaveRequested(m_folder, m_folderPath, m->scene, m->handle, m->definition);
        }
        return true;
    }
    if (o == m_grid->viewport() && e->type() == QEvent::Wheel) {
        auto *we = static_cast<QWheelEvent *>(e);
        if (we->modifiers() & Qt::ControlModifier) {
            m_slider->setValue(m_slider->value() + (we->angleDelta().y() > 0 ? 8 : -8));
            return true;
        }
    }
    if (o == m_grid && e->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() == Qt::Key_Delete) {
            deleteSelected();
            return true;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            onActivated(m_grid->currentIndex());
            return true;
        }
    }
    // "drop reference": dropping an item on the search field searches its name.
    if (o == m_search && (e->type() == QEvent::DragEnter || e->type() == QEvent::Drop)) {
        auto *de = static_cast<QDropEvent *>(e);
        if (!de->mimeData()->hasFormat(QString::fromLatin1(kAssetMimeType)))
            return false;
        if (e->type() == QEvent::DragEnter) {
            de->acceptProposedAction();
            return true;
        }
        const auto items = decodeDraggedAssets(de->mimeData()->data(QString::fromLatin1(kAssetMimeType)));
        if (!items.isEmpty()) {
            m_search->setText(items.first().name);
            runSearch(items.first().name);
        }
        de->acceptProposedAction();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

void AssetViewDock::setIconSize(int px)
{
    m_delegate->setIconSize(px);
    m_grid->setIconSize(QSize(px, px));
    QSettings().setValue(QStringLiteral("assetView/iconSize"), px);
    // Larger tiles get the large icon unit.
    m_items->setThumbnailUnit(px > 160 ? QStringLiteral("IconLarge") : QStringLiteral("Icon"));
    m_grid->doItemsLayout();
}

void AssetViewDock::setListMode(bool on)
{
    m_delegate->setListMode(on);
    m_grid->setViewMode(on ? QListView::ListMode : QListView::IconMode);
    m_grid->setMovement(QListView::Static);
    m_grid->setWrapping(!on);
    m_slider->setEnabled(!on);
    if (m_viewButton->isChecked() != on)
        m_viewButton->setChecked(on);
    m_viewButton->setIcon(theme::icon(on ? QStringLiteral("list-view") : QStringLiteral("grid-view")));
    QSettings().setValue(QStringLiteral("assetView/listMode"), on);
    m_grid->doItemsLayout();
}

// --- session ---------------------------------------------------------------------------------

void AssetViewDock::onLoggedIn()
{
    m_stack->setCurrentIndex(1);
    m_treeModel->reload();
    m_typesChecked.clear();
    refreshTypeAvailability();
    const QString last = QSettings().value(QStringLiteral("assetView/lastFolder")).toString();
    if (!last.isEmpty() && m_folder.isNull() && !m_explicitSelection) {
        m_treeModel->revealPath(last, [this](const QModelIndex &idx) {
            if (!idx.isValid() || m_explicitSelection || !m_folder.isNull())
                return; // the user (or a caller) chose another folder meanwhile
            for (QModelIndex p = idx.parent(); p.isValid(); p = p.parent())
                m_tree->expand(p);
            m_tree->setCurrentIndex(idx);
            m_tree->scrollTo(idx);
        });
    }
}

void AssetViewDock::onLoggedOut()
{
    m_offlineLabel->setText(m_client->state() == AssetServerClient::State::Connecting
                                    || m_client->state() == AssetServerClient::State::LoggingIn
                                ? tr("Connecting to the asset server…")
                                : tr("Not connected to the asset server."));
    m_stack->setCurrentIndex(0);
    if (m_client->state() == AssetServerClient::State::Connecting || m_client->state() == AssetServerClient::State::LoggingIn)
        return;
    m_treeModel->clear();
    m_items->clear();
    m_folder = {};
    m_folderPath.clear();
    for (QToolButton *b : std::as_const(m_typeButtons))
        b->setEnabled(false);
    updateStatus();
}

void AssetViewDock::checkUnknownTypes()
{
    // A type registered since the login (OBC Control's CONTROL_PROJECT after its first
    // save): read the database's types again, once per unknown id.
    bool unknown = false;
    for (int r = 0; r < m_items->rowCount(); ++r) {
        const int type = m_items->itemAt(r)->rec.type;
        if (type > 0 && hubTypeName(type).isEmpty() && !m_typesChecked.contains(type)) {
            m_typesChecked.insert(type);
            unknown = true;
        }
    }
    if (unknown)
        refreshTypeAvailability();
}

void AssetViewDock::refreshTypeAvailability()
{
    for (QToolButton *b : std::as_const(m_typeButtons))
        b->setEnabled(false);
    // Database-dependent types (material definitions, …) are found by name.
    m_client->objectTypes(this, [this](const GhError &e, QList<GhObjectType> types) {
        if (!e) {
            QList<QPair<int, QString>> list;
            for (const GhObjectType &t : types)
                list.append({t.id, t.name});
            registerHubTypes(list);
            m_items->typesRegistered(); // OBC Control projects get their icon, badge and type name
        }
        const QList<AssetTypeTab> &tabs = assetTypeTabs();
        for (int i = 0; i < tabs.size(); ++i) {
            QToolButton *b = m_typeButtons[i];
            for (int t : tabTypeIds(i))
                m_client->typeExists(t, b, [b](const GhError &e, bool exists) {
                    if (!e && exists)
                        b->setEnabled(true);
                });
        }
    });
}

// --- folders and files ----------------------------------------------------------------------------

void AssetViewDock::selectFolderPath(const QString &path, std::function<void(bool)> done)
{
    m_explicitSelection = true;
    m_treeModel->revealPath(path, [this, done](const QModelIndex &idx) {
        if (idx.isValid()) {
            for (QModelIndex p = idx.parent(); p.isValid(); p = p.parent())
                m_tree->expand(p);
            m_tree->setCurrentIndex(idx);
            m_tree->scrollTo(idx);
        }
        if (done)
            done(idx.isValid());
    });
}

bool AssetViewDock::selectFileInGrid(const GhUuid &id)
{
    const int r = m_items->rowOf(id);
    if (r < 0)
        return false;
    QModelIndex pi = m_proxy->mapFromSource(m_items->index(r));
    if (!pi.isValid()) {
        setTypeTabs({}); // a type filter hides it: show all types
        pi = m_proxy->mapFromSource(m_items->index(r));
        if (!pi.isValid())
            return false;
    }
    m_grid->selectionModel()->select(pi, QItemSelectionModel::ClearAndSelect);
    m_grid->setCurrentIndex(pi);
    m_grid->scrollTo(pi);
    updateStatus();
    return true;
}

void AssetViewDock::revealAsset(const GhUuid &id, std::function<void(bool)> done)
{
    if (id.isNull() || !m_client->isLoggedIn()) {
        if (done)
            done(false);
        return;
    }
    if (!m_items->isSearch() && selectFileInGrid(id)) {
        if (done)
            done(true);
        return;
    }
    // File -> its first folder link -> that folder's path -> reveal the folder, then the file
    // (GetMainFolderID and GetPathName answer only for folders, W§4.1).
    m_client->fileLinks(id, this, [this, id, done](const gh::GhError &e, const gh::GhFileLinks &links) {
        if (e || links.folders.isEmpty()) {
            if (done)
                done(false);
            return;
        }
        const GhUuid folder = links.folders.first().folder;
        m_client->pathName(folder, this, [this, id, folder, done](const gh::GhError &e2, QString path) {
            if (e2 || path.isEmpty()) {
                if (done)
                    done(false);
                return;
            }
            m_pendingReveal = id;
            const bool same = folder == m_folder && !m_items->isSearch();
            selectFolderPath(path, [this, id, same, done](bool ok) {
                if (ok && same && selectFileInGrid(id))
                    m_pendingReveal = {};
                if (done)
                    done(ok);
            });
        });
    });
}

void AssetViewDock::showFolder(const GhUuid &id, const QString &path)
{
    if (m_items->isSearch())
        m_resultBar->hide();
    m_folder = id;
    m_folderPath = path;
    QSettings().setValue(QStringLiteral("assetView/lastFolder"), path);
    addHistory(path);
    reloadFiles();
}

void AssetViewDock::reloadFiles()
{
    if (m_folder.isNull() || !m_client->isLoggedIn())
        return;
    const int gen = ++m_folderGeneration;
    const GhUuid folder = m_folder;
    const QString path = m_folderPath;
    // Keep the selection across refreshes.
    QList<GhUuid> selected;
    for (int r : selectedRows())
        if (const auto *it = m_items->itemAt(r))
            selected.append(it->rec.id);
    m_client->listFiles(folder, this, [this, gen, folder, path, selected](const GhError &e, QList<FileRecord> files) {
        if (gen != m_folderGeneration)
            return;
        if (e) {
            emit errorMessage(tr("Cannot list %1: %2").arg(path, e.message()));
            return;
        }
        if (m_items->isSearch() && m_resultBar->isVisible())
            return; // the user went to search results meanwhile
        m_items->setItems(folder, files);
        checkUnknownTypes();
        for (const GhUuid &id : selected) {
            const int r = m_items->rowOf(id);
            if (r >= 0)
                m_grid->selectionModel()->select(m_proxy->mapFromSource(m_items->index(r)), QItemSelectionModel::Select);
        }
        if (!m_pendingReveal.isNull() && selectFileInGrid(m_pendingReveal))
            m_pendingReveal = {};
        updateStatus();
        emit folderShown(folder, path, int(files.size()));
    });
}

void AssetViewDock::scheduleReload()
{
    m_reloadTimer->start();
}

int AssetViewDock::visibleCount() const
{
    return m_proxy->rowCount();
}

void AssetViewDock::updateStatus()
{
    const int n = m_proxy->rowCount();
    const int sel = int(m_grid->selectionModel()->selectedIndexes().size());
    QString text = n == 1 ? tr("1 item") : tr("%1 items").arg(n);
    if (sel > 0)
        text += tr(" | %1 selected").arg(sel);
    m_count->setText(text);
}

void AssetViewDock::onTypeTabClicked(int i)
{
    QToolButton *clicked = m_typeButtons[i];
    const bool ctrl = QApplication::keyboardModifiers() & Qt::ControlModifier;
    if (!ctrl) {
        // Plain click: show only this type; clicking the only active tab again shows all.
        const bool nowChecked = clicked->isChecked();
        for (QToolButton *b : std::as_const(m_typeButtons))
            b->setChecked(false);
        clicked->setChecked(nowChecked);
    }
    updateTypeFilter();
}

void AssetViewDock::setTypeTabs(const QStringList &letters)
{
    const QList<AssetTypeTab> &tabs = assetTypeTabs();
    for (int i = 0; i < tabs.size(); ++i)
        m_typeButtons[i]->setChecked(letters.contains(tabs[i].letter));
    updateTypeFilter();
}

void AssetViewDock::updateTypeFilter()
{
    QSet<int> types;
    const QList<AssetTypeTab> &tabs = assetTypeTabs();
    for (int i = 0; i < tabs.size(); ++i)
        if (m_typeButtons[i]->isChecked())
            for (int t : tabTypeIds(i))
                types.insert(t);
    m_proxy->setTypeFilter(types);
    updateStatus();
}

QList<DraggedAsset> AssetViewDock::selectedAssets() const
{
    QList<DraggedAsset> out;
    for (int r : selectedRows())
        if (const auto *it = m_items->itemAt(r))
            out.append({it->rec.id, it->rec.type, it->rec.name, it->folder});
    return out;
}

namespace {
bool allImages(const QList<DraggedAsset> &items)
{
    if (items.isEmpty())
        return false;
    for (const DraggedAsset &d : items)
        if (d.type != int(ObjectType::Image) || d.id.isNull())
            return false;
    return true;
}
} // namespace

bool AssetViewDock::canExport(const QList<DraggedAsset> &items) const
{
    if (items.isEmpty() || !m_exportFilter)
        return false;
    const int type = items.first().type;
    if (type != int(ObjectType::Geometry) && type != int(ObjectType::Scene))
        return false;
    for (const DraggedAsset &d : items)
        if (d.type != type || d.id.isNull())
            return false;
    return m_exportFilter(type);
}

void AssetViewDock::exportSelected()
{
    const QList<DraggedAsset> items = selectedAssets();
    if (allImages(items))
        emit exportImagesRequested(items);
    else if (canExport(items))
        emit exportAssetsRequested(items);
}

QList<int> AssetViewDock::selectedRows() const
{
    QList<int> rows;
    const QModelIndexList sel = m_grid->selectionModel()->selectedIndexes();
    for (const QModelIndex &i : sel)
        rows.append(m_proxy->mapToSource(i).row());
    std::sort(rows.begin(), rows.end());
    return rows;
}

void AssetViewDock::onActivated(const QModelIndex &proxyIndex)
{
    if (!proxyIndex.isValid())
        return;
    const auto *it = m_items->itemAt(m_proxy->mapToSource(proxyIndex).row());
    if (!it)
        return;
    addHistory(m_folderPath);
    if (isControlProjectType(it->rec.type)) {
        // Not an editor asset: the editor offers to open it in OBC Control (§2.9).
        emit controlProjectOpenRequested({it->rec.id, it->rec.type, it->rec.name, it->folder});
        return;
    }
    if (it->rec.type == ObjectType::Scene) {
        emit openSceneRequested(it->rec.id.toEngineString(), it->rec.name);
        return;
    }
    // Anything else goes into the scene as if dropped on the empty space of the Scene Tree.
    emit addToSceneRequested({it->rec.id, it->rec.type, it->rec.name, it->folder});
}

// --- search --------------------------------------------------------------------------------------------

void AssetViewDock::runSearch(const QString &text)
{
    if (text.isEmpty()) {
        leaveSearch();
        return;
    }
    if (!m_client->isLoggedIn())
        return;
    m_resultLabel->setText(tr("Freetext: %1 — searching…").arg(text));
    m_resultBar->show();
    ++m_folderGeneration;
    m_client->search(text, this, [this, text](const GhError &e, QList<SearchHit> hits) {
        if (e) {
            m_resultLabel->setText(tr("Freetext: %1 — %2").arg(text, e.message()));
            return;
        }
        m_lastSearch = text;
        m_lastHits = hits;
        m_lastResults->setEnabled(true);
        m_items->setSearchResults(hits);
        checkUnknownTypes();
        m_resultLabel->setText(hits.size() == 1 ? tr("Freetext: %1 — 1 result").arg(text)
                                                : tr("Freetext: %1 — %2 results").arg(text).arg(hits.size()));
        updateStatus();
    });
}

void AssetViewDock::leaveSearch()
{
    m_resultBar->hide();
    if (m_items->isSearch()) {
        m_items->clear();
        if (!m_folder.isNull())
            reloadFiles();
    }
}

void AssetViewDock::loadSearches()
{
    m_savedSearches = QSettings().value(QStringLiteral("assetView/savedSearches")).toStringList();
    m_saved->clear();
    for (const QString &s : std::as_const(m_savedSearches))
        m_saved->addItem(new QListWidgetItem(theme::icon(QStringLiteral("saved-search")), s));
}

void AssetViewDock::saveSearches()
{
    QSettings().setValue(QStringLiteral("assetView/savedSearches"), m_savedSearches);
    loadSearches();
}

// --- history / bookmarks (kept locally; the original stores them on the hub) ---------------

void AssetViewDock::addHistory(const QString &path)
{
    if (path.isEmpty())
        return;
    QSettings s;
    QStringList h = s.value(QStringLiteral("assetView/history")).toStringList();
    h.removeAll(path);
    h.prepend(path);
    while (h.size() > 20)
        h.removeLast();
    s.setValue(QStringLiteral("assetView/history"), h);
}

void AssetViewDock::rebuildHistoryMenu()
{
    m_historyMenu->clear();
    const QStringList h = QSettings().value(QStringLiteral("assetView/history")).toStringList();
    for (const QString &p : h)
        m_historyMenu->addAction(theme::icon(QStringLiteral("gh-folder")), p, this, [this, p] { selectFolderPath(p); });
    if (h.isEmpty())
        m_historyMenu->addAction(tr("(empty)"))->setEnabled(false);
    else {
        m_historyMenu->addSeparator();
        m_historyMenu->addAction(tr("Clear history"), this, [] { QSettings().remove(QStringLiteral("assetView/history")); });
    }
}

void AssetViewDock::rebuildBookmarkMenu()
{
    m_bookmarkMenu->clear();
    QStringList b = QSettings().value(QStringLiteral("assetView/bookmarks")).toStringList();
    b.sort(Qt::CaseInsensitive);
    QAction *add = m_bookmarkMenu->addAction(theme::icon(QStringLiteral("plus")), tr("Bookmark current folder"), this, [this] {
        QSettings s;
        QStringList list = s.value(QStringLiteral("assetView/bookmarks")).toStringList();
        if (!m_folderPath.isEmpty() && !list.contains(m_folderPath))
            list.append(m_folderPath);
        s.setValue(QStringLiteral("assetView/bookmarks"), list);
    });
    add->setEnabled(!m_folderPath.isEmpty());
    m_bookmarkMenu->addSeparator();
    for (const QString &p : std::as_const(b)) {
        QMenu *sub = m_bookmarkMenu->addMenu(theme::icon(QStringLiteral("gh-folder")), p);
        sub->addAction(tr("Go to"), this, [this, p] { selectFolderPath(p); });
        sub->addAction(theme::icon(QStringLiteral("trash")), tr("Remove bookmark"), this, [p] {
            QSettings s;
            QStringList list = s.value(QStringLiteral("assetView/bookmarks")).toStringList();
            list.removeAll(p);
            s.setValue(QStringLiteral("assetView/bookmarks"), list);
        });
    }
}

// --- context menus and actions -------------------------------------------------------------------

void AssetViewDock::treeContextMenu(const QPoint &pos)
{
    if (!m_client->isLoggedIn())
        return;
    const QModelIndex idx = m_tree->indexAt(pos);
    QMenu menu;
    if (idx.isValid()) {
        const GhUuid id = m_treeModel->idAt(idx);
        menu.addAction(theme::icon(QStringLiteral("gh-folder")), tr("Create Subfolder…"), this, [this, id] { createFolder(id); });
        menu.addAction(tr("Rename"), QKeySequence(Qt::Key_F2), this, [this, idx] { m_tree->edit(idx); });
        menu.addAction(theme::icon(QStringLiteral("trash")), tr("Delete…"), this, [this, idx] { deleteFolder(idx); });
        menu.addSeparator();
        menu.addAction(theme::icon(QStringLiteral("bookmark")), tr("Add to Bookmarks"), this, [this, idx] {
            QSettings s;
            QStringList list = s.value(QStringLiteral("assetView/bookmarks")).toStringList();
            const QString p = m_treeModel->pathOf(idx);
            if (!list.contains(p))
                list.append(p);
            s.setValue(QStringLiteral("assetView/bookmarks"), list);
        });
        menu.addAction(tr("Copy Path"), this, [this, idx] { QApplication::clipboard()->setText(m_treeModel->pathOf(idx)); });
        menu.addAction(tr("Copy UUID"), this, [id] { QApplication::clipboard()->setText(id.toEngineString()); });
        menu.addSeparator();
        menu.addAction(theme::icon(QStringLiteral("refresh")), tr("Refresh"), this, [this, id] { m_treeModel->refresh(id); });
    } else {
        menu.addAction(theme::icon(QStringLiteral("gh-folder")), tr("Create Root Folder…"), this,
                       [this] { createFolder(m_client->rootId()); });
        menu.addAction(theme::icon(QStringLiteral("refresh")), tr("Refresh"), this, [this] { m_treeModel->refresh({}); });
    }
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void AssetViewDock::gridContextMenu(const QPoint &pos)
{
    if (!m_client->isLoggedIn())
        return;
    const QModelIndex idx = m_grid->indexAt(pos);
    if (idx.isValid() && !m_grid->selectionModel()->isSelected(idx))
        m_grid->setCurrentIndex(idx);
    const QList<int> rows = selectedRows();
    QMenu menu;
    if (!rows.isEmpty()) {
        const auto *first = m_items->itemAt(rows.first());
        const bool inFolder = !first->folder.isNull();
        if (rows.size() == 1 && first->rec.type == ObjectType::Scene)
            menu.addAction(theme::icon(QStringLiteral("scene")), tr("Open Scene"), this,
                           [this, idx] { onActivated(idx.isValid() ? idx : m_grid->currentIndex()); });
        if (rows.size() == 1 && isControlProjectType(first->rec.type))
            menu.addAction(theme::icon(QStringLiteral("obc-control")), tr("Open in OBC Control…"), this,
                           [this, idx] { onActivated(idx.isValid() ? idx : m_grid->currentIndex()); });
        const QList<DraggedAsset> picked = selectedAssets();
        if (allImages(picked) || canExport(picked)) {
            // Image items (guide "Asset View", Images): exported through the engine.
            // Geometries (OBJ) and scenes (FBX): OBC's addition, through an OBC renderer.
            menu.addAction(tr("Export…"), QKeySequence(Qt::CTRL | Qt::Key_E), this, &AssetViewDock::exportSelected);
            menu.addSeparator();
        }
        QAction *rename = menu.addAction(tr("Rename"), QKeySequence(Qt::Key_F2), this, &AssetViewDock::renameSelected);
        rename->setEnabled(rows.size() == 1 && inFolder && first->checkedOutBy <= 0);
        QAction *dup = menu.addAction(tr("Duplicate"), this, &AssetViewDock::duplicateSelected);
        dup->setEnabled(rows.size() == 1 && inFolder);
        QAction *del = menu.addAction(theme::icon(QStringLiteral("trash")), tr("Delete…"), QKeySequence(Qt::Key_Delete), this,
                                      &AssetViewDock::deleteSelected);
        del->setEnabled(inFolder);
        menu.addSeparator();
        menu.addAction(tr("Check Out"), QKeySequence(Qt::CTRL | Qt::Key_O), this, [this] { checkOutSelected(true); });
        menu.addAction(tr("Check In"), QKeySequence(Qt::CTRL | Qt::Key_I), this, [this] { checkOutSelected(false); });
        menu.addSeparator();
        menu.addAction(tr("Copy UUID"), QKeySequence(Qt::CTRL | Qt::Key_U), this, [this] { copySelectedIds(false); });
        menu.addAction(tr("Copy Path"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_U), this, [this] { copySelectedIds(true); });
        menu.addAction(theme::icon(QStringLiteral("properties")), tr("Properties"), QKeySequence(Qt::CTRL | Qt::Key_P), this,
                       [this] { m_propsButton->setChecked(true); });
        menu.addAction(theme::icon(QStringLiteral("archive")), tr("Add to Archive"), this,
                       [this] { emit addToArchiveRequested(selectedAssets()); });
        menu.addSeparator();
    }
    if (!m_folder.isNull()) {
        menu.addAction(theme::icon(QStringLiteral("scene")), tr("Create New Scene…"), this,
                       [this] { emit createSceneRequested(m_folderPath); });
        menu.addAction(theme::icon(QStringLiteral("gh-folder")), tr("New Folder…"), this, [this] { createFolder(m_folder); });
    }
    menu.addAction(theme::icon(QStringLiteral("refresh")), tr("Refresh"), QKeySequence(Qt::Key_F5), this, &AssetViewDock::reloadFiles);
    menu.exec(m_grid->viewport()->mapToGlobal(pos));
}

void AssetViewDock::createFolder(const GhUuid &parent)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New Folder"), tr("Folder name:"), QLineEdit::Normal,
                                               QStringLiteral("NewFolder"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    QString why;
    if (!AssetServerClient::isValidName(name, &why))
        return emit errorMessage(why);
    m_client->createFolder(parent, name, this, [this, parent, name](const GhError &e, GhUuid) {
        if (e)
            return emit errorMessage(tr("Cannot create folder %1: %2").arg(name, e.message()));
        emit statusMessage(tr("Folder %1 created").arg(name), 3000);
        m_treeModel->refresh(parent == m_client->rootId() ? GhUuid() : parent);
        if (QModelIndex idx = m_treeModel->indexFor(parent); idx.isValid())
            m_tree->expand(idx);
    });
}

void AssetViewDock::deleteFolder(const QModelIndex &idx)
{
    const GhUuid id = m_treeModel->idAt(idx);
    const GhUuid parent = m_treeModel->parentIdOf(id);
    const QString path = m_treeModel->pathOf(idx);
    if (QMessageBox::question(this, tr("Delete Folder"), tr("Delete the folder %1?\nOnly empty folders can be deleted.").arg(path))
        != QMessageBox::Yes)
        return;
    m_client->deleteFolder(parent, id, this, [this, parent, path](const GhError &e) {
        if (e)
            return emit errorMessage(tr("Cannot delete %1: %2").arg(path, e.message()));
        emit statusMessage(tr("Folder %1 deleted").arg(path), 3000);
        m_treeModel->refresh(parent == m_client->rootId() ? GhUuid() : parent);
    });
}

void AssetViewDock::renameSelected()
{
    const QModelIndexList sel = m_grid->selectionModel()->selectedIndexes();
    if (sel.size() == 1)
        m_grid->edit(sel.first());
}

void AssetViewDock::deleteSelected()
{
    QList<DraggedAsset> items;
    for (int r : selectedRows())
        if (const auto *it = m_items->itemAt(r))
            items.append({it->rec.id, it->rec.type, it->rec.name, it->folder});
    deleteAssets(items);
}

void AssetViewDock::deleteAssets(const QList<DraggedAsset> &in)
{
    QList<DraggedAsset> items;
    bool allHere = true;
    for (const DraggedAsset &a : in) {
        if (a.folder.isNull() || a.id.isNull())
            continue;
        items.append(a);
        allHere = allHere && a.folder == m_folder;
    }
    if (items.isEmpty())
        return;
    const QString what = items.size() == 1 ? items.first().name : tr("%1 items").arg(items.size());
    const QString where = allHere ? m_folderPath : tr("their folders");
    if (QMessageBox::question(this, tr("Delete"),
                              tr("Delete %1 from %2?\n\nOnly the link in this folder is removed; other folder links and "
                                 "references are kept.")
                                  .arg(what, where))
        != QMessageBox::Yes)
        return;
    for (const auto &it : items)
        m_client->deleteFile(it.folder, it.id, this, [this, name = it.name](const GhError &e) {
            if (e)
                emit errorMessage(tr("Cannot delete %1: %2").arg(name, e.message()));
            scheduleReload();
        });
}

void AssetViewDock::duplicateSelected()
{
    const QList<int> rows = selectedRows();
    if (rows.size() != 1)
        return;
    const auto *it = m_items->itemAt(rows.first());
    if (!it || it->folder.isNull())
        return;
    QStringList existing;
    for (int i = 0; i < m_items->rowCount(); ++i)
        existing << m_items->itemAt(i)->rec.name;
    QString proposal = it->rec.name + QStringLiteral("_copy");
    for (int n = 2; existing.contains(proposal); ++n)
        proposal = QStringLiteral("%1_copy%2").arg(it->rec.name).arg(n);
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Duplicate"), tr("Name of the copy:"), QLineEdit::Normal, proposal, &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    QString why;
    if (!AssetServerClient::isValidName(name, &why))
        return emit errorMessage(why);
    m_client->duplicateFile(it->folder, it->rec.id, name, this, [this, name](const GhError &e, GhUuid) {
        if (e)
            return emit errorMessage(tr("Duplicate failed: %1").arg(e.message()));
        emit statusMessage(tr("Duplicated as %1").arg(name), 3000);
        scheduleReload();
    });
}

void AssetViewDock::checkOutSelected(bool out)
{
    for (int r : selectedRows()) {
        const auto *it = m_items->itemAt(r);
        if (!it)
            continue;
        const GhUuid id = it->rec.id;
        auto done = [this, id, out, name = it->rec.name](const GhError &e) {
            if (e)
                return emit errorMessage(tr("%1 failed for %2: %3").arg(out ? tr("Check out") : tr("Check in"), name, e.message()));
            m_items->refreshLockState(id);
        };
        if (out)
            m_client->checkOut(id, this, done);
        else
            m_client->checkIn(id, this, done);
    }
}

void AssetViewDock::copySelectedIds(bool paths)
{
    QStringList out;
    for (int r : selectedRows())
        if (const auto *it = m_items->itemAt(r))
            out << (paths ? m_folderPath + u'/' + it->rec.name : it->rec.id.toEngineString());
    if (!out.isEmpty())
        QApplication::clipboard()->setText(out.join(u'\n'));
}

void AssetViewDock::showProperties(bool on)
{
    m_props->setVisible(on);
    updateProperties();
}

void AssetViewDock::updateProperties()
{
    if (!m_props->isVisible())
        return;
    const QList<int> rows = selectedRows();
    if (rows.size() != 1) {
        m_props->clearAll();
        m_props->setEnabled(false); // disabled for multiple selections (as documented)
        return;
    }
    m_props->setEnabled(true);
    const auto *it = m_items->itemAt(rows.first());
    m_props->shown = it->rec.id;
    m_props->setPreview(it->thumb);
    m_props->set(QStringLiteral("Name"), it->rec.name);
    m_props->set(QStringLiteral("Type"), assetTypeName(it->rec.type));
    m_props->set(QStringLiteral("Path"), it->folder.isNull() ? QString() : m_folderPath + u'/' + it->rec.name);
    m_props->set(QStringLiteral("Owner"), m_client->userNick(it->rec.owner));
    m_props->set(QStringLiteral("Size"), fmtSize(it->rec.size));
    m_props->set(QStringLiteral("Created"), fmtTime(it->rec.created));
    m_props->set(QStringLiteral("Modified"), fmtTime(it->rec.modified));
    m_props->set(QStringLiteral("Links"), QString::number(it->rec.links));
    m_props->set(QStringLiteral("UUID"), it->rec.id.toEngineString());
    m_props->set(QStringLiteral("Locked by"), QString());
    m_props->set(QStringLiteral("Checked out by"), QString());
    const GhUuid id = it->rec.id;
    m_client->objectInfo(id, this, [this, id](const GhError &e, GhObjectInfo info) {
        if (e || m_props->shown != id)
            return;
        m_props->set(QStringLiteral("Owner"), m_client->userNick(info.owner));
        m_props->set(QStringLiteral("Locked by"), info.lockedBy ? m_client->userNick(info.lockedBy) : tr("—"));
        m_props->set(QStringLiteral("Checked out by"), info.checkedOutBy ? m_client->userNick(info.checkedOutBy) : tr("—"));
        m_props->set(QStringLiteral("Created"), fmtTime(info.created));
        m_props->set(QStringLiteral("Modified"), fmtTime(info.modified));
    });
}

void AssetViewDock::onAssetsDropped(const GhUuid &folder, const QList<DraggedAsset> &items, Qt::DropAction action)
{
    if (action == Qt::LinkAction) {
        emit statusMessage(tr("Creating folder links is not supported yet; use Shift to move or a plain drop to copy."), 5000);
        return;
    }
    for (const DraggedAsset &d : items) {
        if (d.folder.isNull() || d.folder == folder)
            continue;
        if (action == Qt::MoveAction) {
            m_client->moveFile(d.folder, d.id, folder, this, [this, name = d.name](const GhError &e) {
                if (e)
                    emit errorMessage(tr("Cannot move %1: %2").arg(name, e.message()));
                else
                    emit statusMessage(tr("Moved %1").arg(name), 3000);
                scheduleReload();
            });
        } else {
            m_client->copyFile(d.folder, d.id, folder, this, [this, name = d.name](const GhError &e, GhUuid) {
                if (e)
                    emit errorMessage(tr("Cannot copy %1: %2").arg(name, e.message()));
                else
                    emit statusMessage(tr("Copied %1").arg(name), 3000);
                scheduleReload();
            });
        }
    }
}

void AssetViewDock::assetSaved(const GhUuid &folder)
{
    m_treeModel->refresh(folder == m_client->rootId() ? GhUuid() : folder);
    if (folder == m_folder)
        scheduleReload();
}

void AssetViewDock::findFile(const GhUuid &folder, const QString &name, int type, std::function<void(GhUuid)> done)
{
    if (!m_client->isLoggedIn())
        return done({});
    m_client->fileId(folder, name, type, this, [done](const GhError &e, const GhUuid &id) { done(e ? GhUuid() : id); });
}

// --- live refresh (Receiver callbacks, §9) ----------------------------------------------------------

void AssetViewDock::handleFolderChanged(const GhUuid &folder, int what)
{
    if (what == Update::FolderAdded || what == Update::FolderRemoved)
        m_treeModel->refresh(folder == m_client->rootId() ? GhUuid() : folder);
    if (folder == m_folder && !m_items->isSearch())
        scheduleReload();
}

void AssetViewDock::handleFileChanged(const GhUuid &id, int what)
{
    if (what == Update::FolderRenamed) {
        const GhUuid parent = m_treeModel->parentIdOf(id);
        m_treeModel->refresh(parent == m_client->rootId() ? GhUuid() : parent);
        return;
    }
    if (m_items->rowOf(id) < 0)
        return;
    if (what == Update::LockChanged)
        m_items->refreshLockState(id);
    else if (!m_items->isSearch())
        scheduleReload();
}

void AssetViewDock::handleDbEvent(const GhUuid &a, const GhUuid &b, const GhUuid &c, int event)
{
    auto treeRefresh = [this](const GhUuid &f) { m_treeModel->refresh(f == m_client->rootId() ? GhUuid() : f); };
    switch (event) {
    case DbEvent::FolderCreated:
    case DbEvent::FolderDeleted:
        treeRefresh(a);
        break;
    case DbEvent::FolderRenamed:
        treeRefresh(b);
        break;
    case DbEvent::FileAdded:
    case DbEvent::FileLinkRemoved:
    case DbEvent::LinkRenamed:
        if (a == m_folder && !m_items->isSearch())
            scheduleReload();
        break;
    case DbEvent::FileMoved:
        if ((a == m_folder || b == m_folder) && !m_items->isSearch())
            scheduleReload();
        Q_UNUSED(c);
        break;
    case DbEvent::FileLocked:
    case DbEvent::FileUnlocked:
    case DbEvent::CheckedOut:
    case DbEvent::CheckedIn:
        if (m_items->rowOf(a) >= 0)
            m_items->refreshLockState(a);
        break;
    default:
        break;
    }
}

} // namespace obc
