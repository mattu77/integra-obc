// Subscene property page (ui/editor-m6.md §4.2): drop zone, Group / Ungroup,
// Save to Database (with the lock-flag hazard of editor-commands-m6.md §4.4),
// Re-establish, formats, and the subscene's containers as read-only rows.
#pragma once

#include "model/SubsceneSession.h"

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace obc {

class CommandBackend;
class SceneSession;

class SubscenePage : public QWidget
{
    Q_OBJECT
public:
    SubscenePage(CommandBackend *link, SceneSession *session, QWidget *parent = nullptr);
    SubsceneSession *subscene() const { return m_sub; }
    void setHost(int host, const QString &hostName);
    // Save to Database as the button does, but without the dialogs.
    void saveToDatabase(bool unlockFirst, std::function<void(bool, const QString &)> done = {});

signals:
    void openSceneRequested(const QString &uuid);
    void showInAssetViewRequested(const QString &uuid);
    void statusMessage(const QString &text);
    // After Save to Database: another editing copy of the scene may be outdated (E§4.4).
    void savedToDatabase(const QString &uuid);

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void update();

    CommandBackend *m_link;
    SubsceneSession *m_sub;
    QString m_hostName;
    QLabel *m_title = nullptr;
    QLabel *m_drop = nullptr;
    QPushButton *m_group = nullptr;
    QPushButton *m_ungroup = nullptr;
    QPushButton *m_save = nullptr;
    QCheckBox *m_unlock = nullptr;
    QPushButton *m_reestablish = nullptr;
    QLineEdit *m_requested = nullptr;
    QLabel *m_active = nullptr;
    QListWidget *m_rows = nullptr;
};

} // namespace obc
