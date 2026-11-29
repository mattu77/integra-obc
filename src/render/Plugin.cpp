#include "Plugin.h"

#include "LiveScene.h"

#include "pluginhost/FaultGuard.h"
#include "pluginhost/Scratch.h"

namespace obc::render {

void InstanceDeleter::operator()(InstanceRecord *p) const
{
    if (!p)
        return;
    const ClassRecord &c = p->pluginClass();
    if (p->self && c.cb.destroy && c.module && !c.module->quarantined) {
        pluginhost::CallScope scope;
        void *self = p->self;
        if (const int sig = pluginhost::FaultGuard::run(c.module, "destroy", [&] { c.cb.destroy(self); }))
            pluginHost().quarantine(*c.module, QStringLiteral("destroy"), sig);
    }
    pluginHost().instanceDestroyed(&c);
    delete p;
}

QString pluginModeName(PluginMode mode)
{
    switch (mode) {
    case PluginMode::Off: return QStringLiteral("off");
    case PluginMode::Animated: return QStringLiteral("animated");
    case PluginMode::Live: return QStringLiteral("live");
    }
    return {};
}

std::optional<PluginMode> parsePluginMode(const QString &name)
{
    const QString n = name.trimmed().toLower();
    if (n == QLatin1String("off") || n == QLatin1String("as-saved") || n == QLatin1String("saved"))
        return PluginMode::Off;
    if (n == QLatin1String("animated"))
        return PluginMode::Animated;
    if (n == QLatin1String("live"))
        return PluginMode::Live;
    return std::nullopt;
}

UnimplementedClass classifyUnimplemented(const QString &plugin)
{
    // census.md §3.1 (data binding and template control are neutral without input).
    if (plugin == QLatin1String("DataPool") || plugin.startsWith(QLatin1String("Data"))
        || plugin.startsWith(QLatin1String("Control")) || plugin == QLatin1String("Script"))
        return UnimplementedClass::Neutral;
    if (plugin == QLatin1String("Temo") || plugin == QLatin1String("CFxAlpha") || plugin == QLatin1String("SoftClip"))
        return UnimplementedClass::RenderEffect;
    if (plugin == QLatin1String("ezPostFxRenderer"))
        return UnimplementedClass::PostEffect;
    return UnimplementedClass::Layout;
}

} // namespace obc::render
