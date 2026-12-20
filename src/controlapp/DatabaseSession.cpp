#include "DatabaseSession.h"

#include "dialogs/AssetServerDialogs.h"
#include "help/HelpMenu.h"

#include <QTimer>
#include <QWidget>

namespace obc::control {

namespace {
bool sameServer(const gh::GhServerConfig &a, const gh::GhServerConfig &b)
{
    return a.namingHost.compare(b.namingHost, Qt::CaseInsensitive) == 0 && a.namingPort == b.namingPort
        && a.serverName.compare(b.serverName, Qt::CaseInsensitive) == 0;
}
} // namespace

DatabaseSession::DatabaseSession(QObject *parent)
    : QObject(parent)
{
    connect(&m_client, &gh::AssetServerClient::stateChanged, this, &DatabaseSession::stateChanged);
    connect(&m_client, &gh::AssetServerClient::loggedIn, this, [this] {
        m_target.reset();
        const auto waiting = std::exchange(m_waiting, {});
        for (const auto &fn : waiting)
            fn(true);
    });
    // A login someone waits for failed (no dialog open yet): ask in the dialog.
    auto failed = [this](const QString &reason) {
        if (!m_waiting.isEmpty() && !m_dialog)
            QTimer::singleShot(0, this, [this, reason] {
                if (!m_waiting.isEmpty() && !m_dialog && !m_client.isLoggedIn())
                    showLoginDialog(m_targetParent, reason);
            });
    };
    connect(&m_client, &gh::AssetServerClient::loginFailed, this, failed);
    connect(&m_client, &gh::AssetServerClient::connectionFailed, this, failed);
}

DatabaseSession::~DatabaseSession()
{
    if (m_client.isLoggedIn())
        m_client.logoffAndWait(500);
}

void DatabaseSession::autoLogin()
{
    const AssetServerSettings s = AssetServerSettings::load();
    // For scripted runs the password may come from the environment (never stored).
    const QString envPassword = qEnvironmentVariable("OBC_GH_PASSWORD");
    const QString password = !envPassword.isEmpty() ? envPassword : (s.remember ? s.password : QString());
    if (password.isEmpty() || m_client.state() != gh::AssetServerClient::State::Disconnected)
        return;
    m_user = s.user;
    m_client.connectToServer(s.server);
    m_client.login(s.user, password);
}

void DatabaseSession::ensureLoggedIn(QWidget *parent, std::function<void(bool)> then)
{
    if (m_client.isLoggedIn()) {
        if (then)
            then(true);
        return;
    }
    if (then)
        m_waiting << std::move(then);
    showLoginDialog(parent);
}

void DatabaseSession::ensureLoggedInTo(const gh::GhServerConfig &server, const QString &user, QWidget *parent,
                                       std::function<void(bool)> then)
{
    using S = gh::AssetServerClient::State;
    const bool sameDb = sameServer(m_client.config(), server);
    const bool sameUser = user.isEmpty() || m_client.userName().compare(user, Qt::CaseInsensitive) == 0;
    if (m_client.isLoggedIn() && sameDb && sameUser) {
        if (then)
            then(true);
        return;
    }
    if (then)
        m_waiting << std::move(then);
    m_target = std::make_pair(server, user);
    m_targetParent = parent;
    if (m_dialog) { // already asking: the dialog stays, its answer serves this request too
        m_dialog->raise();
        m_dialog->activateWindow();
        return;
    }
    const bool busy = m_client.state() == S::Connecting || m_client.state() == S::LoggingIn;
    if (busy && sameDb && (user.isEmpty() || m_user.compare(user, Qt::CaseInsensitive) == 0))
        return; // the start-up login to that database is under way
    if (m_client.isLoggedIn())
        m_client.logoffAndWait(500);
    if (m_client.state() != S::Disconnected)
        m_client.disconnectFromServer();
    const AssetServerSettings s = AssetServerSettings::load();
    const QString envPassword = qEnvironmentVariable("OBC_GH_PASSWORD");
    const bool saved = s.remember && sameServer(s.server, server) && (user.isEmpty() || s.user.compare(user, Qt::CaseInsensitive) == 0);
    const QString password = !envPassword.isEmpty() ? envPassword : (saved ? s.password : QString());
    if (password.isEmpty()) {
        showLoginDialog(parent);
        return;
    }
    m_user = user.isEmpty() ? s.user : user;
    m_client.connectToServer(server);
    m_client.login(m_user, password);
}

void DatabaseSession::showLoginDialog(QWidget *parent, const QString &error)
{
    if (m_dialog) {
        m_dialog->raise();
        m_dialog->activateWindow();
        return;
    }
    AssetServerSettings settings = AssetServerSettings::load();
    if (m_target) {
        // The editor's database and user; the saved password only where it belongs to them.
        const bool sameSaved = sameServer(settings.server, m_target->first)
            && (m_target->second.isEmpty() || settings.user.compare(m_target->second, Qt::CaseInsensitive) == 0);
        settings.server = m_target->first;
        if (!m_target->second.isEmpty())
            settings.user = m_target->second;
        if (!sameSaved) {
            settings.password.clear();
            settings.remember = false;
        }
    }
    const QString envPassword = qEnvironmentVariable("OBC_GH_PASSWORD");
    if (settings.password.isEmpty() && !envPassword.isEmpty())
        settings.password = envPassword; // offered in the field, not stored unless "remember" is ticked
    auto *dlg = new LoginDialog(&m_client, settings, parent);
    help::setHelpId(dlg, help::id::ControlDatabaseLogin); // F1: OBC Control's login, not the editor's
    m_dialog = dlg;
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowModality(Qt::WindowModal);
    if (!error.isEmpty())
        dlg->setError(error);
    connect(dlg, &LoginDialog::credentialsUsed, this, [this](const QString &user, const QString &) { m_user = user; });
    connect(dlg, &QDialog::rejected, this, [this] {
        m_target.reset();
        const auto waiting = std::exchange(m_waiting, {});
        for (const auto &fn : waiting)
            fn(false);
    });
    dlg->open();
}

void DatabaseSession::logOff()
{
    if (m_client.isLoggedIn())
        m_client.logoff([this](const gh::GhError &) { m_client.disconnectFromServer(); });
    else
        m_client.disconnectFromServer();
}

QString DatabaseSession::stateText() const
{
    using S = gh::AssetServerClient::State;
    switch (m_client.state()) {
    case S::Disconnected: return QStringLiteral("offline");
    case S::Connecting: return QStringLiteral("connecting…");
    case S::Connected: return QStringLiteral("not logged in (%1)").arg(m_client.config().serverName);
    case S::LoggingIn: return QStringLiteral("logging in…");
    case S::LoggedIn: return QStringLiteral("%1@%2").arg(m_client.userName(), m_client.config().serverName);
    }
    return {};
}

} // namespace obc::control
