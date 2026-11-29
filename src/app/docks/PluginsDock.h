#pragma once

#include "model/PluginCatalog.h"

#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QWidget>

class QComboBox;
class QLineEdit;
class QListWidget;

namespace obc {

class IconService;

// Grid tile: blue name label above the icon.
class PluginTileDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &index) const override;
};

class PluginsDock : public QWidget
{
    Q_OBJECT
public:
    explicit PluginsDock(QWidget *parent = nullptr);

    void setCatalog(const PluginCatalog &catalog);
    void setRenderEngine(const QString &renderEngine);
    // Icons are fetched from the running engine at runtime (never stored).
    void setIconSource(IconService *icons);
    // The icon source (re)connected: fetch the icons again.
    void retryIcons();

    enum Roles { PluginIdRole = Qt::UserRole + 1, PluginKindRole };

    // Engine icon if fetched (in memory only), else our own per-kind icon.
    QPixmap iconFor(const PluginInfo &p);
    // The context menu of a media-asset tile (LI§5, GFX§8.6, image-channels.md IC§5): "Add as
    // DVE", "Add as Hybrid" (not for an Image channel: DVE only), "Edit in Media Assets" (GFX
    // and Image channels). Nothing for another id.
    void mediaAssetMenu(class QMenu *menu, const QString &id);

signals:
    void iconsUpdated();
    // A Live channel's context menu (live-inputs.md LI§5): "Add as DVE" / "Add as Hybrid".
    void mediaAssetRequested(const QString &id, bool hybrid);
    // A GFX channel (picture number 64 + n, gfx-channels.md GFX§8.6) or an Image channel (96 + n,
    // image-channels.md IC§5): "Edit in Media Assets"; an Asset View scene dropped on a GFX tile.
    void mediaAssetEditRequested(int channel);
    void gfxSceneDropped(int channel, const QString &uuid);

private:
    void rebuildCategories();
    void rebuildGrid();
    void requestIcons();
    QPixmap fallbackIcon(const PluginInfo &p) const;
    void requestIcon(const QString &id);

    PluginCatalog m_catalog;
    QString m_renderEngine;
    IconService *m_icons = nullptr;
    QHash<QString, QPixmap> m_iconCache; // in-memory only
    QHash<QString, bool> m_iconRequested;

    QListWidget *m_categories = nullptr;
    QComboBox *m_kind = nullptr;
    QListWidget *m_grid = nullptr;
    QLineEdit *m_search = nullptr;
};

} // namespace obc
