// Scene Overview dock (ui/editor-m6.md §6): the active scene and its
// subscenes from `#S*MEDIA_ASSETS*OVERVIEW*H_DATA GET` (editor-commands-m6.md §7).
#pragma once

#include "model/SubsceneSession.h"

#include <QWidget>

class QLabel;
class QListWidget;

namespace obc {

class CommandBackend;

class SceneOverviewDock : public QWidget
{
    Q_OBJECT
public:
    explicit SceneOverviewDock(CommandBackend *link, QWidget *parent = nullptr);
    void setScene(const QString &scene, const QString &mainScene);
    void refresh();
    const QList<OverviewEntry> &entries() const { return m_entries; }
    bool busy() const { return m_busy; }

signals:
    // Double-click on a scene tile (not a subscene template): open it.
    void openSceneRequested(const QString &uuid, const QString &handle);
    void revealContainerRequested(int handle);
    void goBackToMainRequested();

private:
    void rebuild();

    CommandBackend *m_link;
    QString m_scene;
    QString m_main;
    QList<OverviewEntry> m_entries;
    QLabel *m_back = nullptr;
    QListWidget *m_list = nullptr;
    bool m_busy = false;
    int m_gen = 0;
};

} // namespace obc
