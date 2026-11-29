// Parameter kinds and the PARAMETER descriptor formatting (P§11.3, SKA§5.1):
// the text the engine sends for a class, reproduced from the declarations.
#include "HostTypes.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace obc::pluginhost {

bool ParamInfo::numeric() const
{
    switch (type) {
    case OBC_PARAM_FLOAT:
    case OBC_PARAM_INT:
    case OBC_PARAM_BOOL:
    case OBC_PARAM_RADIO:
    case OBC_PARAM_LIST:
    case OBC_PARAM_DATA:
    case OBC_PARAM_SLIDER_FLOAT:
    case OBC_PARAM_SLIDER_INT:
    case OBC_PARAM_DROPDOWN:
    case OBC_PARAM_STORED_DROPDOWN:
    case OBC_PARAM_HLIST:
        return true;
    default:
        return false;
    }
}

bool ParamInfo::textual() const
{
    switch (type) {
    case OBC_PARAM_STRING:
    case OBC_PARAM_TEXT:
    case OBC_PARAM_IMAGE:
    case OBC_PARAM_CONTAINER:
    case OBC_PARAM_FONT:
    case OBC_PARAM_STORED_FONT:
    case OBC_PARAM_FILE:
    case OBC_PARAM_STORED_FILE:
    case OBC_PARAM_DIRECTORY:
        return true;
    default:
        return false;
    }
}

int ClassRecord::paramIndex(QStringView n) const
{
    for (size_t i = 0; i < params.size(); ++i)
        if (params[i].name == n)
            return int(i);
    return -1;
}

int ClassRecord::paramIndexUtf8(const char *n, size_t len) const
{
    for (size_t i = 0; i < params.size(); ++i) {
        const QByteArray &p = params[i].nameUtf8;
        if (size_t(p.size()) == len && (len == 0 || std::memcmp(p.constData(), n, len) == 0))
            return int(i);
    }
    return -1;
}

QString kindName(uint32_t kind)
{
    switch (kind) {
    case OBC_KIND_GEOMETRY: return QStringLiteral("GEOMETRY");
    case OBC_KIND_CONTAINER_FUNCTION: return QStringLiteral("CONTAINER_FUNCTION");
    case OBC_KIND_SCENE_FUNCTION: return QStringLiteral("SCENE_FUNCTION");
    case OBC_KIND_SHADER: return QStringLiteral("SHADER");
    case OBC_KIND_RENDERER_SHADER: return QStringLiteral("RENDERER_SHADER");
    case OBC_KIND_GEOMETRY_MODIFIER: return QStringLiteral("GEOMETRY_MODIFIER");
    case OBC_KIND_CAMERA_FUNCTION: return QStringLiteral("CAMERA_FUNCTION");
    case OBC_KIND_LIGHT_FUNCTION: return QStringLiteral("LIGHT_FUNCTION");
    case OBC_KIND_IMAGE: return QStringLiteral("IMAGE");
    }
    return {};
}

uint32_t kindFromName(const QString &name)
{
    for (uint32_t k = OBC_KIND_GEOMETRY; k <= OBC_KIND_IMAGE; ++k)
        if (kindName(k) == name)
            return k;
    return 0;
}

QString paramTypeName(uint32_t type)
{
    switch (type) {
    case OBC_PARAM_FLOAT: return QStringLiteral("FLOAT");
    case OBC_PARAM_INT: return QStringLiteral("INT");
    case OBC_PARAM_BOOL: return QStringLiteral("BOOL");
    case OBC_PARAM_COLOR: return QStringLiteral("COLOR");
    case OBC_PARAM_RADIO: return QStringLiteral("RADIO");
    case OBC_PARAM_PUSHBUTTON: return QStringLiteral("PUSHBUTTON");
    case OBC_PARAM_STRING: return QStringLiteral("STRING");
    case OBC_PARAM_INFO: return QStringLiteral("INFO");
    case OBC_PARAM_TEXT: return QStringLiteral("TEXT");
    case OBC_PARAM_LIST: return QStringLiteral("LIST");
    case OBC_PARAM_IMAGE: return QStringLiteral("IMAGE");
    case OBC_PARAM_CONTAINER: return QStringLiteral("CONTAINER");
    case OBC_PARAM_DATA: return QStringLiteral("DATA");
    case OBC_PARAM_UNIFORM_18:
    case OBC_PARAM_UNIFORM_19:
    case OBC_PARAM_UNIFORM_20:
    case OBC_PARAM_UNIFORM_21:
    case OBC_PARAM_UNIFORM_23:
    case OBC_PARAM_UNIFORM_25:
    case OBC_PARAM_UNIFORM_26:
    case OBC_PARAM_UNIFORM_22: return QStringLiteral("UNIFORM_%1").arg(type);
    case OBC_PARAM_SLIDER_FLOAT: return QStringLiteral("SLIDER_FLOAT");
    case OBC_PARAM_SLIDER_INT: return QStringLiteral("SLIDER_INT");
    case OBC_PARAM_DROPDOWN:
    case OBC_PARAM_STORED_DROPDOWN: return QStringLiteral("DROPDOWN");
    case OBC_PARAM_HLIST: return QStringLiteral("HLIST");
    case OBC_PARAM_FONT:
    case OBC_PARAM_STORED_FONT: return QStringLiteral("FONT");
    case OBC_PARAM_FILE:
    case OBC_PARAM_STORED_FILE: return QStringLiteral("FILE");
    case OBC_PARAM_DIRECTORY: return QStringLiteral("DIRECTORY");
    case OBC_PARAM_LABEL: return QStringLiteral("LABEL");
    case OBC_PARAM_SEPARATOR: return QStringLiteral("SEPARATOR");
    case OBC_PARAM_SPACER: return QStringLiteral("SPACER");
    }
    return {};
}

namespace {

// Strings of the GET_WITH_ESCAPED_CHARS form: backslash, quote, `$`, `[` and `]` escaped (P§1.6;
// `$ [ ]` as in every recorded descriptor that has them: ControlObject, ControlText, DataText).
QString quoted(const QString &s)
{
    QString e = s;
    e.replace(u'\\', QStringLiteral("\\\\"));
    e.replace(u'"', QStringLiteral("\\\""));
    e.replace(u'$', QStringLiteral("\\$"));
    e.replace(u'[', QStringLiteral("\\["));
    e.replace(u']', QStringLiteral("\\]"));
    return u'"' + e + u'"';
}

QString fixed(double v) { return QString::number(v, 'f', 6); }
QString integer(double v) { return QString::number(qint64(std::llround(v))); }

QString items(const QStringList &l)
{
    QString out;
    for (const QString &i : l)
        out += u' ' + quoted(i);
    return out;
}

} // namespace

QString formatParam(const ParamInfo &p)
{
    if (!p.descriptorOverride.isEmpty())
        return p.descriptorOverride;
    QString out = quoted(p.name) + u' ' + quoted(p.label) + u' ' + paramTypeName(p.type);
    switch (p.type) {
    case OBC_PARAM_FLOAT:
        return out + u' ' + fixed(p.def) + u' ' + fixed(p.min) + u' ' + fixed(p.max);
    case OBC_PARAM_SLIDER_FLOAT:
        return out + u' ' + fixed(p.def) + u' ' + fixed(p.min) + u' ' + fixed(p.max) + u' ' + QString::number(p.width);
    case OBC_PARAM_INT:
    case OBC_PARAM_BOOL:
    case OBC_PARAM_SLIDER_INT:
        // The engine prints these with two spaces after the type (P§11.3).
        return out + u' ' + u' ' + integer(p.def) + u' ' + integer(p.min) + u' ' + integer(p.max);
    case OBC_PARAM_RADIO:
    case OBC_PARAM_HLIST:
        return out + u' ' + integer(p.def) + items(p.items);
    case OBC_PARAM_LIST:
    case OBC_PARAM_DROPDOWN:
    case OBC_PARAM_STORED_DROPDOWN:
        return out + u' ' + integer(p.def) + u' ' + QString::number(p.width) + u' ' + QString::number(p.height) + items(p.items);
    case OBC_PARAM_COLOR: {
        auto byte = [](float c) { return quint32(std::lround(std::clamp(double(c), 0.0, 1.0) * 255.0)); };
        const quint32 packed = byte(p.defColor[0]) | (byte(p.defColor[1]) << 8) | (byte(p.defColor[2]) << 16) | (byte(p.defColor[3]) << 24);
        return out + u' ' + QString::number(packed) + QStringLiteral(" 0 0");
    }
    case OBC_PARAM_STRING:
        return out + u' ' + quoted(p.defText) + u' ' + QString::number(p.width) + u' ' + QString::number(p.maxLength) + u' ' + quoted(p.charset);
    case OBC_PARAM_TEXT:
        return out + u' ' + quoted(p.defText) + u' ' + QString::number(p.width) + u' ' + QString::number(p.height);
    case OBC_PARAM_IMAGE:
    case OBC_PARAM_CONTAINER:
    case OBC_PARAM_FONT:
    case OBC_PARAM_STORED_FONT:
    case OBC_PARAM_DIRECTORY:
        return out + u' ' + quoted(p.defText);
    case OBC_PARAM_FILE:
        return out + u' ' + quoted(p.defText) + u' ' + quoted(p.charset) + u' ' + quoted(p.filter);
    case OBC_PARAM_STORED_FILE: // ABI 1.7 (PB4H§0): an empty string, the default directory, the filter
        return out + QStringLiteral(" \"\" ") + quoted(p.defText) + u' ' + quoted(p.filter);
    default:
        return out;
    }
}

QString ClassRecord::descriptorText() const
{
    if (flags & OBC_CLASS_NO_DESCRIPTOR)
        return {};
    QStringList entries;
    for (const ParamInfo &p : params)
        if (p.inDescriptor())
            entries << QStringLiteral("{ ") + formatParam(p) + QStringLiteral(" }");
    return entries.join(u' ');
}

QString ClassRecord::catalogId() const
{
    switch (kind) {
    case OBC_KIND_GEOMETRY: return QStringLiteral("BUILT_IN*GEOM*") + name;
    case OBC_KIND_CONTAINER_FUNCTION:
    case OBC_KIND_SCENE_FUNCTION: return QStringLiteral("BUILT_IN*FUNCTION*") + name;
    case OBC_KIND_SHADER: return QStringLiteral("BUILT_IN*SHADER*") + name;
    default: return QStringLiteral("BUILT_IN*%1*").arg(kindName(kind)) + name;
    }
}

} // namespace obc::pluginhost
