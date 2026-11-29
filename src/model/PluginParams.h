// Generated plugin editors (specs/protocol/property-commands.md §11): the
// escaped reply tokenizer (§1.6), the PARAMETER descriptor grammar (§11.3),
// the instance DATA grammar with the ENABLED / SHOW / UPDATE flags (§11.4 as
// corrected by specs/script/sg.md VSG§2.1), the script kinds of VSG§1.1,
// and the SET / INVOKE wire forms per parameter type (§11.5, §11.6).
// Pure functions, no I/O.
#pragma once

#include "PropertyValues.h"
#include "engine/ReplyParser.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace obc::plugin {

// Tokenizer for GET_WITH_ESCAPED_CHARS replies: quoted strings with backslash
// escapes (any "\x" stands for x: \" \\ \{ \} and also \[ \] were seen), brace
// groups whose nesting ignores escaped and quoted braces, and bare words.
// Real newlines inside quotes are kept.
QList<ReplyValue> parseEscaped(QStringView input);

enum class ParamType {
    Float,
    Int,
    Bool,
    Color,
    Radio,
    String,
    Text,
    Info,
    PushButton,
    Container,
    Image,
    Font,
    File,
    List,
    Dropdown,
    SliderFloat,
    SliderInt,  // scripts (VSG§1.1); not seen in 5.3's plugin catalogue
    HList,      // the script kinds of VSG§1.1 from here on
    Label,      // INFO_MESSAGE
    Separator,
    Spacer,
    Dir,
    Unsupported // LABEL, DATA, SUBSTANCE, IMAGE_EX, unknown
};
QString paramTypeName(ParamType t);
ParamType paramTypeFromName(const QString &name);

// One `{ "<name>" "<label>" <TYPE> … }` entry of PARAMETER / DYNAMIC_PARAMETER.
struct ParamDescriptor {
    QString name;
    QString rawLabel;  // as sent, with the indentation spaces
    QString typeName;  // e.g. "FLOAT", "SLIDER_INT", "HLIST"
    ParamType type = ParamType::Unsupported;
    // FLOAT / INT / SLIDER_*: default, min, max (+ width for sliders)
    double defNumber = 0, min = 0, max = 0;
    int width = 0, height = 0;
    bool hasNumericDefault = false;
    // BOOL default
    bool defBool = false;
    // COLOR packed default (P§1.4)
    quint64 packedDefault = 0;
    // RADIO / LIST / DROPDOWN / HLIST: default index and entries
    int defIndex = 0;
    QStringList items;
    QString separator;        // HLIST column separator (VSG§5)
    // STRING / TEXT / CONTAINER / IMAGE / FONT / INFO / FILE / DIR default
    // text; INFO_MESSAGE: its text. width/height: LIST, HLIST, TEXT,
    // INFO_MESSAGE px, STRING / DROPDOWN chars; height = SPACER px.
    QString defText;
    int maxLength = 0;        // STRING
    QString allowedChars;     // STRING character class ("A-Za-z0-9", empty = any)
    QString filePath, fileFilter; // FILE: "<file>" "<path>" "<filter>" (P§11.3 [I], VSG-Q3); defText = file
    QStringList rawArgs;      // everything after the type (kept for unsupported types)

    QString label() const { return pv::labelText(rawLabel); }
    int indentSpaces() const { return pv::labelIndentSpaces(rawLabel); }
    bool isValueType() const
    {
        return type != ParamType::Info && type != ParamType::PushButton && type != ParamType::Separator && type != ParamType::Spacer
               && type != ParamType::Unsupported;
    }
    // Index-valued kinds (SET <index>, clamped to the entries).
    bool isIndexType() const
    {
        return type == ParamType::Radio || type == ParamType::List || type == ParamType::Dropdown || type == ParamType::HList;
    }
    bool hasDefault() const;   // drives the blue label / reset
    QVariant defaultValue() const; // in the value representation of ParamState::value
};

QList<ParamDescriptor> parseDescriptors(QStringView payload);
ParamDescriptor parseDescriptor(const ReplyValue &entry);

// One `{ … }` entry of `<instance>*DATA GET_WITH_ESCAPED_CHARS`.
struct ParamState {
    enum class Shape { Value, Button, Info, Unknown };
    Shape shape = Shape::Unknown;
    QString text;          // the value token (unescaped string or number text)
    QList<double> numbers; // numeric tokens of the value (4 for a COLOR)
    bool show = true;
    bool enabled = true;
    bool update = true;
    bool hasInlineDescriptor = false;
    ParamDescriptor inlineDescriptor; // the current descriptor of a changed entry (P§11.2, VSG§2.1)

    // Value as the editor shows it for `d`: double (FLOAT/INT/sliders),
    // bool, int index (RADIO/LIST/DROPDOWN), pv::Rgba as QList<double>
    // {r,g,b,a} (COLOR), QString (strings, references).
    QVariant value(const ParamDescriptor &d) const;
};

QList<ParamState> parseData(QStringView payload);
ParamState parseDataEntry(const ReplyValue &entry);
// `PLUGIN_EDITOR RECOMPUTE_PARAMETER <name>{ … }` (the engine command text
// without "COMMAND", VSG§2.1): the name and its DATA entry.
bool parseRecomputeParameter(const QString &command, QString *name, ParamState *state);

// SET wire form (without the "-1 ") for a value in the representation of
// ParamState::value. Empty when the type is not settable.
QString setCommand(const QString &instance, const ParamDescriptor &d, const QVariant &value);
// Push buttons are invoked, never SET (P§11.6).
QString invokeCommand(const QString &instance, const ParamDescriptor &d);

// Class-level reads (cached per plugin id) and instance reads (§11.2).
QString guiTypeGet(const QString &pluginId);      // BUILT_IN*GEOM*Rectangle*GUI_TYPE GET
QString tabsGet(const QString &pluginId);
QString parameterGet(const QString &pluginId);    // …*PARAMETER GET_WITH_ESCAPED_CHARS
QString displayNameGet(const QString &pluginId);  // @…*DISPLAY_NAME GET
QString dataGet(const QString &instance);         // #c*GEOM*DATA GET_WITH_ESCAPED_CHARS
QString dynamicParameterGet(const QString &instance);
QString activeGet(const QString &instance);
QString recomputeStatus(const QString &instance); // #c*FUNCTION*X RECOMPUTE_STATUS

// Chooses the descriptor list for a DATA reply: DYNAMIC_PARAMETER when its
// entry count matches DATA, else the class PARAMETER (P§11.2).
const QList<ParamDescriptor> &chooseDescriptors(const QList<ParamDescriptor> &classParams,
                                                const QList<ParamDescriptor> &dynamicParams, int dataCount);

// Client-side STRING rules (P§11.5): maximum length and the allowed-character
// class. Returns the filtered text.
QString filterString(const ParamDescriptor &d, const QString &text);

} // namespace obc::plugin
