#pragma once

#include <QWidget>

class QMenu;
class QToolButton;

namespace obc {

// Top strip: workspace selector, Import/Archive/Post/Config/On Air, status icons.
class TopBar : public QWidget
{
    Q_OBJECT
public:
    explicit TopBar(QWidget *parent = nullptr);

    // Shows the current workspace; on air it returns to the workspace (OA§1.1).
    QToolButton *workspaceButton() const { return m_workspace; }
    // The cog: the application menu (File, Edit, workspaces, docks …).
    QToolButton *settingsButton() const { return m_settings; }
    void setWorkspaceName(const QString &name);
    void setConnectionState(bool connected, const QString &details);
    // The active backend in the engine indicator's tooltip (NB§2.5), e.g. "Native renderer 0.1.0".
    void setBackendName(const QString &name);
    void setAssetServerState(bool loggedIn, const QString &details);
    // SC§4: the Show Commands toggle button's state.
    void setShowCommandsOn(bool on);
    // OA§2.2 step 7: the On Air button turns red while on air.
    void setOnAir(bool on);
    void setPost(bool on); // checked and blue while the Post page is shown (PR§6)
    // Post and On Air are shown only toward a renderer that has them (`post`, `onair-switch`):
    // the original's information pages toward other engines are left out (OBC: removed, user
    // decision 2026-11-20; editor-m6.md §11).
    void setModesAvailable(bool post, bool onAir);
    QToolButton *engineButton() const { return m_db; }

signals:
    // SC§4: the top bar's console button (Alt+C): MAIN SHOW_COMMANDS toggle.
    void showCommandsClicked();
    // The engine indicator was clicked (SL§3.2 step 4: Retry / Start renderer).
    void engineClicked();
    void importClicked();
    void archiveClicked();
    void postClicked();
    void configClicked();
    void onAirClicked();
    void settingsClicked();
    void assetServerClicked();

private:
    QToolButton *m_workspace = nullptr;
    QToolButton *m_settings = nullptr;
    QToolButton *m_db = nullptr;     // engine link
    QString m_backendName;
    QString m_connectionDetails;
    QToolButton *m_gh = nullptr;     // asset server session
    QToolButton *m_console = nullptr; // Show Commands (SC§4)
    QToolButton *m_onAir = nullptr;
    QToolButton *m_post = nullptr;
    bool m_onAirActive = false;
};

} // namespace obc
