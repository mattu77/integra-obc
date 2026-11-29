// The Media dock (specs/render/live-inputs.md LI§5, clip-channels.md CL§7): the scene's Media Asset
// manager (DVE / Texture / Hybrid lists: active check box, name, drag to reorder
// DVEs, a Live asset dropped here becomes a DVE, context menu Set to Texture /
// DVE / Hybrid, Jump to Container, Remove) and the Media Asset panel of the
// selected channel (Transformation, Content drawn by OBC; Keyer, Color
// Correction, Talent Reflection, SHM Aux kept and saved). Every edit sends the
// command of LI§2.4 in an undo bracket; with an OBC renderer the source status
// of each channel is shown (live-sources.md LS§4, clip-players.md CP§4). A Clip channel
// adds the Clip section (ClipControls.h), a GFX channel the GFX tab (gfx-channels.md GFX§8.6),
// an Image channel the Image tab (image-channels.md IC§5).
#pragma once

#include "model/MediaAssets.h"

#include <QHash>
#include <QPointer>
#include <QTreeWidget>
#include <QWidget>

class QLabel;
class QTabWidget;
class QTimer;

namespace obc {

namespace ui {
class FieldLabel;
}

class ClipControls;
class CommandBackend;
class SceneSession;
class SceneTreeModel;

// The three lists; accepts a Live asset from the Plugins panel and DVE reordering.
class MediaListView : public QTreeWidget
{
    Q_OBJECT
public:
    using QTreeWidget::QTreeWidget;
signals:
    void liveAssetDropped(int channel);
    // BUILT_IN*IMAGE*BACKGROUND / FOREGROUND from the Built Ins "Channel" folder (GMA§2.5).
    void graphicsEntryDropped(bool foreground);
    void dveMoved(int from, int to, bool after);
    // A scene from the Asset View (gfx-channels.md GFX§8.6): into the first free GFX channel,
    // as DVE or (dropped on the Texture list) as texture; dropped on a GFX channel's entry, that
    // channel's scene (OBC rule, GFX§8.6).
    void sceneDropped(const QString &uuid, bool texture);
    void gfxSceneDropped(int channel, const QString &uuid);
    // An image from the Asset View (image-channels.md IC§5): dropped on an Image channel's
    // entry, that channel's image; on the DVE list elsewhere, the first free Image channel
    // becomes a DVE with it.
    void imageDropped(int channel, const QString &uuid);
    void imageAssetDropped(const QString &uuid);

protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
};

class MediaAssetsPanel : public QWidget
{
    Q_OBJECT
public:
    MediaAssetsPanel(CommandBackend *link, SceneSession *session, SceneTreeModel *tree, QWidget *parent = nullptr);
    void setScene(const QString &scene);
    MediaAssetSession *session() const { return m_media; }
    MediaListView *lists() const { return m_lists; }
    int selectedChannel() const { return m_channel; } // the picture number (Live n, 32 + Clip n)
    ClipControls *clipControls() const { return m_clipControls; }
    // Selects the channel's entry; a channel no list shows (a GFX channel used only by an image
    // zone, a channel picked in the Plugins panel) stays selected until another entry is chosen.
    void selectChannel(int channel);
    // selectChannel() with the channel's own tab in front (a GFX channel: the GFX tab, its Scene).
    void editChannel(int channel);
    // A GFX channel's scene (GFX§8.6): set (a scene uuid / `SCENE*<path>`) or cleared (empty),
    // the channel selected and its Scene zone refreshed once the renderer answered.
    void setGfxScene(int channel, const QString &scene);
    // An Image channel's image (image-channels.md IC§5): set (an image uuid) or cleared (empty),
    // the channel selected and its Image zone refreshed once the renderer answered.
    void setImage(int channel, const QString &image);
    // IC§5: an Asset View image into the first Image channel that is INACTIVE and has no image,
    // as DVE.
    void addImage(const QString &uuid);

    // Plugins panel's context menu (LI§5): add a Live asset as DVE / Hybrid.
    void addMediaAsset(const QString &id, bool hybrid);
    // GFX§8.6: an Asset View scene into the first GFX channel without a scene and INACTIVE.
    void addGfxScene(const QString &uuid, bool texture);
    // The context menu of a channel's entry in the lists (LI§5; an Image channel has no "Set to
    // Texture" / "Set to Hybrid", IC§5).
    void entryMenu(class QMenu *menu, QTreeWidgetItem *entry);

signals:
    void statusMessage(const QString &text);

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    void rebuild();
    void loadChannel();
    void contextMenu(const QPoint &pos);
    void jumpToContainers(int channel);
    void pollStatus();
    void updateStatusLine();
    QWidget *buildTab(const QString &group);
    QWidget *buildGfxTab(); // gfx-channels.md GFX§7, §8.6
    void loadGfx(const QHash<QString, QString> &v);
    QWidget *buildImageTab(); // image-channels.md IC§5
    void loadImage(const QHash<QString, QString> &v);

    QPointer<CommandBackend> m_link;
    SceneSession *m_session;
    SceneTreeModel *m_tree;
    MediaAssetSession *m_media;
    MediaListView *m_lists = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_status = nullptr;
    QTabWidget *m_tabs = nullptr;
    ClipControls *m_clipControls = nullptr; // the Clip section (clip-channels.md CL§7)
    int m_clipTab = -1;
    int m_gfxTab = -1;
    class QLabel *m_gfxScene = nullptr; // the Scene drop zone (name)
    QHash<QString, QWidget *> m_gfxFields;  // GFX tab property → editor
    int m_imageTab = -1;
    class QLabel *m_imageZone = nullptr; // the Image drop zone (name)
    QHash<QString, QWidget *> m_imageFields; // Image tab property → editor
    QString m_image;     // the selected Image channel's IMAGE string
    QString m_imageSize; // its pixel size "w h" when known
    QTimer *m_poll = nullptr;
    QTimer *m_reload = nullptr; // the fields again after an edit (clamps, LOCK_POS)
    QHash<QString, QWidget *> m_fields; // property → editor
    struct ResetLabel {
        ui::FieldLabel *label = nullptr;
        double def = 0;
    };
    QHash<QString, ResetLabel> m_resetLabels; // number fields with a default: blue when changed, a click resets
    QHash<int, QString> m_sourceStatus;
    int m_channel = 0;
    bool m_pinned = false; // m_channel is selected though no list shows it
    QString m_resolution; // of the selected channel
    bool m_loading = false;
};

} // namespace obc
