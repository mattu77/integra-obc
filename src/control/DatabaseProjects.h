// OBC Control projects in the OBC Database (specs/control/README.md CT§9, notes C3c):
// a project is a database file of OBC Control's own object type CONTROL_PROJECT
// (registered on the first save through ExistObjectTypeName / AddObjectType with id 0,
// specs/db/protocol.md P§8.8 — the path archive imports use) with one unit, PROJECT,
// holding the project's JSON (CT§9). The client is the editor's asset-server client
// (src/gh); no widgets, so a web panel or CLI can load projects the same way.
//
// Conflicts: open() remembers the file's modified time and checksum; save() over that
// file first reads them again and reports a conflict (with who saved and when) when
// either changed, unless forced. No lock is held while a project is open (an operator
// keeps a show open for hours; a lock would block every other machine).
#pragma once

#include "gh/AssetServerClient.h"

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

namespace obc::control {

// A project file in the database as last opened or saved here.
struct DbProjectRef
{
    gh::GhUuid id;
    QString path;          // "/folder/…/name"
    quint32 modified = 0;  // Unix seconds
    quint64 checksum = 0;
    int modifiedBy = 0;    // user id
    QString modifiedByName;

    bool isValid() const { return !id.isNull(); }
    QString name() const { return path.mid(path.lastIndexOf(u'/') + 1); }
    QString folder() const;
    // "saved by <user>, <date time>" (local time).
    QString savedText() const;
};

class DatabaseProjects : public QObject
{
    Q_OBJECT
public:
    static constexpr const char *kTypeName = "CONTROL_PROJECT";
    static constexpr const char *kUnitName = "PROJECT";

    explicit DatabaseProjects(gh::AssetServerClient *client, QObject *parent = nullptr);
    gh::AssetServerClient *client() const { return m_client; }

    template<typename T> using Callback = std::function<void(const QString &error, T)>;

    // The type id (0 = no project was ever saved to this database). Cached per login.
    void lookupType(Callback<int> cb);
    // The type id, registered when absent (needs an administrator the first time).
    void ensureType(Callback<int> cb);

    struct Opened
    {
        QByteArray json;
        DbProjectRef ref;
    };
    // Reads "/folder/name" (a CONTROL_PROJECT file).
    void open(const QString &path, Callback<Opened> cb);
    // Who saved the file at `path` last and when (for the Open dialog).
    void info(const QString &path, Callback<DbProjectRef> cb);

    struct Saved
    {
        DbProjectRef ref;      // the file after the save
        // Not saved: `conflict` = the file was changed since `opened` (current = who / when);
        // `exists` = another project of that name is in the folder (not the one opened).
        bool conflict = false;
        bool exists = false;
        DbProjectRef current;
    };
    // Saves `json` as "/folder/name": a new file, or an overwrite of the existing one.
    // Without `force`: refused (Saved::conflict / exists, error empty) when the file is
    // not `opened` or changed since `opened` was read.
    void save(const QString &path, const QByteArray &json, const DbProjectRef &opened, bool force, Callback<Saved> cb);

private:
    void stat(const gh::GhUuid &id, const QString &path, Callback<DbProjectRef> cb);
    void locate(const QString &path, int type, Callback<QPair<gh::GhUuid, gh::GhUuid>> cb); // folder, file (null = none)
    gh::GhFileWrite content(const QByteArray &json) const;

    QPointer<gh::AssetServerClient> m_client;
    int m_type = 0;
    qint32 m_typeSession = 0;
};

} // namespace obc::control
