// Icons for scene tree property items: fetched from the running engine over
// the binary port (GET_ICON_PNG with a plugin id or an object location such
// as GEOM*#g), kept in memory only; our own SVGs are the fallback.
#pragma once

#include "model/SceneTree.h"

#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace obc {

class IconService;

class EngineIconCache : public QObject
{
    Q_OBJECT
public:
    // `icons`: the backend's icon service (NB§3.1); null = our SVGs only.
    explicit EngineIconCache(IconService *icons, QObject *parent = nullptr);
    // The icon source (re)connected: fetch again what failed.
    void retry();

    // Cached engine icon at size × size, or a null pixmap (a fetch is started once).
    QPixmap get(const QString &key, int size = 64);
    // Drop a cached icon at every size (ICON_CHANGED) and fetch it again on next use.
    void invalidate(const QString &key);
    void invalidateObject(const QString &object); // "#24619": every key ending in it

    // The main window's cache (property asset slots use it); may be null.
    static EngineIconCache *shared();
    static void setShared(EngineIconCache *cache);

    // Engine key for an item ("GEOM*#4127", "BUILT_IN*FUNCTION*Grid", "ALPHA"); empty = none.
    static QString keyFor(const TreeItem &item);
    // Our own SVG name for an item.
    static QString fallbackFor(const TreeItem &item);

signals:
    void updated();

private:
    IconService *m_link = nullptr;
    QHash<QString, QPixmap> m_cache;
    QSet<QString> m_requested;
    QSet<QString> m_failed;
    QTimer m_notify;
};

} // namespace obc
