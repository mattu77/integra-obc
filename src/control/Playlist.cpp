// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 INTEGRA Mateusz Ryczko
#include "Playlist.h"

#include "ActionCommands.h"
#include "TlTemplate.h"

#include <QCollator>
#include <QJsonArray>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUuid>

#include <algorithm>

#include <memory>

namespace obc::control {

namespace {
QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
} // namespace

namespace playlist {

Playlist create(const QString &name)
{
    Playlist p;
    p.id = newId();
    p.name = name;
    return p;
}

QString nextNumber(const Playlist &pl)
{
    qlonglong best = -1;
    for (const Page &p : pl.pages) {
        bool ok = false;
        const qlonglong n = p.number.toLongLong(&ok);
        if (ok)
            best = qMax(best, n);
    }
    return QString::number(best < 0 ? 1000 : best + 1);
}

Page fromTemplate(const Action &tpl, const QString &number)
{
    Page p;
    p.id = newId();
    p.number = number;
    p.description = tpl.name;
    p.channel = tpl.channel;
    p.data = tpl.data;
    p.data.remove(QStringLiteral("tileFields"));
    return p;
}

Page empty(const QString &number)
{
    Page p;
    p.id = newId();
    p.number = number;
    p.data = Action::create(ActionType::Template).data;
    return p;
}

QString add(Playlist &pl, Page p, int at)
{
    if (p.id.isEmpty())
        p.id = newId();
    const QString id = p.id;
    if (at < 0 || at > pl.pages.size())
        pl.pages.append(p);
    else
        pl.pages.insert(at, p);
    if (pl.cursor.isEmpty() || pl.indexOf(pl.cursor) < 0)
        pl.cursor = id;
    return id;
}

QString duplicate(Playlist &pl, const QString &pageId)
{
    const int i = pl.indexOf(pageId);
    if (i < 0)
        return {};
    Page copy = pl.pages[i];
    copy.id = newId();
    copy.number = nextNumber(pl);
    return add(pl, copy, i + 1);
}

bool remove(Playlist &pl, const QString &pageIdRef)
{
    const QString pageId = pageIdRef; // the caller may pass the page's own id
    const int i = pl.indexOf(pageId);
    if (i < 0)
        return false;
    pl.pages.removeAt(i);
    if (pl.cursor == pageId)
        pl.cursor = pl.pages.isEmpty() ? QString() : pl.pages.at(qMin(i, int(pl.pages.size()) - 1)).id;
    return true;
}

bool move(Playlist &pl, int from, int to)
{
    if (from < 0 || from >= pl.pages.size() || to < 0 || to >= pl.pages.size() || from == to)
        return false;
    pl.pages.move(from, to);
    normalize(pl);
    return true;
}

QString nextId(const Playlist &pl, const QString &pageId)
{
    const QStringList o = order(pl);
    const int i = int(o.indexOf(pageId));
    return i >= 0 && i + 1 < o.size() ? o.at(i + 1) : QString();
}

QString previousId(const Playlist &pl, const QString &pageId)
{
    const QStringList o = order(pl);
    const int i = int(o.indexOf(pageId));
    return i > 0 ? o.at(i - 1) : QString();
}

// --- sorting (CT§13.1b) ---------------------------------------------------------------------

QStringList sortColumns()
{
    return {QStringLiteral("number"), QStringLiteral("description"), QStringLiteral("template"), QStringLiteral("layer"),
            QStringLiteral("duration")};
}

QString columnTitle(const QString &column)
{
    if (column == QLatin1String("number"))
        return QStringLiteral("Page");
    if (column == QLatin1String("description"))
        return QStringLiteral("Description");
    if (column == QLatin1String("template"))
        return QStringLiteral("Template");
    if (column == QLatin1String("layer"))
        return QStringLiteral("Layer");
    if (column == QLatin1String("duration"))
        return QStringLiteral("Duration");
    return {};
}

QString sortText(const Page &p, const QString &column)
{
    if (column == QLatin1String("number"))
        return p.number;
    if (column == QLatin1String("description"))
        return p.description;
    if (column == QLatin1String("template"))
        return p.data.value(QStringLiteral("scene")).toString().section(u'/', -1);
    if (column == QLatin1String("duration"))
        return p.duration > 0 ? QString::number(p.duration) : QString();
    if (column == QLatin1String("layer")) {
        const Action a = p.action();
        if (tl::isTlTemplate(a)) {
            const tl::Info i = tl::info(a);
            return QStringLiteral("%1 · %2").arg(i.layer, i.state);
        }
        const QString layer = a.str("layer");
        QString word = layer.isEmpty() ? QStringLiteral("Main") : layer.section(u'_', 0, 0).toLower();
        if (!word.isEmpty())
            word[0] = word[0].toUpper();
        return word;
    }
    return {};
}

namespace {
// < 0, 0, > 0 like strcmp: numbers (and numeric page numbers) by value, texts naturally.
int comparePages(const Playlist &pl, const Page &a, const Page &b, const QString &column, const QCollator &coll)
{
    if (column == QLatin1String("duration")) {
        const double da = a.duration > 0 ? a.duration : pl.carouselDuration;
        const double db = b.duration > 0 ? b.duration : pl.carouselDuration;
        return da < db ? -1 : (da > db ? 1 : 0);
    }
    return coll.compare(sortText(a, column), sortText(b, column));
}

QCollator naturalCollator()
{
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    return c;
}

// The top level in the stored order (groups as blocks; empty groups at the end).
QList<Entry> storedEntries(const Playlist &pl)
{
    QList<Entry> out;
    QHash<QString, int> at;
    for (const Page &p : pl.pages) {
        if (p.group.isEmpty()) {
            out.append(Entry{{}, {p.id}});
            continue;
        }
        const auto it = at.constFind(p.group);
        if (it == at.constEnd()) {
            at.insert(p.group, int(out.size()));
            out.append(Entry{p.group, {p.id}});
        } else {
            out[*it].pages << p.id;
        }
    }
    for (const PageGroup &g : pl.groups)
        if (!at.contains(g.id))
            out.append(Entry{g.id, {}});
    return out;
}

QList<Entry> sortedEntries(const Playlist &pl, const QString &column, bool descending)
{
    QList<Entry> list = storedEntries(pl);
    if (!sortColumns().contains(column))
        return list;
    const QCollator coll = naturalCollator();
    const auto less = [&](const QString &x, const QString &y) {
        const Page *a = pl.page(x), *b = pl.page(y);
        const int c = comparePages(pl, *a, *b, column, coll);
        return descending ? c > 0 : c < 0;
    };
    for (Entry &e : list)
        std::stable_sort(e.pages.begin(), e.pages.end(), less);
    std::stable_sort(list.begin(), list.end(), [&](const Entry &x, const Entry &y) {
        if (x.pages.isEmpty() || y.pages.isEmpty())
            return !x.pages.isEmpty() && y.pages.isEmpty(); // empty groups last
        return less(x.pages.first(), y.pages.first());
    });
    return list;
}
} // namespace

QList<Entry> entries(const Playlist &pl)
{
    return sortedEntries(pl, pl.sortColumn, pl.sortDescending);
}

QStringList order(const Playlist &pl)
{
    QStringList out;
    for (const Entry &e : entries(pl))
        out << e.pages;
    return out;
}

bool sortBy(Playlist &pl, const QString &column, bool descending)
{
    if (!sortColumns().contains(column))
        return false;
    QList<Page> sorted;
    for (const Entry &e : sortedEntries(pl, column, descending))
        for (const QString &id : e.pages)
            sorted << *pl.page(id);
    pl.pages = sorted;
    pl.sortColumn.clear();
    pl.sortDescending = false;
    return true;
}

// --- groups (CT§13.1a) ----------------------------------------------------------------------

void normalize(Playlist &pl)
{
    for (Page &p : pl.pages)
        if (!p.group.isEmpty() && pl.groupIndex(p.group) < 0)
            p.group.clear();
    QList<Page> ordered;
    QSet<QString> done;
    for (const Page &p : std::as_const(pl.pages)) {
        if (p.group.isEmpty()) {
            ordered << p;
        } else if (!done.contains(p.group)) {
            done.insert(p.group);
            for (const Page &q : std::as_const(pl.pages))
                if (q.group == p.group)
                    ordered << q;
        }
    }
    pl.pages = ordered;
}

QString addGroup(Playlist &pl, const QString &name, const QStringList &pageIds)
{
    PageGroup g;
    g.id = newId();
    g.name = name;
    pl.groups.append(g);
    // The pages gather at the first one's place (stored order).
    QString first;
    for (const Page &p : std::as_const(pl.pages))
        if (pageIds.contains(p.id)) {
            first = p.id;
            break;
        }
    if (!first.isEmpty()) {
        QList<Page> taken;
        for (const Page &p : std::as_const(pl.pages))
            if (pageIds.contains(p.id))
                taken << p;
        const int at = pl.indexOf(first);
        // Insert the block where the first page was (counting only the pages that stay before it).
        int insertAt = 0;
        for (int i = 0; i < at; ++i)
            if (!pageIds.contains(pl.pages[i].id))
                ++insertAt;
        pl.pages.removeIf([&](const Page &p) { return pageIds.contains(p.id); });
        // A page inside another group's block would split it: the new group goes after that block.
        if (insertAt > 0 && insertAt < pl.pages.size() && !pl.pages[insertAt].group.isEmpty()
            && pl.pages[insertAt].group == pl.pages[insertAt - 1].group) {
            const QString split = pl.pages[insertAt].group;
            while (insertAt < pl.pages.size() && pl.pages[insertAt].group == split)
                ++insertAt;
        }
        for (Page &p : taken)
            p.group = g.id;
        for (int i = 0; i < taken.size(); ++i)
            pl.pages.insert(insertAt + i, taken[i]);
    }
    normalize(pl);
    return g.id;
}

bool renameGroup(Playlist &pl, const QString &groupId, const QString &name)
{
    PageGroup *g = pl.group(groupId);
    if (!g || name.trimmed().isEmpty())
        return false;
    g->name = name.trimmed();
    return true;
}

bool removeGroup(Playlist &pl, const QString &groupId)
{
    const int i = pl.groupIndex(groupId);
    if (i < 0)
        return false;
    pl.groups.removeAt(i);
    for (Page &p : pl.pages)
        if (p.group == groupId)
            p.group.clear();
    return true;
}

QStringList groupPages(const Playlist &pl, const QString &groupId)
{
    QStringList out;
    for (const Page &p : pl.pages)
        if (p.group == groupId)
            out << p.id;
    return out;
}

bool moveTo(Playlist &pl, const QString &pageIdRef, const QString &groupIdRef, const QString &beforeRef)
{
    // Copies: the callers may pass ids of the list's own pages, which move below.
    const QString pageId = pageIdRef, groupId = groupIdRef, beforePageId = beforeRef;
    const int from = pl.indexOf(pageId);
    if (from < 0 || (!groupId.isEmpty() && pl.groupIndex(groupId) < 0) || beforePageId == pageId)
        return false;
    Page p = pl.pages.takeAt(from);
    p.group = groupId;
    int at = beforePageId.isEmpty() ? -1 : pl.indexOf(beforePageId);
    if (at < 0) {
        at = int(pl.pages.size());
        if (!groupId.isEmpty()) // the end of the group (its pages' last index + 1)
            for (int i = 0; i < pl.pages.size(); ++i)
                if (pl.pages[i].group == groupId)
                    at = i + 1;
    } else if (p.group.isEmpty() && !pl.pages[at].group.isEmpty() && at > 0 && pl.pages[at - 1].group == pl.pages[at].group) {
        // Not inside another group's block: after it.
        const QString g = pl.pages[at].group;
        while (at < pl.pages.size() && pl.pages[at].group == g)
            ++at;
    }
    pl.pages.insert(at, p);
    normalize(pl);
    return true;
}

bool setGroup(Playlist &pl, const QString &pageIdRef, const QString &groupIdRef)
{
    const QString pageId = pageIdRef, groupId = groupIdRef;
    const Page *p = pl.page(pageId);
    if (!p || p->group == groupId)
        return false;
    if (!groupId.isEmpty())
        return moveTo(pl, pageId, groupId, {});
    // Out of its group: right after the group's block.
    const QString old = p->group;
    QString before;
    bool past = false;
    for (const Page &q : std::as_const(pl.pages)) {
        if (q.group == old) {
            past = true;
            continue;
        }
        if (past) {
            before = q.id;
            break;
        }
    }
    return moveTo(pl, pageId, {}, before);
}

bool step(Playlist &pl, const QString &pageIdRef, int delta)
{
    const QString pageId = pageIdRef;
    const int i = pl.indexOf(pageId);
    if (i < 0 || (delta != 1 && delta != -1))
        return false;
    const QString g = pl.pages[i].group;
    const int j = i + delta;
    if (!g.isEmpty() && (j < 0 || j >= pl.pages.size() || pl.pages[j].group != g)) {
        // Leaves its group: before (up) or after (down) the group's block.
        if (delta < 0) // the first page of its group: before the block (where it is, ungrouped)
            return moveTo(pl, pageId, {}, i + 1 < pl.pages.size() ? pl.pages[i + 1].id : QString());
        return setGroup(pl, pageId, {});
    }
    if (j < 0 || j >= pl.pages.size())
        return false;
    const QString other = pl.pages[j].group;
    if (other == g) {
        pl.pages.swapItemsAt(i, j);
        return true;
    }
    // An ungrouped page next to a group joins it: at its end (up) or its start (down).
    if (delta < 0)
        return moveTo(pl, pageId, other, {});
    return moveTo(pl, pageId, other, pl.pages[j].id);
}

bool moveGroup(Playlist &pl, const QString &groupIdRef, const QString &beforeRef)
{
    const QString groupId = groupIdRef, beforePageId = beforeRef;
    if (pl.groupIndex(groupId) < 0)
        return false;
    QList<Page> block;
    for (const Page &p : std::as_const(pl.pages))
        if (p.group == groupId)
            block << p;
    if (block.isEmpty())
        return false;
    for (const Page &p : std::as_const(block))
        if (p.id == beforePageId)
            return false;
    pl.pages.removeIf([&](const Page &p) { return p.group == groupId; });
    int at = beforePageId.isEmpty() ? -1 : pl.indexOf(beforePageId);
    if (at < 0) {
        at = int(pl.pages.size());
    } else if (!pl.pages[at].group.isEmpty() && at > 0 && pl.pages[at - 1].group == pl.pages[at].group) {
        const QString g = pl.pages[at].group;
        while (at < pl.pages.size() && pl.pages[at].group == g)
            ++at;
    }
    for (int i = 0; i < block.size(); ++i)
        pl.pages.insert(at + i, block[i]);
    return true;
}

// --- the clipboard (CT§13.1d) ---------------------------------------------------------------

QJsonObject copy(const Playlist &pl, const QStringList &pageIds, const QStringList &groupIds)
{
    QJsonArray items;
    for (const Entry &e : storedEntries(pl)) {
        if (!e.group.isEmpty() && groupIds.contains(e.group)) {
            QJsonArray pages;
            for (const QString &id : e.pages)
                pages.append(pl.page(id)->toJson());
            items.append(QJsonObject{{QStringLiteral("group"), pl.group(e.group)->toJson()}, {QStringLiteral("pages"), pages}});
            continue;
        }
        for (const QString &id : e.pages)
            if (pageIds.contains(id))
                items.append(QJsonObject{{QStringLiteral("page"), pl.page(id)->toJson()}});
    }
    return QJsonObject{{QStringLiteral("format"), QLatin1String(kClipboardMime)}, {QStringLiteral("items"), items}};
}

QStringList paste(Playlist &pl, const QJsonObject &clip, const QString &afterPageId, const QString &intoGroup)
{
    QStringList made;
    const QJsonArray items = clip.value(QStringLiteral("items")).toArray();
    if (items.isEmpty())
        return made;
    // Where pages go: after the anchor page (in its group), else the end of a group, else the end.
    QString group;
    int at = int(pl.pages.size());
    if (const int i = pl.indexOf(afterPageId); i >= 0) {
        group = pl.pages[i].group;
        at = i + 1;
    } else if (pl.groupIndex(intoGroup) >= 0) {
        group = intoGroup;
        for (int k = 0; k < pl.pages.size(); ++k)
            if (pl.pages[k].group == group)
                at = k + 1;
    }
    const auto fresh = [&](const QJsonObject &o, const QString &g) {
        Page p = Page::fromJson(o);
        p.id = newId();
        p.number = nextNumber(pl);
        p.group = g;
        return p;
    };
    for (const QJsonValue &v : items) {
        const QJsonObject item = v.toObject();
        if (item.contains(QStringLiteral("page"))) {
            const Page p = fresh(item.value(QStringLiteral("page")).toObject(), group);
            pl.pages.insert(at++, p);
            made << p.id;
        } else if (item.contains(QStringLiteral("group"))) {
            // One level: a pasted group goes after the group block it lands in.
            if (!group.isEmpty()) {
                while (at < pl.pages.size() && pl.pages[at].group == group)
                    ++at;
                group.clear();
            }
            PageGroup g = PageGroup::fromJson(item.value(QStringLiteral("group")).toObject());
            g.id = newId();
            pl.groups.append(g);
            for (const QJsonValue &pv : item.value(QStringLiteral("pages")).toArray()) {
                const Page p = fresh(pv.toObject(), g.id);
                pl.pages.insert(at++, p);
                made << p.id;
            }
        }
    }
    normalize(pl);
    if (pl.cursor.isEmpty() && !made.isEmpty())
        pl.cursor = made.first();
    return made;
}

} // namespace playlist

QString PlaylistRunner::opWord(Op op)
{
    switch (op) {
    case Op::Read: return QStringLiteral("read");
    case Op::Take: return QStringLiteral("take");
    case Op::Continue: return QStringLiteral("continue");
    case Op::Update: return QStringLiteral("update");
    case Op::Out: return QStringLiteral("out");
    case Op::OutAll: return QStringLiteral("outall");
    case Op::Initialize: return QStringLiteral("initialize");
    case Op::Next: return QStringLiteral("next");
    case Op::Previous: return QStringLiteral("previous");
    }
    return {};
}

bool PlaylistRunner::opFromWord(const QString &w, Op *op)
{
    for (Op o : {Op::Read, Op::Take, Op::Continue, Op::Update, Op::Out, Op::OutAll, Op::Initialize, Op::Next, Op::Previous})
        if (opWord(o) == w) {
            *op = o;
            return true;
        }
    return false;
}

QString PlaylistRunner::opTitle(Op op)
{
    switch (op) {
    case Op::Read: return QStringLiteral("Read");
    case Op::Take: return QStringLiteral("Take");
    case Op::Continue: return QStringLiteral("Continue");
    case Op::Update: return QStringLiteral("Update");
    case Op::Out: return QStringLiteral("Take Out");
    case Op::OutAll: return QStringLiteral("Take Out All");
    case Op::Initialize: return QStringLiteral("Initialize");
    case Op::Next: return QStringLiteral("Next Page");
    case Op::Previous: return QStringLiteral("Previous Page");
    }
    return {};
}

bool PlaylistRunner::pageOp(Op op)
{
    return op == Op::Read || op == Op::Take || op == Op::Continue || op == Op::Update || op == Op::Out;
}

PlaylistRunner::PlaylistRunner(ControlExecutor *exec, EnginePool *pool, std::function<Project *()> project, QObject *parent)
    : QObject(parent)
    , m_exec(exec)
    , m_pool(pool)
    , m_project(std::move(project))
{
}

PlaylistRunner::~PlaylistRunner()
{
    qDeleteAll(m_carousels);
}

bool PlaylistRunner::can(const Page &p, Op op) const
{
    const Action a = p.action();
    switch (op) {
    case Op::Read:
        return m_pool && m_pool->setup().preview() && supports(a, Verb::Preview);
    case Op::Take:
        return supports(a, Verb::Execute);
    case Op::Continue:
        return supports(a, Verb::Continue) && (!m_exec || m_exec->tlContinueRefusal(a, m_exec->channelName(p.channel)).isEmpty());
    case Op::Update:
        return supports(a, Verb::Update);
    case Op::Out:
        return supports(a, Verb::Out);
    default:
        return true;
    }
}

PlaylistRunner::Result PlaylistRunner::run(const QString &playlistKey, Op op, const QString &pageKey, DoneFn done)
{
    Result res;
    const auto refuse = [&](int code, const QString &why) {
        res.started = false;
        res.code = code;
        res.error = why;
        return res;
    };
    Project *project = m_project ? m_project() : nullptr;
    Playlist *pl = project ? project->playlist(playlistKey) : nullptr;
    if (!pl)
        return refuse(404, QStringLiteral("no such playlist"));
    const QString plId = pl->id;
    if (op == Op::Next || op == Op::Previous) {
        if (pl->pages.isEmpty())
            return refuse(409, QStringLiteral("the playlist is empty"));
        QString to = op == Op::Next ? playlist::nextId(*pl, pl->cursor) : playlist::previousId(*pl, pl->cursor);
        if (pl->indexOf(pl->cursor) < 0)
            to = pl->pages.first().id;
        if (!to.isEmpty() && to != pl->cursor) {
            pl->cursor = to;
            emit cursorChanged(plId);
        }
        res.started = true;
        if (done)
            QTimer::singleShot(0, this, [done] { done(true, {}); });
        return res;
    }
    if (op == Op::OutAll) {
        // CT§13.1c: a manual Take Out All stops the playlist's carousel.
        stopCarousel(plId, QStringLiteral("Take Out All"));
        // Every page on air on its channel, each TL layer once (CT§13.2).
        QList<Action> outs;
        QSet<QString> tlLayers;
        for (const Page &p : std::as_const(pl->pages)) {
            const Action a = p.action();
            if (m_exec->state(p.id, p.channel).kind != StateKind::OnAir)
                continue;
            if (tl::isTlTemplate(a)) {
                const QString key = m_exec->channelName(p.channel) + u'\n' + tl::info(a).layer;
                if (tlLayers.contains(key))
                    continue;
                tlLayers.insert(key);
            }
            outs << a;
        }
        res.started = true;
        if (outs.isEmpty()) {
            if (done)
                QTimer::singleShot(0, this, [done] { done(true, {}); });
            return res;
        }
        struct Agg {
            int pending = 0;
            QStringList errors;
        };
        auto agg = std::make_shared<Agg>();
        agg->pending = int(outs.size());
        for (const Action &a : std::as_const(outs))
            m_exec->trigger(a, Verb::Out, [agg, done](bool ok, const QString &error) {
                if (!ok)
                    agg->errors << error;
                if (--agg->pending == 0 && done)
                    done(agg->errors.isEmpty(), agg->errors.join(QStringLiteral("; ")));
            });
        return res;
    }
    if (op == Op::Initialize) {
        // CT§13.2: every master of the playlist's TL pages, on Program and (when there is one) Preview.
        QStringList masters;
        for (const Page &p : std::as_const(pl->pages)) {
            const Action a = p.action();
            if (!tl::isTlTemplate(a))
                continue;
            const tl::Info i = tl::info(a);
            const QString m = i.master.isEmpty() ? tl::masterPath(a.str("scene"), i.background) : i.master;
            if (!m.isEmpty() && !masters.contains(m))
                masters << m;
        }
        if (masters.isEmpty())
            return refuse(409, QStringLiteral("the playlist has no Transition Logic page"));
        QStringList channels{QString()};
        if (const ChannelDef *pv = m_pool ? m_pool->setup().preview() : nullptr)
            channels << pv->name;
        struct Agg {
            int pending = 0;
            QStringList errors;
        };
        auto agg = std::make_shared<Agg>();
        agg->pending = int(masters.size() * channels.size());
        res.started = true;
        for (const QString &m : std::as_const(masters))
            for (const QString &ch : std::as_const(channels)) {
                Action init = Action::create(ActionType::TlInit, QStringLiteral("%1: Initialize %2").arg(pl->name, m));
                init.setStr("scene", m);
                init.channel = ch;
                m_exec->trigger(init, Verb::Execute, [agg, done](bool ok, const QString &error) {
                    if (!ok)
                        agg->errors << error;
                    if (--agg->pending == 0 && done)
                        done(agg->errors.isEmpty(), agg->errors.join(QStringLiteral("; ")));
                });
            }
        return res;
    }
    // A page op.
    const Page *page = pageKey.isEmpty() ? pl->page(pl->cursor) : pl->findPage(pageKey);
    if (!page)
        return refuse(pageKey.isEmpty() && pl->pages.isEmpty() ? 409 : 404,
                      pageKey.isEmpty() ? (pl->pages.isEmpty() ? QStringLiteral("the playlist is empty") : QStringLiteral("no page at the cursor"))
                                        : QStringLiteral("no such page"));
    if (!can(*page, op)) {
        QString why = QStringLiteral("%1 is not possible for page %2").arg(opTitle(op), page->title());
        if (op == Op::Read && !(m_pool && m_pool->setup().preview()))
            why = QStringLiteral("no Preview channel configured");
        else if (op == Op::Continue && m_exec)
            if (const QString f = m_exec->tlContinueRefusal(page->action(), m_exec->channelName(page->channel)); !f.isEmpty())
                why = f;
        return refuse(409, why);
    }
    const Action a = page->action();
    const QString pageId = page->id;
    if (pl->cursor != pageId) {
        pl->cursor = pageId;
        emit cursorChanged(plId);
    }
    Verb v = Verb::Execute;
    switch (op) {
    case Op::Read: v = Verb::Preview; break;
    case Op::Take: v = Verb::Execute; break;
    case Op::Continue: v = Verb::Continue; break;
    case Op::Update: v = Verb::Update; break;
    case Op::Out: v = Verb::Out; break;
    default: break;
    }
    // Take + Advance after Take (Trio's Take + Read Next): once the take succeeded, the cursor
    // moves on and the next page is cued on Preview.
    DoneFn fn = done;
    if (op == Op::Take && pl->advance) {
        const QPointer<PlaylistRunner> self(this);
        fn = [self, plId, pageId, done](bool ok, const QString &error) {
            if (ok && self)
                self->advanceFrom(plId, pageId);
            if (done)
                done(ok, error);
        };
    }
    if (!m_exec->trigger(a, v, fn))
        return refuse(409, QStringLiteral("%1 could not start").arg(opTitle(op)));
    res.started = true;
    return res;
}

// --- the carousel (CT§13.1c) ----------------------------------------------------------------

struct PlaylistRunner::Carousel {
    QString group;
    QString page; // taken last
    QString next; // taken at the timeout ("" = stop then)
    QTimer timer;
    QElapsedTimer since;
    qint64 durationMs = 0;
    bool taking = false;
};

QStringList PlaylistRunner::carouselScope(const Playlist &pl, const QString &group) const
{
    const QStringList all = playlist::order(pl);
    if (group.isEmpty())
        return all;
    QStringList out;
    for (const QString &id : all)
        if (const Page *p = pl.page(id); p && p->group == group)
            out << id;
    return out;
}

PlaylistRunner::Result PlaylistRunner::startCarousel(const QString &playlistKey, const QString &groupKey, const QString &pageKey)
{
    Result res;
    const auto refuse = [&](int code, const QString &why) {
        res.started = false;
        res.code = code;
        res.error = why;
        return res;
    };
    Project *project = m_project ? m_project() : nullptr;
    Playlist *pl = project ? project->playlist(playlistKey) : nullptr;
    if (!pl)
        return refuse(404, QStringLiteral("no such playlist"));
    QString group;
    if (!groupKey.isEmpty()) {
        const PageGroup *g = pl->findGroup(groupKey);
        if (!g)
            return refuse(404, QStringLiteral("no such group"));
        group = g->id;
    }
    const QStringList scope = carouselScope(*pl, group);
    QString first;
    if (!pageKey.isEmpty()) {
        const Page *p = pl->findPage(pageKey);
        if (!p)
            return refuse(404, QStringLiteral("no such page"));
        if (!scope.contains(p->id))
            return refuse(409, QStringLiteral("page %1 is not in the group").arg(p->title()));
        first = p->id;
    } else {
        first = scope.contains(pl->cursor) ? pl->cursor : scope.value(0);
    }
    bool any = false;
    for (const QString &id : scope)
        if (const Page *p = pl->page(id); p && can(*p, Op::Take))
            any = true;
    if (!any)
        return refuse(409, scope.isEmpty() ? QStringLiteral("no page to take in the carousel") : QStringLiteral("no page of the carousel can be taken"));
    const QString plId = pl->id;
    delete m_carousels.take(plId);
    m_carouselStopReason.remove(plId);
    auto *c = new Carousel;
    c->group = group;
    c->next = first;
    c->timer.setSingleShot(true);
    connect(&c->timer, &QTimer::timeout, this, [this, plId] { carouselStep(plId); });
    m_carousels.insert(plId, c);
    res.started = true;
    emit carouselChanged(plId);
    carouselStep(plId);
    return res;
}

bool PlaylistRunner::stopCarousel(const QString &playlistKey, const QString &reason)
{
    Project *project = m_project ? m_project() : nullptr;
    const Playlist *pl = project ? project->playlist(playlistKey) : nullptr;
    const QString plId = pl ? pl->id : playlistKey;
    Carousel *c = m_carousels.take(plId);
    if (!c)
        return false;
    delete c;
    m_carouselStopReason.insert(plId, reason);
    emit carouselChanged(plId);
    return true;
}

void PlaylistRunner::stopAllCarousels()
{
    const QStringList ids = m_carousels.keys();
    for (const QString &id : ids)
        stopCarousel(id);
}

PlaylistRunner::CarouselInfo PlaylistRunner::carousel(const QString &playlistKey) const
{
    CarouselInfo info;
    const Project *project = m_project ? m_project() : nullptr;
    const Playlist *pl = project ? std::as_const(*project).playlist(playlistKey) : nullptr;
    const QString plId = pl ? pl->id : playlistKey;
    info.stopReason = m_carouselStopReason.value(plId);
    const Carousel *c = m_carousels.value(plId);
    if (!c)
        return info;
    info.running = true;
    info.group = c->group;
    info.page = c->page;
    info.next = c->next;
    if (c->timer.isActive())
        info.remainingMs = qMax<qint64>(0, c->durationMs - c->since.elapsed());
    return info;
}

void PlaylistRunner::carouselStep(const QString &playlistId)
{
    Carousel *c = m_carousels.value(playlistId);
    if (!c)
        return;
    Project *project = m_project ? m_project() : nullptr;
    Playlist *pl = project ? project->playlist(playlistId) : nullptr;
    if (!pl || (!c->group.isEmpty() && pl->groupIndex(c->group) < 0)) {
        stopCarousel(playlistId, pl ? QStringLiteral("the group was deleted") : QStringLiteral("the playlist was deleted"));
        return;
    }
    if (c->next.isEmpty()) { // the last page's time is over (no loop)
        stopCarousel(playlistId, QStringLiteral("the last page was taken"));
        return;
    }
    const QStringList scope = carouselScope(*pl, c->group);
    // The page to take: `next` (or the scope's first when it went away), skipping pages that
    // cannot be taken; once round at most.
    int i = int(scope.indexOf(c->next));
    if (i < 0)
        i = 0;
    const Page *page = nullptr;
    const int n = int(scope.size());
    const int limit = pl->carouselLoop ? n : n - i; // no loop: not round past the last page
    for (int k = 0; k < limit; ++k) {
        const int j = (i + k) % n;
        const Page *p = pl->page(scope.at(j));
        if (p && can(*p, Op::Take)) {
            page = p;
            break;
        }
    }
    if (!page) {
        stopCarousel(playlistId, QStringLiteral("no page of the carousel can be taken"));
        return;
    }
    const QString pageId = page->id;
    const int at = int(scope.indexOf(pageId));
    QString next;
    if (at + 1 < scope.size())
        next = scope.at(at + 1);
    else if (pl->carouselLoop)
        next = scope.value(0);
    const qint64 ms = qint64((page->duration > 0 ? page->duration : pl->carouselDuration) * 1000.0);
    c->page = pageId;
    c->next = next;
    c->taking = true;
    if (pl->cursor != pageId) {
        pl->cursor = pageId;
        emit cursorChanged(playlistId);
    }
    const QPointer<PlaylistRunner> self(this);
    const bool started = m_exec->trigger(page->action(), Verb::Execute, [self, playlistId, pageId, ms](bool ok, const QString &error) {
        if (!self)
            return;
        Carousel *c = self->m_carousels.value(playlistId);
        if (!c || c->page != pageId || !c->taking)
            return; // stopped or restarted meanwhile
        c->taking = false;
        if (!ok) {
            self->stopCarousel(playlistId, QStringLiteral("the take failed: %1").arg(error));
            return;
        }
        // The page's time runs from its take's success.
        c->durationMs = qMax<qint64>(100, ms);
        c->since.start();
        c->timer.start(int(c->durationMs));
        emit self->carouselChanged(playlistId);
    });
    if (!started)
        return; // the refusal comes through the callback (stops the carousel)
    emit carouselChanged(playlistId);
}

void PlaylistRunner::advanceFrom(const QString &playlistId, const QString &pageId)
{
    Project *project = m_project ? m_project() : nullptr;
    Playlist *pl = project ? project->playlist(playlistId) : nullptr;
    // Only when the operator did not move the cursor meanwhile.
    if (!pl || pl->cursor != pageId)
        return;
    const QString next = playlist::nextId(*pl, pageId);
    if (next.isEmpty())
        return;
    pl->cursor = next;
    emit cursorChanged(playlistId);
    if (const Page *np = pl->page(next); np && can(*np, Op::Read))
        m_exec->trigger(np->action(), Verb::Preview);
}

} // namespace obc::control
