// Plug-in Overlay (specs/ui/scene-tree.md §4.2): a floating panel over the
// Scene Tree with Favorites, Recently Used, a search field and a grid of every
// plugin, built-in and material definition that can be added to a container.
#pragma once

#include "model/PluginCatalog.h"

#include <QFrame>
#include <QList>

#include <functional>

class QLineEdit;
class QListWidget;
class QListWidgetItem;

namespace obc {

class PluginOverlay : public QFrame
{
    Q_OBJECT
public:
    explicit PluginOverlay(QWidget *parent = nullptr);

    void setCatalog(const PluginCatalog &catalog);
    void setRenderEngine(const QString &renderEngine);
    void setIconProvider(std::function<QPixmap(const PluginInfo &)> fn);
    void refreshIcons();

    // Opens for these containers (focuses the search field).
    void openFor(const QList<int> &handles);
    QList<int> targets() const { return m_targets; }
    // Records a plugin as recently used (also when added by drag and drop).
    void noteUsed(const PluginInfo &p);
    // Chooses the current grid entry (tests / Enter).
    bool chooseCurrent();
    void setSearchText(const QString &text);

signals:
    void pluginChosen(const QList<int> &handles, const obc::PluginInfo &plugin);
    void closed();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void rebuildGrid();
    void rebuildSmallLists();
    QListWidgetItem *makeItem(const PluginInfo &p) const;
    void choose(QListWidgetItem *item);
    void closeOverlay();
    QList<PluginInfo> addable() const;
    void saveFavorites() const;
    const PluginInfo *findPlugin(const QString &id) const;

    PluginCatalog m_catalog;
    QList<PluginInfo> m_all;
    QString m_renderEngine;
    std::function<QPixmap(const PluginInfo &)> m_icon;
    QStringList m_favorites; // ids, persisted
    QStringList m_recent;    // ids, this session only
    QList<int> m_targets;
    QListWidget *m_favList = nullptr;
    QListWidget *m_recentList = nullptr;
    QListWidget *m_grid = nullptr;
    QLineEdit *m_search = nullptr;
};

} // namespace obc
