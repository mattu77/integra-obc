// Internals shared by DbWeb.cpp (server, authentication, static files) and
// DbWebApi.cpp (the /api/v1 routes of web.md WEB§5).
#pragma once

#include "DbWeb.h"

#include "gh/GhUuid.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringDecoder>
#include <QTimeZone>

namespace obc::db {

struct DbWeb::Ctx {
    const HttpRequest &req;
    QStringList params;   // captured {} segments of the route
    int user = 0;         // authenticated database user (0 = none)
    bool viaCookie = false;
    QByteArray token;     // web session token (cookie) or "bearer:<id>"
    QByteArray csrf;
    QJsonValue body;      // parsed JSON body (Undefined when there is none)
};

namespace web {

inline HttpResponse json(int status, const QJsonValue &v)
{
    HttpResponse r;
    r.status = status;
    r.body = v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
                         : QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact);
    return r;
}

// WEB§5 error form: {"error":{"code","message","gh_exception"?}}.
inline HttpResponse error(int status, const char *code, const QString &message, const char *gh = nullptr)
{
    QJsonObject e{{QStringLiteral("code"), QString::fromLatin1(code)}, {QStringLiteral("message"), message}};
    if (gh)
        e.insert(QStringLiteral("gh_exception"), QString::fromLatin1(gh));
    return json(status, QJsonObject{{QStringLiteral("error"), e}});
}

inline HttpResponse denied(const QString &message = QStringLiteral("Insufficient access rights"))
{
    return error(403, "access_denied", message, "AccessDenied");
}

inline QString idText(const GhUuid &u)
{
    return u.isNull() ? QString() : u.toEngineString(false);
}

inline GhUuid parseId(const QString &t, bool *ok = nullptr)
{
    bool good = false;
    const GhUuid u = t.isEmpty() ? GhUuid() : GhUuid::parse(t, &good);
    if (ok)
        *ok = good && !u.isNull();
    return u;
}

inline QJsonValue iso(quint32 secs)
{
    if (!secs)
        return QJsonValue::Null;
    return QDateTime::fromSecsSinceEpoch(secs, QTimeZone::UTC).toString(Qt::ISODate);
}

inline QString maskText(int m)
{
    return QStringLiteral("0x%1").arg(m & 0xFFFF, 4, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("0X"), QLatin1String("0x"));
}

// "0x0133", "0133" (hex) or a JSON number.
inline bool parseMask(const QJsonValue &v, int *out)
{
    bool ok = false;
    int m = 0;
    if (v.isDouble()) {
        m = v.toInt(-1);
        ok = m >= 0;
    } else if (v.isString()) {
        QString s = v.toString().trimmed();
        if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
            s = s.mid(2);
        m = s.toInt(&ok, 16);
    }
    if (!ok || m < 0 || m > 0x0FFF)
        return false;
    *out = m;
    return true;
}

// Names are opaque bytes (W§10): UTF-8 when valid, else Latin-1 text plus
// "<key>_b64" with the bytes (WEB§5).
inline void putName(QJsonObject &o, const QString &key, const QByteArray &b)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(b);
    if (utf8.hasError()) {
        o.insert(key, QString::fromLatin1(b));
        o.insert(key + QStringLiteral("_b64"), QString::fromLatin1(b.toBase64()));
    } else {
        o.insert(key, s);
    }
}

inline bool constantTimeEqual(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size() || a.isEmpty())
        return false;
    unsigned char d = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        d |= static_cast<unsigned char>(a[i] ^ b[i]);
    return d == 0;
}

inline QString text(const QByteArray &b)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8.decode(b);
    return utf8.hasError() ? QString::fromLatin1(b) : s;
}

} // namespace web
} // namespace obc::db
