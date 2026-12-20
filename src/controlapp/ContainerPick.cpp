#include "ContainerPick.h"
#include "help/HelpMenu.h"

#include "ActionCommands.h"
#include "Theme.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <functional>

namespace obc::control {

namespace {
constexpr int kNamesRole = Qt::UserRole + 1;
}

// --- ContainerPathEdit --------------------------------------------------------------------------

ContainerPathEdit::ContainerPathEdit(QWidget *parent)
    : QWidget(parent)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    m_edit = new QLineEdit;
    m_edit->setToolTip(QStringLiteral("The container's name path in the scene tree, e.g. $Group$Title (a single name finds the "
                                      "first container of that name); Pick… chooses it from the scene's tree"));
    h->addWidget(m_edit, 1);
    m_pick = new QPushButton(theme::icon(QStringLiteral("container")), QStringLiteral("Pick…"));
    m_pick->setToolTip(QStringLiteral("Choose the container from the scene's tree, read from the Preview renderer (else Program)"));
    h->addWidget(m_pick);
    connect(m_edit, &QLineEdit::textEdited, this, &ContainerPathEdit::edited);
    connect(m_pick, &QPushButton::clicked, this, &ContainerPathEdit::pickRequested);
}

QStringList ContainerPathEdit::names() const
{
    return parseContainerPath(m_edit->text());
}

void ContainerPathEdit::setNames(const QStringList &names)
{
    m_edit->setText(containerPathText(names));
}

void ContainerPathEdit::setPlaceholderText(const QString &t)
{
    m_edit->setPlaceholderText(t);
}

// --- ContainerPickDialog ------------------------------------------------------------------------

ContainerPickDialog::ContainerPickDialog(const SceneTree &tree, const QStringList &current, const QString &markFunction, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Pick a container"));
    help::setHelpId(this, help::id::ControlPickContainer);
    resize(440, 480);
    auto *v = new QVBoxLayout(this);
    auto *info = new QLabel(QStringLiteral("The tree of %1, read from %2.")
                                .arg(tree.source.startsWith(QLatin1String("RENDERER*")) ? QStringLiteral("the scene on the %1 layer").arg(tree.source.section(u'*', 1).section(u'_', 0, 0).toLower())
                                                                                     : QStringLiteral("the scene"),
                                     tree.engine));
    info->setWordWrap(true);
    v->addWidget(info);
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(QStringLiteral("Filter by name"));
    m_filter->setClearButtonEnabled(true);
    v->addWidget(m_filter);
    m_tree = new QTreeWidget;
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({QStringLiteral("Container"), QStringLiteral("Functions")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    v->addWidget(m_tree, 1);
    QHash<QString, QTreeWidgetItem *> byPath;
    for (const TreeNode &n : tree.nodes) {
        const QString parentPath = n.path.contains(u'/') ? n.path.section(u'/', 0, -2) : QString();
        QTreeWidgetItem *parentItem = byPath.value(parentPath);
        auto *it = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(m_tree);
        it->setText(0, n.name);
        it->setText(1, n.functions.join(QStringLiteral(", ")));
        it->setIcon(0, theme::icon(n.hasGeometry ? QStringLiteral("geometry") : QStringLiteral("container")));
        it->setData(0, kNamesRole, n.names);
        it->setToolTip(0, QStringLiteral("%1  (%2, %3)").arg(containerPathText(n.names), n.path, n.handle));
        if (!markFunction.isEmpty() && n.functions.contains(markFunction)) {
            QFont f = it->font(0);
            f.setBold(true);
            it->setFont(0, f);
            it->setFont(1, f);
        }
        byPath.insert(n.path, it);
    }
    m_tree->expandAll();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setEnabled(false);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *cur) { m_ok->setEnabled(cur && !cur->isHidden()); });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        if (it)
            accept();
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        // A container is shown when its name or a descendant's matches.
        std::function<bool(QTreeWidgetItem *)> filter = [&](QTreeWidgetItem *it) {
            bool any = false;
            for (int i = 0; i < it->childCount(); ++i)
                any |= filter(it->child(i));
            const bool match = text.isEmpty() || it->text(0).contains(text, Qt::CaseInsensitive);
            it->setHidden(!(match || any));
            return match || any;
        };
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
            filter(m_tree->topLevelItem(i));
    });
    if (tree.nodes.isEmpty())
        info->setText(info->text() + QStringLiteral(" The scene has no containers."));
    selectNames(current);
}

QStringList ContainerPickDialog::pickedNames() const
{
    const QTreeWidgetItem *it = m_tree->currentItem();
    return it ? it->data(0, kNamesRole).toStringList() : QStringList();
}

bool ContainerPickDialog::selectNames(const QStringList &names)
{
    if (names.isEmpty())
        return false;
    // The exact name path; a shorter typed path ($Title) finds the first container of that name.
    QTreeWidgetItem *first = nullptr;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        const QStringList n = (*it)->data(0, kNamesRole).toStringList();
        if (n == names) {
            first = *it;
            break;
        }
        if (!first && n.size() >= names.size() && n.mid(n.size() - names.size()) == names)
            first = *it;
    }
    if (!first)
        return false;
    m_tree->setCurrentItem(first);
    m_tree->scrollToItem(first);
    return true;
}

} // namespace obc::control
