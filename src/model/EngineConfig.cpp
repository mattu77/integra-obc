#include "EngineConfig.h"

#include "engine/CommandBackend.h"

namespace obc::config {

QList<Section> sections()
{
    auto ro = [](const char *key, const char *label) { return Field{QString::fromLatin1(key), QString::fromUtf8(label), false}; };
    Section ui{QStringLiteral("User Interface"), false,
               {ro("GUI_SHOW_BLUR_FONTS", "Show \"-Blur-\" fonts"),
                ro("GUI_SHOW_OUTLINE_FONTS", "Show \"-Outline-\" fonts"),
                {QStringLiteral("IMPORT_DEFAULT_TYPE"), QStringLiteral("Import default type"), true},
                ro("DATABASE*FOLDER_MOVE_MODE", "Allow folder move"),
                ro("COMMUNICATION*PERFORMANCE_GUI_INTERVAL", "Performance update interval"),
                ro("MERGE_MODE", "Default merge mode"),
                ro("SPLIT_MODE", "Default split mode"),
                ro("COLOR_SPACE", "Default color space"),
                ro("UPDATE_CONTROL_TEXT", "Update control text"),
                ro("GUI_USE_CLASSIC_ICONS", "Use classic icon set"),
                ro("GUI_TIMEOUT", "GUI timeout"),
                ro("TREE_COLORS", "Tree colors"),
                ro("TREE_COLORS_ACTIVE_NUM", "Active tree colors"),
                ro("TREE_COLORS_TEXT", "Tree color tags")}};
    Section aliases{QStringLiteral("Path Aliases"), false, {}};
    aliases.fields.append({QStringLiteral("IMPORT*PATH_DEFAULT"), QStringLiteral("Default import path"), true});
    for (int i = 1; i <= 10; ++i)
        for (const char *f : {"ALIAS", "PATH", "TYPE"})
            aliases.fields.append({QStringLiteral("IMPORT*%1*%2").arg(i).arg(QLatin1String(f)),
                                   QStringLiteral("Import %1 %2").arg(i).arg(QString::fromLatin1(f).toLower()), true});
    for (int i = 1; i <= 5; ++i)
        for (const char *f : {"ALIAS", "PATH"})
            aliases.fields.append({QStringLiteral("ARCHIVE*%1*%2").arg(i).arg(QLatin1String(f)),
                                   QStringLiteral("Archive %1 %2").arg(i).arg(QString::fromLatin1(f).toLower()), true});
    Section scene{QStringLiteral("Scene Default Values"), false,
                  {ro("SCENE_DEFAULTS*RENDERENGINE_VERSION", "Render engine"),
                   ro("SCENE_DEFAULTS*ANIMATION_SPEED", "Animation speed"),
                   ro("SCENE_DEFAULTS*CAMERA_NEAR", "Camera near"),
                   ro("SCENE_DEFAULTS*CAMERA_FAR", "Camera far"),
                   ro("SCENE_DEFAULTS*BACKGROUND_COLOR", "Background color"),
                   ro("SCENE_DEFAULTS*SHOW_MERGE_STYLE_DIALOG", "Show merge style dialog")}};
    Section import3d{QStringLiteral("Import 3D Options"), false,
                     {ro("3DIMPORT_OPTIONS_OBJ*UNIFY", "OBJ unify"), ro("3DIMPORT_OPTIONS_DXF*UNIFY", "DXF unify"),
                      ro("3DIMPORT_OPTIONS_3DS*UNIFY", "3DS unify")}};
    Section output{QStringLiteral("Output Formats"), false, {ro("VIDEO*OUTPUT", "Output format")}};
    Section local{QStringLiteral("Local Settings"), false,
                  {ro("CFG_FILE_PATH", "Configuration file"), ro("LOCAL_DATA*RENDER_TO_DISK_PATH", "Post render path")}};
    // Pages that only some renderers have (ConfigDialog decides).
    Section render{QStringLiteral("Render Options"), true, {}};
    Section clipInput{QStringLiteral("Video Input: Clip Input"), true, {}};
    Section liveInput{QStringLiteral("Video Input: Live Input"), true, {}};
    // OBC's fill and key stream outputs (specs/output/outputs.md OO§5.6): an OBC renderer only.
    Section videoOutput{QStringLiteral("Video Output"), true, {}};
    // The ports (gfx-channels.md GFX§8.5): OBC Renderer (config=communication) or Viz.exe (read only).
    Section communication{QStringLiteral("Communication"), true, {}};
    // The editor's asset server connection (DatabasePage), whatever the renderer.
    Section database{QStringLiteral("Database"), true, {}};
    // The original's order; its sections without a page in OBC are left out.
    return {communication, database, import3d, local, aliases, output, render, scene, ui, clipInput, liveInput, videoOutput};
}

QString getCmd(const QString &key)
{
    return QStringLiteral("CONFIGURATION*%1 GET").arg(key);
}

QString setCmd(const QString &key, const QString &value)
{
    return QStringLiteral("CONFIGURATION*%1 SET %2").arg(key, value);
}

bool isEditable(const QString &key)
{
    return CommandBackend::isConfigurationWriteAllowed(key);
}

EngineConfig::EngineConfig(CommandBackend *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
{
}

void EngineConfig::read(const QStringList &keys, std::function<void(const QHash<QString, QString> &)> done)
{
    if (!m_link || keys.isEmpty()) {
        done(m_values);
        return;
    }
    auto remaining = std::make_shared<int>(int(keys.size()));
    for (const QString &k : keys) {
        m_link->send(getCmd(k), this, [this, k, remaining, done](const EngineReply &r) {
            if (r.ok())
                m_values.insert(k, r.payload.trimmed());
            else
                m_values.remove(k);
            if (--*remaining == 0)
                done(m_values);
        });
    }
}

void EngineConfig::write(const QString &key, const QString &valueIn, std::function<void(bool, const QString &)> done)
{
    const QString value = valueIn.trimmed();
    if (!m_link || !isEditable(key) || value.contains(u'\n') || value.contains(QChar(0))) {
        done(false, m_values.value(key));
        return;
    }
    // Permanent (E§9.3): the dialog asks the user before calling this.
    m_link->send(setCmd(key, value.isEmpty() ? QStringLiteral("\"\"") : value), this, [this, key, done](const EngineReply &s) {
        m_link->send(getCmd(key), this, [this, key, ok = s.ok(), done](const EngineReply &g) {
            if (g.ok())
                m_values.insert(key, g.payload.trimmed());
            done(ok && g.ok(), m_values.value(key));
        });
    });
}

} // namespace obc::config
