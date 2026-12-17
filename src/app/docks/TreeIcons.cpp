#include "TreeIcons.h"

#include "Theme.h"
#include "engine/CommandBackend.h"

namespace obc {

EngineIconCache::EngineIconCache(IconService *icons, QObject *parent)
    : QObject(parent)
    , m_link(icons)
{
    m_notify.setSingleShot(true);
    m_notify.setInterval(40);
    connect(&m_notify, &QTimer::timeout, this, &EngineIconCache::updated);
}

namespace {
QPointer<EngineIconCache> &sharedRef()
{
    static QPointer<EngineIconCache> cache;
    return cache;
}
} // namespace

EngineIconCache *EngineIconCache::shared()
{
    return sharedRef().data();
}

void EngineIconCache::setShared(EngineIconCache *cache)
{
    sharedRef() = cache;
}

void EngineIconCache::retry()
{
    // Retry what failed while the icon source was unavailable.
    m_failed.clear();
    m_requested.clear();
    m_notify.start();
}

QPixmap EngineIconCache::get(const QString &keyIn, int size)
{
    if (keyIn.isEmpty())
        return {};
    // Other sizes than the lists' 64 are cached as "<size>|<key>" (the
    // object suffix stays last for invalidateObject()).
    const QString key = size == 64 ? keyIn : QString::number(size) + u'|' + keyIn;
    auto it = m_cache.constFind(key);
    if (it != m_cache.constEnd())
        return *it;
    if (m_failed.contains(key) || m_requested.contains(key) || !m_link || !m_link->isAvailable())
        return {};
    m_requested.insert(key);
    m_link->requestIconPng(keyIn, size, size, this, [this, key](const QByteArray &png, const QString &) {
        m_requested.remove(key);
        QPixmap pm;
        if (png.isEmpty() || !pm.loadFromData(png, "PNG")) {
            m_failed.insert(key);
            return;
        }
        // Class icons (RGBA on transparent) are adapted to the dark theme;
        // thumbnails (material previews, stored asset icons: opaque) are not.
        m_cache.insert(key, pm.hasAlphaChannel() ? theme::forDarkTheme(pm) : pm);
        m_notify.start();
    });
    return {};
}

void EngineIconCache::invalidate(const QString &key)
{
    if (key.isEmpty())
        return;
    auto matches = [&](const QString &k) { return k == key || k.endsWith(u'|' + key); };
    const QStringList keys = m_cache.keys();
    for (const QString &k : keys)
        if (matches(k))
            m_cache.remove(k);
    const QStringList failed(m_failed.begin(), m_failed.end());
    for (const QString &k : failed)
        if (matches(k))
            m_failed.remove(k);
    m_notify.start();
}

void EngineIconCache::invalidateObject(const QString &object)
{
    if (object.isEmpty())
        return;
    const QStringList keys = m_cache.keys();
    for (const QString &k : keys)
        if (k.endsWith(u'*' + object))
            m_cache.remove(k);
    const QStringList failed(m_failed.begin(), m_failed.end());
    for (const QString &k : failed)
        if (k.endsWith(u'*' + object))
            m_failed.remove(k);
    m_notify.start();
}

QString EngineIconCache::keyFor(const TreeItem &item)
{
    switch (item.kind) {
    case TreeItem::Kind::Geometry:
    case TreeItem::Kind::MaterialDefinition:
    case TreeItem::Kind::Material:
    case TreeItem::Kind::Texture:
        return item.token; // object icon: GEOM*#g, MATERIAL_DEFINITION*#d, …
    case TreeItem::Kind::Function:
        return QStringLiteral("BUILT_IN*FUNCTION*") + item.name;
    case TreeItem::Kind::BuiltIn:
        // A classic shader: its class icon, once the class is known (TreeItem::cls).
        if (item.isShader())
            return item.cls.isEmpty() ? QString() : QStringLiteral("BUILT_IN*SHADER*") + item.cls;
        return item.name;
    case TreeItem::Kind::Subscene:
        return QStringLiteral("SUBSCENE");
    case TreeItem::Kind::Transformation:
    case TreeItem::Kind::Animation:
    case TreeItem::Kind::Other:
        break;
    }
    return {};
}

QString EngineIconCache::fallbackFor(const TreeItem &item)
{
    switch (item.kind) {
    case TreeItem::Kind::Transformation:
        return QStringLiteral("axes");
    case TreeItem::Kind::Geometry:
        return QStringLiteral("geometry");
    case TreeItem::Kind::Subscene:
        return QStringLiteral("subscene");
    case TreeItem::Kind::Material:
    case TreeItem::Kind::MaterialDefinition:
        return QStringLiteral("material");
    case TreeItem::Kind::Texture:
        return QStringLiteral("texture");
    case TreeItem::Kind::Function:
        return QStringLiteral("function");
    case TreeItem::Kind::Animation:
        return QStringLiteral("gear");
    case TreeItem::Kind::BuiltIn:
        if (item.isShader())
            return QStringLiteral("shader-plugin");
        if (item.name == QLatin1String("ALPHA"))
            return QStringLiteral("alpha");
        if (item.name == QLatin1String("EXPERT"))
            return QStringLiteral("expert");
        if (item.name == QLatin1String("LIGHT"))
            return QStringLiteral("light");
        if (item.name == QLatin1String("KEY"))
            return QStringLiteral("key");
        if (item.name == QLatin1String("SCRIPT"))
            return QStringLiteral("script");
        if (item.name == QLatin1String("EXTRUSION"))
            return QStringLiteral("extrusion");
        {
            // B4f global built-ins (PB4F).
            static const QHash<QString, QString> b4f = {
                {QStringLiteral("GLOW"), QStringLiteral("glow")}, {QStringLiteral("CLIPPER_TARGET"), QStringLiteral("clipper")},
                {QStringLiteral("LOOK_AT"), QStringLiteral("look-at")}, {QStringLiteral("PRIORITY"), QStringLiteral("zsort")},
                {QStringLiteral("WINDOW_MASK"), QStringLiteral("window-mask")}, {QStringLiteral("MASK_SOURCE"), QStringLiteral("mask-source")}, {QStringLiteral("MASK_TARGET"), QStringLiteral("mask-target")}, {QStringLiteral("INSTANCING_PLUGIN"), QStringLiteral("instancing")},
                {QStringLiteral("INSTANCING_PRODUCER_PLUGIN"), QStringLiteral("instancing")}, {QStringLiteral("PROJECTOR"), QStringLiteral("projector")},
                {QStringLiteral("PROJECTION_TARGET"), QStringLiteral("projector")}, {QStringLiteral("VIRTUAL_WINDOW"), QStringLiteral("virtual-window")},
                {QStringLiteral("SHADOW_CASTER"), QStringLiteral("shadow-caster")}, {QStringLiteral("SHADOW_RECEIVER"), QStringLiteral("shadow-receiver")}};
            if (const auto it = b4f.constFind(item.name); it != b4f.cend())
                return *it;
        }
        return QStringLiteral("plugin");
    case TreeItem::Kind::Other:
        break;
    }
    return QStringLiteral("plugin");
}

} // namespace obc
