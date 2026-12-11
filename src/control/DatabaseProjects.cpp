#include "DatabaseProjects.h"

#include <QDateTime>
#include <QLocale>
#include <QTimer>

namespace obc::control {

using gh::GhError;
using gh::GhUuid;

namespace {
std::pair<QString, QString> splitPath(const QString &pathIn)
{
    QString p = pathIn.trimmed();
    if (!p.startsWith(u'/'))
        p.prepend(u'/');
    const qsizetype slash = p.lastIndexOf(u'/');
    return {slash <= 0 ? QStringLiteral("/") : p.left(slash), p.mid(slash + 1)};
}

// "/folder/name" from "folder/name", "/folder/name", "name" (the root).
QString normalPath(const QString &path)
{
    const auto [folder, name] = splitPath(path);
    return folder == QLatin1String("/") ? u'/' + name : folder + u'/' + name;
}

QString errorText(const GhError &e)
{
    return e.message().isEmpty() ? QStringLiteral("database error") : e.message();
}
} // namespace

QString DbProjectRef::folder() const
{
    return splitPath(path).first;
}

QString DbProjectRef::savedText() const
{
    const QString when = modified ? QLocale().toString(QDateTime::fromSecsSinceEpoch(modified), QLocale::ShortFormat) : QString();
    const QString who = modifiedByName.isEmpty() ? (modifiedBy ? QStringLiteral("user %1").arg(modifiedBy) : QString()) : modifiedByName;
    if (who.isEmpty())
        return when.isEmpty() ? QString() : QStringLiteral("saved %1").arg(when);
    return when.isEmpty() ? QStringLiteral("saved by %1").arg(who) : QStringLiteral("saved by %1, %2").arg(who, when);
}

DatabaseProjects::DatabaseProjects(gh::AssetServerClient *client, QObject *parent)
    : QObject(parent)
    , m_client(client)
{
}

void DatabaseProjects::lookupType(Callback<int> cb)
{
    if (!m_client || !m_client->isLoggedIn()) {
        QTimer::singleShot(0, this, [cb] { cb(QStringLiteral("not logged in to the database"), 0); });
        return;
    }
    if (m_type > 0 && m_typeSession == m_client->sessionId()) {
        const int t = m_type;
        QTimer::singleShot(0, this, [cb, t] { cb({}, t); });
        return;
    }
    const qint32 session = m_client->sessionId();
    m_client->objectTypeId(QLatin1String(kTypeName), this, [this, cb, session](const GhError &e, int id) {
        if (e) {
            cb(errorText(e), 0);
            return;
        }
        if (id > 0) {
            m_type = id;
            m_typeSession = session;
        }
        cb({}, id);
    });
}

void DatabaseProjects::ensureType(Callback<int> cb)
{
    lookupType([this, cb](const QString &error, int id) {
        if (!error.isEmpty() || id > 0) {
            cb(error, id);
            return;
        }
        const qint32 session = m_client->sessionId();
        m_client->ensureObjectType(QLatin1String(kTypeName), this, [this, cb, session](const GhError &e, int t) {
            if (e) {
                // OBC Database (like Graphic Hub) lets only administrators add object types.
                const QString why = e.is("AccessDenied")
                    ? QStringLiteral("this database has no %1 type yet and only an administrator may add one: save the first "
                                     "project as an administrator")
                          .arg(QLatin1String(kTypeName))
                    : errorText(e);
                cb(why, 0);
                return;
            }
            m_type = t;
            m_typeSession = session;
            cb({}, t);
        });
    });
}

gh::GhFileWrite DatabaseProjects::content(const QByteArray &json) const
{
    gh::GhFileWrite w;
    gh::GhUnit u;
    u.index = 0;
    u.attributes = {QByteArray(kUnitName), QByteArrayLiteral("application/json")};
    u.bytes = json;
    u.framed = true; // the hub's flag for every unit but VERSION (V§4.2); the bytes are plain JSON
    w.units << u;
    return w;
}

void DatabaseProjects::locate(const QString &path, int type, Callback<QPair<GhUuid, GhUuid>> cb)
{
    const auto [folderPath, name] = splitPath(path);
    if (name.isEmpty()) {
        QTimer::singleShot(0, this, [cb] { cb(QStringLiteral("no project name"), {}); });
        return;
    }
    QPointer<gh::AssetServerClient> client = m_client;
    m_client->resolveFolderPath(folderPath, this, [client, folderPath, name, type, cb](const GhError &e, GhUuid folder) {
        if (e || folder.isNull() || !client) {
            cb(QStringLiteral("no folder %1 in the database").arg(folderPath), {});
            return;
        }
        client->fileId(folder, name, type, nullptr, [folder, cb](const GhError &e2, GhUuid file) {
            if (e2 && !e2.is("CantGetID")) {
                cb(errorText(e2), {});
                return;
            }
            cb({}, {folder, e2 ? GhUuid() : file});
        });
    });
}

void DatabaseProjects::stat(const GhUuid &id, const QString &path, Callback<DbProjectRef> cb)
{
    QPointer<gh::AssetServerClient> client = m_client;
    m_client->objectInfo(id, this, [this, client, id, path, cb](const GhError &e, gh::GhObjectInfo info) {
        if (e || !client) {
            cb(errorText(e), {});
            return;
        }
        auto ref = std::make_shared<DbProjectRef>();
        ref->id = id;
        ref->path = path;
        ref->modified = info.modified;
        client->fileChecksum(id, this, [this, client, ref, cb](const GhError &e2, quint64 sum) {
            if (e2 || !client) {
                cb(errorText(e2), {});
                return;
            }
            ref->checksum = sum;
            client->modifiedUser(ref->id, this, [client, ref, cb](const GhError &e3, int user) {
                if (!e3 && client) {
                    ref->modifiedBy = user;
                    ref->modifiedByName = client->userNick(user);
                }
                cb({}, *ref);
            });
        });
    });
}

void DatabaseProjects::info(const QString &path, Callback<DbProjectRef> cb)
{
    lookupType([this, path, cb](const QString &error, int type) {
        if (!error.isEmpty() || type <= 0) {
            cb(error.isEmpty() ? QStringLiteral("no OBC Control project in this database") : error, {});
            return;
        }
        locate(path, type, [this, path, cb](const QString &e, QPair<GhUuid, GhUuid> where) {
            if (!e.isEmpty() || where.second.isNull()) {
                cb(e.isEmpty() ? QStringLiteral("no project %1").arg(path) : e, {});
                return;
            }
            stat(where.second, path, cb);
        });
    });
}

void DatabaseProjects::open(const QString &pathIn, Callback<Opened> cb)
{
    const QString path = normalPath(pathIn);
    info(path, [this, path, cb](const QString &error, DbProjectRef ref) {
        if (!error.isEmpty()) {
            cb(error, {});
            return;
        }
        m_client->readFile(ref.id, this, [ref, cb](const GhError &e, gh::GhFileContent c) {
            if (e) {
                cb(errorText(e), {});
                return;
            }
            const gh::GhUnit *u = c.unit(kUnitName);
            if (!u && !c.units.isEmpty())
                u = &c.units.first();
            if (!u) {
                cb(QStringLiteral("%1 holds no project").arg(ref.path), {});
                return;
            }
            cb({}, Opened{u->bytes, ref});
        });
    });
}

void DatabaseProjects::save(const QString &pathIn, const QByteArray &json, const DbProjectRef &opened, bool force, Callback<Saved> cb)
{
    const QString path = normalPath(pathIn);
    const QString name = splitPath(path).second;
    QString why;
    if (!gh::AssetServerClient::isValidName(name, &why)) {
        QTimer::singleShot(0, this, [cb, why, name] { cb(QStringLiteral("\"%1\" is not a valid database name: %2").arg(name, why), {}); });
        return;
    }
    ensureType([this, path, json, opened, force, cb](const QString &error, int type) {
        if (!error.isEmpty()) {
            cb(error, {});
            return;
        }
        locate(path, type, [this, path, json, opened, force, cb, type](const QString &e, QPair<GhUuid, GhUuid> where) {
            if (!e.isEmpty()) {
                cb(e, {});
                return;
            }
            const auto finish = [this, path, cb](const GhUuid &id) {
                stat(id, path, [cb](const QString &e2, DbProjectRef ref) {
                    Saved s;
                    s.ref = ref;
                    cb(e2, s);
                });
            };
            const GhUuid folder = where.first;
            const GhUuid file = where.second;
            if (file.isNull()) {
                gh::GhNewFile nf;
                nf.folder = folder;
                nf.name = path.mid(path.lastIndexOf(u'/') + 1);
                nf.type = type;
                nf.content = content(json);
                m_client->createFile(nf, this, [cb, finish](const GhError &e2, GhUuid id) {
                    if (e2) {
                        cb(errorText(e2), {});
                        return;
                    }
                    finish(id);
                });
                return;
            }
            const auto overwrite = [this, file, json, cb, finish] {
                m_client->overwriteFile(file, content(json), {}, this, [cb, finish, file](const GhError &e2) {
                    if (e2) {
                        cb(errorText(e2), {});
                        return;
                    }
                    finish(file);
                });
            };
            if (force) {
                overwrite();
                return;
            }
            // Another project of that name, or the one opened changed since: ask first.
            stat(file, path, [opened, overwrite, cb](const QString &e2, DbProjectRef now) {
                if (!e2.isEmpty()) {
                    cb(e2, {});
                    return;
                }
                Saved s;
                s.current = now;
                if (now.id != opened.id) {
                    s.exists = true;
                    cb({}, s);
                    return;
                }
                if (now.modified != opened.modified || now.checksum != opened.checksum) {
                    s.conflict = true;
                    cb({}, s);
                    return;
                }
                overwrite();
            });
        });
    });
}

} // namespace obc::control
