#include "ArchiveSession.h"

#include "engine/CommandBackend.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace obc::archive {

QString Item::folder() const
{
    const QString p = assetPath();
    const qsizetype slash = p.lastIndexOf(u'/');
    return slash <= 0 ? QStringLiteral("/") : p.left(slash);
}

QString Item::name() const
{
    return path.section(u'/', -1);
}

QString Item::assetPath() const
{
    if (isUuid())
        return {};
    return path.startsWith(u'/') ? path : u'/' + path;
}

int Item::ghType() const
{
    // G§7.2 type ids.
    if (pool == QLatin1String("SCENE"))
        return 48;
    if (pool == QLatin1String("IMAGE"))
        return 49;
    if (pool == QLatin1String("GEOM"))
        return 50;
    if (pool == QLatin1String("FONT"))
        return 51;
    if (pool == QLatin1String("MATERIAL"))
        return 47;
    if (pool == QLatin1String("BASE_FONT"))
        return 148;
    if (pool == QLatin1String("MATERIAL_DEFINITION"))
        return 274;
    if (pool == QLatin1String("FONT_FILE"))
        return 319;
    if (pool == QLatin1String("FONT_FACE"))
        return 321;
    return 0;
}

QList<Item> parseItems(const QString &payload)
{
    // Space-separated words; asset names cannot contain spaces (E§5.3).
    QList<Item> out;
    for (const QString &w : payload.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        Item it;
        const qsizetype star = w.indexOf(u'*');
        if (w.startsWith(u'<') || star < 0) {
            it.path = w;
        } else {
            it.pool = w.left(star);
            it.path = w.mid(star + 1);
        }
        if (!out.contains(it))
            out.append(it);
    }
    return out;
}

QStringList listTypes()
{
    return {QStringLiteral("SCENE"), QStringLiteral("IMAGE"), QStringLiteral("GEOM"), QStringLiteral("FONT"),
            QStringLiteral("MATERIAL")};
}

QString enginePath(const QString &linuxPath)
{
    QString p = linuxPath;
    if (p.size() >= 2 && p[1] == u':')
        return p; // already a Windows path
    p.replace(u'/', u'\\');
    return QStringLiteral("Z:") + p;
}

bool allUnder(const QList<Item> &items, const QString &rootIn)
{
    QString root = rootIn;
    while (root.endsWith(u'/'))
        root.chop(1);
    if (!root.startsWith(u'/') || root.size() < 2)
        return false;
    for (const Item &it : items) {
        if (it.isUuid() || it.pool.isEmpty())
            return false;
        const QString p = it.assetPath();
        if (!p.startsWith(root + u'/') || p.contains(QLatin1String("/../")) || p.contains(QLatin1String("/./")))
            return false;
    }
    return !items.isEmpty();
}

namespace {
QString quoted(const QString &s)
{
    return u'"' + s + u'"';
}
} // namespace

static QString archivePathFor(const QString &file, const PathService *paths)
{
    return paths ? paths->archivePath(file) : enginePath(file);
}

QString openCmd(const QString &file, const PathService *paths)
{
    return QStringLiteral("ARCHIVE OPEN ") + quoted(archivePathFor(file, paths));
}

QString clearCmd()
{
    return QStringLiteral("ARCHIVE CLEAR");
}

QString contentGet()
{
    return QStringLiteral("ARCHIVE*CONTENT GET");
}

QString entryPointsGet()
{
    return QStringLiteral("ARCHIVE*ENTRYPOINTS GET");
}

QString typeGet(const QString &type)
{
    return QStringLiteral("ARCHIVE*%1 GET").arg(type);
}

QString addCmd(const QString &type, const QString &uuidOrLocation)
{
    return QStringLiteral("ARCHIVE*%1 ADD %2").arg(type, uuidOrLocation);
}

QString storeCmd(const QString &file, const PathService *paths)
{
    return QStringLiteral("ARCHIVE STORE ") + quoted(archivePathFor(file, paths));
}

QString importCmd(const QString &file, const QList<Item> &items, const PathService *paths)
{
    QString c = QStringLiteral("ARCHIVE IMPORT ") + quoted(archivePathFor(file, paths));
    for (const Item &it : items)
        c += u' ' + it.word();
    return c;
}

bool ImportPlan::anyExisting() const
{
    for (const PlanRow &r : rows)
        if (r.state == PlanRow::State::Exists)
            return true;
    return false;
}

QList<Item> ImportPlan::selected() const
{
    QList<Item> out;
    for (const PlanRow &r : rows)
        if (r.import)
            out.append(r.item);
    return out;
}

bool ImportPlan::everything() const
{
    for (const PlanRow &r : rows)
        if (!r.import)
            return false;
    return !rows.isEmpty();
}

// ---------------------------------------------------------------------------

ArchiveSession::ArchiveSession(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
}

void ArchiveSession::clear(std::function<void()> done)
{
    if (!m_link) {
        if (done)
            done();
        return;
    }
    m_link->send(clearCmd(), this, [done](const EngineReply &) {
        if (done)
            done();
    });
}

void ArchiveSession::open(const QString &linuxFile, std::function<void(const Listing &)> done)
{
    if (!m_link) {
        done({});
        return;
    }
    ++m_busy;
    auto send = [this, done](const QString &file) {
        m_link->send(openCmd(file, m_link->paths()), this, [this, done](const EngineReply &r) {
            --m_busy;
            if (!r.ok()) {
                Listing l;
                l.error = r.errorReason.isEmpty() ? r.payload : r.errorReason;
                done(l);
                return;
            }
            list(done);
        });
    };
    if (FileTransfer *ft = m_link->fileTransfer()) {
        // S6 (SL§9): a remote renderer opens the uploaded copy; IMPORT uses the same copy.
        ft->upload(linuxFile, this, [this, linuxFile, send, done](const QString &remote, const QString &error) {
            if (remote.isEmpty()) {
                --m_busy;
                Listing l;
                l.error = QStringLiteral("upload to the renderer failed: %1").arg(error);
                done(l);
                return;
            }
            m_staged.insert(linuxFile, remote);
            send(remote);
        });
        return;
    }
    send(linuxFile);
}

void ArchiveSession::list(std::function<void(const Listing &)> done)
{
    if (!m_link) {
        done({});
        return;
    }
    ++m_busy;
    auto l = std::make_shared<Listing>();
    l->ok = true;
    m_link->send(entryPointsGet(), this, [l](const EngineReply &r) {
        if (r.ok())
            l->entryPoints = parseItems(r.payload);
    });
    for (const QString &t : listTypes())
        m_link->send(typeGet(t), this, [l, t](const EngineReply &r) {
            if (r.ok())
                l->byType.insert(t, parseItems(r.payload));
        });
    m_link->send(contentGet(), this, [this, l, done](const EngineReply &r) {
        --m_busy;
        if (r.ok()) {
            l->content = parseItems(r.payload);
        } else {
            l->ok = false;
            l->error = r.errorReason;
        }
        done(*l);
    });
}

void ArchiveSession::add(const QString &type, const QString &uuidOrLocation, std::function<void(bool, const QString &)> done)
{
    if (!m_link || !listTypes().contains(type) || uuidOrLocation.trimmed().isEmpty() || uuidOrLocation.contains(u' ')) {
        done(false, QStringLiteral("cannot add %1 %2 to an archive").arg(type, uuidOrLocation));
        return;
    }
    m_link->send(addCmd(type, uuidOrLocation), this,
                 [done](const EngineReply &r) { done(r.ok(), r.errorReason); });
}

void ArchiveSession::store(const QString &linuxFile, std::function<void(bool, const QString &)> done)
{
    if (!m_link) {
        done(false, QStringLiteral("not connected"));
        return;
    }
    ++m_busy;
    if (FileTransfer *ft = m_link->fileTransfer()) {
        // S6 (SL§9): the renderer writes into its staging folder; the editor fetches the file.
        QPointer<CommandBackend> link = m_link;
        ft->stagePath(QFileInfo(linuxFile).fileName(), this, [this, link, linuxFile, done](const QString &remote, const QString &error) {
            if (remote.isEmpty() || !link) {
                --m_busy;
                done(false, QStringLiteral("no staging path on the renderer: %1").arg(error));
                return;
            }
            link->send(storeCmd(remote, link->paths()), this, [this, link, remote, linuxFile, done](const EngineReply &r) {
                if (!r.ok() || !link || !link->fileTransfer()) {
                    --m_busy;
                    done(r.ok() && link, r.errorReason);
                    return;
                }
                link->fileTransfer()->download(remote, linuxFile, this, [this, link, remote, done](const QString &e) {
                    --m_busy;
                    if (link && link->fileTransfer())
                        link->fileTransfer()->remove(remote);
                    done(e.isEmpty(), e.isEmpty() ? QString() : QStringLiteral("download from the renderer failed: %1").arg(e));
                });
            });
        });
        return;
    }
    m_link->send(storeCmd(linuxFile, m_link->paths()), this, [this, done](const EngineReply &r) {
        --m_busy;
        done(r.ok(), r.errorReason);
    });
}

void ArchiveSession::plan(const QList<Item> &items, std::function<void(const ImportPlan &)> done)
{
    auto p = std::make_shared<ImportPlan>();
    for (const Item &it : items)
        p->rows.append({it, PlanRow::State::Unknown, true});
    if (p->rows.isEmpty()) {
        done(*p);
        return;
    }
    auto remaining = std::make_shared<int>(int(p->rows.size()));
    for (int i = 0; i < p->rows.size(); ++i) {
        auto settle = [p, i, remaining, done](bool exists, bool ok) {
            PlanRow &row = p->rows[i];
            row.state = !ok ? PlanRow::State::Unknown : (exists ? PlanRow::State::Exists : PlanRow::State::New);
            // Existing (or unknown) items are skipped unless the user picks Replace.
            row.import = row.state == PlanRow::State::New;
            if (--*remaining == 0)
                done(*p);
        };
        const Item it = p->rows[i].item;
        if (it.pool == QLatin1String("BASE_FONT")) {
            // A base font is known by its id, not by its name: fonts reference it by id
            // and a hub holds several of one name (ST§8.2). A name that is taken says
            // nothing, and skipping it would leave the archive's fonts without their
            // glyph source. It is always part of the import; the renderer stores it
            // beside a namesake and leaves the same base font (same id) untouched.
            settle(false, true);
            continue;
        }
        if (m_exists) {
            m_exists(it, settle);
        } else if (m_link && !it.pool.isEmpty()) {
            // E§6.1: <POOL> EXIST "<POOL>*<path>" -> 0 / 1.
            m_link->send(QStringLiteral("%1 EXIST \"%2\"").arg(it.pool, it.word()), this, [settle](const EngineReply &r) {
                const auto v = reply::toInt(r);
                settle(v.value_or(0) != 0, v.has_value());
            });
        } else {
            settle(false, false);
        }
    }
}

void ArchiveSession::import(const QString &linuxFile, const ImportPlan &plan, const QString &restrictRoot,
                            std::function<void(bool, const QString &)> done)
{
    if (!m_link) {
        done(false, QStringLiteral("not connected"));
        return;
    }
    const QList<Item> items = plan.selected();
    if (items.isEmpty()) {
        done(false, QStringLiteral("nothing to import"));
        return;
    }
    for (const PlanRow &r : plan.rows)
        if (r.import && r.state == PlanRow::State::Unknown) {
            done(false, QStringLiteral("%1: existence unknown; refusing to import (the engine overwrites silently)").arg(r.item.word()));
            return;
        }
    if (!restrictRoot.isEmpty()) {
        QList<Item> all;
        for (const PlanRow &r : plan.rows)
            all.append(r.item);
        if (!allUnder(all, restrictRoot)) {
            done(false, QStringLiteral("refused: the archive contains items outside %1").arg(restrictRoot));
            return;
        }
    }
    ++m_busy;
    // Plain IMPORT; the existence check above replaces the engine's conflict
    // modes (E§5.7). The reply comes when the import is finished.
    // S6: a remote renderer imports the copy uploaded by open().
    const QString file = m_link->fileTransfer() ? m_staged.value(linuxFile, linuxFile) : linuxFile;
    const QString c = plan.everything() ? importCmd(file, {}, m_link->paths()) : importCmd(file, items, m_link->paths());
    m_link->send(c, this, [this, done](const EngineReply &r) {
        const bool ok = r.ok();
        const QString err = r.errorReason;
        m_link->send(clearCmd(), this, [this, ok, err, done](const EngineReply &) {
            --m_busy;
            done(ok, err);
        });
    });
}

} // namespace obc::archive
