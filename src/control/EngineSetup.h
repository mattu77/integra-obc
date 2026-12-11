// OBC Control's engines and channels (specs/control/README.md CT§2, settings CT§7).
// A global list in the user's settings (not in the project): QSettings of the
// editor's organisation/application ("Integra" / "OBC Editor"), group `control`,
// in $XDG_CONFIG_HOME where it is set (src/platform/XdgDirs.h).
#pragma once

#include <QList>
#include <QSettings>
#include <QString>
#include <QStringList>

#include <memory>

namespace obc::control {

struct EngineDef
{
    QString id;   // stable key (uuid), referenced by channels
    QString name;
    QString host = QStringLiteral("127.0.0.1");
    quint16 port = 6100;
    bool enabled = true;

    QString address() const { return QStringLiteral("%1:%2").arg(host).arg(port); }
    bool operator==(const EngineDef &) const = default;
};

enum class ChannelRole { None, Program, Preview };

struct ChannelDef
{
    QString name;
    ChannelRole role = ChannelRole::None;
    QStringList engines; // EngineDef::id, in order

    bool operator==(const ChannelDef &) const = default;
};

QString roleWord(ChannelRole r);           // "program", "preview", ""
ChannelRole roleFromWord(const QString &w);

struct EngineSetup
{
    QList<EngineDef> engines;
    QList<ChannelDef> channels;

    const EngineDef *engine(const QString &id) const;
    const ChannelDef *channel(const QString &name) const;
    const ChannelDef *program() const; // the channel with the Program role
    const ChannelDef *preview() const; // the channel with the Preview role, or nullptr

    // Exactly one Program channel (the first one, or a new "Program" one),
    // at most one Preview; engine ids of channels that exist; unique channel names.
    void normalise();

    // One engine "Local" at 127.0.0.1:6100 in a "Program" channel.
    static EngineSetup defaults();
    // Group `control` of `s` (engines, channels); defaults() when nothing is stored.
    static EngineSetup load(QSettings &s);
    void save(QSettings &s) const;

    static QString newEngineId();
    bool operator==(const EngineSetup &) const = default;
};

// The settings OBC Control uses (CT§7): the editor's organisation and application,
// XDG_CONFIG_HOME honoured on every platform.
std::unique_ptr<QSettings> openSettings();
inline constexpr const char *kSettingsGroup = "control";

} // namespace obc::control
