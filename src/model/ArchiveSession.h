// Archives (.via) through the engine's ARCHIVE object
// (specs/protocol/editor-commands-m6.md §5): open, list, export (add +
// store), and import "as is" with OBC's own existence check, because the
// engine overwrites existing assets silently (E§5.5). The engine has one
// archive object shared by every client (UI §8.2).
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {
class CommandBackend;
class PathService;
}

namespace obc::archive {

// One `<POOL>*<path>` word of CONTENT / ENTRYPOINTS (E§5.3), or an entry point
// given as a uuid.
struct Item {
    QString pool; // SCENE, IMAGE, GEOM, FONT, MATERIAL, … (empty for a uuid entry point)
    QString path; // "vizartist-qt-test/obc_m6_s1" (no leading '/'); a "<uuid>" for uuid entry points
    QString word() const { return pool.isEmpty() ? path : pool + u'*' + path; }
    QString folder() const;     // "/vizartist-qt-test"
    QString name() const;       // "obc_m6_s1"
    QString assetPath() const;  // "/vizartist-qt-test/obc_m6_s1"
    bool isUuid() const { return pool.isEmpty() && path.startsWith(u'<'); }
    int ghType() const;         // asset-server type id (G§7.2), 0 = unknown
    bool operator==(const Item &o) const { return pool == o.pool && path == o.path; }
};
QList<Item> parseItems(const QString &payload);
// Types with a list / add command (E§5.3, §5.4).
QStringList listTypes(); // SCENE IMAGE GEOM FONT MATERIAL

// Wine path of a local file as the engine sees it (E§5.2): "/home/u/x.via" ->
// "Z:\home\u\x.via".
QString enginePath(const QString &linuxPath);
// Every item lies below `root` ("/vizartist-qt-test"); uuid items are not
// accepted.
bool allUnder(const QList<Item> &items, const QString &root);

QString openCmd(const QString &file, const PathService *paths = nullptr);          // ARCHIVE OPEN "<Z:…>"
QString clearCmd();                            // ARCHIVE CLEAR
QString contentGet();                          // ARCHIVE*CONTENT GET
QString entryPointsGet();                      // ARCHIVE*ENTRYPOINTS GET
QString typeGet(const QString &type);          // ARCHIVE*<TYPE> GET
QString addCmd(const QString &type, const QString &uuidOrLocation); // ARCHIVE*<TYPE> ADD …
QString storeCmd(const QString &file, const PathService *paths = nullptr);         // ARCHIVE STORE "<Z:…>"
// ARCHIVE IMPORT "<Z:…>" [<item> …] (plain IMPORT; E§5.7 step 4). With an
// empty list the whole archive is imported.
QString importCmd(const QString &file, const QList<Item> &items, const PathService *paths = nullptr);

// The import plan (E§5.7): every item with its existence state and the
// user's decision.
struct PlanRow {
    Item item;
    enum class State { Unknown, New, Exists } state = State::Unknown;
    bool import = true; // New: always; Exists: Replace (true) / Skip (false)
};
struct ImportPlan {
    QList<PlanRow> rows;
    bool anyExisting() const;
    QList<Item> selected() const;
    bool everything() const; // every row imported: the item list may be omitted
};

class ArchiveSession : public QObject
{
    Q_OBJECT
public:
    // `exists(item, cb)` checks one item in the asset server (the app uses the
    // hub, E§5.7 step 2). Without a checker the engine's `<POOL> EXIST` is used.
    using ExistsCheck = std::function<void(const Item &, std::function<void(bool exists, bool ok)>)>;

    explicit ArchiveSession(CommandBackend *link, QObject *parent = nullptr);
    void setExistsCheck(ExistsCheck fn) { m_exists = std::move(fn); }

    struct Listing {
        QList<Item> content;
        QList<Item> entryPoints;
        QHash<QString, QList<Item>> byType;
        bool ok = false;
        QString error;
    };

    void clear(std::function<void()> done = {});
    void open(const QString &linuxFile, std::function<void(const Listing &)> done);
    void list(std::function<void(const Listing &)> done);
    // Export (E§5.4).
    void add(const QString &type, const QString &uuidOrLocation, std::function<void(bool ok, const QString &error)> done);
    // STORE overwrites without asking: the caller checks the local file first.
    void store(const QString &linuxFile, std::function<void(bool ok, const QString &error)> done);
    // Import (E§5.7): existence check of every item → plan.
    void plan(const QList<Item> &items, std::function<void(const ImportPlan &)> done);
    // ARCHIVE IMPORT with the confirmed items, then ARCHIVE CLEAR. Refuses
    // when `restrictRoot` is set and an item lies outside it.
    void import(const QString &linuxFile, const ImportPlan &plan, const QString &restrictRoot,
                std::function<void(bool ok, const QString &error)> done);
    bool busy() const { return m_busy > 0; }

private:
    QPointer<CommandBackend> m_link;
    ExistsCheck m_exists;
    int m_busy = 0;
    QHash<QString, QString> m_staged; // S6: local archive → its uploaded copy on a remote renderer
};

} // namespace obc::archive
