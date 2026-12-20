#include "FontManagementDock.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"

#include "Widgets.h"
#include "assets/ServerTreeModel.h"
#include "gh/GhRecords.h"
#include "model/FontManagement.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace obc {

namespace {

QStringList fontFiles(const QMimeData *m)
{
    QStringList out;
    if (!m || !m->hasUrls())
        return out;
    for (const QUrl &u : m->urls())
        if (u.isLocalFile() && fontmgmt::isFontFile(u.toLocalFile()) && QFileInfo(u.toLocalFile()).isFile())
            out << u.toLocalFile();
    return out;
}

QString stateText(const fontmgmt::ImportEntry &e)
{
    using S = fontmgmt::ImportEntry::State;
    switch (e.state) {
    case S::Reading:
        return FontManagementDock::tr("Reading…");
    case S::Ready:
        return FontManagementDock::tr("Ready");
    case S::Importing:
        return FontManagementDock::tr("Importing…");
    case S::Imported:
        return e.status == QLatin1String("NEW_IMPORTED") ? FontManagementDock::tr("Imported")
               : e.status == QLatin1String("ALREADY_IMPORTED") ? FontManagementDock::tr("Already imported")
                                                                 : e.status;
    case S::Failed:
        return FontManagementDock::tr("Failed: %1").arg(e.status);
    }
    return {};
}

// Browse Fonts: the faces can be dragged like the font faces of the Asset View (onto a
// container's row, the empty space of the Scene Tree or a Font slot).
class FaceList : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;

protected:
    QStringList mimeTypes() const override { return {QString::fromLatin1(kAssetMimeType)}; }
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override
    {
        QList<DraggedAsset> faces;
        for (const QTreeWidgetItem *it : items) {
            bool ok = false;
            const gh::GhUuid id = gh::GhUuid::parse(it->data(0, Qt::UserRole).toString(), &ok);
            if (ok && !id.isNull())
                faces.append({id, gh::ObjectType::FontFace, QStringLiteral("%1 %2").arg(it->text(0), it->text(1)).trimmed(), {}});
        }
        if (faces.isEmpty())
            return nullptr;
        auto *md = new QMimeData;
        md->setData(QString::fromLatin1(kAssetMimeType), encodeDraggedAssets(faces));
        return md;
    }
};

} // namespace

FontManagementDock::FontManagementDock(CommandBackend *link, QWidget *parent)
    : QWidget(parent)
    , m_manager(new fontmgmt::FontManager(link, this))
{
    help::setHelpId(this, help::id::EditorAssetsFonts); // F1: the Font Management section
    setAcceptDrops(true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("fontTabs"));
    lay->addWidget(m_tabs, 1);

    // --- Import Fonts ---
    auto *importPage = new QWidget(m_tabs);
    auto *il = new QVBoxLayout(importPage);
    il->setContentsMargins(4, 4, 4, 4);
    m_imports = new QTreeWidget(importPage);
    m_imports->setObjectName(QStringLiteral("fontImportList"));
    m_imports->setHeaderLabels({tr("File"), tr("Family"), tr("Style"), tr("Status")});
    m_imports->setRootIsDecorated(true);
    m_imports->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_imports->setToolTip(tr("Drop font files (.ttf, .otf, .ttc, .pfb) here"));
    il->addWidget(m_imports, 1);
    auto *buttons = new QHBoxLayout;
    m_add = new QPushButton(tr("Add…"), importPage);
    m_remove = new QPushButton(tr("Remove"), importPage);
    m_import = new QPushButton(tr("Import"), importPage);
    m_import->setObjectName(QStringLiteral("fontImportButton"));
    buttons->addWidget(m_add);
    buttons->addWidget(m_remove);
    buttons->addStretch(1);
    buttons->addWidget(m_import);
    il->addLayout(buttons);
    m_status = new QLabel(importPage);
    m_status->setWordWrap(true);
    il->addWidget(m_status);
    m_tabs->addTab(importPage, tr("Import Fonts"));

    // --- Browse Fonts ---
    auto *browsePage = new QWidget(m_tabs);
    auto *bl = new QVBoxLayout(browsePage);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(0);
    QWidget *top = ui::bar(QStringLiteral("dockToolbar"), browsePage, 28);
    auto *tl = static_cast<QHBoxLayout *>(top->layout());
    auto *refresh = ui::toolButton(top, QStringLiteral("refresh"), tr("Refresh"));
    tl->addWidget(refresh);
    tl->addStretch(1);
    bl->addWidget(top);
    m_library = new FaceList(browsePage);
    m_library->setObjectName(QStringLiteral("fontLibraryList"));
    m_library->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_library->setDragEnabled(true);
    m_library->setDragDropMode(QAbstractItemView::DragOnly);
    m_library->setToolTip(tr("Drag a font face onto a container, the Scene Tree or a Font slot"));
    m_library->setHeaderLabels({tr("Family"), tr("Style"), tr("File")});
    m_library->setRootIsDecorated(false);
    m_library->setSortingEnabled(true);
    m_library->sortByColumn(0, Qt::AscendingOrder);
    bl->addWidget(m_library, 1);
    m_tabs->addTab(browsePage, tr("Browse Fonts"));

    connect(m_manager, &fontmgmt::FontManager::entriesChanged, this, &FontManagementDock::rebuildImports);
    connect(m_manager, &fontmgmt::FontManager::libraryChanged, this, &FontManagementDock::rebuildLibrary);
    connect(m_manager, &fontmgmt::FontManager::fontsUpdated, this, [this] {
        m_libraryStale = true;
        if (m_tabs->currentIndex() == 1 && isVisible())
            m_manager->refreshLibrary();
        emit fontsChanged();
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int i) {
        if (i == 1 && m_libraryStale)
            m_manager->refreshLibrary();
    });
    // The renderer keeps its font library until it is told to read it again (TV§3.5).
    connect(refresh, &QToolButton::clicked, this, [this] { m_manager->updateLibrary(); });
    connect(m_imports, &QTreeWidget::itemSelectionChanged, this, &FontManagementDock::updateButtons);
    connect(m_add, &QPushButton::clicked, this, [this] {
        QSettings s;
        const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Font Files"), s.value(QStringLiteral("fonts/lastDir")).toString(),
                                                                tr("Font files (*.ttf *.otf *.ttc *.pfb *.TTF *.OTF *.TTC *.PFB)"));
        if (!files.isEmpty())
            s.setValue(QStringLiteral("fonts/lastDir"), QFileInfo(files.first()).absolutePath());
        addFiles(files);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        QList<int> rows;
        for (QTreeWidgetItem *it : m_imports->selectedItems()) {
            QTreeWidgetItem *top = it->parent() ? it->parent() : it;
            const int r = m_imports->indexOfTopLevelItem(top);
            if (r >= 0 && !rows.contains(r))
                rows << r;
        }
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows)
            m_manager->removeAt(r);
    });
    connect(m_import, &QPushButton::clicked, this, [this] {
        m_status->setText(tr("Importing…"));
        updateButtons();
        m_manager->importAll([this] {
            int ok = 0, failed = 0;
            for (const fontmgmt::ImportEntry &e : m_manager->entries()) {
                ok += e.state == fontmgmt::ImportEntry::State::Imported;
                failed += e.state == fontmgmt::ImportEntry::State::Failed;
            }
            m_status->setText(failed ? tr("%1 imported, %2 failed.").arg(ok).arg(failed) : tr("%1 imported.").arg(ok));
            m_libraryStale = true;
            updateButtons();
            emit fontsChanged();
        });
        updateButtons();
    });
    rebuildImports();
}

int FontManagementDock::addFiles(const QStringList &localFiles)
{
    int n = 0;
    for (const QString &f : localFiles)
        if (fontmgmt::isFontFile(f) && m_manager->addFile(f))
            ++n;
    if (n)
        m_tabs->setCurrentIndex(0);
    return n;
}

void FontManagementDock::dragEnterEvent(QDragEnterEvent *e)
{
    if (!fontFiles(e->mimeData()).isEmpty())
        e->acceptProposedAction();
}

void FontManagementDock::dropEvent(QDropEvent *e)
{
    const QStringList files = fontFiles(e->mimeData());
    if (files.isEmpty())
        return;
    addFiles(files);
    e->acceptProposedAction();
}

void FontManagementDock::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (m_tabs->currentIndex() == 1 && m_libraryStale)
        m_manager->refreshLibrary();
}

void FontManagementDock::rebuildImports()
{
    m_imports->clear();
    for (const fontmgmt::ImportEntry &e : m_manager->entries()) {
        const QFileInfo fi(e.file);
        auto *top = new QTreeWidgetItem(m_imports, {fi.fileName(), QString(), QString(), stateText(e)});
        top->setToolTip(0, e.file);
        if (e.faces.size() == 1) {
            top->setText(1, e.faces[0].section(u'\t', 0, 0));
            top->setText(2, e.faces[0].section(u'\t', 1));
        } else {
            for (const QString &f : e.faces)
                new QTreeWidgetItem(top, {QString(), f.section(u'\t', 0, 0), f.section(u'\t', 1), QString()});
            top->setExpanded(true);
        }
    }
    for (int c = 0; c < m_imports->columnCount(); ++c)
        m_imports->resizeColumnToContents(c);
    updateButtons();
}

void FontManagementDock::rebuildLibrary()
{
    m_libraryStale = false;
    m_library->setSortingEnabled(false);
    m_library->clear();
    for (const fontmgmt::LibraryFace &f : m_manager->library()) {
        auto *it = new QTreeWidgetItem(m_library, {f.family, f.style, f.fileName});
        it->setData(0, Qt::UserRole, f.faceId);
        it->setToolTip(0, f.faceId);
    }
    m_library->setSortingEnabled(true);
    for (int c = 0; c < m_library->columnCount(); ++c)
        m_library->resizeColumnToContents(c);
}

void FontManagementDock::updateButtons()
{
    bool ready = false;
    for (const fontmgmt::ImportEntry &e : m_manager->entries())
        ready = ready || e.state == fontmgmt::ImportEntry::State::Ready;
    m_import->setEnabled(ready && !m_manager->busy());
    m_remove->setEnabled(!m_imports->selectedItems().isEmpty() && !m_manager->busy());
}

} // namespace obc
