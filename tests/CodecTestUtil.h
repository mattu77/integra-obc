// Helpers shared by the codec tests (tst_codec_*.cpp): vector paths, file
// loading and the "expected JSON is contained in the actual JSON" comparison
// the vector READMEs ask for (specs/format/scene-data.md §17).
#pragma once

#include <QByteArray>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cmath>

namespace codectest {

inline QString vectorDir(const QString &sub)
{
    return QStringLiteral(OBC_SPECS_DIR "/format/vectors/") + sub;
}

inline QByteArray readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

inline QJsonObject readJson(const QString &path)
{
    return QJsonDocument::fromJson(readFile(path)).object();
}

// Plain hex text, '#' comment lines, whitespace ignored (element-stream.md §9).
inline QByteArray readHex(const QString &path)
{
    QByteArray hex;
    for (const QByteArray &line : readFile(path).split('\n'))
        if (!line.trimmed().startsWith('#'))
            hex += line;
    hex.replace(' ', "").replace('\t', "").replace('\r', "");
    return QByteArray::fromHex(hex);
}

struct CompareOptions {
    QSet<QString> skipKeys;     // keys not compared at any level
    bool emptyArrayIsWildcard = false; // an empty expected array matches anything
};

// True if every value in `expected` is present in `actual` with the same
// value; arrays must have the same length. Differences go to *diffs.
inline bool contains(const QJsonValue &expected, const QJsonValue &actual, const QString &path, QStringList *diffs,
                     const CompareOptions &opt = {})
{
    if (expected.isObject()) {
        if (!actual.isObject()) {
            *diffs << path + QStringLiteral(": not an object");
            return false;
        }
        bool ok = true;
        const QJsonObject e = expected.toObject();
        const QJsonObject a = actual.toObject();
        for (auto it = e.begin(); it != e.end(); ++it) {
            if (opt.skipKeys.contains(it.key()))
                continue;
            if (!a.contains(it.key())) {
                *diffs << path + u'.' + it.key() + QStringLiteral(": missing");
                ok = false;
                continue;
            }
            ok &= contains(it.value(), a.value(it.key()), path + u'.' + it.key(), diffs, opt);
        }
        return ok;
    }
    if (expected.isArray()) {
        const QJsonArray e = expected.toArray();
        if (e.isEmpty() && opt.emptyArrayIsWildcard)
            return true;
        if (!actual.isArray() || actual.toArray().size() != e.size()) {
            *diffs << path + QStringLiteral(": array length %1 vs %2").arg(e.size()).arg(actual.toArray().size());
            return false;
        }
        const QJsonArray a = actual.toArray();
        bool ok = true;
        for (qsizetype i = 0; i < e.size(); ++i)
            ok &= contains(e[i], a[i], path + QStringLiteral("[%1]").arg(i), diffs, opt);
        return ok;
    }
    if (expected.isDouble()) {
        const double x = expected.toDouble(), y = actual.toDouble(std::nan(""));
        if (!actual.isDouble() || !(x == y || std::abs(x - y) <= 1e-6 * std::max(1.0, std::abs(x)))) {
            *diffs << path + QStringLiteral(": %1 vs %2").arg(x).arg(actual.toVariant().toString());
            return false;
        }
        return true;
    }
    if (expected != actual) {
        *diffs << path + QStringLiteral(": '%1' vs '%2'").arg(expected.toVariant().toString(), actual.toVariant().toString());
        return false;
    }
    return true;
}

} // namespace codectest
