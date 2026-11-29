// Scene management beyond one scene (specs/protocol/editor-commands-m6.md
// §3): identity and state reads, the dirty flag, revert (reload), switching
// the edited scene without a reload, closing background scenes, creating a
// scene asset in a folder, locks and the "Save changes?" decision. Pure
// command builders + small sequences over CommandBackend, so they can be tested
// against FakeEngine.
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class CommandBackend;
struct EngineReply;

// One line of `SCENE INFO` (E§3.1):
// "#55051, <A7E1…96EA>, #ref=0, channel=0, session=1". Subscene templates
// have channel=1 and no session field (E§4.3).
struct SceneInfoEntry {
    QString handle; // "#55051"
    QString uuid;   // "<…>" upper case; the null uuid for never-saved scenes
    int ref = 0;
    int channel = 0;
    bool session = false; // loaded for editing (session=1)
    bool isTemplate() const { return !session; }
    bool saved() const;
};
QList<SceneInfoEntry> parseSceneInfoEntries(const QString &payload);
bool isNullUuid(const QString &uuid);
// "SCENE*vizartist-qt-test/obc_m6_s1" -> "/vizartist-qt-test/obc_m6_s1";
// "SCENE*#53364" (never saved) -> empty.
QString scenePathFromLocation(const QString &locationPath);

namespace scmd {
QString sceneInfo();                       // SCENE INFO
QString isChanged(const QString &scene);   // SCENE IS_CHANGED #S
QString markUnchanged(const QString &scene); // SCENE MARK_UNCHANGED "#S"
QString reload(const QString &scene);      // SCENE RELOAD "#S"
QString save(const QString &scene);        // SCENE SAVE "#S"
QString saveAs(const QString &scene, const QString &path); // SCENE SAVE_AS "#S" "/folder/name"
QString newScene();                        // SCENE NEW "" ""
QString close(const QString &scene);       // SCENE CLOSE "#S" DEFAULT
QString nameGet(const QString &scene);
QString uuidGet(const QString &scene);
QString locationPathGet(const QString &scene);
QString isLocked(const QString &uuid);     // DATABASE ISLOCKED <uuid>
QString lock(const QString &uuid);
QString unlock(const QString &uuid);
QString showOnEditor(const QString &editor, const QString &scene); // EDITOR*N*MAIN_LAYER SET_OBJECT "#S" USE_CONFIG_VALUE
} // namespace scmd

// "Save changes?" (E§3.4, UI §2.3).
enum class SaveChoice { Save, Ignore, Discard, Cancel };
// Which choices a prompt offers: Ignore is not offered on quit and on Close.
struct SavePrompt {
    enum class Reason { Replace, New, Close, Revert, Quit };
    static bool offersIgnore(Reason r) { return r == Reason::Replace || r == Reason::New; }
};

// Lock decision when opening a scene (E§3.7). `lockingUser` / `checkedOutBy`
// are hub user ids (0 = none), `me` the engine's asset-server user id.
struct LockDecision {
    enum class Kind { Free, OwnUser, OtherUser };
    Kind kind = Kind::Free;
    int byUser = 0;
    bool checkedOut = false;
    static LockDecision decide(int lockingUser, int checkedOutBy, int me);
};

// Recent scenes (E§3.8, UI §2.6): newest first, unique by uuid, max 10.
struct RecentScene {
    QString uuid;
    QString path; // "/folder/name"
    QString name;
    bool operator==(const RecentScene &o) const { return uuid == o.uuid && path == o.path && name == o.name; }
};
QList<RecentScene> addRecent(QList<RecentScene> list, const RecentScene &entry, int max = 10);

class SceneLifecycle : public QObject
{
    Q_OBJECT
public:
    explicit SceneLifecycle(CommandBackend *link, QObject *parent = nullptr);

    // SCENE IS_CHANGED with an id. `cb(changed, ok)`.
    void queryChanged(const QString &scene, QObject *ctx, std::function<void(bool changed, bool ok)> cb);
    // Revert (E§3.6): SCENE RELOAD "#S" → SCENE MARK_UNCHANGED "#S" (the
    // reload does not clear the flag) → [POP #S, PUSH #S when `resetInstance`]
    // → SCENE IS_CHANGED. Every step with an id. All container handles of the
    // scene change: the caller drops its cached handles.
    void revert(const QString &scene, bool resetInstance, QObject *ctx, std::function<void(bool ok, const QString &error)> done);
    // Switching the edited scene without a reload (E§3.5): MAIN_LAYER
    // SET_OBJECT (id), then (when `pushInstance`) PUSH #B.
    void showScene(const QString &editor, const QString &scene, bool pushInstance, QObject *ctx,
                   std::function<void(bool ok, const QString &error)> done);
    // "Create New Scene…" in a folder (E§3.2): SCENE NEW "" "" → SAVE_AS
    // "/folder/name" → SCENE CLOSE (the scratch scene is on no editor). The
    // caller then opens the saved asset. `done(uuid)` (empty on failure).
    void createSceneAsset(const QString &path, QObject *ctx, std::function<void(const QString &uuid, const QString &error)> done);
    // SCENE SAVE with an id (E§3.2). `done(ok, error)`.
    void save(const QString &scene, QObject *ctx, std::function<void(bool ok, const QString &error)> done);

private:
    QPointer<CommandBackend> m_link;
};

} // namespace obc
