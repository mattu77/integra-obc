#pragma once

#include <QHash>
#include <QWidget>

#include <functional>

class QHBoxLayout;
class QLabel;
class QToolButton;
class QVBoxLayout;

namespace obc {

// Scene Editor: tool column on the left, the backend's view, playback bar below.
class SceneEditorDock : public QWidget
{
    Q_OBJECT
public:
    explicit SceneEditorDock(QWidget *parent = nullptr);
    // The backend's view widget (NB§2.1), placed where the engine's host
    // container is; null keeps a placeholder (no view for this backend).
    void setView(QWidget *view);

    QWidget *viewContainer() const { return m_view; }
    // Editor properties toggled by the tool column, e.g. "SHOW_BB".
    QStringList toggleProperties() const { return m_toggles.keys(); }
    void setToggleState(const QString &property, bool on);
    void setCurrentCamera(int camera); // 1 … 16; 0: no scene
    void setOverlayMessage(const QString &text);
    // A banner above the view (e.g. "engine runs in CONFIG mode"); empty hides it.
    void setBanner(const QString &text);
    // SL§6.2 / SL§3.2 step 4: a non-modal bar with actions ("The renderer
    // stopped. [Restart renderer] [Show crash log]"); empty text hides it.
    struct NoticeAction {
        QString text;
        std::function<void()> run;
    };
    void setNotice(const QString &text, const QList<NoticeAction> &actions = {});
    bool toggleState(const QString &property) const;
    // The Snap button (ui/scene-editor-snapshot.md): enabled while a scene is shown.
    void setSnapshotEnabled(bool on);
    // The playback bar under the view (M5).
    void setPlaybackBar(QWidget *bar);

signals:
    void editorFlagToggled(const QString &property, bool on);
    void cameraPicked(int camera);
    void snapshotRequested();

private:
    QToolButton *m_camera = nullptr;
    QWidget *m_view = nullptr;
    QHash<QString, QToolButton *> m_toggles;
    QToolButton *m_snap = nullptr;
    QLabel *m_banner = nullptr;
    QWidget *m_notice = nullptr;
    QLabel *m_noticeText = nullptr;
    QHBoxLayout *m_noticeLayout = nullptr;
    QList<QWidget *> m_noticeButtons;
    QVBoxLayout *m_outer = nullptr;
    QHBoxLayout *m_middle = nullptr;
};

} // namespace obc
