// OBC Control's project model (specs/control/README.md CT§2, §9): tabs of
// actions, saved as one JSON document (`*.obcctl`). Fields this version does
// not know are kept on load and written back on save (CT§9, forward
// compatibility): the unknown keys of the document, of each tab, of each
// action and of each action's `data`.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::control {

// The action types (CT§4). C1: Command, SceneLoader, Director, Group; C2: the
// container types (Visibility … Omo), Camera and Template; C2.1: Scene Out and
// Cleanup Renderer. Any other `type` word read from a file is kept as Unknown (the
// action round-trips but is not executable here).
enum class ActionType {
    Command, SceneLoader, Director, Group,
    Visibility, Transformation, Text, Image, Alpha, Omo, Camera, Template,
    SceneOut, Cleanup,
    TlInit, // CT§12.2 Initialize Transition Logic
    Unknown
};

// Every known type, in the order the New action menus list them.
QList<ActionType> actionTypes();
// The types that act on one container of the layer's scene (CT§4 `<C>`).
bool usesContainer(ActionType t);

// The verbs (CT§3). Preview = Execute on the Preview channel.
enum class Verb { Execute, Continue, Update, Out, Preview };

QString typeWord(ActionType t);          // "command", "sceneLoader", "director", "group", "visibility", …, "sceneOut", "cleanupRenderer"
ActionType typeFromWord(const QString &w); // Unknown for anything else
QString typeTitle(ActionType t);         // "Command", "Scene Loader", …
QString verbName(Verb v);

// The renderer layers (CT§4 `<L>`).
QStringList layerWords(); // FRONT_LAYER, MAIN_LAYER, BACK_LAYER

// Director operations (CT§4 Director).
QStringList directorOps(); // START, CONTINUE, STOP, START REVERSE, CONTINUE REVERSE, GOTO, SHOW
// The operations a template runs on Execute / Continue (CT§5): "" (none) and the
// director operations without arguments.
QStringList templateOps(); // "", START, CONTINUE, STOP, START REVERSE, CONTINUE REVERSE

// A block's place on a canvas grid (CT§6, §9 `layout`): column, row, and the size
// in cells. Top-level blocks: the tab's grid; group children: the group's inner
// grid (the cells below the group's own first row).
struct GridRect
{
    int col = 0;
    int row = 0;
    int cols = 1;
    int rows = 1;

    int right() const { return col + cols; }  // one past the last column
    int bottom() const { return row + rows; } // one past the last row
    bool intersects(const GridRect &o) const { return col < o.right() && o.col < right() && row < o.bottom() && o.row < bottom(); }
    bool contains(int c, int r) const { return c >= col && c < right() && r >= row && r < bottom(); }
    bool operator==(const GridRect &o) const { return col == o.col && row == o.row && cols == o.cols && rows == o.rows; }
};

struct Action
{
    QString id;      // uuid without braces
    QString name;
    QString type;    // the type word as stored (kept verbatim for unknown types)
    QString colour;  // "#rrggbb"
    int delayMs = 0;
    QString shortcut; // QKeySequence::PortableText
    QString tooltip;
    QString channel;  // "" = the Program channel (CT§2 channel override)
    // How big the tile draws the name (notes C2.1): "" = normal, "large", "xlarge".
    QString titleSize;
    // Linked actions (CT§2, notes C3b): copies with the same `link` share their name,
    // type, data, delay, channel, colour and tooltip; layout, shortcut, title size and
    // the tile-field choice (data.tileFields) are each copy's own. "" = not linked.
    QString link;
    // Type-specific data, kept as JSON so that unknown keys survive. Group
    // children live in `children` (written back into data.children).
    QJsonObject data;
    QList<Action> children;
    QJsonObject extra; // unknown top-level keys of the action
    // CT§9 `layout`: false until the action has a cell (a new action, or a file
    // without layouts: ControlLayout's tidy() places it in reading order).
    bool placed = false;
    GridRect layout;
    QJsonObject layoutExtra; // unknown keys of `layout`

    ActionType kind() const { return typeFromWord(type); }

    // Typed access to `data` (CT§4).
    QString str(const char *key, const QString &def = {}) const;
    void setStr(const char *key, const QString &v) { data.insert(QLatin1String(key), v); }
    bool flag(const char *key, bool def = false) const;
    void setFlag(const char *key, bool v) { data.insert(QLatin1String(key), v); }
    double number(const char *key, double def = 0) const;
    void setNumber(const char *key, double v) { data.insert(QLatin1String(key), v); }

    // A new action of a type with defaults and a fresh id.
    static Action create(ActionType t, const QString &name = {});
    // A deep copy with fresh ids (also for the children); not linked to anything.
    Action duplicate() const;

    QJsonObject toJson() const;
    static Action fromJson(const QJsonObject &o);
};

struct Tab
{
    QString name;
    QList<Action> actions;
    QJsonObject extra;

    QJsonObject toJson() const;
    static Tab fromJson(const QJsonObject &o);
};

// CT§13: a page of a playlist = a template with its own values (the data of a Template action),
// a page number, a description and an optional channel ("" = Program).
struct Page
{
    QString id;
    QString number;
    QString description;
    QString channel;
    QString group;       // CT§13.1a: the id of the page's group ("" = none)
    double duration = 0; // CT§13.1c: seconds on air in a carousel (0 = the playlist's default)
    QJsonObject data;  // a Template action's data (scene, fields, values, tl …)
    QJsonObject extra; // unknown keys

    // The Template action the executor runs for this page (its id = the page's id, so states
    // follow the page).
    Action action() const;
    QString title() const; // "1001 Anna Smith"
    QJsonObject toJson() const;
    static Page fromJson(const QJsonObject &o);
};

// CT§13.1a: a group of pages of a playlist (one level; its pages are consecutive in the list).
struct PageGroup
{
    QString id;
    QString name;
    bool collapsed = false;
    QJsonObject extra;

    QJsonObject toJson() const;
    static PageGroup fromJson(const QJsonObject &o);
};

// CT§13.1: an ordered list of pages with a cursor (the page the next Take takes).
struct Playlist
{
    QString id;
    QString name;
    QString cursor;      // a page id ("" = none)
    bool advance = true; // Advance after Take
    QList<Page> pages;   // the stored order (a group's pages consecutive)
    QList<PageGroup> groups;
    // CT§13.1b: the column the list is shown sorted by ("" = the stored order) and its direction.
    QString sortColumn;
    bool sortDescending = false;
    // CT§13.1c: the carousel's default seconds per page and whether it starts again after the last.
    double carouselDuration = 5.0;
    bool carouselLoop = true;
    QJsonObject sortExtra, carouselExtra; // unknown keys of `sort` and `carousel`
    QJsonObject extra;

    int groupIndex(const QString &groupId) const;
    PageGroup *group(const QString &groupId);
    const PageGroup *group(const QString &groupId) const;
    // A group by id, else by name (the first).
    const PageGroup *findGroup(const QString &key) const;

    int indexOf(const QString &pageId) const;
    Page *page(const QString &pageId);
    const Page *page(const QString &pageId) const;
    // A page by id, else by number (the first).
    const Page *findPage(const QString &key) const;
    QJsonObject toJson() const;
    static Playlist fromJson(const QJsonObject &o);
};

struct Project
{
    static constexpr int kVersion = 1;
    static constexpr const char *kFormat = "obc-control-project";

    QList<Tab> tabs;
    QList<Playlist> playlists; // CT§13
    QJsonObject settings; // CT§9 project settings (none used in C1; kept)
    QJsonObject extra;
    int fileVersion = kVersion;

    QByteArray toJson() const;
    // false (and `error`) when the document is not an OBC Control project.
    bool fromJson(const QByteArray &bytes, QString *error = nullptr);
    bool save(const QString &path, QString *error = nullptr) const;
    bool load(const QString &path, QString *error = nullptr);

    // The action with this id at any depth (group children too), or nullptr.
    Action *find(const QString &id);
    const Action *find(const QString &id) const;
    // The top-level action of its tab that holds `id` (itself when it is top level; a
    // group child's outermost group), or nullptr. On Air runs this one (notes C1.4).
    const Action *topLevelOf(const QString &id) const;
    // The first action named `name` in tab order (top level), or nullptr.
    const Action *findByName(const QString &name) const;
    // Every top-level action, in tab order.
    QList<const Action *> allActions() const;

    static Project createDefault(); // one empty tab

    // CT§13: a playlist by id, else by name (the first); a page of any playlist by its id.
    Playlist *playlist(const QString &key);
    const Playlist *playlist(const QString &key) const;
    Page *findPage(const QString &pageId, Playlist **owner = nullptr);
    const Page *findPage(const QString &pageId) const;
};

// Linked actions (CT§2, notes C3b).
namespace links {
// Groups are not linked (a group's data is its children).
bool canLink(const Action &a);
// The shared part of `src` written into `dst` (name, type, colour, delay, channel,
// tooltip, data without `tileFields`); dst keeps its id, layout, shortcut, title size,
// tile fields, children and unknown keys.
void copyShared(Action &dst, const Action &src);
// True when the shared parts of `a` and `b` are the same.
bool sameShared(const Action &a, const Action &b);
// A linked copy of `original` (which gets a link id when it has none): fresh id, the
// same link and shared data, no shortcut; the caller places it.
Action makeLinkedCopy(Action &original);
// The other copies linked with `id` (any tab, any depth), in tab order.
QList<Action *> others(Project &p, const QString &id);
int otherCount(const Project &p, const QString &id);
// Writes the shared part of `id` into every other copy; returns their ids.
QStringList propagate(Project &p, const QString &id);
// The ids in `after` (an action and its children) whose shared part differs from the
// same id in `before`.
QStringList changedShared(const Action &before, const Action &after);
// Takes `id` out of its link (the others stay linked; one left = unlinked too).
void unlink(Project &p, const QString &id);
// After a load or a delete: a link with one copy left is cleared; copies that
// disagree (a file edited by hand, an older writer) take the first copy's shared
// part, in tab order. Returns true when anything changed.
bool normalise(Project &p);
} // namespace links

} // namespace obc::control
