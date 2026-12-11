// OBC Control's connection to the OBC Database / Graphic Hub (specs/control/README.md
// CT§6 "Scenes / images"): the editor's asset-server client, logged in like the
// editor — the same saved settings (server, user, the remembered password), the
// password from OBC_GH_PASSWORD for scripted runs (never stored), the editor's
// login dialog when there is no password or the login fails. Nothing is stored
// anywhere new: the dialog writes the editor's own `assetServer/…` settings.
#pragma once

#include "gh/AssetServerClient.h"

#include <QObject>
#include <QPointer>

#include <optional>

#include <functional>

class QWidget;

namespace obc {
class LoginDialog;
}

namespace obc::control {

class DatabaseSession : public QObject
{
    Q_OBJECT
public:
    explicit DatabaseSession(QObject *parent = nullptr);
    ~DatabaseSession() override;

    gh::AssetServerClient *client() { return &m_client; }
    bool isLoggedIn() const { return m_client.isLoggedIn(); }

    // At start-up: logs in on its own only when a password is at hand (remembered
    // or OBC_GH_PASSWORD); otherwise stays offline until a picker needs the database.
    void autoLogin();
    // Logged in → `then(true)` at once; else the login dialog (window-modal on
    // `parent`), then `then(true)` after a login or `then(false)` when the user
    // works offline.
    void ensureLoggedIn(QWidget *parent, std::function<void(bool)> then);
    // Notes C5 (a project handed over by OBC Editor): logged in to `server` as `user`
    // → `then(true)` at once; logged in elsewhere → logged off first; then the
    // password of the shared settings when they name that server and user (or
    // OBC_GH_PASSWORD), else — or when that login fails — the login dialog filled
    // with that server and user. No password ever comes from the editor.
    void ensureLoggedInTo(const gh::GhServerConfig &server, const QString &user, QWidget *parent,
                          std::function<void(bool)> then);
    void showLoginDialog(QWidget *parent, const QString &error = {});
    void logOff();

    // "logged in as Admin (VizDbServer)", "offline", … for the status bar.
    QString stateText() const;

signals:
    void stateChanged();

private:
    gh::AssetServerClient m_client;
    QPointer<LoginDialog> m_dialog;
    QList<std::function<void(bool)>> m_waiting;
    QString m_user;
    // The database a handoff asked for (prefills the login dialog), and the window a
    // failed login of it shows the dialog on.
    std::optional<std::pair<gh::GhServerConfig, QString>> m_target;
    QPointer<QWidget> m_targetParent;
};

} // namespace obc::control
