// XDG_CONFIG_HOME / XDG_DATA_HOME / XDG_STATE_HOME / XDG_CACHE_HOME on every
// platform. Qt honours them on Linux only; on Windows and macOS QSettings (the
// registry, ~/Library/Preferences) and QStandardPaths are shared by all runs.
// When a variable is set there (the tests give each run its own folders), OBC
// keeps its files in it as it does on Linux.
#pragma once

#include <QSettings>
#include <QString>

namespace obc::platform {

// $var where Qt does not already use it (Windows, macOS) and it is set, else "".
inline QString xdgOverride(const char *var)
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return qEnvironmentVariable(var);
#else
    Q_UNUSED(var)
    return {};
#endif
}

// QSettings() in $XDG_CONFIG_HOME (INI) where xdgOverride() gives it.
// Idempotent; call before the first QSettings.
inline void settingsFollowXdg()
{
    if (const QString dir = xdgOverride("XDG_CONFIG_HOME"); !dir.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir);
    }
}

// The format for QSettings(format, UserScope, organization, application), after
// settingsFollowXdg(): the (organization, application) constructor ignores it.
inline QSettings::Format userSettingsFormat()
{
    static const bool once = (settingsFollowXdg(), true);
    Q_UNUSED(once)
    return QSettings::defaultFormat();
}

} // namespace obc::platform
