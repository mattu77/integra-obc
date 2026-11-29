// History dock (ui/editor-m6.md §1.2): the undo stack of the edited scene's
// instance, one row per step, Start first; a click jumps there with
// @UNDOREDO*STACK GOTO (editor-commands-m6.md §1.2).
#pragma once

#include "model/TreeCommands.h"

#include <QWidget>

class QLabel;
class QListWidget;
class QTimer;

namespace obc {

class SceneSession;

class HistoryDock : public QWidget
{
    Q_OBJECT
public:
    explicit HistoryDock(SceneSession *session, QWidget *parent = nullptr);
    // "shared undo history" header while another GUI has editor windows (Q28).
    void setSharedHistory(bool shared);
    // Row 0 = Start; row n = after step n.
    int rowCount() const;
    int currentRow() const;
    void jumpTo(int row); // what a click does (in-process automation)
    QListWidget *list() const { return m_list; }

signals:
    void clearHistoryRequested();

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void rebuild(const UndoStackState &s);

    SceneSession *m_session;
    QLabel *m_header = nullptr;
    QListWidget *m_list = nullptr;
    QTimer *m_poll = nullptr;
    QTimer *m_keyJump = nullptr;
    int m_pendingRow = -1;
    bool m_waiting = false;
};

} // namespace obc
