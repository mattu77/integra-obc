#include "ReplyParser.h"

namespace obc {

namespace {

bool isSpace(QChar c)
{
    return c == u' ' || c == u'\t' || c == u'\n' || c == u'\r' || c == u'\f' || c == u'\v';
}

class Tokenizer
{
public:
    explicit Tokenizer(QStringView in) : m_in(in) {}

    QList<ReplyValue> run(bool &complete)
    {
        QList<ReplyValue> out;
        complete = true;
        for (;;) {
            skipSpace();
            if (atEnd())
                break;
            const QChar c = m_in[m_pos];
            if (c == u'{') {
                out.append(readBraced(complete));
            } else if (c == u'"') {
                out.append(readQuoted(complete));
            } else if (c == u'}') {
                // Stray closing brace: keep it as a word so nothing is lost.
                ++m_pos;
                out.append(ReplyValue::word(QStringLiteral("}")));
            } else {
                out.append(readWord());
            }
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

    ReplyValue readBraced(bool &complete)
    {
        Q_ASSERT(m_in[m_pos] == u'{');
        ++m_pos;
        const qsizetype start = m_pos;
        int depth = 1;
        while (!atEnd()) {
            const QChar c = m_in[m_pos];
            if (c == u'\\' && m_pos + 1 < m_in.size()) {
                m_pos += 2; // escaped char never changes nesting
                continue;
            }
            if (c == u'{') {
                ++depth;
            } else if (c == u'}') {
                if (--depth == 0)
                    break;
            }
            ++m_pos;
        }
        const QStringView inner = m_in.mid(start, m_pos - start);
        bool innerComplete = true;
        ReplyValue v = ReplyValue::list(ReplyParser::parse(inner, &innerComplete), inner.toString());
        if (atEnd()) {
            v.complete = false;
            complete = false;
        } else {
            ++m_pos; // closing brace
        }
        if (!innerComplete) {
            v.complete = false;
            complete = false;
        }
        return v;
    }

    ReplyValue readQuoted(bool &complete)
    {
        Q_ASSERT(m_in[m_pos] == u'"');
        ++m_pos;
        QString s;
        bool closed = false;
        while (!atEnd()) {
            const QChar c = m_in[m_pos];
            if (c == u'\\' && m_pos + 1 < m_in.size()) {
                const QChar n = m_in[m_pos + 1];
                if (n == u'"' || n == u'\\') {
                    s.append(n);
                    m_pos += 2;
                    continue;
                }
                s.append(c);
                ++m_pos;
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
        if (!closed) {
            v.complete = false;
            complete = false;
        }
        return v;
    }

    ReplyValue readWord()
    {
        const qsizetype start = m_pos;
        while (!atEnd()) {
            const QChar c = m_in[m_pos];
            // A brace ends a bare word: `}{` and `a{b` both split.
            if (isSpace(c) || c == u'{' || c == u'}')
                break;
            ++m_pos;
        }
        return ReplyValue::word(m_in.mid(start, m_pos - start).toString());
    }

    QStringView m_in;
    qsizetype m_pos = 0;
};

} // namespace

const ReplyValue &ReplyValue::at(qsizetype i) const
{
    static const ReplyValue empty;
    if (i < 0 || i >= items.size())
        return empty;
    return items[i];
}

QString ReplyValue::toString() const
{
    if (kind == Kind::List)
        return text.trimmed();
    return text;
}

int ReplyValue::toInt(bool *ok) const
{
    return toString().toInt(ok);
}

double ReplyValue::toDouble(bool *ok) const
{
    return toString().toDouble(ok);
}

QStringList ReplyValue::toStringList() const
{
    if (kind != Kind::List)
        return {text};
    QStringList out;
    out.reserve(items.size());
    for (const ReplyValue &v : items)
        out.append(v.toString());
    return out;
}

ReplyValue ReplyValue::word(const QString &s)
{
    ReplyValue v;
    v.kind = Kind::Word;
    v.text = s;
    return v;
}

ReplyValue ReplyValue::quoted(const QString &s)
{
    ReplyValue v;
    v.kind = Kind::Quoted;
    v.text = s;
    return v;
}

ReplyValue ReplyValue::list(const QList<ReplyValue> &items, const QString &raw)
{
    ReplyValue v;
    v.kind = Kind::List;
    v.items = items;
    v.text = raw;
    return v;
}

bool ReplyValue::operator==(const ReplyValue &o) const
{
    if (kind != o.kind)
        return false;
    if (kind == Kind::List)
        return items == o.items;
    return text == o.text;
}

QList<ReplyValue> ReplyParser::parse(QStringView input, bool *complete)
{
    bool c = true;
    Tokenizer t(input);
    QList<ReplyValue> out = t.run(c);
    if (complete)
        *complete = c;
    return out;
}

QStringList ReplyParser::words(QStringView input)
{
    QStringList out;
    const QList<ReplyValue> values = parse(input);
    out.reserve(values.size());
    for (const ReplyValue &v : values)
        out.append(v.toString());
    return out;
}

QString ReplyParser::quote(const QString &arg)
{
    bool needs = arg.isEmpty();
    for (QChar c : arg) {
        if (isSpace(c) || c == u'"' || c == u'{' || c == u'}' || c == u'\\') {
            needs = true;
            break;
        }
    }
    if (!needs)
        return arg;
    QString s = arg;
    s.replace(u'\\', QStringLiteral("\\\\"));
    s.replace(u'"', QStringLiteral("\\\""));
    return u'"' + s + u'"';
}

std::optional<EngineError> EngineError::parse(QStringView payload)
{
    // Observed: `ERROR <FOOBAR GET > : invalid command FOOBAR`
    static const QString kPrefix = QStringLiteral("ERROR");
    if (!payload.startsWith(kPrefix))
        return std::nullopt;
    QStringView rest = payload.mid(kPrefix.size());
    if (!rest.isEmpty() && !isSpace(rest.front()))
        return std::nullopt; // e.g. ERRORS_COUNT ... is not an error reply
    rest = rest.trimmed();

    EngineError e;
    if (rest.startsWith(u'<')) {
        const qsizetype sep = rest.indexOf(QStringLiteral("> :"));
        if (sep >= 0) {
            e.command = rest.mid(1, sep - 1).trimmed().toString();
            e.reason = rest.mid(sep + 3).trimmed().toString();
            return e;
        }
        const qsizetype close = rest.lastIndexOf(u'>');
        if (close > 0) {
            e.command = rest.mid(1, close - 1).trimmed().toString();
            e.reason = rest.mid(close + 1).trimmed().toString();
            if (e.reason.startsWith(u':'))
                e.reason = e.reason.mid(1).trimmed();
            return e;
        }
    }
    e.reason = rest.toString();
    return e;
}

} // namespace obc
