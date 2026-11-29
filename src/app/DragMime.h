// Mime types of the drags inside OBC Editor (Plugins panel, Scene Tree,
// Scene Editor). All payloads are compact JSON.
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace obc {

// A plugin / built-in / material definition from the Plugins panel or the
// Plug-in Overlay: {"id": "...", "kind": <PluginInfo::Kind>, "name": "..."}.
inline constexpr char kPluginMime[] = "application/x-obc-plugin";
// Containers dragged inside the Scene Tree: {"scene": "#S", "handles": [..]}.
inline constexpr char kContainersMime[] = "application/x-obc-containers";
// A property icon dragged from a row: {"scene": "#S", "handle": n, "token": "GEOM*#g"}.
inline constexpr char kPropertyMime[] = "application/x-obc-tree-property";
// The toolbar's new-container button.
inline constexpr char kNewContainerMime[] = "application/x-obc-new-container";

struct DraggedPlugin {
    QString id;
    int kind = 0;
    QString name;
};

inline QByteArray encodePlugin(const DraggedPlugin &p)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("id"), p.id}, {QStringLiteral("kind"), p.kind},
                                     {QStringLiteral("name"), p.name}})
        .toJson(QJsonDocument::Compact);
}

inline DraggedPlugin decodePlugin(const QByteArray &b)
{
    const QJsonObject o = QJsonDocument::fromJson(b).object();
    return {o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("kind")).toInt(),
            o.value(QStringLiteral("name")).toString()};
}

inline QByteArray encodeContainers(const QString &scene, const QList<int> &handles)
{
    QJsonArray a;
    for (int h : handles)
        a.append(h);
    return QJsonDocument(QJsonObject{{QStringLiteral("scene"), scene}, {QStringLiteral("handles"), a}})
        .toJson(QJsonDocument::Compact);
}

inline QList<int> decodeContainers(const QByteArray &b, QString *scene = nullptr)
{
    const QJsonObject o = QJsonDocument::fromJson(b).object();
    if (scene)
        *scene = o.value(QStringLiteral("scene")).toString();
    QList<int> out;
    for (const QJsonValue &v : o.value(QStringLiteral("handles")).toArray())
        out.append(v.toInt());
    return out;
}

inline QByteArray encodeProperty(const QString &scene, int handle, const QString &token)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("scene"), scene},
                                     {QStringLiteral("handle"), handle},
                                     {QStringLiteral("token"), token}})
        .toJson(QJsonDocument::Compact);
}

inline bool decodeProperty(const QByteArray &b, QString *scene, int *handle, QString *token)
{
    const QJsonObject o = QJsonDocument::fromJson(b).object();
    *scene = o.value(QStringLiteral("scene")).toString();
    *handle = o.value(QStringLiteral("handle")).toInt();
    *token = o.value(QStringLiteral("token")).toString();
    return *handle > 0 && !token->isEmpty();
}

} // namespace obc
