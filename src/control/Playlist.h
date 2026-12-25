// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
//
// Playlists of OBC Control (specs/control/README.md CT§13): editing a playlist's pages (pure
// functions) and the operations of a playlist (Read, Take, Continue, Update, Take Out, Take Out
// All, Initialize, next / previous) run through the executor shared with Actions, so a TL
// layer's state is one per renderer (CT§13.4). No widgets: the window and the REST API use it.
#pragma once

#include "ControlExecutor.h"
#include "ControlProject.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc::control {

namespace playlist {
Playlist create(const QString &name);
// The next free page number: the largest numeric number + 1, else 1000.
QString nextNumber(const Playlist &pl);
// A page made from a Template action of the project (its data and values; description = its name).
Page fromTemplate(const Action &tpl, const QString &number);
// An empty page (a template to be read in the page editor).
Page empty(const QString &number);
// Appends `p` (or inserts at `at`); the cursor goes to it when there was none. Returns its id.
QString add(Playlist &pl, Page p, int at = -1);
// A copy after the original with the next number; returns its id ("" = no such page).
QString duplicate(Playlist &pl, const QString &pageId);
// Removes the page; the cursor moves to the next page (else the previous one).
bool remove(Playlist &pl, const QString &pageId);
// Moves the page at `from` to `to` (indices in the list after removal semantics of QList::move).
bool move(Playlist &pl, int from, int to);
// Next / previous in the shown order (CT§13.1b: the sorted order while the list is sorted).
QString nextId(const Playlist &pl, const QString &pageId);     // "" = the last page
QString previousId(const Playlist &pl, const QString &pageId); // "" = the first page

// CT§13.1b: the columns the list can be sorted by (number, description, template, layer,
// duration) and their titles.
QStringList sortColumns();
QString columnTitle(const QString &column);
// The text a page is sorted by in a column (the template's scene name, "layer · state" …).
QString sortText(const Page &p, const QString &column);
// The top level of the list in the shown order: an ungrouped page (group "", one page) or a group
// with its pages. With a sort column the pages are sorted within their group and the top level by
// its (first) page; stable; empty groups after the rest.
struct Entry {
    QString group;
    QStringList pages;
};
QList<Entry> entries(const Playlist &pl);
QStringList order(const Playlist &pl); // the page ids in the shown order
// "Sort playlist by…": stores that order (groups stay blocks) and shows the stored order again.
bool sortBy(Playlist &pl, const QString &column, bool descending);

// CT§13.1a: groups (one level). A new group takes the given pages (consecutive, at the first
// one's place); an empty one goes after the rest. Returns its id.
QString addGroup(Playlist &pl, const QString &name, const QStringList &pageIds = {});
bool renameGroup(Playlist &pl, const QString &groupId, const QString &name);
// Removes the group; its pages stay, ungrouped, where they were.
bool removeGroup(Playlist &pl, const QString &groupId);
QStringList groupPages(const Playlist &pl, const QString &groupId);
// Moves a page into a group (at its end) or out of its group ("": right after the group).
bool setGroup(Playlist &pl, const QString &pageId, const QString &groupId);
// Moves a page into `groupId` ("" = none) before `beforePageId` ("" = at the end of the group, or
// of the list). The group's pages stay consecutive.
bool moveTo(Playlist &pl, const QString &pageId, const QString &groupId, const QString &beforePageId);
// Ctrl+Up / Ctrl+Down: one step in the stored order; at a group's edge the page leaves the group,
// next to a group it joins it.
bool step(Playlist &pl, const QString &pageId, int delta);
// Moves a group's pages (a block) before `beforePageId` ("" = the end; inside another group's
// block = after that block).
bool moveGroup(Playlist &pl, const QString &groupId, const QString &beforePageId);
// Keeps every group's pages consecutive (at its first page) and drops unknown group ids.
void normalize(Playlist &pl);

// CT§13.1d: the clipboard form of pages and groups (`{format, items: [{page} | {group, pages}]}`).
inline constexpr char kClipboardMime[] = "application/x-obc-control-pages";
QJsonObject copy(const Playlist &pl, const QStringList &pageIds, const QStringList &groupIds = {});
// Pastes after `afterPageId` (into its group), else at the end of `intoGroup`, else at the end;
// a pasted group goes after the block it lands in. New ids and the next free numbers. Returns the
// new pages' ids.
QStringList paste(Playlist &pl, const QJsonObject &clip, const QString &afterPageId = {}, const QString &intoGroup = {});
} // namespace playlist

class PlaylistRunner : public QObject
{
    Q_OBJECT
public:
    enum class Op { Read, Take, Continue, Update, Out, OutAll, Initialize, Next, Previous };
    static QString opWord(Op op);                 // read, take, continue, update, out, outall, initialize, next, previous
    static bool opFromWord(const QString &w, Op *op);
    static QString opTitle(Op op);                // "Read", "Take", "Take Out All" …
    // Whether the op acts on one page (the cursor or a given page).
    static bool pageOp(Op op);

    using DoneFn = ControlExecutor::DoneFn;
    // `project` returns the project the window shows (never null while the runner is used).
    PlaylistRunner(ControlExecutor *exec, EnginePool *pool, std::function<Project *()> project, QObject *parent = nullptr);
    ~PlaylistRunner() override;

    struct Result {
        bool started = false; // false: refused (nothing sent); `code` says why (404, 409)
        int code = 200;
        QString error;
    };
    // Runs `op` on the playlist `playlistKey` (id or name), on the page `pageKey` (id or number;
    // empty = the cursor page). A page op first moves the cursor to that page. Take advances the
    // cursor after a successful take (Advance after Take) and reads the next page on the Preview channel when there is
    // one. `done` after the renderers' replies (not called when refused).
    Result run(const QString &playlistKey, Op op, const QString &pageKey = {}, DoneFn done = {});
    // Whether `op` can run on the page now (the verbs of its template; Read needs a Preview channel;
    // Continue not while the page's TL layer holds an object that filters continues).
    bool can(const Page &p, Op op) const;

    // CT§13.1c: the carousel takes the pages of the playlist (or of one group) one after another in
    // the shown order, each for its duration (else the playlist's), and starts again after the last
    // when the playlist loops. It starts at `pageKey`, else at the cursor when that is in the
    // carousel, else at the first page. Refused (404, 409) for an unknown playlist / group / page
    // or when no page can be taken.
    Result startCarousel(const QString &playlistKey, const QString &groupKey = {}, const QString &pageKey = {});
    // Stops it (the page on air stays). False when it was not running.
    bool stopCarousel(const QString &playlistKey, const QString &reason = {});
    void stopAllCarousels();
    struct CarouselInfo {
        bool running = false;
        QString group;        // "" = the whole playlist
        QString page;         // the page taken last (on air)
        QString next;         // the page taken next ("" = the carousel ends after this one)
        qint64 remainingMs = 0; // until the next take (or the end)
        QString stopReason;   // why it stopped last ("" = by the operator or not run yet)
    };
    CarouselInfo carousel(const QString &playlistKey) const;

signals:
    // The cursor of a playlist moved (by an op).
    void cursorChanged(const QString &playlistId);
    void logged(const obc::control::LogEntry &entry);
    // A carousel started, took a page or stopped.
    void carouselChanged(const QString &playlistId);

private:
    struct Carousel;
    void advanceFrom(const QString &playlistId, const QString &pageId);
    void carouselStep(const QString &playlistId);
    QStringList carouselScope(const Playlist &pl, const QString &group) const;
    QHash<QString, Carousel *> m_carousels; // playlist id → running carousel
    QHash<QString, QString> m_carouselStopReason;
    ControlExecutor *m_exec;
    EnginePool *m_pool;
    std::function<Project *()> m_project;
};

} // namespace obc::control
