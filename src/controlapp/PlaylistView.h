// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// The Playlists tab of OBC Control (specs/control/README.md CT§13): a playlist chooser (new,
// rename, delete), the page list (number, description, template, Transition Logic layer and
// state or renderer layer, the state on Program and Preview, the cursor; drag to reorder), the
// operations (Read, Take, Continue, Update, Take Out, Take Out All, Initialize, Advance after
// Take) with their keys, the bar of the Transition Logic layers on air and the page editor
// (number, description, channel and the template part of the Action editor). The keys are
// configurable (PlaylistKeysDialog, Settings → Playlist Keys…).
#pragma once

#include "ControlProject.h"
#include "Playlist.h"

#include <QDialog>
#include <QHash>
#include <QKeySequence>
#include <QTreeWidget>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QTimer;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QMenu;
class QShortcut;
class QToolButton;

namespace obc::control {

class ActionForm;
class DatabaseSession;

// The page list: drops move pages or a group (reported, the view rebuilds the rows). Pages go
// into `group` ("" = none) before `before` ("" = at the end of the group / the list).
class PageTree : public QTreeWidget
{
    Q_OBJECT
public:
    using QTreeWidget::QTreeWidget;
signals:
    void dropRequested(const QStringList &pageIds, const QString &movedGroup, const QString &group, const QString &before);

protected:
    void dropEvent(QDropEvent *e) override;
};

class PlaylistView : public QWidget
{
    Q_OBJECT
public:
    using Op = PlaylistRunner::Op;
    PlaylistView(ControlExecutor *exec, EnginePool *pool, PlaylistRunner *runner, std::function<Project *()> project,
                 QWidget *parent = nullptr);

    void setContext(DatabaseSession *db);
    void setChannels(const QStringList &names);
    // On Air mode (CT§13.2): pages run; no structure or template changes; values stay editable.
    void setOnAir(bool on);
    // The project changed as a whole (new, open): the chooser and the list are rebuilt.
    void reload();
    // A playlist's cursor moved elsewhere (REST, the runner): the selection follows.
    void showCursor(const QString &playlistId);

    // The playlist shown ("" = none) / the selected page (= the cursor).
    QString currentPlaylistId() const;
    void selectPlaylist(const QString &id);
    QString selectedPageId() const;
    void selectPage(const QString &pageId);

    // Runs `op` on the playlist shown (a page op on the selected page). False when refused (the
    // reason goes to statusMessage).
    bool runOp(Op op);

    // Editing (refused On Air). The ids of what was made ("" = refused).
    QString addPlaylist(const QString &name);
    bool renamePlaylist(const QString &name);
    bool deletePlaylist();
    QString addPage(const QString &templateActionId = {}); // "" = an empty page
    // A new page with the scene of `pageId` (its template settings, fields and values): the
    // New page menu's "Scenes on this playlist".
    QString addPageLike(const QString &pageId);
    QString duplicatePage();
    bool deletePage(); // the selected pages (a group row: deleteGroup)
    bool movePage(int delta);

    // CT§13.1a groups. The selected group row ("" = a page or nothing); the selected pages.
    QString selectedGroupId() const;
    QStringList selectedPageIds() const;
    void selectGroup(const QString &groupId);
    QString newGroup(const QString &name = {}); // of the selected pages; "" name = asked
    bool renameGroup(const QString &name = {});  // the selected group
    bool deleteGroup();                          // the selected group (its pages stay)
    bool moveToGroup(const QString &groupId);    // the selected pages ("" = out of their group)
    bool setGroupCollapsed(const QString &groupId, bool collapsed);
    // CT§13.1b sorting: the list shown sorted by a column ("" = the stored order); "Sort playlist
    // by…" stores the order (refused On Air).
    bool setSort(const QString &column, bool descending = false);
    bool sortPlaylistBy(const QString &column, bool descending = false);
    // CT§13.1d the clipboard: copy (On Air too), cut and paste (refused On Air). Paste returns the
    // new pages' ids.
    bool copyPages();
    bool cutPages();
    QStringList pastePages();
    // CT§13.1c the carousel of the playlist shown (a group row selected: of that group).
    bool startCarousel();
    bool stopCarousel();
    bool toggleCarousel();

    // The keys (CT§13.2): defaults, the stored ones (`control/playlistKeys/<op>`).
    static QList<Op> keyOps();
    static QKeySequence defaultKey(Op op);
    static QKeySequence key(Op op);
    static void storeKey(Op op, const QKeySequence &seq);
    // The editing keys of the page list and the carousel key (same settings group).
    enum class EditKey { Cut, Copy, Paste, NewGroup, Carousel };
    static QList<EditKey> editKeys();
    static QString editWord(EditKey k);  // cut, copy, paste, group, carousel
    static QString editTitle(EditKey k); // "Cut", "New Group", "Start / Stop Carousel" …
    static QKeySequence defaultEditKey(EditKey k);
    static QKeySequence editKey(EditKey k);
    static void storeEditKey(EditKey k, const QKeySequence &seq);
    void applyKeys();

    // Tests and the manual's pictures.
    QComboBox *playlistCombo() const { return m_combo; }
    PageTree *pageTree() const { return m_tree; }
    ActionForm *pageForm() const { return m_form; }
    QLineEdit *numberEdit() const { return m_number; }
    QLineEdit *descriptionEdit() const { return m_description; }
    QComboBox *channelCombo() const { return m_channel; }
    QCheckBox *advanceCheck() const { return m_advance; }
    QLabel *layersBar() const { return m_layers; }
    QToolButton *opButton(Op op) const { return m_opButtons.value(int(op)); }
    QToolButton *addPageButton() const { return m_addPage; }
    QToolButton *groupButton() const { return m_groupBtn; }
    QToolButton *sortButton() const { return m_sortBtn; }
    QToolButton *carouselButton() const { return m_carouselBtn; }
    QLabel *carouselLabel() const { return m_carouselState; }
    QDoubleSpinBox *pageDurationSpin() const { return m_duration; }
    QDoubleSpinBox *carouselDurationSpin() const { return m_carDuration; }
    QCheckBox *loopCheck() const { return m_loop; }
    // The row of a page / a group (nullptr = not shown).
    QTreeWidgetItem *pageItem(const QString &pageId) const;
    QTreeWidgetItem *groupItem(const QString &groupId) const;
    // The answers to the questions (tests answer without dialogs).
    std::function<bool(const QString &question)> confirm;
    std::function<bool(const QString &title, QString *name)> askName;

signals:
    // The project changed (the window marks it unsaved).
    void edited();
    void statusMessage(const QString &text);

private:
    Playlist *playlist();
    const Playlist *playlist() const;
    Page *page();
    void rebuildCombo();
    void rebuildRows();
    void updateRow(const QString &pageId);
    void fillRow(QTreeWidgetItem *it, const Page &p) const;
    void fillGroupRow(QTreeWidgetItem *it, const PageGroup &g) const;
    void updateCursorIcon();
    void updateCarousel();
    void updateSortIndicator();
    void fillSortMenu(QMenu *m);
    void fillContextMenu(QMenu *menu);
    void updateEditor();
    void updateButtons();
    void updateLayers();
    void commitPage();
    void onFormEdited();
    void fillAddMenu();
    void fillNewPageMenu(QMenu *m);
    QString insertNewPage(Page p);
    bool ask(const QString &question);

    ControlExecutor *m_exec;
    EnginePool *m_pool;
    PlaylistRunner *m_runner;
    std::function<Project *()> m_project;
    DatabaseSession *m_db = nullptr;
    QStringList m_channels;
    bool m_onAir = false;
    bool m_loading = false;
    QString m_shownPage;

    QComboBox *m_combo = nullptr;
    QToolButton *m_newPl = nullptr;
    QToolButton *m_renamePl = nullptr;
    QToolButton *m_deletePl = nullptr;
    PageTree *m_tree = nullptr;
    QToolButton *m_addPage = nullptr;
    QToolButton *m_dupPage = nullptr;
    QToolButton *m_delPage = nullptr;
    QToolButton *m_upPage = nullptr;
    QToolButton *m_downPage = nullptr;
    QToolButton *m_groupBtn = nullptr;
    QToolButton *m_sortBtn = nullptr;
    QToolButton *m_carouselBtn = nullptr;
    QLabel *m_carouselState = nullptr;
    QDoubleSpinBox *m_duration = nullptr;
    QDoubleSpinBox *m_carDuration = nullptr;
    QCheckBox *m_loop = nullptr;
    QTimer *m_carouselTick = nullptr;
    QHash<int, QToolButton *> m_opButtons;
    QCheckBox *m_advance = nullptr;
    QLabel *m_layers = nullptr;
    QWidget *m_editor = nullptr;
    QLabel *m_editorPlaceholder = nullptr;
    QWidget *m_right = nullptr; // the page editor column
    QLineEdit *m_number = nullptr;
    QLineEdit *m_description = nullptr;
    QComboBox *m_channel = nullptr;
    ActionForm *m_form = nullptr;
    QList<QShortcut *> m_shortcuts;
};

// Settings → Playlist Keys…: one key per operation, Restore Defaults.
class PlaylistKeysDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PlaylistKeysDialog(QWidget *parent = nullptr);
    // Stores the keys (OK).
    void store() const;
    QKeySequenceEdit *edit(PlaylistRunner::Op op) const { return m_edits.value(int(op)); }
    QKeySequenceEdit *edit(PlaylistView::EditKey k) const { return m_editKeys.value(int(k)); }
    void restoreDefaults();

private:
    QHash<int, QKeySequenceEdit *> m_edits;
    QHash<int, QKeySequenceEdit *> m_editKeys;
};

} // namespace obc::control
