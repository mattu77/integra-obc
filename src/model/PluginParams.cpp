#include "PluginParams.h"

#include <QRegularExpression>

#include <cmath>

namespace obc::plugin {

namespace {

bool isSpace(QChar c)
{
    return c == u' ' || c == u'\t' || c == u'\n' || c == u'\r' || c == u'\f' || c == u'\v';
}

class EscTokenizer
{
public:
    explicit EscTokenizer(QStringView in) : m_in(in) {}

    QList<ReplyValue> run()
    {
        QList<ReplyValue> out;
        for (;;) {
            skipSpace();
            if (atEnd())
                break;
            const QChar c = m_in[m_pos];
            if (c == u'{')
                out.append(braced());
            else if (c == u'"')
                out.append(quoted());
            else if (c == u'}')
                ++m_pos; // stray closing brace: ignore
            else
                out.append(word());
        }
        return out;
    }

private:
    bool atEnd() const { return m_pos >= m_in.size(); }
    void skipSpace()
    {
        while (!atEnd() && isSpace(m_in[m_pos]))
            ++m_pos;
    }

    ReplyValue braced()
    {
        ++m_pos; // '{'
        const qsizetype start = m_pos;
        int depth = 1;
        bool inQuote = false;
        while (!atEnd()) {
            const QChar c = m_in[m_pos];
            if (c == u'\\' && m_pos + 1 < m_in.size()) {
                m_pos += 2; // escaped character never counts
                continue;
            }
            if (c == u'"') {
                inQuote = !inQuote;
            } else if (!inQuote && c == u'{') {
                ++depth;
            } else if (!inQuote && c == u'}') {
                if (--depth == 0)
                    break;
            }
            ++m_pos;
        }
        const QStringView inner = m_in.mid(start, m_pos - start);
        ReplyValue v = ReplyValue::list(EscTokenizer(inner).run(), inner.toString());
        if (atEnd())
            v.complete = false;
        else
            ++m_pos; // '}'
        return v;
    }

    ReplyValue quoted()
    {
        ++m_pos; // '"'
        QString s;
        bool closed = false;
        while (!atEnd()) {
            const QChar c = m_in[m_pos];
            if (c == u'\\' && m_pos + 1 < m_in.size()) {
                s.append(m_in[m_pos + 1]);
                m_pos += 2;
                continue;
            }
            if (c == u'"') {
                ++m_pos;
                closed = true;
                break;
            }
            s.append(c);
            ++m_pos;
        }
        ReplyValue v = ReplyValue::quoted(s);
        v.complete = closed;
        return v;
    }

    ReplyValue word()
    {
        QString s;
        while (!atEnd()) {
            const QChar c = m_in[m_pos];
            if (isSpace(c) || c == u'{' || c == u'}' || c == u'"')
                break;
            if (c == u'\\' && m_pos + 1 < m_in.size()) {
                s.append(m_in[m_pos + 1]);
                m_pos += 2;
                continue;
            }
            s.append(c);
            ++m_pos;
        }
        return ReplyValue::word(s);
    }

    QStringView m_in;
    qsizetype m_pos = 0;
};

double toNum(const ReplyValue &v, bool *ok = nullptr)
{
    const auto d = pv::parseNumber(v.toString());
    if (ok)
        *ok = d.has_value();
    return d.value_or(0.0);
}

bool isNumberToken(const ReplyValue &v)
{
    return v.kind == ReplyValue::Kind::Word && pv::parseNumber(v.text).has_value();
}

} // namespace

QList<ReplyValue> parseEscaped(QStringView input)
{
    return EscTokenizer(input).run();
}

QString paramTypeName(ParamType t)
{
    switch (t) {
    case ParamType::Float: return QStringLiteral("FLOAT");
    case ParamType::Int: return QStringLiteral("INT");
    case ParamType::Bool: return QStringLiteral("BOOL");
    case ParamType::Color: return QStringLiteral("COLOR");
    case ParamType::Radio: return QStringLiteral("RADIO");
    case ParamType::String: return QStringLiteral("STRING");
    case ParamType::Text: return QStringLiteral("TEXT");
    case ParamType::Info: return QStringLiteral("INFO");
    case ParamType::PushButton: return QStringLiteral("PUSHBUTTON");
    case ParamType::Container: return QStringLiteral("CONTAINER");
    case ParamType::Image: return QStringLiteral("IMAGE");
    case ParamType::Font: return QStringLiteral("FONT");
    case ParamType::File: return QStringLiteral("FILE");
    case ParamType::List: return QStringLiteral("LIST");
    case ParamType::Dropdown: return QStringLiteral("DROPDOWN");
    case ParamType::SliderFloat: return QStringLiteral("SLIDER_FLOAT");
    case ParamType::SliderInt: return QStringLiteral("SLIDER_INT");
    case ParamType::HList: return QStringLiteral("HLIST");
    case ParamType::Label: return QStringLiteral("INFO_MESSAGE");
    case ParamType::Separator: return QStringLiteral("SEPARATOR");
    case ParamType::Spacer: return QStringLiteral("SPACER");
    case ParamType::Dir: return QStringLiteral("DIR");
    case ParamType::Unsupported: break;
    }
    return QStringLiteral("UNSUPPORTED");
}

ParamType paramTypeFromName(const QString &name)
{
    static const QHash<QString, ParamType> map = {
        {QStringLiteral("FLOAT"), ParamType::Float},
        {QStringLiteral("INT"), ParamType::Int},
        {QStringLiteral("BOOL"), ParamType::Bool},
        {QStringLiteral("COLOR"), ParamType::Color},
        {QStringLiteral("RADIO"), ParamType::Radio},
        {QStringLiteral("STRING"), ParamType::String},
        {QStringLiteral("TEXT"), ParamType::Text},
        {QStringLiteral("INFO"), ParamType::Info},
        {QStringLiteral("PUSHBUTTON"), ParamType::PushButton},
        {QStringLiteral("CONTAINER"), ParamType::Container},
        {QStringLiteral("IMAGE"), ParamType::Image},
        {QStringLiteral("FONT"), ParamType::Font},
        {QStringLiteral("FILE"), ParamType::File},
        {QStringLiteral("LIST"), ParamType::List},
        {QStringLiteral("DROPDOWN"), ParamType::Dropdown},
        {QStringLiteral("SLIDER_FLOAT"), ParamType::SliderFloat},
        {QStringLiteral("SLIDER_INT"), ParamType::SliderInt},
        {QStringLiteral("HLIST"), ParamType::HList},
        {QStringLiteral("INFO_MESSAGE"), ParamType::Label},
        {QStringLiteral("SEPARATOR"), ParamType::Separator},
        {QStringLiteral("SPACER"), ParamType::Spacer},
        {QStringLiteral("DIR"), ParamType::Dir},
    };
    return map.value(name, ParamType::Unsupported);
}

bool ParamDescriptor::hasDefault() const
{
    switch (type) {
    case ParamType::Float:
    case ParamType::Int:
    case ParamType::SliderFloat:
    case ParamType::SliderInt:
        return hasNumericDefault;
    case ParamType::Bool:
    case ParamType::Color:
    case ParamType::Radio:
    case ParamType::String:
    case ParamType::Text:
    case ParamType::Container:
    case ParamType::Image:
    case ParamType::Font:
        return true;
    default:
        return false;
    }
}

QVariant ParamDescriptor::defaultValue() const
{
    switch (type) {
    case ParamType::Float:
    case ParamType::SliderFloat:
        return defNumber;
    case ParamType::Int:
    case ParamType::SliderInt:
        return double(std::llround(defNumber));
    case ParamType::Bool:
        return defBool;
    case ParamType::Color: {
        const pv::Rgba c = pv::fromPacked(packedDefault);
        return QVariant::fromValue(QList<double>{c.r, c.g, c.b, c.a});
    }
    case ParamType::Radio:
    case ParamType::List:
    case ParamType::Dropdown:
    case ParamType::HList:
        return defIndex;
    case ParamType::Dir:
    case ParamType::Label:
        return defText;
    case ParamType::String:
    case ParamType::Text:
    case ParamType::Container:
    case ParamType::Image:
    case ParamType::Font:
    case ParamType::File:
        return defText;
    default:
        return {};
    }
}

ParamDescriptor parseDescriptor(const ReplyValue &entry)
{
    ParamDescriptor d;
    const QList<ReplyValue> &it = entry.items;
    if (it.size() < 3)
        return d;
    d.name = it[0].toString();
    d.rawLabel = it[1].toString();
    d.typeName = it[2].toString();
    d.type = paramTypeFromName(d.typeName);
    for (qsizetype i = 3; i < it.size(); ++i)
        d.rawArgs << it[i].toString();
    const QStringList &a = d.rawArgs;
    auto number = [&a](int i, bool *ok = nullptr) {
        const auto v = pv::parseNumber(a.value(i));
        if (ok)
            *ok = v.has_value();
        return v.value_or(0.0);
    };
    switch (d.type) {
    case ParamType::Float:
    case ParamType::Int:
    case ParamType::SliderFloat:
    case ParamType::SliderInt: {
        bool ok = false;
        d.defNumber = number(0, &ok);
        d.hasNumericDefault = ok;
        d.min = a.size() > 1 ? number(1) : -1e30;
        d.max = a.size() > 2 ? number(2) : 1e30;
        if (d.min > d.max)
            std::swap(d.min, d.max);
        d.width = int(number(3));
        break;
    }
    case ParamType::Bool:
        d.defBool = number(0) != 0;
        break;
    case ParamType::Color:
        d.packedDefault = quint64(std::llround(number(0)));
        break;
    case ParamType::Radio:
        d.defIndex = int(number(0));
        d.items = a.mid(1);
        break;
    case ParamType::List:
    case ParamType::Dropdown:
        d.defIndex = int(number(0));
        d.width = int(number(1));
        d.height = int(number(2));
        d.items = a.mid(3);
        break;
    case ParamType::String:
        d.defText = a.value(0);
        d.width = int(number(1));
        d.maxLength = int(number(2));
        d.allowedChars = a.value(3);
        break;
    case ParamType::Text:
        d.defText = a.value(0);
        d.width = int(number(1));
        d.height = int(number(2));
        break;
    case ParamType::Info:
    case ParamType::Container:
    case ParamType::Image:
    case ParamType::Font:
        d.defText = a.value(0);
        break;
    case ParamType::File:
        // Seen on a plugin: "MaterialTable.dmt" "." "*.dmt" -> file, path,
        // filter ([I]); OBC's script host writes the same order (VSG-Q3).
        d.defText = a.value(0);
        d.filePath = a.value(1);
        d.fileFilter = a.value(2);
        break;
    case ParamType::HList:
        d.defIndex = int(number(0));
        d.separator = a.value(1);
        d.width = int(number(2));
        d.height = int(number(3));
        d.items = a.mid(4);
        break;
    case ParamType::Label:
        d.defText = a.value(0);
        d.width = int(number(1));
        d.height = int(number(2));
        break;
    case ParamType::Spacer:
        d.height = int(number(0));
        break;
    case ParamType::Dir:
        d.defText = a.value(0);
        break;
    case ParamType::PushButton:
    case ParamType::Separator:
    case ParamType::Unsupported:
        break;
    }
    return d;
}

QList<ParamDescriptor> parseDescriptors(QStringView payload)
{
    QList<ParamDescriptor> out;
    for (const ReplyValue &e : parseEscaped(payload))
        if (e.isList())
            out.append(parseDescriptor(e));
    return out;
}

ParamState parseDataEntry(const ReplyValue &e)
{
    // { <value> <ENABLED> <SHOW> <UPDATE> [{ <descriptor> }] }, { - <ENABLED> <SHOW> }
    // and { {} <SHOW> } (VSG§2.1, measured on scripts whose calls name the
    // flag they change; P§11.4's SHOW-first order was a guess from plugins
    // and is replaced for plugin pages too, VSG-Q1).
    ParamState s;
    QList<ReplyValue> items = e.items;
    // A changed entry carries its current descriptor as a trailing group.
    if (!items.isEmpty() && items.last().isList() && items.size() >= 5) {
        s.hasInlineDescriptor = true;
        s.inlineDescriptor = parseDescriptor(items.last());
        items.removeLast();
    }
    auto flag = [&items](qsizetype i, bool def) {
        if (i < 0 || i >= items.size())
            return def;
        return items[i].toString() != QLatin1String("0");
    };
    if (items.isEmpty())
        return s;
    const ReplyValue &first = items.first();
    if (first.isList() && first.items.isEmpty() && items.size() <= 2) {
        // INFO: { {} <SHOW> }
        s.shape = ParamState::Shape::Info;
        s.show = flag(1, true);
    } else if (first.kind == ReplyValue::Kind::Word && first.text == QLatin1String("-")) {
        // PUSHBUTTON, SEPARATOR, SPACER: { - <ENABLED> <SHOW> }
        s.shape = ParamState::Shape::Button;
        s.enabled = flag(1, true);
        s.show = flag(2, true);
    } else if (items.size() >= 7 && isNumberToken(items[0]) && isNumberToken(items[1]) && isNumberToken(items[2])
               && isNumberToken(items[3])) {
        // COLOR: 4 floats, then the flags.
        s.shape = ParamState::Shape::Value;
        for (int i = 0; i < 4; ++i)
            s.numbers << toNum(items[i]);
        QStringList t;
        for (int i = 0; i < 4; ++i)
            t << items[i].toString();
        s.text = t.join(u' ');
        s.enabled = flag(4, true);
        s.show = flag(5, true);
        s.update = flag(6, true);
    } else {
        s.shape = ParamState::Shape::Value;
        s.text = first.isList() ? first.text : first.toString();
        bool ok = false;
        const double n = toNum(first, &ok);
        if (ok && first.kind == ReplyValue::Kind::Word)
            s.numbers << n;
        s.enabled = flag(1, true);
        s.show = flag(2, true);
        s.update = flag(3, true);
    }
    return s;
}

QList<ParamState> parseData(QStringView payload)
{
    QList<ParamState> out;
    for (const ReplyValue &e : parseEscaped(payload))
        if (e.isList())
            out.append(parseDataEntry(e));
    return out;
}

bool parseRecomputeParameter(const QString &command, QString *name, ParamState *state)
{
    static const QString head = QStringLiteral("PLUGIN_EDITOR RECOMPUTE_PARAMETER ");
    const QString t = command.trimmed();
    if (!t.startsWith(head))
        return false;
    const QString rest = t.mid(head.size());
    const qsizetype brace = rest.indexOf(u'{');
    if (brace <= 0)
        return false;
    const QList<ReplyValue> v = parseEscaped(QStringView(rest).mid(brace));
    if (v.isEmpty() || !v.first().isList())
        return false;
    *name = rest.left(brace);
    *state = parseDataEntry(v.first());
    return true;
}

QVariant ParamState::value(const ParamDescriptor &d) const
{
    switch (d.type) {
    case ParamType::Float:
    case ParamType::SliderFloat:
    case ParamType::Int:
    case ParamType::SliderInt:
        return numbers.isEmpty() ? QVariant() : QVariant(numbers.first());
    case ParamType::Bool:
        return text.trimmed() != QLatin1String("0") && !text.trimmed().isEmpty();
    case ParamType::Radio:
    case ParamType::List:
    case ParamType::Dropdown:
    case ParamType::HList:
        return numbers.isEmpty() ? QVariant(0) : QVariant(int(numbers.first()));
    case ParamType::Color:
        if (numbers.size() >= 4)
            return QVariant::fromValue(numbers.mid(0, 4));
        return {};
    case ParamType::String:
    case ParamType::Text:
    case ParamType::File:
    case ParamType::Dir:
    case ParamType::Label:
    case ParamType::Container:
    case ParamType::Image:
    case ParamType::Font:
        return text;
    default:
        return {};
    }
}

QString setCommand(const QString &instance, const ParamDescriptor &d, const QVariant &value)
{
    const QString loc = instance + u'*' + d.name;
    switch (d.type) {
    case ParamType::Float:
    case ParamType::SliderFloat: {
        double v = value.toDouble();
        v = std::clamp(v, d.min, d.max); // the engine clamps too; keep the UI honest
        return loc + QStringLiteral(" SET ") + pv::num(v);
    }
    case ParamType::Int:
    case ParamType::SliderInt: {
        double v = std::round(value.toDouble());
        v = std::clamp(v, d.min, d.max);
        return loc + QStringLiteral(" SET ") + pv::num(v);
    }
    case ParamType::Bool:
        return loc + QStringLiteral(" SET ") + (value.toBool() ? u'1' : u'0');
    case ParamType::Radio:
    case ParamType::List:
    case ParamType::Dropdown:
    case ParamType::HList: {
        // Plugin RADIO (and LIST/DROPDOWN [I]) take the 0-based index (P§1.3);
        // scripts clamp them to the entries (VSG§1.2).
        int i = value.toInt();
        if (!d.items.isEmpty())
            i = std::clamp(i, 0, int(d.items.size()) - 1);
        return loc + QStringLiteral(" SET ") + QString::number(std::max(i, 0));
    }
    case ParamType::Color: {
        const QList<double> c = value.value<QList<double>>();
        if (c.size() < 3)
            return {};
        return loc + QStringLiteral(" SET ") + pv::byteColorArgs({c[0], c[1], c[2], c.value(3, 1.0)});
    }
    case ParamType::String:
    case ParamType::Text:
    case ParamType::File:
    case ParamType::Dir:
        return pv::rawStringSet(loc, value.toString());
    case ParamType::Container:
    case ParamType::Image:
    case ParamType::Font:
        // "#10843" / "<uuid>"; empty = bare SET (clears the reference).
        return pv::rawStringSet(loc, value.toString().trimmed());
    default:
        return {};
    }
}

QString invokeCommand(const QString &instance, const ParamDescriptor &d)
{
    if (d.type != ParamType::PushButton)
        return {};
    return instance + u'*' + d.name + QStringLiteral(" INVOKE");
}

QString guiTypeGet(const QString &pluginId)
{
    return pluginId + QStringLiteral("*GUI_TYPE GET");
}

QString tabsGet(const QString &pluginId)
{
    return pluginId + QStringLiteral("*TABS GET");
}

QString parameterGet(const QString &pluginId)
{
    return pluginId + QStringLiteral("*PARAMETER GET_WITH_ESCAPED_CHARS");
}

QString displayNameGet(const QString &pluginId)
{
    return u'@' + pluginId + QStringLiteral("*DISPLAY_NAME GET");
}

QString dataGet(const QString &instance)
{
    return instance + QStringLiteral("*DATA GET_WITH_ESCAPED_CHARS");
}

QString dynamicParameterGet(const QString &instance)
{
    return instance + QStringLiteral("*DYNAMIC_PARAMETER GET_WITH_ESCAPED_CHARS");
}

QString activeGet(const QString &instance)
{
    return instance + QStringLiteral("*ACTIVE GET");
}

QString recomputeStatus(const QString &instance)
{
    return instance + QStringLiteral(" RECOMPUTE_STATUS");
}

const QList<ParamDescriptor> &chooseDescriptors(const QList<ParamDescriptor> &classParams,
                                                const QList<ParamDescriptor> &dynamicParams, int dataCount)
{
    if (!dynamicParams.isEmpty() && dynamicParams.size() == dataCount)
        return dynamicParams;
    return classParams;
}

QString filterString(const ParamDescriptor &d, const QString &textIn)
{
    QString text = textIn;
    text.remove(QChar(0));
    if (!d.allowedChars.isEmpty()) {
        // The allowed set is a character class body ("A-Za-z0-9._-", with
        // "\[" "\]" escapes). Use it as a regex class; if it is not a valid
        // class, do not filter.
        const QRegularExpression re(QStringLiteral("^[") + d.allowedChars + QStringLiteral("]$"));
        if (re.isValid()) {
            QString kept;
            for (QChar c : text)
                if (re.match(QString(c)).hasMatch())
                    kept.append(c);
            text = kept;
        }
    }
    if (d.maxLength > 0 && text.size() > d.maxLength)
        text.truncate(d.maxLength);
    return text;
}

} // namespace obc::plugin
