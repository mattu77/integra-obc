#include "EngineSetup.h"

#include "platform/XdgDirs.h"

#include <QSet>
#include <QSettings>
#include <QUuid>

namespace obc::control {

QString roleWord(ChannelRole r)
{
    switch (r) {
    case ChannelRole::Program: return QStringLiteral("program");
    case ChannelRole::Preview: return QStringLiteral("preview");
    case ChannelRole::None: break;
    }
    return {};
}

ChannelRole roleFromWord(const QString &w)
{
    if (w == QLatin1String("program"))
        return ChannelRole::Program;
    if (w == QLatin1String("preview"))
        return ChannelRole::Preview;
    return ChannelRole::None;
}

const EngineDef *EngineSetup::engine(const QString &id) const
{
    for (const EngineDef &e : engines)
        if (e.id == id)
            return &e;
    return nullptr;
}

const ChannelDef *EngineSetup::channel(const QString &name) const
{
    for (const ChannelDef &c : channels)
        if (c.name == name)
            return &c;
    return nullptr;
}

const ChannelDef *EngineSetup::program() const
{
    for (const ChannelDef &c : channels)
        if (c.role == ChannelRole::Program)
            return &c;
    return nullptr;
}

const ChannelDef *EngineSetup::preview() const
{
    for (const ChannelDef &c : channels)
        if (c.role == ChannelRole::Preview)
            return &c;
    return nullptr;
}

void EngineSetup::normalise()
{
    QSet<QString> ids;
    for (EngineDef &e : engines) {
        if (e.id.isEmpty() || ids.contains(e.id))
            e.id = newEngineId();
        ids.insert(e.id);
        if (e.name.isEmpty())
            e.name = e.host;
    }
    QSet<QString> names;
    bool program = false, preview = false;
    QList<ChannelDef> kept;
    for (ChannelDef c : channels) {
        c.name = c.name.trimmed();
        if (c.name.isEmpty() || names.contains(c.name))
            continue;
        names.insert(c.name);
        if (c.role == ChannelRole::Program) {
            if (program)
                c.role = ChannelRole::None;
            program = true;
        } else if (c.role == ChannelRole::Preview) {
            if (preview)
                c.role = ChannelRole::None;
            preview = true;
        }
        QStringList valid;
        for (const QString &id : std::as_const(c.engines))
            if (ids.contains(id) && !valid.contains(id))
                valid << id;
        c.engines = valid;
        kept << c;
    }
    channels = kept;
    if (!program) {
        // The first channel without a role becomes Program, else a new one.
        for (ChannelDef &c : channels)
            if (c.role == ChannelRole::None) {
                c.role = ChannelRole::Program;
                program = true;
                break;
            }
        if (!program) {
            QString name = QStringLiteral("Program");
            for (int n = 2; names.contains(name); ++n)
                name = QStringLiteral("Program %1").arg(n);
            channels.prepend(ChannelDef{name, ChannelRole::Program, {}});
        }
    }
}

EngineSetup EngineSetup::defaults()
{
    EngineSetup s;
    EngineDef e;
    e.id = newEngineId();
    e.name = QStringLiteral("Local");
    s.engines << e;
    s.channels << ChannelDef{QStringLiteral("Program"), ChannelRole::Program, {e.id}};
    return s;
}

EngineSetup EngineSetup::load(QSettings &s)
{
    s.beginGroup(QLatin1String(kSettingsGroup));
    EngineSetup out;
    const bool stored = s.contains(QStringLiteral("engines/size"));
    const int ne = s.beginReadArray(QStringLiteral("engines"));
    for (int i = 0; i < ne; ++i) {
        s.setArrayIndex(i);
        EngineDef e;
        e.id = s.value(QStringLiteral("id")).toString();
        e.name = s.value(QStringLiteral("name")).toString();
        e.host = s.value(QStringLiteral("host"), e.host).toString();
        e.port = quint16(s.value(QStringLiteral("port"), 6100).toUInt());
        e.enabled = s.value(QStringLiteral("enabled"), true).toBool();
        out.engines << e;
    }
    s.endArray();
    const int nc = s.beginReadArray(QStringLiteral("channels"));
    for (int i = 0; i < nc; ++i) {
        s.setArrayIndex(i);
        ChannelDef c;
        c.name = s.value(QStringLiteral("name")).toString();
        c.role = roleFromWord(s.value(QStringLiteral("role")).toString());
        c.engines = s.value(QStringLiteral("engines")).toStringList();
        out.channels << c;
    }
    s.endArray();
    s.endGroup();
    if (!stored)
        return defaults();
    out.normalise();
    return out;
}

void EngineSetup::save(QSettings &s) const
{
    s.beginGroup(QLatin1String(kSettingsGroup));
    s.remove(QStringLiteral("engines"));
    s.remove(QStringLiteral("channels"));
    s.beginWriteArray(QStringLiteral("engines"), int(engines.size()));
    for (int i = 0; i < engines.size(); ++i) {
        s.setArrayIndex(i);
        const EngineDef &e = engines[i];
        s.setValue(QStringLiteral("id"), e.id);
        s.setValue(QStringLiteral("name"), e.name);
        s.setValue(QStringLiteral("host"), e.host);
        s.setValue(QStringLiteral("port"), e.port);
        s.setValue(QStringLiteral("enabled"), e.enabled);
    }
    s.endArray();
    s.beginWriteArray(QStringLiteral("channels"), int(channels.size()));
    for (int i = 0; i < channels.size(); ++i) {
        s.setArrayIndex(i);
        const ChannelDef &c = channels[i];
        s.setValue(QStringLiteral("name"), c.name);
        s.setValue(QStringLiteral("role"), roleWord(c.role));
        s.setValue(QStringLiteral("engines"), c.engines);
    }
    s.endArray();
    s.endGroup();
}

QString EngineSetup::newEngineId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

std::unique_ptr<QSettings> openSettings()
{
    obc::platform::settingsFollowXdg();
    return std::make_unique<QSettings>(obc::platform::userSettingsFormat(), QSettings::UserScope,
                                       QStringLiteral("Integra"), QStringLiteral("OBC Editor"));
}

} // namespace obc::control
