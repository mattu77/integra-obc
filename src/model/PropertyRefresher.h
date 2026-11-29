// Refresh policy of the open property editor (property-commands.md §12.2):
// property SETs, undo and redo broadcast nothing, so the open editor is
// re-read
//  1. after our own REMEMBER_END and UNDO/REDO (the editor models re-read
//     themselves; notifyUndoRedo() matches the reply's locations, P§2.3),
//  2. on `UNDO_REDO UPDATE`,
//  3. on ICON_CHANGED naming the edited material (or any material, for the
//     Scene tab's background),
//  4. on CONTAINER_EDITOR TRANSFORMATION / GUI_REBUILD_CONTAINER of an edited
//     container,
//  6. on animator ticks (at most 10 per second),
//  7. by polling every 500 ms while the main window is active (canPoll()).
// 1–4 are debounced to one request per 50 ms.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace obc {
class CommandBackend;
}

namespace obc::props {

class PropertyRefresher : public QObject
{
    Q_OBJECT
public:
    explicit PropertyRefresher(CommandBackend *link, QObject *parent = nullptr);

    // Edited containers ("#c") and editor objects ("#c*MATERIAL_DEFINITION",
    // "#S*CAMERA3", …).
    void setWatched(const QStringList &containers, const QStringList &objects);
    // Scene tab: re-read on any material ICON_CHANGED (the background colour
    // is a Material whose handle we do not know).
    void setWatchAnyMaterialIcon(bool on) { m_anyMaterialIcon = on; }
    void setPolling(bool on);
    bool polling() const { return m_poll.isActive(); }
    void setPollInterval(int ms) { m_poll.setInterval(ms); }
    // Poll gate (window active, no gesture, no keyboard focus in a field, no
    // outstanding read). Polls are skipped while it returns false.
    void setCanPoll(std::function<bool()> fn) { m_canPoll = std::move(fn); }
    // Our own UNDO / REDO reply: refresh when it names a watched object.
    void notifyUndoRedo(const QString &replyPayload);
    // Feeds an id-0 COMMAND text (also connected to the link).
    void handleEngineCommand(const QString &text);

signals:
    // `poll` is true for the periodic re-read.
    void refreshRequested(bool poll);

private:
    void schedule();

    QPointer<CommandBackend> m_link;
    QStringList m_containers;
    QStringList m_objects;
    bool m_anyMaterialIcon = false;
    QTimer m_debounce;
    QTimer m_poll;
    QElapsedTimer m_lastTick;
    std::function<bool()> m_canPoll;
};

} // namespace obc::props
