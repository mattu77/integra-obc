#include "AssetPickerDialog.h"
#include "help/HelpMenu.h"

#include "DatabaseSession.h"

#include "Theme.h"
#include "assets/AssetItemsModel.h"
#include "assets/ServerTreeModel.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>

namespace obc::control {

namespace {
// "SCENE*/a/b/name", "a/b/name", "/a/b/name" → {"/a/b", "name"}; a uuid or handle → {}.
std::pair<QString, QString> splitCurrent(QString t)
{
    t = t.trimmed();
    if (t.size() >= 2 && t.startsWith(u'"') && t.endsWith(u'"'))
        t = t.mid(1, t.size() - 2);
    const qsizetype star = t.indexOf(u'*');
    if (star > 0 && !t.left(star).contains(u'/'))
        t = t.mid(star + 1);
    if (t.isEmpty() || t.startsWith(u'<') || t.startsWith(u'#'))
        return {};
    if (!t.startsWith(u'/'))
        t.prepend(u'/');
    const qsizetype slash = t.lastIndexOf(u'/');
    return {slash <= 0 ? QStringLiteral("/") : t.left(slash), t.mid(slash + 1)};
}
} // namespace

AssetPickerDialog::AssetPickerDialog(gh::AssetServerClient *client, int type, const QString &current, QWidget *parent)
    : QDialog(parent)
    , m_client(client)
    , m_type(type)
{
    setObjectName(QStringLiteral("AssetPickerDialog"));
    help::setHelpId(this, help::id::ControlAssetPicker);
    setWindowTitle(type == gh::ObjectType::Scene   ? QStringLiteral("Choose a scene")
                   : type == gh::ObjectType::Image ? QStringLiteral("Choose an image")
                                                   : QStringLiteral("Choose %1").arg(gh::objectTypeName(type)));
    setWindowIcon(theme::icon(QStringLiteral("database")));
    auto *lay = new QVBoxLayout(this);
    m_filter = new QLineEdit;
    m_filter->setClearButtonEnabled(true);
    m_filter->setPlaceholderText(QStringLiteral("Filter this folder by name · Enter searches the whole database"));
    lay->addWidget(m_filter);

    auto *split = new QSplitter(Qt::Horizontal);
    m_tree = new ServerTreeModel(client, this);
    m_treeView = new QTreeView;
    m_treeView->setModel(m_tree);
    m_treeView->setHeaderHidden(true);
    m_treeView->setDragEnabled(false);
    m_treeView->setAcceptDrops(false);
    m_treeView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    split->addWidget(m_treeView);

    m_items = new AssetItemsModel(client, this);
    m_proxy = new AssetFilterProxy(this);
    m_proxy->setSourceModel(m_items);
    m_proxy->setTypeFilter({type});
    m_proxy->setSort(AssetFilterProxy::SortKey::Name, Qt::AscendingOrder);
    m_list = new QListView;
    m_list->setModel(m_proxy);
    m_delegate = new AssetTileDelegate(m_list);
    m_delegate->setListMode(true);
    m_list->setItemDelegate(m_delegate);
    m_list->setViewMode(QListView::ListMode);
    m_list->setUniformItemSizes(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setDragEnabled(false);
    split->addWidget(m_list);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    lay->addWidget(split, 1);

    m_status = new QLabel;
    m_status->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    m_status->setWordWrap(true);
    lay->addWidget(m_status);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = box->button(QDialogButtonBox::Ok);
    connect(box, &QDialogButtonBox::accepted, this, &AssetPickerDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);

    connect(m_treeView->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &i) { showFolder(i); });
    connect(m_list, &QListView::doubleClicked, this, [this] { accept(); });
    connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, &AssetPickerDialog::updateState);
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &t) {
        if (m_items->isSearch() && t.trimmed().isEmpty()) {
            // Back from the search results to the folder.
            const QModelIndex cur = m_treeView->currentIndex();
            if (cur.isValid())
                showFolder(cur);
            else
                m_items->clear();
        }
        m_proxy->setTextFilter(m_items->isSearch() ? QString() : t);
        updateState();
    });
    connect(m_filter, &QLineEdit::returnPressed, this, [this] { search(m_filter->text()); });
    connect(m_tree, &ServerTreeModel::loadError, this, [this](const QString &e) { m_status->setText(e); });

    m_tree->reload();
    const auto [folder, name] = splitCurrent(current);
    if (!folder.isEmpty()) {
        m_selectName = name;
        openFolder(folder);
    }
    updateState();
    resize(720, 480);
}

void AssetPickerDialog::openFolder(const QString &path, std::function<void(bool)> done)
{
    QPointer<AssetPickerDialog> self(this);
    m_tree->revealPath(path, [self, done](const QModelIndex &idx) {
        if (!self)
            return;
        if (!idx.isValid()) {
            if (done)
                done(false);
            return;
        }
        for (QModelIndex p = idx.parent(); p.isValid(); p = p.parent())
            self->m_treeView->expand(p);
        self->m_treeView->selectionModel()->blockSignals(true);
        self->m_treeView->setCurrentIndex(idx);
        self->m_treeView->selectionModel()->blockSignals(false);
        self->m_treeView->scrollTo(idx);
        self->showFolder(idx, done);
    });
}

void AssetPickerDialog::showFolder(const QModelIndex &treeIndex, std::function<void(bool)> done)
{
    const gh::GhUuid folder = m_tree->idAt(treeIndex);
    m_folderPath = m_tree->pathOf(treeIndex);
    const int gen = ++m_generation;
    if (folder.isNull()) {
        m_items->clear();
        if (done)
            done(false);
        return;
    }
    m_status->setText(QStringLiteral("Reading %1…").arg(m_folderPath));
    m_client->listFiles(folder, this, [this, gen, folder, done](const gh::GhError &e, QList<gh::FileRecord> files) {
        if (gen != m_generation)
            return;
        if (e) {
            m_status->setText(QStringLiteral("Cannot list %1: %2").arg(m_folderPath, e.message()));
            if (done)
                done(false);
            return;
        }
        m_items->setItems(folder, files);
        m_proxy->setTextFilter(m_filter->text());
        if (!m_selectName.isEmpty()) {
            selectAsset(m_selectName);
            m_selectName.clear();
        }
        updateState();
        if (done)
            done(true);
    });
}

bool AssetPickerDialog::selectAsset(const QString &name)
{
    for (int r = 0; r < m_proxy->rowCount(); ++r) {
        const QModelIndex i = m_proxy->index(r, 0);
        if (i.data(Qt::DisplayRole).toString() == name) {
            m_list->setCurrentIndex(i);
            m_list->scrollTo(i);
            return true;
        }
    }
    return false;
}

QStringList AssetPickerDialog::listedNames() const
{
    QStringList names;
    for (int r = 0; r < m_proxy->rowCount(); ++r)
        names << m_proxy->index(r, 0).data(Qt::DisplayRole).toString();
    return names;
}

void AssetPickerDialog::search(const QString &textIn, std::function<void(bool)> done)
{
    const QString text = textIn.trimmed();
    if (text.isEmpty()) {
        if (done)
            done(false);
        return;
    }
    const int gen = ++m_generation;
    m_status->setText(QStringLiteral("Searching the database for \"%1\"…").arg(text));
    m_client->search(text, this, [this, gen, text, done](const gh::GhError &e, QList<gh::SearchHit> hits) {
        if (gen != m_generation)
            return;
        if (e) {
            m_status->setText(QStringLiteral("Search failed: %1").arg(e.message()));
            if (done)
                done(false);
            return;
        }
        m_items->setSearchResults(hits);
        m_proxy->setTextFilter(QString());
        updateState();
        m_status->setText(QStringLiteral("Search results for \"%1\" (clear the filter to go back to the folder)").arg(text));
        if (done)
            done(true);
    });
}

void AssetPickerDialog::setSaveMode(const QString &name)
{
    if (!m_name) {
        auto *row = new QHBoxLayout;
        row->addWidget(new QLabel(QStringLiteral("Name:")));
        m_name = new QLineEdit;
        m_name->setObjectName(QStringLiteral("saveName"));
        row->addWidget(m_name, 1);
        static_cast<QVBoxLayout *>(layout())->insertLayout(layout()->count() - 2, row);
        connect(m_name, &QLineEdit::textChanged, this, &AssetPickerDialog::updateState);
        connect(m_name, &QLineEdit::returnPressed, this, &AssetPickerDialog::accept);
        connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &i) {
            if (i.isValid() && !m_items->isSearch())
                m_name->setText(i.data(Qt::DisplayRole).toString());
        });
    }
    m_name->setText(name);
    updateState();
}

void AssetPickerDialog::updateState()
{
    const QModelIndex cur = m_list->currentIndex();
    if (m_name) {
        QString why;
        const QString name = m_name->text().trimmed();
        const bool valid = !name.isEmpty() && gh::AssetServerClient::isValidName(name, &why);
        m_ok->setEnabled(valid && !m_folderPath.isEmpty() && !m_items->isSearch());
        if (!m_client->isLoggedIn())
            m_status->setText(QStringLiteral("Not logged in to the database."));
        else if (m_folderPath.isEmpty() || m_items->isSearch())
            m_status->setText(QStringLiteral("Choose a folder."));
        else if (!name.isEmpty() && !valid)
            m_status->setText(QStringLiteral("Not a valid name: %1").arg(why));
        else
            m_status->setText((m_folderPath.endsWith(u'/') ? m_folderPath : m_folderPath + u'/') + name);
        return;
    }
    m_ok->setEnabled(cur.isValid());
    if (m_items->isSearch())
        return;
    if (!m_client->isLoggedIn()) {
        m_status->setText(QStringLiteral("Not logged in to the database."));
    } else if (cur.isValid()) {
        const QString path = m_folderPath.endsWith(u'/') ? m_folderPath + cur.data(Qt::DisplayRole).toString()
                                                         : m_folderPath + u'/' + cur.data(Qt::DisplayRole).toString();
        m_status->setText(path);
        if (m_detailFn) {
            const int gen = ++m_detailGeneration;
            QPointer<AssetPickerDialog> self(this);
            m_detailFn(path, [self, gen, path](const QString &detail) {
                if (self && gen == self->m_detailGeneration && !detail.isEmpty())
                    self->m_status->setText(QStringLiteral("%1 — %2").arg(path, detail));
            });
        }
    } else if (m_folderPath.isEmpty()) {
        m_status->setText(QStringLiteral("Choose a folder."));
    } else {
        m_status->setText(QStringLiteral("%1: %2 shown").arg(m_folderPath).arg(m_proxy->rowCount()));
    }
}

void AssetPickerDialog::accept()
{
    if (m_name) {
        if (!m_ok->isEnabled())
            return;
        m_path = (m_folderPath.endsWith(u'/') ? m_folderPath : m_folderPath + u'/') + m_name->text().trimmed();
        QDialog::accept();
        return;
    }
    const QModelIndex cur = m_list->currentIndex();
    if (!cur.isValid())
        return;
    const QString name = cur.data(Qt::DisplayRole).toString();
    const gh::GhUuid id = cur.data(AssetItemsModel::IdRole).value<gh::GhUuid>();
    if (!m_items->isSearch()) {
        m_path = (m_folderPath.endsWith(u'/') ? m_folderPath : m_folderPath + u'/') + name;
        QDialog::accept();
        return;
    }
    // A search hit: its path from the database, else its uuid.
    m_ok->setEnabled(false);
    m_client->pathName(id, this, [this, id](const gh::GhError &e, QString p) {
        m_path = !e && p.startsWith(u'/') && p.size() > 1 ? p : id.toEngineString();
        QDialog::accept();
    });
}

void AssetPickerDialog::pick(DatabaseSession *db, QWidget *parent, int type, const QString &current,
                             std::function<void(const QString &)> picked)
{
    if (!db)
        return;
    QPointer<QWidget> guard(parent);
    db->ensureLoggedIn(parent, [db, guard, type, current, picked](bool ok) {
        if (!ok || !guard)
            return;
        auto *d = new AssetPickerDialog(db->client(), type, current, guard);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowModality(Qt::WindowModal);
        connect(d, &QDialog::accepted, d, [d, picked] {
            if (picked)
                picked(d->path());
        });
        d->open();
    });
}

} // namespace obc::control
