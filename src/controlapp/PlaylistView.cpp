// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
#include "PlaylistView.h"

#include "ActionCommands.h"
#include "ActionForm.h"
#include "ControlExecutor.h"
#include "EngineSetup.h"
#include "Theme.h"
#include "TlTemplate.h"
#include "help/HelpMenu.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace obc::control {



namespace {
enum Column { ColCursor, ColNumber, ColDescription, ColFields, ColTemplate, ColLayer, ColProgram, ColPreview, ColDuration, ColCount };
const QColor kOnAir(0xe0, 0x57, 0x4c);
const QColor kPreview(0x4c, 0xb8, 0x6a);
const QColor kError(0xf0, 0xa8, 0x30);
constexpr int kIdRole = Qt::UserRole + 1;    // a page row: the page id (ColNumber)
constexpr int kGroupRole = Qt::UserRole + 2; // a group row: the group id (ColNumber)

QString pageIdOf(const QTreeWidgetItem *it)
{
    return it ? it->data(ColNumber, kIdRole).toString() : QString();
}

QString groupIdOf(const QTreeWidgetItem *it)
{
    return it ? it->data(ColNumber, kGroupRole).toString() : QString();
}

// The sortable columns (CT§13.1b).
QString columnWord(int col)
{
    switch (col) {
    case ColNumber: return QStringLiteral("number");
    case ColDescription: return QStringLiteral("description");
    case ColTemplate: return QStringLiteral("template");
    case ColLayer: return QStringLiteral("layer");
    case ColDuration: return QStringLiteral("duration");
    default: return {};
    }
}

int columnOf(const QString &word)
{
    for (int c = 0; c < ColCount; ++c)
        if (!word.isEmpty() && columnWord(c) == word)
            return c;
    return -1;
}

QString seconds(double s)
{
    return QStringLiteral("%1 s").arg(QLocale::c().toString(s, 'g', 6));
}

QToolButton *toolButton(const QString &icon, const QString &text, const QString &tip)
{
    auto *b = new QToolButton;
    if (!icon.isEmpty())
        b->setIcon(theme::icon(icon));
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setToolButtonStyle(icon.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
    return b;
}

QString opIcon(PlaylistRunner::Op op)
{
    switch (op) {
    case PlaylistRunner::Op::Read: return QStringLiteral("cue");
    case PlaylistRunner::Op::Take: return QStringLiteral("play");
    case PlaylistRunner::Op::Continue: return QStringLiteral("continue");
    case PlaylistRunner::Op::Update: return QStringLiteral("refresh");
    case PlaylistRunner::Op::Out: return QStringLiteral("take-out");
    case PlaylistRunner::Op::OutAll: return QStringLiteral("take-out-all");
    case PlaylistRunner::Op::Initialize: return QStringLiteral("tl-init");
    case PlaylistRunner::Op::Next: return QStringLiteral("nav-next");
    case PlaylistRunner::Op::Previous: return QStringLiteral("nav-prev");
    }
    return {};
}

QString opTip(PlaylistRunner::Op op)
{
    switch (op) {
    case PlaylistRunner::Op::Read: return QStringLiteral("Show the page on the Preview channel");
    case PlaylistRunner::Op::Take: return QStringLiteral("Take the page on air (then the cursor moves to the next page when Advance after Take is on)");
    case PlaylistRunner::Op::Continue: return QStringLiteral("Continue the page's animation");
    case PlaylistRunner::Op::Update: return QStringLiteral("Send the page's values to the page on air, without animation");
    case PlaylistRunner::Op::Out: return QStringLiteral("Take the page off air (a Transition Logic page: its layer goes to O)");
    case PlaylistRunner::Op::OutAll: return QStringLiteral("Take every page of the playlist off air");
    case PlaylistRunner::Op::Initialize:
        return QStringLiteral("Load the Transition Logic master scenes of the playlist and put every layer to O, on Program and Preview");
    case PlaylistRunner::Op::Next: return QStringLiteral("Move the cursor to the next page");
    case PlaylistRunner::Op::Previous: return QStringLiteral("Move the cursor to the previous page");
    }
    return {};
}

QString stateText(const ActionState &s, bool preview)
{
    switch (s.kind) {
    case StateKind::Sending: return QStringLiteral("sending…");
    case StateKind::OnAir: return preview ? QStringLiteral("PVW") : QStringLiteral("ON AIR");
    case StateKind::Error: return QStringLiteral("ERROR");
    case StateKind::Idle: break;
    }
    return {};
}

QColor stateColour(const ActionState &s, bool preview)
{
    switch (s.kind) {
    case StateKind::Sending: return theme::kAccent;
    case StateKind::OnAir: return preview ? kPreview : kOnAir;
    case StateKind::Error: return kError;
    case StateKind::Idle: break;
    }
    return theme::kTextDim;
}
} // namespace

// --- PageTree -------------------------------------------------------------------------------

void PageTree::dropEvent(QDropEvent *e)
{
    QTreeWidgetItem *cur = currentItem();
    if (e->source() != this || !cur) {
        e->ignore();
        return;
    }
    // What moves: a group row (its block) or the selected pages.
    const QString movedGroup = groupIdOf(cur);
    QStringList pages;
    if (movedGroup.isEmpty())
        for (QTreeWidgetItemIterator it(this); *it; ++it)
            if ((*it)->isSelected() && !pageIdOf(*it).isEmpty())
                pages << pageIdOf(*it);
    if (movedGroup.isEmpty() && pages.isEmpty()) {
        e->ignore();
        return;
    }
    // The first page of a top-level row (a page, or a group's first page; "" = an empty group).
    const auto firstPage = [](QTreeWidgetItem *top) -> QString {
        if (!top)
            return {};
        if (!groupIdOf(top).isEmpty())
            return top->childCount() ? pageIdOf(top->child(0)) : QString();
        return pageIdOf(top);
    };
    const auto nextTop = [this, &firstPage](QTreeWidgetItem *top) -> QString {
        const int i = indexOfTopLevelItem(top);
        return i >= 0 && i + 1 < topLevelItemCount() ? firstPage(topLevelItem(i + 1)) : QString();
    };
    QTreeWidgetItem *at = itemAt(e->position().toPoint());
    const DropIndicatorPosition ind = dropIndicatorPosition();
    QString group, before;
    if (!at || ind == OnViewport) {
        // the end of the list
    } else if (const QString g = groupIdOf(at); !g.isEmpty()) {
        if (ind == OnItem) {
            group = g; // into the group, at its end
        } else if (ind == BelowItem && at->isExpanded() && at->childCount()) {
            group = g;
            before = pageIdOf(at->child(0));
        } else if (ind == AboveItem) {
            before = firstPage(at);
        } else {
            before = nextTop(at);
        }
    } else {
        QTreeWidgetItem *parent = at->parent();
        group = groupIdOf(parent);
        if (ind == AboveItem) {
            before = pageIdOf(at);
        } else if (parent) {
            const int i = parent->indexOfChild(at);
            before = i + 1 < parent->childCount() ? pageIdOf(parent->child(i + 1)) : QString();
        } else {
            before = nextTop(at);
        }
    }
    // The rows are rebuilt from the playlist: nothing moves here.
    e->setDropAction(Qt::IgnoreAction);
    e->accept();
    if (!movedGroup.isEmpty())
        group.clear(); // a group goes between top-level rows (one level)
    emit dropRequested(pages, movedGroup, group, before);
}

// --- PlaylistView ---------------------------------------------------------------------------

PlaylistView::PlaylistView(ControlExecutor *exec, EnginePool *pool, PlaylistRunner *runner, std::function<Project *()> project, QWidget *parent)
    : QWidget(parent)
    , m_exec(exec)
    , m_pool(pool)
    , m_runner(runner)
    , m_project(std::move(project))
{
    setObjectName(QStringLiteral("playlistView"));
    help::setHelpId(this, help::id::ControlPlaylists);
    auto *top = new QVBoxLayout(this);
    top->setContentsMargins(6, 6, 6, 6);

    // The playlist chooser.
    auto *bar = new QHBoxLayout;
    auto *plLabel = new QLabel(QStringLiteral("Playlist"));
    m_combo = new QComboBox;
    m_combo->setObjectName(QStringLiteral("playlistCombo"));
    m_combo->setMinimumWidth(200);
    m_newPl = toolButton(QStringLiteral("plus"), QStringLiteral("New playlist"), QStringLiteral("Add a playlist to the project"));
    m_newPl->setObjectName(QStringLiteral("newPlaylist"));
    m_renamePl = toolButton(QStringLiteral("rename"), QStringLiteral("Rename…"), QStringLiteral("Rename the playlist"));
    m_deletePl = toolButton(QStringLiteral("trash"), QStringLiteral("Delete"), QStringLiteral("Delete the playlist and its pages"));
    bar->addWidget(plLabel);
    bar->addWidget(m_combo);
    bar->addWidget(m_newPl);
    bar->addWidget(m_renamePl);
    bar->addWidget(m_deletePl);
    bar->addStretch();
    // CT§13.1c: the carousel's settings of the playlist.
    auto *carLabel = new QLabel(QStringLiteral("Carousel: each page"));
    m_carDuration = new QDoubleSpinBox;
    m_carDuration->setObjectName(QStringLiteral("carouselDuration"));
    m_carDuration->setRange(0.5, 86400);
    m_carDuration->setDecimals(1);
    m_carDuration->setSingleStep(1);
    m_carDuration->setSuffix(QStringLiteral(" s"));
    m_carDuration->setValue(5);
    m_carDuration->setToolTip(QStringLiteral("How long the carousel shows a page whose own duration is not set"));
    m_loop = new QCheckBox(QStringLiteral("Loop"));
    m_loop->setObjectName(QStringLiteral("carouselLoop"));
    m_loop->setToolTip(QStringLiteral("After the last page the carousel starts again with the first one"));
    connect(m_carDuration, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (m_loading)
            return;
        if (Playlist *pl = playlist(); pl && !qFuzzyCompare(pl->carouselDuration, v)) {
            pl->carouselDuration = v;
            for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
                if (const Page *p = pl->page(pageIdOf(*it)))
                    fillRow(*it, *p);
            emit edited();
        }
    });
    connect(m_loop, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loading)
            return;
        if (Playlist *pl = playlist(); pl && pl->carouselLoop != on) {
            pl->carouselLoop = on;
            emit edited();
        }
    });
    bar->addWidget(carLabel);
    bar->addWidget(m_carDuration);
    bar->addWidget(m_loop);
    top->addLayout(bar);

    // The operations.
    auto *ops = new QHBoxLayout;
    for (Op op : {Op::Read, Op::Take, Op::Continue, Op::Update, Op::Out, Op::OutAll, Op::Initialize}) {
        QToolButton *b = toolButton(opIcon(op), PlaylistRunner::opTitle(op), opTip(op));
        b->setObjectName(QStringLiteral("op:") + PlaylistRunner::opWord(op));
        connect(b, &QToolButton::clicked, this, [this, op] { runOp(op); });
        m_opButtons.insert(int(op), b);
        ops->addWidget(b);
        if (op == Op::Update || op == Op::OutAll)
            ops->addSpacing(12);
    }
    ops->addSpacing(12);
    m_carouselBtn = toolButton(QStringLiteral("key-loop"), QStringLiteral("Carousel"), QString());
    m_carouselBtn->setObjectName(QStringLiteral("carouselButton"));
    m_carouselBtn->setCheckable(true);
    connect(m_carouselBtn, &QToolButton::clicked, this, [this] { toggleCarousel(); });
    ops->addWidget(m_carouselBtn);
    m_carouselState = new QLabel;
    m_carouselState->setObjectName(QStringLiteral("carouselState"));
    m_carouselState->setTextFormat(Qt::RichText);
    ops->addWidget(m_carouselState);
    m_carouselTick = new QTimer(this);
    m_carouselTick->setInterval(250);
    connect(m_carouselTick, &QTimer::timeout, this, &PlaylistView::updateCarousel);
    ops->addStretch();
    m_advance = new QCheckBox(QStringLiteral("Advance after Take"));
    m_advance->setObjectName(QStringLiteral("advanceCheck"));
    m_advance->setToolTip(QStringLiteral("After Take the cursor moves to the next page, which is shown on the Preview channel"));
    connect(m_advance, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loading)
            return;
        if (Playlist *pl = playlist(); pl && pl->advance != on) {
            pl->advance = on;
            emit edited();
        }
    });
    ops->addWidget(m_advance);
    top->addLayout(ops);

    auto *split = new QSplitter(Qt::Horizontal);
    top->addWidget(split, 1);

    // The page list with its buttons.
    auto *left = new QWidget;
    auto *lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    m_tree = new PageTree;
    m_tree->setObjectName(QStringLiteral("pageTree"));
    m_tree->setColumnCount(ColCount);
    m_tree->setHeaderLabels({QString(), QStringLiteral("Page"), QStringLiteral("Description"), QStringLiteral("Fields"), QStringLiteral("Template"),
                             QStringLiteral("Layer"), QStringLiteral("Program"), QStringLiteral("Preview"), QStringLiteral("Duration")});
    m_tree->setRootIsDecorated(true);
    m_tree->setIndentation(14);
    m_tree->setUniformRowHeights(true);
    m_tree->setAllColumnsShowFocus(true);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setDragDropMode(QAbstractItemView::InternalMove);
    m_tree->setDefaultDropAction(Qt::MoveAction);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(ColFields, QHeaderView::Stretch);
    m_tree->setColumnWidth(ColDescription, 220);
    m_tree->setColumnWidth(ColCursor, 24);
    m_tree->setColumnWidth(ColNumber, 70);
    m_tree->setColumnWidth(ColTemplate, 130);
    m_tree->setColumnWidth(ColLayer, 110);
    m_tree->setColumnWidth(ColProgram, 70);
    m_tree->setColumnWidth(ColPreview, 60);
    m_tree->setColumnWidth(ColDuration, 64);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    // CT§13.1b: a click on a header sorts the list by it (ascending, descending, the stored order).
    m_tree->header()->setSectionsClickable(true);
    connect(m_tree->header(), &QHeaderView::sectionClicked, this, [this](int col) {
        const Playlist *pl = playlist();
        const QString word = columnWord(col);
        if (!pl || word.isEmpty()) {
            updateSortIndicator();
            return;
        }
        if (pl->sortColumn != word)
            setSort(word, false);
        else if (!pl->sortDescending)
            setSort(word, true);
        else
            setSort({});
    });
    connect(m_tree, &PageTree::dropRequested, this, [this](const QStringList &pages, const QString &movedGroup, const QString &group, const QString &before) {
        Playlist *pl = playlist();
        if (m_onAir || !pl || !pl->sortColumn.isEmpty())
            return;
        bool changed = false;
        if (!movedGroup.isEmpty())
            changed = playlist::moveGroup(*pl, movedGroup, before);
        else
            for (const QString &id : pages)
                changed = playlist::moveTo(*pl, id, group, before) || changed;
        if (!changed)
            return;
        const QString keep = selectedPageId();
        rebuildRows();
        if (!movedGroup.isEmpty())
            selectGroup(movedGroup);
        else
            selectPage(keep);
        emit edited();
    });
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *it) { setGroupCollapsed(groupIdOf(it), false); });
    connect(m_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *it) { setGroupCollapsed(groupIdOf(it), true); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] {
        if (m_loading)
            return;
        Playlist *pl = playlist();
        const QString id = selectedPageId();
        if (pl && !id.isEmpty())
            pl->cursor = id; // the selected row is the cursor (not a change of the project)
        updateCursorIcon();
        updateEditor();
        updateButtons();
        updateCarousel();
    });
    // Double-click on a page = Read (Trio's page list); on a group it opens or closes it.
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        if (!pageIdOf(it).isEmpty())
            runOp(Op::Read);
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu;
        fillContextMenu(&menu);
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    });
    lv->addWidget(m_tree, 1);
    auto *pageBar = new QHBoxLayout;
    m_addPage = toolButton(QStringLiteral("plus"), QStringLiteral("New page"), QStringLiteral("Add a page: empty, or from a Template action of the project"));
    m_addPage->setObjectName(QStringLiteral("addPage"));
    m_addPage->setPopupMode(QToolButton::InstantPopup);
    m_addPage->setMenu(new QMenu(m_addPage));
    connect(m_addPage->menu(), &QMenu::aboutToShow, this, &PlaylistView::fillAddMenu);
    m_dupPage = toolButton(QStringLiteral("duplicate"), QStringLiteral("Duplicate"), QStringLiteral("Copy the page after it, with the next number"));
    m_delPage = toolButton(QStringLiteral("trash"), QStringLiteral("Delete"), QStringLiteral("Delete the page"));
    m_upPage = toolButton(QStringLiteral("page-up"), QString(), QStringLiteral("Move the page up (Ctrl+Up)"));
    m_downPage = toolButton(QStringLiteral("page-down"), QString(), QStringLiteral("Move the page down (Ctrl+Down)"));
    m_upPage->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_downPage->setToolButtonStyle(Qt::ToolButtonIconOnly);
    connect(m_dupPage, &QToolButton::clicked, this, [this] { duplicatePage(); });
    connect(m_delPage, &QToolButton::clicked, this, [this] { deletePage(); });
    connect(m_upPage, &QToolButton::clicked, this, [this] { movePage(-1); });
    connect(m_downPage, &QToolButton::clicked, this, [this] { movePage(1); });
    m_groupBtn = toolButton(QStringLiteral("group"), QStringLiteral("Group"), QStringLiteral("Put the selected pages into a new group"));
    m_groupBtn->setObjectName(QStringLiteral("newGroup"));
    connect(m_groupBtn, &QToolButton::clicked, this, [this] { newGroup(); });
    m_sortBtn = toolButton(QStringLiteral("sort"), QStringLiteral("Sort"), QStringLiteral("Sort the playlist (store the order) or show it in its stored order"));
    m_sortBtn->setObjectName(QStringLiteral("sortButton"));
    m_sortBtn->setPopupMode(QToolButton::InstantPopup);
    m_sortBtn->setMenu(new QMenu(m_sortBtn));
    connect(m_sortBtn->menu(), &QMenu::aboutToShow, this, [this] { fillSortMenu(m_sortBtn->menu()); });
    pageBar->addWidget(m_addPage);
    pageBar->addWidget(m_dupPage);
    pageBar->addWidget(m_delPage);
    pageBar->addWidget(m_groupBtn);
    pageBar->addWidget(m_sortBtn);
    pageBar->addStretch();
    pageBar->addWidget(m_upPage);
    pageBar->addWidget(m_downPage);
    lv->addLayout(pageBar);
    m_layers = new QLabel;
    m_layers->setObjectName(QStringLiteral("tlLayersBar"));
    m_layers->setTextFormat(Qt::RichText);
    m_layers->setWordWrap(true);
    m_layers->setStyleSheet(QStringLiteral("padding: 4px; background: #1d2126; border-radius: 3px;"));
    lv->addWidget(m_layers);
    split->addWidget(left);

    // The page editor.
    auto *right = new QWidget;
    m_right = right;
    auto *rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    m_editorPlaceholder = new QLabel(QStringLiteral("Select a page to edit it."));
    m_editorPlaceholder->setAlignment(Qt::AlignCenter);
    m_editorPlaceholder->setStyleSheet(QStringLiteral("color: #9a9ea3; padding: 20px;"));
    rv->addWidget(m_editorPlaceholder);
    m_editor = new QWidget;
    m_editor->setObjectName(QStringLiteral("pageEditor"));
    auto *ev = new QVBoxLayout(m_editor);
    ev->setContentsMargins(6, 0, 0, 0);
    auto *pf = new QFormLayout;
    pf->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_number = new QLineEdit;
    m_number->setObjectName(QStringLiteral("pageNumber"));
    m_number->setToolTip(QStringLiteral("The page's number (any text; new pages get the next free number)"));
    m_description = new QLineEdit;
    m_description->setObjectName(QStringLiteral("pageDescription"));
    m_channel = new QComboBox;
    m_channel->setObjectName(QStringLiteral("pageChannel"));
    m_channel->setToolTip(QStringLiteral("The channel the page is taken on (Read always uses the Preview channel)"));
    pf->addRow(QStringLiteral("Page"), m_number);
    pf->addRow(QStringLiteral("Description"), m_description);
    pf->addRow(QStringLiteral("Channel"), m_channel);
    m_duration = new QDoubleSpinBox;
    m_duration->setObjectName(QStringLiteral("pageDuration"));
    m_duration->setRange(0, 86400);
    m_duration->setDecimals(1);
    m_duration->setSuffix(QStringLiteral(" s"));
    m_duration->setSpecialValueText(QStringLiteral("Playlist default"));
    m_duration->setToolTip(QStringLiteral("How long the carousel shows this page before it takes the next one"));
    pf->addRow(QStringLiteral("Duration"), m_duration);
    ev->addLayout(pf);
    m_form = new ActionForm(false);
    m_form->setPageMode(true);
    ev->addWidget(m_form, 1);
    connect(m_number, &QLineEdit::textEdited, this, &PlaylistView::commitPage);
    connect(m_description, &QLineEdit::textEdited, this, &PlaylistView::commitPage);
    connect(m_channel, &QComboBox::currentIndexChanged, this, &PlaylistView::commitPage);
    connect(m_duration, &QDoubleSpinBox::valueChanged, this, &PlaylistView::commitPage);
    connect(m_form, &ActionForm::edited, this, &PlaylistView::onFormEdited);
    // The ControlObject's description becomes the page's (user request 2026-12-25).
    connect(m_form, &ActionForm::descriptionRead, this, [this](const QString &d) {
        if (m_onAir || selectedPageId().isEmpty())
            return;
        m_description->setText(d);
        commitPage();
    });
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_editor);
    rv->addWidget(scroll, 1);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setSizes({620, 420});

    connect(m_combo, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_loading)
            rebuildRows();
    });
    connect(m_newPl, &QToolButton::clicked, this, [this] {
        QString name = QStringLiteral("Playlist %1").arg(m_project()->playlists.size() + 1);
        if (askName ? askName(QStringLiteral("New playlist"), &name) : [&] {
                bool ok = false;
                name = QInputDialog::getText(this, QStringLiteral("New playlist"), QStringLiteral("Name"), QLineEdit::Normal, name, &ok);
                return ok;
            }())
            addPlaylist(name);
    });
    connect(m_renamePl, &QToolButton::clicked, this, [this] {
        const Playlist *pl = playlist();
        if (!pl)
            return;
        QString name = pl->name;
        if (askName ? askName(QStringLiteral("Rename playlist"), &name) : [&] {
                bool ok = false;
                name = QInputDialog::getText(this, QStringLiteral("Rename playlist"), QStringLiteral("Name"), QLineEdit::Normal, name, &ok);
                return ok;
            }())
            renamePlaylist(name);
    });
    connect(m_deletePl, &QToolButton::clicked, this, [this] { deletePlaylist(); });

    connect(m_exec, &ControlExecutor::stateChanged, this, &PlaylistView::updateRow);
    connect(m_exec, &ControlExecutor::tlChanged, this, &PlaylistView::updateLayers);
    connect(m_exec, &ControlExecutor::tlChanged, this, &PlaylistView::updateButtons); // Filter Continues
    connect(m_runner, &PlaylistRunner::cursorChanged, this, &PlaylistView::showCursor);
    connect(m_runner, &PlaylistRunner::carouselChanged, this, [this](const QString &id) {
        if (id != currentPlaylistId())
            return;
        updateCarousel();
        const PlaylistRunner::CarouselInfo c = m_runner->carousel(id);
        if (!c.running && !c.stopReason.isEmpty())
            emit statusMessage(QStringLiteral("Carousel stopped: %1").arg(c.stopReason));
    });

    // Ctrl+Up / Ctrl+Down move the page (not configurable: editing keys).
    auto *up = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Up), m_tree, nullptr, nullptr, Qt::WidgetShortcut);
    connect(up, &QShortcut::activated, this, [this] { movePage(-1); });
    auto *down = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Down), m_tree, nullptr, nullptr, Qt::WidgetShortcut);
    connect(down, &QShortcut::activated, this, [this] { movePage(1); });
    auto *del = new QShortcut(QKeySequence(QKeySequence::Delete), m_tree, nullptr, nullptr, Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, [this] {
        if (!selectedGroupId().isEmpty())
            deleteGroup();
        else
            deletePage();
    });
    applyKeys();
    reload();
}

void PlaylistView::setContext(DatabaseSession *db)
{
    m_db = db;
    m_form->setContext(db, m_pool);
}

void PlaylistView::setChannels(const QStringList &names)
{
    m_channels = names;
    m_form->setChannels(names);
    updateEditor();
    updateButtons();
}

void PlaylistView::setOnAir(bool on)
{
    m_onAir = on;
    m_form->setOnAir(on);
    // On air the page list takes the whole width: the page editor is hidden (user request 2026-12-25).
    if (m_right)
        m_right->setVisible(!on);
    updateSortIndicator(); // also the drag mode
    updateEditor();
    updateButtons();
}

void PlaylistView::reload()
{
    rebuildCombo();
    rebuildRows();
}

Playlist *PlaylistView::playlist()
{
    Project *p = m_project();
    const QString id = m_combo->currentData().toString();
    return p && !id.isEmpty() ? p->playlist(id) : nullptr;
}

const Playlist *PlaylistView::playlist() const
{
    const Project *p = m_project();
    const QString id = m_combo->currentData().toString();
    return p && !id.isEmpty() ? p->playlist(id) : nullptr;
}

Page *PlaylistView::page()
{
    Playlist *pl = playlist();
    return pl ? pl->page(selectedPageId()) : nullptr;
}

QString PlaylistView::currentPlaylistId() const
{
    return m_combo->currentData().toString();
}

void PlaylistView::selectPlaylist(const QString &id)
{
    const int i = m_combo->findData(id);
    if (i >= 0)
        m_combo->setCurrentIndex(i);
}

QString PlaylistView::selectedPageId() const
{
    return pageIdOf(m_tree->currentItem());
}

QString PlaylistView::selectedGroupId() const
{
    return groupIdOf(m_tree->currentItem());
}

QStringList PlaylistView::selectedPageIds() const
{
    QStringList out;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->isSelected() && !pageIdOf(*it).isEmpty())
            out << pageIdOf(*it);
    if (out.isEmpty() && !selectedPageId().isEmpty())
        out << selectedPageId();
    return out;
}

QTreeWidgetItem *PlaylistView::pageItem(const QString &pageId) const
{
    if (pageId.isEmpty())
        return nullptr;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if (pageIdOf(*it) == pageId)
            return *it;
    return nullptr;
}

QTreeWidgetItem *PlaylistView::groupItem(const QString &groupId) const
{
    if (groupId.isEmpty())
        return nullptr;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        if (groupIdOf(m_tree->topLevelItem(i)) == groupId)
            return m_tree->topLevelItem(i);
    return nullptr;
}

void PlaylistView::selectPage(const QString &pageId)
{
    QTreeWidgetItem *it = pageItem(pageId);
    if (!it)
        return;
    // The cursor in a closed group opens it (like the cursor, not a change of the project).
    if (it->parent() && !it->parent()->isExpanded()) {
        if (Playlist *pl = playlist())
            if (PageGroup *g = pl->group(groupIdOf(it->parent())))
                g->collapsed = false;
        it->parent()->setExpanded(true);
    }
    m_tree->setCurrentItem(it);
    m_tree->scrollToItem(it);
}

void PlaylistView::selectGroup(const QString &groupId)
{
    if (QTreeWidgetItem *it = groupItem(groupId))
        m_tree->setCurrentItem(it);
}

void PlaylistView::showCursor(const QString &playlistId)
{
    if (playlistId != currentPlaylistId())
        return;
    if (const Playlist *pl = playlist(); pl && pl->cursor != selectedPageId())
        selectPage(pl->cursor);
}

void PlaylistView::rebuildCombo()
{
    const QString keep = m_combo->currentData().toString();
    m_loading = true;
    m_combo->clear();
    const Project *p = m_project();
    for (const Playlist &pl : p->playlists)
        m_combo->addItem(theme::icon(QStringLiteral("playlist")), pl.name, pl.id);
    int i = m_combo->findData(keep);
    if (i < 0 && m_combo->count() > 0)
        i = 0;
    m_combo->setCurrentIndex(i);
    m_loading = false;
}

void PlaylistView::fillRow(QTreeWidgetItem *it, const Page &p) const
{
    const Action a = p.action();
    it->setData(ColNumber, kIdRole, p.id);
    it->setText(ColNumber, p.number);
    it->setText(ColDescription, p.description);
    // The page's field values in the template's field order, joined by "|" (user request
    // 2026-12-25); sub-fields (`id.part`) left out, line breaks shown as spaces.
    {
        const QHash<QString, QString> values = templateValues(a);
        QStringList parts;
        for (const TemplateField &f : templateFields(a))
            if (!f.id.contains(u'.'))
                parts << values.value(f.id).simplified();
        const QString joined = parts.join(QStringLiteral(" | "));
        it->setText(ColFields, joined);
        it->setToolTip(ColFields, joined);
    }
    const QString scene = a.str("scene");
    it->setText(ColTemplate, scene.section(u'/', -1));
    it->setToolTip(ColTemplate, scene);
    // CT§13.1c: the page's own duration, else the playlist's (dim).
    if (p.duration > 0) {
        it->setText(ColDuration, seconds(p.duration));
        it->setForeground(ColDuration, QBrush(theme::kText));
        it->setToolTip(ColDuration, QStringLiteral("The carousel shows this page for %1").arg(seconds(p.duration)));
    } else {
        const Playlist *pl = playlist();
        const double d = pl ? pl->carouselDuration : 5.0;
        it->setText(ColDuration, seconds(d));
        it->setForeground(ColDuration, QBrush(theme::kTextDim));
        it->setToolTip(ColDuration, QStringLiteral("The playlist's default duration (%1)").arg(seconds(d)));
    }
    if (tl::isTlTemplate(a)) {
        const tl::Info i = tl::info(a);
        it->setIcon(ColLayer, theme::icon(QStringLiteral("transition-logic")));
        it->setText(ColLayer, playlist::sortText(p, QStringLiteral("layer")));
        const QStringList problems = tl::problems(i);
        it->setToolTip(ColLayer, QStringLiteral("Transition Logic: layer %1, state %2").arg(i.layer, i.state)
                                     + (problems.isEmpty() ? QString() : u'\n' + problems.join(u'\n')));
        // Amber when the page cannot be taken at all (an unknown layer or state); a state that
        // is reached through another one only says so in the tooltip.
        const bool broken = i.layer.isEmpty() || i.state.isEmpty() || i.state == tl::kOut
            || (!i.layers.isEmpty() && !i.layers.contains(i.layer)) || (!i.events.isEmpty() && !i.stateNames().contains(i.state));
        it->setForeground(ColLayer, broken ? QBrush(kError) : QBrush(theme::kText));
    } else {
        it->setIcon(ColLayer, QIcon());
        it->setText(ColLayer, playlist::sortText(p, QStringLiteral("layer")));
        it->setToolTip(ColLayer, QStringLiteral("The renderer layer the template's scene is loaded into"));
        it->setForeground(ColLayer, QBrush(theme::kText));
    }
    const ActionState pgm = m_exec->state(p.id, p.channel);
    it->setText(ColProgram, stateText(pgm, false));
    it->setForeground(ColProgram, stateColour(pgm, false));
    it->setToolTip(ColProgram, pgm.error);
    const ChannelDef *pv = m_pool ? m_pool->setup().preview() : nullptr;
    const ActionState pvw = pv ? m_exec->state(p.id, pv->name) : ActionState{};
    it->setText(ColPreview, stateText(pvw, true));
    it->setForeground(ColPreview, stateColour(pvw, true));
    it->setToolTip(ColPreview, pvw.error);
    QFont f = it->font(ColProgram);
    f.setBold(true);
    it->setFont(ColProgram, f);
    it->setFont(ColPreview, f);
}

void PlaylistView::fillGroupRow(QTreeWidgetItem *it, const PageGroup &g) const
{
    it->setData(ColNumber, kGroupRole, g.id);
    it->setIcon(ColNumber, theme::icon(QStringLiteral("group")));
    it->setText(ColDescription, g.name);
    QFont f = it->font(ColDescription);
    f.setBold(true);
    it->setFont(ColDescription, f);
    const int n = it->childCount();
    it->setText(ColTemplate, n == 1 ? QStringLiteral("1 page") : QStringLiteral("%1 pages").arg(n));
    it->setForeground(ColTemplate, QBrush(theme::kTextDim));
    it->setToolTip(ColDescription, QStringLiteral("Group %1").arg(g.name));
}

void PlaylistView::rebuildRows()
{
    m_loading = true;
    m_tree->clear();
    const Playlist *pl = playlist();
    QTreeWidgetItem *cursor = nullptr;
    const auto pageRow = [&](const Page &p) {
        auto *it = new QTreeWidgetItem;
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
        fillRow(it, p);
        if (p.id == pl->cursor)
            cursor = it;
        return it;
    };
    QList<QTreeWidgetItem *> groups;
    if (pl)
        for (const playlist::Entry &e : playlist::entries(*pl)) {
            if (e.group.isEmpty()) {
                if (const Page *p = pl->page(e.pages.value(0)))
                    m_tree->addTopLevelItem(pageRow(*p));
                continue;
            }
            const PageGroup *g = pl->group(e.group);
            if (!g)
                continue;
            auto *gi = new QTreeWidgetItem;
            gi->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
            for (const QString &id : e.pages)
                if (const Page *p = pl->page(id))
                    gi->addChild(pageRow(*p));
            fillGroupRow(gi, *g);
            m_tree->addTopLevelItem(gi);
            gi->setExpanded(!g->collapsed);
            groups << gi;
        }
    if (cursor && cursor->parent() && !cursor->parent()->isExpanded())
        cursor->parent()->setExpanded(true);
    m_tree->setCurrentItem(cursor);
    m_advance->setChecked(pl ? pl->advance : true);
    m_carDuration->setValue(pl ? pl->carouselDuration : 5.0);
    m_loop->setChecked(pl ? pl->carouselLoop : true);
    m_loading = false;
    updateCursorIcon();
    updateSortIndicator();
    updateEditor();
    updateButtons();
    updateLayers();
    updateCarousel();
}

void PlaylistView::updateCursorIcon()
{
    const Playlist *pl = playlist();
    const QString cur = pl ? pl->cursor : QString();
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        const bool is = !cur.isEmpty() && pageIdOf(*it) == cur;
        (*it)->setIcon(ColCursor, is ? theme::icon(QStringLiteral("cursor")) : QIcon());
    }
}

void PlaylistView::updateSortIndicator()
{
    const Playlist *pl = playlist();
    const int col = pl ? columnOf(pl->sortColumn) : -1;
    QHeaderView *h = m_tree->header();
    h->setSortIndicatorShown(col >= 0);
    if (col >= 0)
        h->setSortIndicator(col, pl->sortDescending ? Qt::DescendingOrder : Qt::AscendingOrder);
    // Pages are moved by hand only in the stored order (Trio: sorting off to reorder).
    const bool drag = !m_onAir && col < 0;
    m_tree->setDragDropMode(drag ? QAbstractItemView::InternalMove : QAbstractItemView::NoDragDrop);
    for (int c = 0; c < ColCount; ++c)
        if (!columnWord(c).isEmpty())
            m_tree->headerItem()->setToolTip(c, QStringLiteral("Click to sort the list by %1 (again: descending, a third time: the stored order)")
                                                    .arg(playlist::columnTitle(columnWord(c)).toLower()));
}

void PlaylistView::updateRow(const QString &pageId)
{
    const Playlist *pl = playlist();
    const Page *p = pl ? pl->page(pageId) : nullptr;
    if (!p)
        return;
    if (QTreeWidgetItem *it = pageItem(pageId))
        fillRow(it, *p);
    if (pageId == selectedPageId())
        updateButtons();
}

void PlaylistView::updateEditor()
{
    const Page *p = page();
    m_editorPlaceholder->setVisible(!p);
    m_editor->setVisible(p);
    if (!p) {
        m_shownPage.clear();
        m_form->clear();
        return;
    }
    m_loading = true;
    if (m_number->text() != p->number)
        m_number->setText(p->number);
    if (m_description->text() != p->description)
        m_description->setText(p->description);
    m_channel->clear();
    m_channel->addItem(QStringLiteral("Program (default)"), QString());
    if (m_pool)
        for (const ChannelDef &c : m_pool->setup().channels)
            if (c.role != ChannelRole::Program && c.role != ChannelRole::Preview)
                m_channel->addItem(c.name, c.name);
    int ci = m_channel->findData(p->channel);
    if (ci < 0) {
        m_channel->addItem(p->channel + QStringLiteral(" (not configured)"), p->channel);
        ci = m_channel->count() - 1;
    }
    m_channel->setCurrentIndex(ci);
    m_duration->setValue(p->duration);
    m_duration->setEnabled(!m_onAir);
    m_number->setReadOnly(m_onAir);
    m_description->setReadOnly(m_onAir);
    m_channel->setEnabled(!m_onAir);
    // The form is reloaded only for another page (it keeps its own state while edited).
    if (m_shownPage != p->id || !m_form->hasAction()) {
        m_form->setAction(p->action());
        m_shownPage = p->id;
    }
    m_loading = false;
}

void PlaylistView::commitPage()
{
    if (m_loading)
        return;
    Page *p = page();
    if (!p || m_onAir)
        return;
    p->number = m_number->text().trimmed();
    p->description = m_description->text();
    p->channel = m_channel->currentData().toString();
    p->duration = m_duration->value();
    if (QTreeWidgetItem *it = m_tree->currentItem())
        fillRow(it, *p);
    emit edited();
}

void PlaylistView::onFormEdited()
{
    Page *p = page();
    if (!p || !m_form->hasAction() || m_form->action().id != p->id)
        return;
    p->data = m_form->action().data;
    if (QTreeWidgetItem *it = m_tree->currentItem())
        fillRow(it, *p);
    updateButtons();
    emit edited();
}

void PlaylistView::updateButtons()
{
    const Playlist *pl = playlist();
    const Page *p = pl ? pl->page(selectedPageId()) : nullptr;
    for (auto it = m_opButtons.begin(); it != m_opButtons.end(); ++it) {
        const Op op = Op(it.key());
        bool on = false;
        if (PlaylistRunner::pageOp(op))
            on = p && m_runner->can(*p, op);
        else if (op == Op::OutAll)
            on = pl && !pl->pages.isEmpty();
        else if (op == Op::Initialize) {
            if (pl)
                for (const Page &pg : pl->pages)
                    if (tl::isTlTemplate(pg.action()))
                        on = true;
        }
        it.value()->setEnabled(on);
        const QKeySequence k = key(op);
        it.value()->setToolTip(opTip(op) + (k.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(k.toString(QKeySequence::NativeText))));
    }
    m_newPl->setEnabled(!m_onAir);
    m_renamePl->setEnabled(!m_onAir && pl);
    m_deletePl->setEnabled(!m_onAir && pl);
    m_addPage->setEnabled(!m_onAir && pl);
    m_dupPage->setEnabled(!m_onAir && p);
    m_delPage->setEnabled(!m_onAir && (p || !selectedGroupId().isEmpty()));
    const bool stored = pl && pl->sortColumn.isEmpty();
    const int row = pl && p ? pl->indexOf(p->id) : -1;
    m_upPage->setEnabled(!m_onAir && stored && row >= 0 && (row > 0 || !p->group.isEmpty()));
    m_downPage->setEnabled(!m_onAir && stored && row >= 0 && (row + 1 < pl->pages.size() || !p->group.isEmpty()));
    m_groupBtn->setEnabled(!m_onAir && p);
    m_sortBtn->setEnabled(pl && !pl->pages.isEmpty());
    m_advance->setEnabled(pl);
    m_carDuration->setEnabled(pl);
    m_loop->setEnabled(pl);
    m_carouselBtn->setEnabled(pl && (m_runner->carousel(pl->id).running || !pl->pages.isEmpty()));
}

void PlaylistView::updateLayers()
{
    QStringList parts;
    const Project *proj = m_project();
    if (m_pool)
        for (const ChannelDef &c : m_pool->setup().channels) {
            QStringList layers;
            for (const ControlExecutor::TlLayerOnAir &l : m_exec->tlLayersOnAir(c.name)) {
                QString who = l.owner;
                if (const Page *pg = proj->findPage(l.owner))
                    who = pg->title();
                else if (const Action *a = proj->find(l.owner))
                    who = a->name;
                layers << QStringLiteral("<b>%1</b>: %2 <span style=\"color:#9a9ea3\">(%3)</span>")
                              .arg(l.layer.toHtmlEscaped(), l.state.toHtmlEscaped(), who.toHtmlEscaped());
            }
            if (!layers.isEmpty())
                parts << QStringLiteral("<span style=\"color:%1\">%2</span> %3")
                             .arg(c.role == ChannelRole::Preview ? kPreview.name() : kOnAir.name(), c.name.toHtmlEscaped(), layers.join(QStringLiteral(" · ")));
        }
    m_layers->setText(parts.isEmpty() ? QStringLiteral("<span style=\"color:#9a9ea3\">No Transition Logic layer on air</span>")
                                      : parts.join(QStringLiteral("<br>")));
}

bool PlaylistView::ask(const QString &question)
{
    if (confirm)
        return confirm(question);
    return QMessageBox::question(this, QStringLiteral("Playlists"), question) == QMessageBox::Yes;
}

bool PlaylistView::runOp(Op op)
{
    Playlist *pl = playlist();
    if (!pl) {
        emit statusMessage(QStringLiteral("No playlist"));
        return false;
    }
    const QString pageId = PlaylistRunner::pageOp(op) ? selectedPageId() : QString();
    if (PlaylistRunner::pageOp(op) && pageId.isEmpty()) {
        emit statusMessage(QStringLiteral("%1: no page selected").arg(PlaylistRunner::opTitle(op)));
        return false;
    }
    const QPointer<PlaylistView> self(this);
    const QString title = PlaylistRunner::opTitle(op);
    const PlaylistRunner::Result r = m_runner->run(pl->id, op, pageId, [self, title](bool ok, const QString &error) {
        if (self && !ok)
            emit self->statusMessage(QStringLiteral("%1 failed: %2").arg(title, error));
    });
    if (!r.started) {
        emit statusMessage(QStringLiteral("%1: %2").arg(title, r.error));
        return false;
    }
    if (op == Op::Next || op == Op::Previous)
        showCursor(pl->id);
    return true;
}

QString PlaylistView::addPlaylist(const QString &name)
{
    if (m_onAir || name.trimmed().isEmpty())
        return {};
    Playlist pl = playlist::create(name.trimmed());
    const QString id = pl.id;
    m_project()->playlists.append(pl);
    rebuildCombo();
    selectPlaylist(id);
    rebuildRows();
    emit edited();
    return id;
}

bool PlaylistView::renamePlaylist(const QString &name)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl || name.trimmed().isEmpty())
        return false;
    pl->name = name.trimmed();
    m_combo->setItemText(m_combo->currentIndex(), pl->name);
    emit edited();
    return true;
}

bool PlaylistView::deletePlaylist()
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return false;
    if (!ask(QStringLiteral("Delete the playlist \"%1\" and its %2 pages?").arg(pl->name).arg(pl->pages.size())))
        return false;
    Project *p = m_project();
    const QString id = pl->id;
    p->playlists.removeIf([&](const Playlist &x) { return x.id == id; });
    rebuildCombo();
    rebuildRows();
    emit edited();
    return true;
}

QString PlaylistView::addPage(const QString &templateActionId)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return {};
    Page p;
    if (templateActionId.isEmpty()) {
        p = playlist::empty(playlist::nextNumber(*pl));
    } else {
        const Action *a = m_project()->find(templateActionId);
        if (!a || a->kind() != ActionType::Template)
            return {};
        p = playlist::fromTemplate(*a, playlist::nextNumber(*pl));
    }
    return insertNewPage(std::move(p));
}

QString PlaylistView::insertNewPage(Page p)
{
    Playlist *pl = playlist();
    if (!pl)
        return {};
    // After the selected page (Trio adds below the selection) in its group, at the end of a
    // selected group, else at the end.
    int at = pl->indexOf(selectedPageId());
    if (at >= 0) {
        p.group = pl->pages[at].group;
        ++at;
    } else if (const QString gid = selectedGroupId(); !gid.isEmpty()) {
        p.group = gid;
        for (int i = 0; i < pl->pages.size(); ++i)
            if (pl->pages[i].group == gid)
                at = i + 1;
        if (at < 0)
            at = int(pl->pages.size());
    }
    const QString id = playlist::add(*pl, p, at);
    pl->cursor = id;
    rebuildRows();
    emit edited();
    return id;
}

QString PlaylistView::duplicatePage()
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return {};
    const QString id = playlist::duplicate(*pl, selectedPageId());
    if (id.isEmpty())
        return {};
    pl->cursor = id;
    rebuildRows();
    emit edited();
    return id;
}

bool PlaylistView::deletePage()
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return false;
    if (selectedPageId().isEmpty() && !selectedGroupId().isEmpty())
        return deleteGroup();
    const QStringList ids = selectedPageIds();
    if (ids.isEmpty())
        return false;
    QStringList onAir;
    for (const QString &id : ids)
        if (const Page *p = pl->page(id); p && m_exec->state(p->id, p->channel).kind == StateKind::OnAir)
            onAir << p->title();
    if (!onAir.isEmpty()
        && !ask(onAir.size() == 1 ? QStringLiteral("The page %1 is on air. Delete it anyway (it stays on air)?").arg(onAir.first())
                                  : QStringLiteral("The pages %1 are on air. Delete them anyway (they stay on air)?").arg(onAir.join(QStringLiteral(", ")))))
        return false;
    // The cursor goes to the page after the deleted ones in the shown order (else before them).
    const QStringList shown = playlist::order(*pl);
    QString after;
    for (int i = int(shown.indexOf(ids.last())) + 1; i >= 1 && i < shown.size() && after.isEmpty(); ++i)
        if (!ids.contains(shown[i]))
            after = shown[i];
    for (int i = int(shown.indexOf(ids.first())) - 1; i >= 0 && after.isEmpty(); --i)
        if (!ids.contains(shown[i]))
            after = shown[i];
    for (const QString &id : ids)
        playlist::remove(*pl, id);
    if (!after.isEmpty())
        pl->cursor = after;
    rebuildRows();
    emit edited();
    return true;
}

bool PlaylistView::movePage(int delta)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl || !pl->sortColumn.isEmpty())
        return false;
    const QString id = selectedPageId();
    if (id.isEmpty() || !playlist::step(*pl, id, delta))
        return false;
    rebuildRows();
    selectPage(id);
    emit edited();
    return true;
}

// --- groups (CT§13.1a) ------------------------------------------------------------------------

QString PlaylistView::newGroup(const QString &nameIn)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return {};
    QString name = nameIn;
    if (name.isEmpty()) {
        name = QStringLiteral("Group %1").arg(pl->groups.size() + 1);
        const bool ok = askName ? askName(QStringLiteral("New group"), &name) : [&] {
            bool accepted = false;
            name = QInputDialog::getText(this, QStringLiteral("New group"), QStringLiteral("Name"), QLineEdit::Normal, name, &accepted);
            return accepted;
        }();
        if (!ok)
            return {};
    }
    if (name.trimmed().isEmpty())
        return {};
    const QString keep = selectedPageId();
    const QString id = playlist::addGroup(*pl, name.trimmed(), selectedPageIds());
    rebuildRows();
    if (!keep.isEmpty())
        selectPage(keep);
    else
        selectGroup(id);
    emit edited();
    return id;
}

bool PlaylistView::renameGroup(const QString &nameIn)
{
    Playlist *pl = playlist();
    const QString gid = selectedGroupId();
    const PageGroup *g = pl ? pl->group(gid) : nullptr;
    if (m_onAir || !g)
        return false;
    QString name = nameIn.isEmpty() ? g->name : nameIn;
    if (nameIn.isEmpty()) {
        const bool ok = askName ? askName(QStringLiteral("Rename group"), &name) : [&] {
            bool accepted = false;
            name = QInputDialog::getText(this, QStringLiteral("Rename group"), QStringLiteral("Name"), QLineEdit::Normal, name, &accepted);
            return accepted;
        }();
        if (!ok)
            return false;
    }
    if (!playlist::renameGroup(*pl, gid, name))
        return false;
    if (QTreeWidgetItem *it = groupItem(gid))
        fillGroupRow(it, *pl->group(gid));
    emit edited();
    return true;
}

bool PlaylistView::deleteGroup()
{
    Playlist *pl = playlist();
    const QString gid = selectedGroupId();
    if (m_onAir || !pl || !pl->group(gid))
        return false;
    playlist::removeGroup(*pl, gid);
    rebuildRows();
    emit edited();
    return true;
}

bool PlaylistView::moveToGroup(const QString &groupId)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl || (!groupId.isEmpty() && !pl->group(groupId)))
        return false;
    const QString keep = selectedPageId();
    bool changed = false;
    for (const QString &id : selectedPageIds())
        changed = playlist::setGroup(*pl, id, groupId) || changed;
    if (!changed)
        return false;
    rebuildRows();
    selectPage(keep);
    emit edited();
    return true;
}

bool PlaylistView::setGroupCollapsed(const QString &groupId, bool collapsed)
{
    if (m_loading)
        return false;
    Playlist *pl = playlist();
    PageGroup *g = pl ? pl->group(groupId) : nullptr;
    if (!g || g->collapsed == collapsed)
        return false;
    g->collapsed = collapsed;
    if (QTreeWidgetItem *it = groupItem(groupId); it && it->isExpanded() == collapsed)
        it->setExpanded(!collapsed);
    emit edited();
    return true;
}

// --- sorting (CT§13.1b) -----------------------------------------------------------------------

bool PlaylistView::setSort(const QString &column, bool descending)
{
    Playlist *pl = playlist();
    if (!pl || (!column.isEmpty() && !playlist::sortColumns().contains(column)))
        return false;
    if (pl->sortColumn == column && (column.isEmpty() || pl->sortDescending == descending))
        return false;
    pl->sortColumn = column;
    pl->sortDescending = !column.isEmpty() && descending;
    const QString keep = selectedPageId(), keepGroup = selectedGroupId();
    rebuildRows();
    if (!keepGroup.isEmpty())
        selectGroup(keepGroup);
    else
        selectPage(keep);
    emit edited();
    return true;
}

bool PlaylistView::sortPlaylistBy(const QString &column, bool descending)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl || !playlist::sortBy(*pl, column, descending))
        return false;
    const QString keep = selectedPageId();
    rebuildRows();
    selectPage(keep);
    emit edited();
    return true;
}

void PlaylistView::fillSortMenu(QMenu *m)
{
    m->clear();
    const Playlist *pl = playlist();
    QMenu *by = m->addMenu(theme::icon(QStringLiteral("sort")), QStringLiteral("Sort Playlist By"));
    by->setToolTip(QStringLiteral("Reorder the pages of the playlist (groups keep their pages)"));
    by->setEnabled(!m_onAir && pl);
    for (const QString &c : playlist::sortColumns()) {
        by->addAction(QStringLiteral("%1, Ascending").arg(playlist::columnTitle(c)), this, [this, c] { sortPlaylistBy(c, false); })
            ->setObjectName(QStringLiteral("sortBy:") + c);
        by->addAction(QStringLiteral("%1, Descending").arg(playlist::columnTitle(c)), this, [this, c] { sortPlaylistBy(c, true); });
    }
    QAction *stored = m->addAction(QStringLiteral("Show Stored Order"), this, [this] { setSort({}); });
    stored->setObjectName(QStringLiteral("showStoredOrder"));
    stored->setEnabled(pl && !pl->sortColumn.isEmpty());
}

// --- the clipboard (CT§13.1d) -----------------------------------------------------------------

bool PlaylistView::copyPages()
{
    const Playlist *pl = playlist();
    if (!pl)
        return false;
    QStringList groups;
    if (!selectedGroupId().isEmpty())
        groups << selectedGroupId();
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->isSelected() && !groupIdOf(*it).isEmpty() && !groups.contains(groupIdOf(*it)))
            groups << groupIdOf(*it);
    const QJsonObject clip = playlist::copy(*pl, selectedPageIds(), groups);
    const QJsonArray items = clip.value(QStringLiteral("items")).toArray();
    if (items.isEmpty())
        return false;
    QStringList titles;
    for (const QJsonValue &v : items) {
        const QJsonObject o = v.toObject();
        if (o.contains(QStringLiteral("page")))
            titles << Page::fromJson(o.value(QStringLiteral("page")).toObject()).title();
        else
            titles << o.value(QStringLiteral("group")).toObject().value(QStringLiteral("name")).toString();
    }
    auto *mime = new QMimeData;
    mime->setData(QLatin1String(playlist::kClipboardMime), QJsonDocument(clip).toJson(QJsonDocument::Compact));
    mime->setText(titles.join(u'\n'));
    QApplication::clipboard()->setMimeData(mime);
    emit statusMessage(items.size() == 1 ? QStringLiteral("Copied %1").arg(titles.first()) : QStringLiteral("Copied %1 items").arg(items.size()));
    return true;
}

bool PlaylistView::cutPages()
{
    Playlist *pl = playlist();
    if (m_onAir || !pl || !copyPages())
        return false;
    // A selected group goes with its pages.
    const QString gid = selectedGroupId();
    if (!gid.isEmpty() && selectedPageId().isEmpty()) {
        QStringList pages = playlist::groupPages(*pl, gid);
        for (const QString &id : pages)
            playlist::remove(*pl, id);
        playlist::removeGroup(*pl, gid);
        rebuildRows();
        emit edited();
        return true;
    }
    return deletePage();
}

QStringList PlaylistView::pastePages()
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return {};
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    if (!mime || !mime->hasFormat(QLatin1String(playlist::kClipboardMime))) {
        emit statusMessage(QStringLiteral("Paste: no pages on the clipboard"));
        return {};
    }
    const QJsonObject clip = QJsonDocument::fromJson(mime->data(QLatin1String(playlist::kClipboardMime))).object();
    const QStringList made = playlist::paste(*pl, clip, selectedPageId(), selectedGroupId());
    if (made.isEmpty())
        return {};
    pl->cursor = made.first();
    rebuildRows();
    emit edited();
    return made;
}

// --- the carousel (CT§13.1c) ------------------------------------------------------------------

bool PlaylistView::startCarousel()
{
    const Playlist *pl = playlist();
    if (!pl)
        return false;
    const PlaylistRunner::Result r = m_runner->startCarousel(pl->id, selectedGroupId());
    if (!r.started)
        emit statusMessage(QStringLiteral("Carousel: %1").arg(r.error));
    updateCarousel();
    return r.started;
}

bool PlaylistView::stopCarousel()
{
    const Playlist *pl = playlist();
    const bool was = pl && m_runner->stopCarousel(pl->id);
    updateCarousel();
    return was;
}

bool PlaylistView::toggleCarousel()
{
    const Playlist *pl = playlist();
    if (pl && m_runner->carousel(pl->id).running)
        return stopCarousel();
    return startCarousel();
}

void PlaylistView::updateCarousel()
{
    const Playlist *pl = playlist();
    const PlaylistRunner::CarouselInfo c = pl ? m_runner->carousel(pl->id) : PlaylistRunner::CarouselInfo{};
    m_carouselBtn->setChecked(c.running);
    m_carouselBtn->setText(c.running ? QStringLiteral("Stop Carousel") : QStringLiteral("Carousel"));
    const QKeySequence k = editKey(EditKey::Carousel);
    const QString keyText = k.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(k.toString(QKeySequence::NativeText));
    m_carouselBtn->setToolTip(c.running ? QStringLiteral("Stop the carousel (the page on air stays)") + keyText
                                        : QStringLiteral("Take the pages one after another, each for its duration (a group row selected: that group's pages)")
                                              + keyText);
    if (c.running) {
        if (!m_carouselTick->isActive())
            m_carouselTick->start();
        const Page *p = pl->page(c.page);
        const PageGroup *g = pl->group(c.group);
        QString text = QStringLiteral("<span style=\"color:%1\"><b>%2</b></span>").arg(kOnAir.name(), QStringLiteral("CAROUSEL"));
        if (g)
            text += QStringLiteral(" %1").arg(g->name.toHtmlEscaped());
        if (p)
            text += QStringLiteral(" · %1").arg(p->title().toHtmlEscaped());
        if (c.remainingMs > 0)
            text += QStringLiteral(" · %1 s").arg(QString::number((c.remainingMs + 999) / 1000));
        if (c.next.isEmpty())
            text += QStringLiteral(" · last page");
        m_carouselState->setText(text);
    } else {
        m_carouselTick->stop();
        m_carouselState->clear();
    }
}

void PlaylistView::fillContextMenu(QMenu *menu)
{
    const Playlist *pl = playlist();
    const bool has = !selectedPageId().isEmpty();
    const QString gid = selectedGroupId();
    for (Op op : {Op::Read, Op::Take, Op::Continue, Op::Update, Op::Out}) {
        QAction *a = menu->addAction(theme::icon(opIcon(op)), PlaylistRunner::opTitle(op), this, [this, op] { runOp(op); });
        a->setShortcut(key(op));
        a->setEnabled(has && m_opButtons.value(int(op))->isEnabled());
    }
    menu->addSeparator();
    QMenu *add = menu->addMenu(theme::icon(QStringLiteral("plus")), QStringLiteral("New page"));
    add->setEnabled(!m_onAir && pl);
    connect(add, &QMenu::aboutToShow, this, [this, add] { fillNewPageMenu(add); });
    menu->addAction(theme::icon(QStringLiteral("duplicate")), QStringLiteral("Duplicate"), this, [this] { duplicatePage(); })->setEnabled(!m_onAir && has);
    menu->addAction(theme::icon(QStringLiteral("trash")), QStringLiteral("Delete"), this, [this] { deletePage(); })
        ->setEnabled(!m_onAir && (has || !gid.isEmpty()));
    menu->addSeparator();
    const auto edit = [&](EditKey k, auto fn, bool on) {
        QAction *a = menu->addAction(editTitle(k), this, fn);
        a->setShortcut(editKey(k));
        a->setEnabled(on);
    };
    const bool canPaste = QApplication::clipboard()->mimeData() && QApplication::clipboard()->mimeData()->hasFormat(QLatin1String(playlist::kClipboardMime));
    edit(EditKey::Cut, [this] { cutPages(); }, !m_onAir && (has || !gid.isEmpty()));
    edit(EditKey::Copy, [this] { copyPages(); }, has || !gid.isEmpty());
    edit(EditKey::Paste, [this] { pastePages(); }, !m_onAir && pl && canPaste);
    menu->addSeparator();
    edit(EditKey::NewGroup, [this] { newGroup(); }, !m_onAir && has);
    QMenu *into = menu->addMenu(theme::icon(QStringLiteral("group")), QStringLiteral("Move to Group"));
    into->setEnabled(!m_onAir && has && pl && (!pl->groups.isEmpty()));
    if (pl) {
        for (const PageGroup &g : pl->groups) {
            const QString id = g.id;
            into->addAction(g.name, this, [this, id] { moveToGroup(id); });
        }
        into->addSeparator();
        into->addAction(theme::icon(QStringLiteral("ungroup")), QStringLiteral("No Group"), this, [this] { moveToGroup({}); });
    }
    menu->addAction(theme::icon(QStringLiteral("rename")), QStringLiteral("Rename Group…"), this, [this] { renameGroup(); })->setEnabled(!m_onAir && !gid.isEmpty());
    menu->addAction(theme::icon(QStringLiteral("ungroup")), QStringLiteral("Delete Group"), this, [this] { deleteGroup(); })->setEnabled(!m_onAir && !gid.isEmpty());
    menu->addSeparator();
    QMenu *sort = menu->addMenu(theme::icon(QStringLiteral("sort")), QStringLiteral("Sort"));
    fillSortMenu(sort);
    sort->setEnabled(pl && !pl->pages.isEmpty());
    menu->addSeparator();
    QAction *car = menu->addAction(theme::icon(QStringLiteral("key-loop")), m_carouselBtn->isChecked() ? QStringLiteral("Stop Carousel")
                                                                                                        : (gid.isEmpty() ? QStringLiteral("Start Carousel")
                                                                                                                         : QStringLiteral("Start Carousel of the Group")),
                                   this, [this] { toggleCarousel(); });
    car->setShortcut(editKey(EditKey::Carousel));
    car->setEnabled(m_carouselBtn->isEnabled());
}

void PlaylistView::fillAddMenu()
{
    fillNewPageMenu(m_addPage->menu());
}

// New page (user decision 2026-12-25): an empty page, or a page with one of the scenes already on
// this playlist (its first page's template settings, fields and values) — not the project's
// Template actions.
void PlaylistView::fillNewPageMenu(QMenu *m)
{
    m->clear();
    m->addAction(QStringLiteral("Empty page"), this, [this] { addPage(); })->setObjectName(QStringLiteral("addEmptyPage"));
    const Playlist *pl = playlist();
    if (!pl)
        return;
    QStringList seen;
    for (const Page &pg : pl->pages) {
        const QString scene = pg.data.value(QStringLiteral("scene")).toString().trimmed();
        if (scene.isEmpty() || seen.contains(scene))
            continue;
        if (seen.isEmpty())
            m->addSection(QStringLiteral("Scenes on this playlist"));
        seen << scene;
        const QString id = pg.id;
        QAction *act = m->addAction(theme::icon(tl::isTlTemplate(pg.action()) ? QStringLiteral("transition-logic") : QStringLiteral("scene")),
                                    scene, this, [this, id] { addPageLike(id); });
        act->setObjectName(QStringLiteral("addPageScene"));
    }
}

QString PlaylistView::addPageLike(const QString &pageId)
{
    Playlist *pl = playlist();
    if (m_onAir || !pl)
        return {};
    const Page *src = pl->page(pageId);
    if (!src)
        return {};
    Page p = playlist::empty(playlist::nextNumber(*pl));
    p.data = src->data;
    p.channel = src->channel;
    p.description = src->data.value(QStringLiteral("scene")).toString().section(u'/', -1);
    return insertNewPage(std::move(p));
}

// --- keys -----------------------------------------------------------------------------------

QList<PlaylistView::Op> PlaylistView::keyOps()
{
    return {Op::Read, Op::Take, Op::Continue, Op::Update, Op::Out, Op::OutAll, Op::Initialize, Op::Next, Op::Previous};
}

QKeySequence PlaylistView::defaultKey(Op op)
{
    switch (op) {
    case Op::Read: return QKeySequence(Qt::Key_F9);
    case Op::Take: return QKeySequence(Qt::Key_F10);
    case Op::Continue: return QKeySequence(Qt::Key_F11);
    case Op::Update: return QKeySequence(Qt::CTRL | Qt::Key_U);
    case Op::Out: return QKeySequence(Qt::Key_F12);
    case Op::OutAll: return QKeySequence(Qt::SHIFT | Qt::Key_F12);
    case Op::Initialize: return {};
    case Op::Next: return QKeySequence(Qt::Key_Down);
    case Op::Previous: return QKeySequence(Qt::Key_Up);
    }
    return {};
}

QKeySequence PlaylistView::key(Op op)
{
    auto s = openSettings();
    const QString k = QStringLiteral("%1/playlistKeys/%2").arg(QLatin1String(kSettingsGroup), PlaylistRunner::opWord(op));
    if (!s->contains(k))
        return defaultKey(op);
    return QKeySequence::fromString(s->value(k).toString(), QKeySequence::PortableText);
}

void PlaylistView::storeKey(Op op, const QKeySequence &seq)
{
    auto s = openSettings();
    const QString k = QStringLiteral("%1/playlistKeys/%2").arg(QLatin1String(kSettingsGroup), PlaylistRunner::opWord(op));
    if (seq == defaultKey(op))
        s->remove(k);
    else
        s->setValue(k, seq.toString(QKeySequence::PortableText));
}

QList<PlaylistView::EditKey> PlaylistView::editKeys()
{
    return {EditKey::Cut, EditKey::Copy, EditKey::Paste, EditKey::NewGroup, EditKey::Carousel};
}

QString PlaylistView::editWord(EditKey k)
{
    switch (k) {
    case EditKey::Cut: return QStringLiteral("cut");
    case EditKey::Copy: return QStringLiteral("copy");
    case EditKey::Paste: return QStringLiteral("paste");
    case EditKey::NewGroup: return QStringLiteral("group");
    case EditKey::Carousel: return QStringLiteral("carousel");
    }
    return {};
}

QString PlaylistView::editTitle(EditKey k)
{
    switch (k) {
    case EditKey::Cut: return QStringLiteral("Cut");
    case EditKey::Copy: return QStringLiteral("Copy");
    case EditKey::Paste: return QStringLiteral("Paste");
    case EditKey::NewGroup: return QStringLiteral("New Group");
    case EditKey::Carousel: return QStringLiteral("Start / Stop Carousel");
    }
    return {};
}

QKeySequence PlaylistView::defaultEditKey(EditKey k)
{
    switch (k) {
    case EditKey::Cut: return QKeySequence(Qt::CTRL | Qt::Key_X);
    case EditKey::Copy: return QKeySequence(Qt::CTRL | Qt::Key_C);
    case EditKey::Paste: return QKeySequence(Qt::CTRL | Qt::Key_V);
    case EditKey::NewGroup: return QKeySequence(Qt::CTRL | Qt::Key_G);
    case EditKey::Carousel: return {};
    }
    return {};
}

QKeySequence PlaylistView::editKey(EditKey k)
{
    auto s = openSettings();
    const QString key = QStringLiteral("%1/playlistKeys/%2").arg(QLatin1String(kSettingsGroup), editWord(k));
    if (!s->contains(key))
        return defaultEditKey(k);
    return QKeySequence::fromString(s->value(key).toString(), QKeySequence::PortableText);
}

void PlaylistView::storeEditKey(EditKey k, const QKeySequence &seq)
{
    auto s = openSettings();
    const QString key = QStringLiteral("%1/playlistKeys/%2").arg(QLatin1String(kSettingsGroup), editWord(k));
    if (seq == defaultEditKey(k))
        s->remove(key);
    else
        s->setValue(key, seq.toString(QKeySequence::PortableText));
}

void PlaylistView::applyKeys()
{
    qDeleteAll(m_shortcuts);
    m_shortcuts.clear();
    // The editing keys in the page list (the editors keep their own Ctrl+C …); the carousel key
    // while the tab has the focus.
    for (EditKey k : editKeys()) {
        const QKeySequence seq = editKey(k);
        if (seq.isEmpty())
            continue;
        const bool listOnly = k != EditKey::Carousel;
        auto *s = new QShortcut(seq, listOnly ? static_cast<QWidget *>(m_tree) : this);
        s->setContext(listOnly ? Qt::WidgetShortcut : Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, [this, k] {
            switch (k) {
            case EditKey::Cut: cutPages(); break;
            case EditKey::Copy: copyPages(); break;
            case EditKey::Paste: pastePages(); break;
            case EditKey::NewGroup: newGroup(); break;
            case EditKey::Carousel: toggleCarousel(); break;
            }
        });
        m_shortcuts << s;
    }
    for (Op op : keyOps()) {
        const QKeySequence seq = key(op);
        if (seq.isEmpty())
            continue;
        // Next / previous only in the list (the arrows of the editors stay theirs); the others
        // while the Playlists tab has the focus anywhere.
        const bool listOnly = op == Op::Next || op == Op::Previous;
        auto *s = new QShortcut(seq, listOnly ? static_cast<QWidget *>(m_tree) : this);
        s->setContext(listOnly ? Qt::WidgetShortcut : Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, [this, op] { runOp(op); });
        m_shortcuts << s;
    }
    updateButtons();
    updateCarousel();
}

// --- PlaylistKeysDialog ---------------------------------------------------------------------

PlaylistKeysDialog::PlaylistKeysDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Playlist Keys"));
    setObjectName(QStringLiteral("playlistKeysDialog"));
    help::setHelpId(this, help::id::ControlPlaylists);
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(QStringLiteral("The keys of the playlist operations, active while the Playlists tab is shown. "
                                            "Next and Previous page work in the page list."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto *f = new QFormLayout;
    for (PlaylistRunner::Op op : PlaylistView::keyOps()) {
        auto *e = new QKeySequenceEdit(PlaylistView::key(op));
        e->setMaximumSequenceLength(1);
        e->setClearButtonEnabled(true);
        e->setObjectName(QStringLiteral("key:") + PlaylistRunner::opWord(op));
        m_edits.insert(int(op), e);
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto *icon = new QLabel;
        icon->setPixmap(theme::icon(opIcon(op)).pixmap(16, 16));
        h->addWidget(icon);
        h->addWidget(e, 1);
        f->addRow(PlaylistRunner::opTitle(op), row);
    }
    // The editing keys of the page list and the carousel.
    auto *editing = new QLabel(QStringLiteral("<b>Page list</b>"));
    f->addRow(editing);
    for (PlaylistView::EditKey k : PlaylistView::editKeys()) {
        auto *e = new QKeySequenceEdit(PlaylistView::editKey(k));
        e->setMaximumSequenceLength(1);
        e->setClearButtonEnabled(true);
        e->setObjectName(QStringLiteral("key:") + PlaylistView::editWord(k));
        m_editKeys.insert(int(k), e);
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto *icon = new QLabel;
        icon->setFixedWidth(16); // aligned with the operations' icons
        if (k == PlaylistView::EditKey::NewGroup || k == PlaylistView::EditKey::Carousel)
            icon->setPixmap(theme::icon(k == PlaylistView::EditKey::NewGroup ? QStringLiteral("group") : QStringLiteral("key-loop")).pixmap(16, 16));
        h->addWidget(icon);
        h->addWidget(e, 1);
        f->addRow(PlaylistView::editTitle(k), row);
    }
    v->addLayout(f);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    connect(box->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, &PlaylistKeysDialog::restoreDefaults);
    connect(box, &QDialogButtonBox::accepted, this, [this] {
        store();
        accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
}

void PlaylistKeysDialog::restoreDefaults()
{
    for (PlaylistRunner::Op op : PlaylistView::keyOps())
        m_edits.value(int(op))->setKeySequence(PlaylistView::defaultKey(op));
    for (PlaylistView::EditKey k : PlaylistView::editKeys())
        m_editKeys.value(int(k))->setKeySequence(PlaylistView::defaultEditKey(k));
}

void PlaylistKeysDialog::store() const
{
    for (PlaylistRunner::Op op : PlaylistView::keyOps())
        PlaylistView::storeKey(op, m_edits.value(int(op))->keySequence());
    for (PlaylistView::EditKey k : PlaylistView::editKeys())
        PlaylistView::storeEditKey(k, m_editKeys.value(int(k))->keySequence());
}

} // namespace obc::control
