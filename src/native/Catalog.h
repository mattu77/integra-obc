// The plugin catalogue captured from engine 5.3 (vectors/catalog/catalog-5.3.json,
// scene-runtime.md NR§9.3): GET_MOCKED_PLUGINS, the GET_BUILT_IN_GROUPS
// replies and, per plugin id, GUI_TYPE / TABS / PARAMETER / DISPLAY_NAME.
// Without OBC_ENGINE_DATA the recorded catalogue is not compiled in and the
// same replies come from OBC's own classes: the loaded plugin modules and the
// built-in classes of OwnCatalog.cpp.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace obc::native {

// One PARAMETER descriptor entry (P§11.3).
struct ParamDescriptor {
    QString name, label;
    QString type;          // FLOAT INT BOOL COLOR RADIO STRING PUSHBUTTON INFO TEXT LIST IMAGE CONTAINER …
    QString raw;           // the entry as the engine sends it (inside the braces)
    double def = 0, min = 0, max = 0;
    bool hasRange = false;
    QString defText;       // STRING / TEXT default (unescaped)
    QStringList options;   // RADIO / LIST labels
    quint32 colorDefault = 0xFFFFFFFF;
};

struct PluginClass {
    QString id;            // "BUILT_IN*GEOM*Rectangle"
    QString kind;          // GEOM FUNCTION SHADER IMAGE …
    QString name;          // Rectangle
    QString guiType;       // reply of GUI_TYPE GET, or empty when it answered an error
    bool guiTypeError = false;
    QString tabs;
    QString parameterReply; // reply of PARAMETER GET_WITH_ESCAPED_CHARS (without INFO), or empty
    bool parameterError = false;
    QString displayName;
    bool displayNameError = false;
    QList<ParamDescriptor> params;
    bool creatable = false;
};

class Catalog
{
public:
    Catalog();
    bool isValid() const { return m_valid; }
    QString error() const { return m_error; }

    const PluginClass *plugin(const QString &id) const; // "BUILT_IN*GEOM*Rectangle"
    const PluginClass *plugin(const QString &kind, const QString &name) const;
    // The recorded replies, filtered to what the native backend can create (NR§9.3).
    QString mockedPlugins() const { return m_mocked; }
    QString builtInGroups(const QString &command) const; // the command as sent ("GEOM GET_BUILT_IN_GROUPS …")
    QStringList ids() const { return m_plugins.keys(); }

    // Parses one descriptor list (P§11.3) into entries.
    static QList<ParamDescriptor> parseDescriptors(const QString &reply);

private:
    QHash<QString, PluginClass> m_plugins;
    QHash<QString, QString> m_groups; // command → reply
    QString m_mocked;
    bool m_valid = false;
    QString m_error;
};

} // namespace obc::native
