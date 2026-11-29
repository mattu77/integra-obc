// Tokenizer for engine reply payloads (Tcl-like lists).
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

namespace obc {

// One token of an engine reply.
//
//  - Word:   a bare word, e.g. `EDITOR*3`, `#4114`, `0x1B`
//  - Quoted: a double-quoted string, quotes removed and \" \\ unescaped
//  - List:   a brace group `{ ... }`; `text` keeps the raw inner text
//            (Tcl semantics: braces quote literally), `items` holds the
//            recursively tokenized contents.
struct ReplyValue {
    enum class Kind { Word, Quoted, List };

    Kind kind = Kind::Word;
    QString text;
    QList<ReplyValue> items;
    bool complete = true; // false if the input ended before the closing brace/quote

    bool isList() const { return kind == Kind::List; }
    bool isEmpty() const { return text.isEmpty() && items.isEmpty(); }
    qsizetype size() const { return items.size(); }

    // Safe element access: returns an empty Word value when out of range.
    const ReplyValue &at(qsizetype i) const;
    const ReplyValue &operator[](qsizetype i) const { return at(i); }

    // String view of the value. For lists this is the raw inner text with
    // surrounding whitespace trimmed (so `{Go Off Air}` -> "Go Off Air").
    QString toString() const;
    int toInt(bool *ok = nullptr) const;
    double toDouble(bool *ok = nullptr) const;

    // Child items as strings (for lists); for scalars a one-element list.
    QStringList toStringList() const;

    static ReplyValue word(const QString &s);
    static ReplyValue quoted(const QString &s);
    static ReplyValue list(const QList<ReplyValue> &items, const QString &raw);

    bool operator==(const ReplyValue &o) const;
};

class ReplyParser
{
public:
    // Tokenize a whole payload into its top-level values.
    // `complete` is set to false if any brace group or quote was left open
    // (e.g. a truncated reply); everything up to the end is still returned.
    static QList<ReplyValue> parse(QStringView input, bool *complete = nullptr);

    // Top-level values as strings (see ReplyValue::toString()).
    static QStringList words(QStringView input);

    // Quote an argument for sending: bare if it is safe, else "..." with \" escaped.
    static QString quote(const QString &arg);
};

// Parsed `ERROR <command echo> : reason` payload.
struct EngineError {
    QString command; // echoed command (trimmed)
    QString reason;

    static std::optional<EngineError> parse(QStringView payload);
};

} // namespace obc
