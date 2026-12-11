// Login dialog for the asset server and the "Save Scene As" dialog that
// browses the server tree.
#pragma once

#include <functional>

#include "gh/AssetServerClient.h"

#include <QDialog>

#include <memory>

class QSettings;

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeView;

namespace obc {

class ServerTreeModel;

// Connection settings, kept with QSettings ("assetServer/…"). The password is
// only stored when "remember password" is ticked, and then only obfuscated
// (not encrypted) — see README.
struct AssetServerSettings {
    gh::GhServerConfig server;
    QString user = QStringLiteral("Admin");
    QString password;
    bool remember = false;
    bool configured = false; // host/port/name were set explicitly by the user

    static AssetServerSettings load();
    void save() const;
    static void forgetPassword();
    // Where the settings live: by default QSettings() of the application. A program
    // with another application name (OBC Control) points this at the editor's
    // settings, so both log in with the same server, user and remembered password.
    using Opener = std::function<std::unique_ptr<QSettings>()>;
    static void setSettingsOpener(Opener opener);
};

class LoginDialog : public QDialog
{
    Q_OBJECT
public:
    LoginDialog(gh::AssetServerClient *client, const AssetServerSettings &settings, QWidget *parent = nullptr);
    void setError(const QString &text);

signals:
    // Emitted when a login with these credentials succeeded (kept in memory by
    // the caller for reconnects).
    void credentialsUsed(const QString &user, const QString &password);

private:
    void startLogin();
    void fillUsers();
    gh::GhServerConfig currentConfig() const;

    gh::AssetServerClient *m_client;
    AssetServerSettings m_settings;
    QLineEdit *m_host = nullptr;
    QSpinBox *m_port = nullptr;
    QLineEdit *m_serverName = nullptr;
    QComboBox *m_user = nullptr;
    QLineEdit *m_password = nullptr;
    QCheckBox *m_remember = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_connect = nullptr;
    bool m_busy = false;
};

class SaveSceneDialog : public QDialog
{
    Q_OBJECT
public:
    SaveSceneDialog(gh::AssetServerClient *client, const QString &folderPath, const QString &name,
                    QWidget *parent = nullptr);
    QString folderPath() const { return m_folderPath; }
    QString sceneName() const;
    QString fullPath() const; // "/folder/sub/name"
    void accept() override;
    // Asked for an existing scene before the "Overwrite it?" question: answers with a
    // warning to show with it (who saved the scene, vdb-container.md V§5.6), or empty.
    std::function<void(const gh::GhUuid &existing, std::function<void(QString warning)> answer)> overwriteWarning;

private:
    gh::AssetServerClient *m_client;
    ServerTreeModel *m_model = nullptr;
    QTreeView *m_tree = nullptr;
    QLineEdit *m_name = nullptr;
    QLabel *m_location = nullptr;
    QLabel *m_status = nullptr;
    QString m_folderPath;
    gh::GhUuid m_folder;
    bool m_checked = false;
};

} // namespace obc
