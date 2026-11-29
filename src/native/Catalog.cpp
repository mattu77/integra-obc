#include "Catalog.h"

#ifndef OBC_ENGINE_DATA
#include "OwnCatalog.h"
#endif

#include "engine/ReplyParser.h"

#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>

// Resources of a static library are registered explicitly.
static void initNativeResources()
{
    Q_INIT_RESOURCE(native);
#ifdef OBC_ENGINE_DATA
    Q_INIT_RESOURCE(native_engine);
#endif
}

namespace obc::native {

#ifdef OBC_ENGINE_DATA
namespace {

bool isError(const QString &s)
{
    return s.startsWith(QLatin1String("ERROR <"));
}

} // namespace
#endif

Catalog::Catalog()
{
    initNativeResources();
#ifndef OBC_ENGINE_DATA
    // OBC's own catalogue: the loaded plugin modules and the built-in classes (OwnCatalog.cpp).
    own::CatalogData data = own::buildCatalog();
    m_mocked = data.mocked;
    m_groups = data.groups;
    for (const PluginClass &c : std::as_const(data.classes))
        m_plugins.insert(c.id, c);
    m_valid = !m_plugins.isEmpty();
#else
    QFile f(QStringLiteral(":/obcnative/catalog-5.3.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        m_error = QStringLiteral("catalogue resource missing");
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    m_mocked = root.value(QLatin1String("mocked")).toString();
    const QJsonObject groups = root.value(QLatin1String("groups")).toObject();
    for (auto it = groups.begin(); it != groups.end(); ++it)
        m_groups.insert(it.key(), it.value().toString());
    const QJsonObject classes = root.value(QLatin1String("classes")).toObject();
    for (auto it = classes.begin(); it != classes.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        PluginClass c;
        c.id = it.key();
        const QStringList parts = c.id.split(u'*');
        c.kind = parts.value(1);
        c.name = parts.mid(2).join(u'*');
        const QString gui = o.value(QLatin1String("gui_type")).toString();
        c.guiTypeError = isError(gui);
        c.guiType = c.guiTypeError ? QString() : gui;
        c.tabs = o.value(QLatin1String("tabs")).toString();
        const QString param = o.value(QLatin1String("parameter")).toString();
        c.parameterError = isError(param);
        c.parameterReply = c.parameterError ? QString() : param;
        const QString dn = o.value(QLatin1String("display_name")).toString();
        c.displayNameError = isError(dn);
        c.displayName = c.displayNameError ? QString() : dn;
        if (!c.parameterError)
            c.params = parseDescriptors(c.parameterReply);
        m_plugins.insert(c.id, c);
    }
    m_valid = !m_plugins.isEmpty();
#endif
}

const PluginClass *Catalog::plugin(const QString &id) const
{
    auto it = m_plugins.find(id);
    return it == m_plugins.end() ? nullptr : &*it;
}

const PluginClass *Catalog::plugin(const QString &kind, const QString &name) const
{
    return plugin(QStringLiteral("BUILT_IN*%1*%2").arg(kind, name));
}

QString Catalog::builtInGroups(const QString &command) const
{
    return m_groups.value(command.simplified());
}

QList<ParamDescriptor> Catalog::parseDescriptors(const QString &reply)
{
    // Top-level brace groups; each is `"name" "label" TYPE …` (P§11.3). The
    // escaped form backslash-escapes quotes and braces inside strings.
    QList<ParamDescriptor> out;
    const QString s = reply;
    qsizetype i = 0;
    while (i < s.size()) {
        if (s[i] != u'{') {
            ++i;
            continue;
        }
        // Find the matching close brace, skipping quoted strings.
        qsizetype j = i + 1;
        int depth = 1;
        bool quoted = false;
        while (j < s.size() && depth > 0) {
            const QChar ch = s[j];
            if (ch == u'\\' && j + 1 < s.size()) {
                j += 2;
                continue;
            }
            if (ch == u'"')
                quoted = !quoted;
            else if (!quoted && ch == u'{')
                ++depth;
            else if (!quoted && ch == u'}')
                --depth;
            ++j;
        }
        const QString inner = s.mid(i + 1, j - i - 2);
        i = j;
        // Tokenize: quoted strings (with escapes) and words.
        QStringList tok;
        qsizetype k = 0;
        while (k < inner.size()) {
            if (inner[k].isSpace()) {
                ++k;
                continue;
            }
            if (inner[k] == u'"') {
                QString v;
                ++k;
                while (k < inner.size() && inner[k] != u'"') {
                    if (inner[k] == u'\\' && k + 1 < inner.size())
                        ++k;
                    v += inner[k++];
                }
                ++k;
                tok << v;
            } else {
                qsizetype e = k;
                while (e < inner.size() && !inner[e].isSpace())
                    ++e;
                tok << inner.mid(k, e - k);
                k = e;
            }
        }
        ParamDescriptor d;
        d.raw = inner;
        d.name = tok.value(0);
        d.label = tok.value(1);
        d.type = tok.value(2);
        const QStringList rest = tok.mid(3);
        if (d.type == QLatin1String("FLOAT") || d.type == QLatin1String("INT") || d.type == QLatin1String("BOOL")
            || d.type == QLatin1String("SLIDER_FLOAT")) {
            d.def = rest.value(0).toDouble();
            d.min = rest.value(1).toDouble();
            d.max = rest.value(2).toDouble();
            d.hasRange = rest.size() >= 3;
        } else if (d.type == QLatin1String("COLOR")) {
            d.colorDefault = rest.value(0).toUInt();
        } else if (d.type == QLatin1String("RADIO") || d.type == QLatin1String("LIST")) {
            d.def = rest.value(0).toDouble();
            d.options = rest.mid(1);
        } else if (d.type == QLatin1String("DROPDOWN")) {
            // default, width, height, items (P§11.3; PB4H§0)
            d.def = rest.value(0).toDouble();
            d.options = rest.mid(3);
        } else if (d.type == QLatin1String("FILE")) {
            // "" "<default directory>" "<filter>": the value starts as the directory (PB4H§0 [V]); with a
            // default name "<directory>\<name>" (DataMaterialTable `.\MaterialTable.dmt`, PB4K§1 [V]).
            d.defText = rest.value(0).isEmpty() ? rest.value(1) : rest.value(1) + u'\\' + rest.value(0);
        } else if (d.type == QLatin1String("STRING") || d.type == QLatin1String("TEXT")) {
            d.defText = rest.value(0);
        } else if (d.type == QLatin1String("CONTAINER") || d.type == QLatin1String("IMAGE")) {
            d.defText = rest.value(0);
        }
        out.append(d);
    }
    return out;
}

} // namespace obc::native
