#include "PluginCatalog.h"

#include "engine/ReplyParser.h"

#include <QSet>

#include <algorithm>

namespace obc {

QString PluginCatalog::commandFor(PluginInfo::Kind kind)
{
    switch (kind) {
    case PluginInfo::Kind::Geometry:
        return QStringLiteral("GEOM GET_BUILT_IN_GROUPS NO_VIP_NAME INCLUDE_DISPLAY_NAME");
    case PluginInfo::Kind::SceneFunction:
        return QStringLiteral("FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_SCENE NO_VIP_NAME INCLUDE_DISPLAY_NAME");
    case PluginInfo::Kind::Shader:
        return QStringLiteral("SHADER GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME");
    case PluginInfo::Kind::ContainerFunction:
        return QStringLiteral("FUNCTION GET_BUILT_IN_GROUPS PLUGINTYPE_CONTAINER NO_VIP_NAME INCLUDE_DISPLAY_NAME");
    case PluginInfo::Kind::RendererShader:
        return QStringLiteral("RENDERER_SHADER_PLUGIN GET_BUILT_IN_GROUPS PLUGINTYPE_SHADER NO_VIP_NAME INCLUDE_DISPLAY_NAME");
    case PluginInfo::Kind::Image:
        return QStringLiteral("IMAGE GET_BUILT_IN_GROUPS");
    case PluginInfo::Kind::BuiltIn:
    case PluginInfo::Kind::MaterialDefinition:
        break; // from MAIN GET_MOCKED_PLUGINS
    }
    return {};
}

QList<PluginInfo::Kind> PluginCatalog::allKinds()
{
    return {PluginInfo::Kind::Geometry, PluginInfo::Kind::ContainerFunction, PluginInfo::Kind::SceneFunction,
            PluginInfo::Kind::Shader, PluginInfo::Kind::RendererShader, PluginInfo::Kind::Image};
}

QString PluginCatalog::prettifyId(const QString &id)
{
    QString last = id.section(u'*', -1);
    bool allUpper = true;
    for (QChar c : last) {
        if (c.isLower()) {
            allUpper = false;
            break;
        }
    }
    if (!allUpper)
        return last;
    QStringList words = last.split(u'_', Qt::SkipEmptyParts);
    for (QString &w : words)
        w = w.left(1) + w.mid(1).toLower();
    return words.join(u' ');
}

QList<PluginInfo> PluginCatalog::parseGroups(PluginInfo::Kind kind, const QString &payload)
{
    QList<PluginInfo> out;
    for (const ReplyValue &row : ReplyParser::parse(payload)) {
        if (!row.isList() || row.size() < 2)
            continue;
        PluginInfo p;
        p.kind = kind;
        p.id = row.at(0).toString();
        p.category = row.at(1).toString();
        if (kind == PluginInfo::Kind::Image) {
            p.renderEngines = row.at(2).toStringList();
        } else {
            p.displayName = row.at(2).toString();
            p.renderEngines = row.at(3).toStringList();
        }
        p.renderEngines.removeAll(QString());
        // A renderer shader is a V4 material (SKA§34.4): Modern scenes only, whatever its tags.
        if (kind == PluginInfo::Kind::RendererShader)
            p.renderEngines = QStringList{QStringLiteral("V4")};
        // Image channels are shown as "Image 1" … (image-channels.md IC§5).
        if (kind == PluginInfo::Kind::Image && p.id.startsWith(QLatin1String("BUILT_IN*IMAGE*IMAGECHANNEL")))
            p.displayName = QStringLiteral("Image %1").arg(p.id.mid(27));
        if (p.displayName.isEmpty())
            p.displayName = prettifyId(p.id);
        // 2DRibbon and 2DPatch work in V4 scenes too in OBC (user rule 2026-11-01): OBC extensions.
        if (kind == PluginInfo::Kind::Geometry
            && (p.id == QLatin1String("BUILT_IN*GEOM*2DRibbon") || p.id == QLatin1String("BUILT_IN*GEOM*2DPatch"))
            && !p.renderEngines.isEmpty() && !p.renderEngines.contains(QStringLiteral("V4")))
            p.extensionEngines << QStringLiteral("V4");
        if (!p.id.isEmpty())
            out.append(p);
    }
    return out;
}

QHash<QString, QString> PluginCatalog::parseMockedNames(const QString &payload)
{
    QHash<QString, QString> out;
    for (const ReplyValue &row : ReplyParser::parse(payload)) {
        if (row.isList() && row.size() >= 2)
            out.insert(row.at(0).toString(), row.at(1).toString());
    }
    return out;
}

QList<PluginInfo> PluginCatalog::parseMockedProperties(const QString &payload)
{
    QList<PluginInfo> out;
    for (const ReplyValue &row : ReplyParser::parse(payload)) {
        if (!row.isList() || row.size() < 5)
            continue;
        const QString id = row.at(0).toString();
        const QString display = row.at(1).toString();
        const QString kind = row.at(2).toString();
        const bool visible = row.at(4).toInt() != 0;
        if (!visible || id.isEmpty())
            continue;
        PluginInfo p;
        p.id = id;
        p.renderEngines = row.at(3).toStringList();
        p.renderEngines.removeAll(QString());
        if (kind.isEmpty() && !id.contains(u'*')) {
            // TRANSFORMATION is always present and cannot be added.
            if (id == QLatin1String("TRANSFORMATION"))
                continue;
            p.kind = PluginInfo::Kind::BuiltIn;
            p.category = QStringLiteral("Global");
            p.displayName = display.isEmpty() ? prettifyId(id) : display;
            // Extrude works in V4 scenes too in OBC (PB4A§1.4, user rule): an OBC extension.
            if (id == QLatin1String("EXTRUSION") && !p.renderEngines.isEmpty() && !p.renderEngines.contains(QStringLiteral("V4")))
                p.extensionEngines << QStringLiteral("V4");
        } else if (kind == QLatin1String("MATERIAL_DEFINITION") && id.startsWith(QLatin1String("MATERIAL_DEFINITION*"))) {
            p.kind = PluginInfo::Kind::MaterialDefinition;
            p.category = QStringLiteral("Materials");
            QString n = display;
            if (n.endsWith(QLatin1String("Material")) && n.size() > 8)
                n.chop(8);
            p.displayName = n.isEmpty() ? prettifyId(id) : n;
        } else {
            continue;
        }
        out.append(p);
    }
    return out;
}

bool PluginCatalog::isContainerProperty(PluginInfo::Kind kind)
{
    switch (kind) {
    case PluginInfo::Kind::Geometry:
    case PluginInfo::Kind::ContainerFunction:
    case PluginInfo::Kind::Shader: // `#c*SHADER SET BUILT_IN*SHADER*<Name>` (PSH§2.5)
    case PluginInfo::Kind::RendererShader: // `#c*RENDERER_SHADER_PLUGIN SET BUILT_IN*RENDERER_SHADER*<Name>` (SKA§34.4)
    case PluginInfo::Kind::BuiltIn:
    case PluginInfo::Kind::MaterialDefinition:
        return true;
    default:
        return false;
    }
}

void PluginCatalog::clear()
{
    m_byKind.clear();
}

void PluginCatalog::setPlugins(PluginInfo::Kind kind, const QList<PluginInfo> &plugins)
{
    m_byKind.insert(int(kind), plugins);
}

void PluginCatalog::setDisplayNameOverrides(const QHash<QString, QString> &names)
{
    m_names = names;
}

QList<PluginInfo> PluginCatalog::plugins() const
{
    QList<PluginInfo> out;
    QList<PluginInfo::Kind> kinds = allKinds();
    kinds << PluginInfo::Kind::BuiltIn << PluginInfo::Kind::MaterialDefinition;
    for (PluginInfo::Kind k : kinds) {
        QList<PluginInfo> list = m_byKind.value(int(k));
        for (PluginInfo &p : list) {
            // Generated names (empty display field) can be improved from the mocked list.
            if (p.displayName == prettifyId(p.id) && m_names.contains(p.id))
                p.displayName = m_names.value(p.id);
        }
        std::stable_sort(list.begin(), list.end(), [](const PluginInfo &a, const PluginInfo &b) {
            return QString::compare(a.displayName, b.displayName, Qt::CaseInsensitive) < 0;
        });
        out.append(list);
    }
    return out;
}

QStringList PluginCatalog::categories() const
{
    QSet<QString> set;
    for (const auto &list : m_byKind) {
        for (const PluginInfo &p : list) {
            if (!p.category.isEmpty())
                set.insert(p.category);
        }
    }
    QStringList out(set.begin(), set.end());
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return QString::compare(a, b, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QList<PluginInfo> PluginCatalog::filtered(const QString &category, const QString &renderEngine,
                                          const QString &search) const
{
    QList<PluginInfo> out;
    for (const PluginInfo &p : plugins()) {
        // OBC has no global illumination (user decision 2026-11-20): the GI settings built-in is
        // not offered; scenes that have it keep it.
        if (p.id == QLatin1String("GLOBAL_ILLUM_SETTINGS"))
            continue;
        if (!category.isEmpty() && p.category != category)
            continue;
        if (!p.supports(renderEngine))
            continue;
        if (!search.isEmpty() && !p.displayName.contains(search, Qt::CaseInsensitive)
            && !p.id.contains(search, Qt::CaseInsensitive))
            continue;
        out.append(p);
        if (!renderEngine.isEmpty() && !p.renderEngines.contains(renderEngine) && p.extensionEngines.contains(renderEngine))
            out.last().displayName += QStringLiteral(" (OBC extension)");
    }
    return out;
}

bool PluginCatalog::isEmpty() const
{
    for (const auto &list : m_byKind) {
        if (!list.isEmpty())
            return false;
    }
    return true;
}

} // namespace obc
