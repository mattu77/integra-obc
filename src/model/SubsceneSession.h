// Subscenes (specs/protocol/editor-commands-m6.md §4) and the Scene Overview
// data (§7). Reads and edits of one subscene host container; the REMEMBER /
// tree brackets go through SceneSession so they never interleave with other
// edits.
#pragma once

#include "SceneTree.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

namespace obc {

class CommandBackend;
class SceneSession;

namespace subscene {

QString placeholderMutation(int host);                    // #c*SUBSCENE SET SUBSCENE*SUBSCENE
QString assignMutation(int host, const QString &uuid);    // #c*SUBSCENE SET <uuid>
QString deleteMutation(int host);                         // #c*SUBSCENE DELETE
QString requestedFormatSet(int host, const QString &format);
QString get(int host);                                    // #c*SUBSCENE GET -> wrapper handle
QString isGrouped(int host);                              // #c*SUBSCENE IS_GROUPED
QString group(int host);
QString ungroup(int host);
QString saveToDatabase(int host);
QString reEstablish(int host);
QString treeGetEx(int host);                              // #c*SUBSCENE*TREE GET_EX 1 1 0 1

// Rows of the subscene's own tree: "2/g/1" paths (host path + "g").
// The prefix is dropped so they nest like a normal tree: "1", "1/1", …
QList<SceneTreeRow> parseSubsceneTree(const QString &payload);

struct State {
    int host = 0;
    QString wrapper;     // "#55697" (empty while no scene is assigned)
    QString name;
    QString uuid;
    bool assigned = false;
    bool grouped = true;
    QString requestedFormat;
    QString activeFormat;
    QList<SceneTreeRow> rows; // the subscene's containers (virtual rows)
    bool valid = false;
    bool anyLocked() const;
};

} // namespace subscene

// One row of `#S*MEDIA_ASSETS*OVERVIEW*H_DATA GET` (E§7).
struct OverviewEntry {
    QString path;   // "1", "1/1", "1/1/1"
    int depth = 1;
    QString kind;   // SCENE, SUBSCENE, others unknown (M6-Q7)
    QString name;   // scene name / handle (unsaved) / container name (SUBSCENE)
    QString object; // uuid or handle; the host container for SUBSCENE
    QString handle; // field 7 of SCENE rows: the scene in memory
    bool isScene() const { return kind == QLatin1String("SCENE"); }
    bool isSubsceneHost() const { return kind == QLatin1String("SUBSCENE"); }
};
QList<OverviewEntry> parseOverview(const QString &payload);
QString overviewGet(const QString &scene);

class SubsceneSession : public QObject
{
    Q_OBJECT
public:
    SubsceneSession(CommandBackend *link, SceneSession *session, QObject *parent = nullptr);

    // Reads the state of host container `host` ("#c" as int). Emits changed().
    void setHost(int host);
    int host() const { return m_state.host; }
    const subscene::State &state() const { return m_state; }
    void refresh();
    bool busy() const { return m_busy > 0; }

    // Edits (E§4.1, §4.4). `after` runs when the edit and the re-read are done.
    void addPlaceholder(int host, std::function<void()> after = {});
    void assign(const QString &uuid, std::function<void()> after = {});
    void setRequestedFormat(const QString &format);
    void group(std::function<void()> after = {});
    void ungroup(std::function<void()> after = {});
    void remove(std::function<void()> after = {});
    void reEstablish(std::function<void(bool ok, const QString &reply)> after = {});
    // Save to Database (E§4.4). With `unlockFirst` the subscene containers'
    // `lock = 1` from an ungroup are cleared first (UNGROUP if grouped,
    // LOCK SET 0 on each, GROUP again) so the saved scene is not locked.
    void saveToDatabase(bool unlockFirst, std::function<void(bool ok, const QString &reply)> after = {});

signals:
    void changed();
    void message(const QString &text);
    void errorMessage(const QString &text);

private:
    void read(std::function<void()> after = {});

    QPointer<CommandBackend> m_link;
    QPointer<SceneSession> m_session;
    subscene::State m_state;
    int m_gen = 0;
    int m_busy = 0;
};

} // namespace obc
