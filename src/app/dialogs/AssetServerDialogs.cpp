#include "AssetServerDialogs.h"
#include "help/HelpMenu.h"

#include "Theme.h"
#include "assets/ServerTreeModel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTreeView>
#include <QVBoxLayout>

namespace obc {

using namespace gh;

namespace {

// Obfuscation only (keeps the password from being readable at a glance in
// the settings file). It is NOT encryption.
QByteArray obfuscate(const QString &s)
{
    QByteArray b = s.toUtf8();
    static const QByteArray key = QByteArrayLiteral("OBC-Editor");
    for (int i = 0; i < b.size(); ++i)
        b[i] = char(b[i] ^ key[i % key.size()]);
    return b.toBase64();
}

QString deobfuscate(const QByteArray &enc)
{
    QByteArray b = QByteArray::fromBase64(enc);
    static const QByteArray key = QByteArrayLiteral("OBC-Editor");
    for (int i = 0; i < b.size(); ++i)
        b[i] = char(b[i] ^ key[i % key.size()]);
    return QString::fromUtf8(b);
}

AssetServerSettings::Opener &settingsOpener()
{
    static AssetServerSettings::Opener opener;
    return opener;
}

std::unique_ptr<QSettings> openStore()
{
    if (const auto &o = settingsOpener())
        return o();
    return std::make_unique<QSettings>();
}

} // namespace

void AssetServerSettings::setSettingsOpener(Opener opener)
{
    settingsOpener() = std::move(opener);
}

AssetServerSettings AssetServerSettings::load()
{
    const auto store = openStore();
    QSettings &s = *store;
    AssetServerSettings a;
    s.beginGroup(QStringLiteral("assetServer"));
    a.configured = s.contains(QStringLiteral("namingHost"));
    a.server.namingHost = s.value(QStringLiteral("namingHost"), a.server.namingHost).toString();
    a.server.namingPort = quint16(s.value(QStringLiteral("namingPort"), a.server.namingPort).toUInt());
    a.server.serverName = s.value(QStringLiteral("serverName"), a.server.serverName).toString();
    a.user = s.value(QStringLiteral("user"), a.user).toString();
    a.remember = s.value(QStringLiteral("rememberPassword"), false).toBool();
    if (a.remember)
        a.password = deobfuscate(s.value(QStringLiteral("password")).toByteArray());
    s.endGroup();
    return a;
}

void AssetServerSettings::save() const
{
    const auto store = openStore();
    QSettings &s = *store;
    s.beginGroup(QStringLiteral("assetServer"));
    if (configured) {
        s.setValue(QStringLiteral("namingHost"), server.namingHost);
        s.setValue(QStringLiteral("namingPort"), server.namingPort);
        s.setValue(QStringLiteral("serverName"), server.serverName);
    }
    s.setValue(QStringLiteral("user"), user);
    s.setValue(QStringLiteral("rememberPassword"), remember);
    if (remember)
        s.setValue(QStringLiteral("password"), obfuscate(password));
    else
        s.remove(QStringLiteral("password"));
    s.endGroup();
}

void AssetServerSettings::forgetPassword()
{
    const auto store = openStore();
    QSettings &s = *store;
    s.remove(QStringLiteral("assetServer/password"));
    s.setValue(QStringLiteral("assetServer/rememberPassword"), false);
}

// --- login dialog ----------------------------------------------------------------------------

LoginDialog::LoginDialog(AssetServerClient *client, const AssetServerSettings &settings, QWidget *parent)
    : QDialog(parent)
    , m_client(client)
    , m_settings(settings)
{
    setWindowTitle(tr("Asset Server Login"));
    help::setHelpId(this, help::id::EditorLogin);
    setWindowIcon(theme::icon(QStringLiteral("database")));
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(16, 14, 16, 12);
    lay->setSpacing(10);

    auto *head = new QHBoxLayout;
    auto *icon = new QLabel(this);
    icon->setPixmap(theme::icon(QStringLiteral("server")).pixmap(32, 32));
    head->addWidget(icon);
    auto *title = new QLabel(tr("<b>Connect to the asset server</b><br><span style='color:#9a9ea3'>"
                                "Scenes, images and other assets are stored there.</span>"),
                             this);
    head->addWidget(title, 1);
    lay->addLayout(head);

    auto *form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight);
    auto *serverRow = new QHBoxLayout;
    m_host = new QLineEdit(settings.server.namingHost, this);
    m_host->setToolTip(tr("Host of the naming service"));
    m_port = new QSpinBox(this);
    m_port->setRange(1, 65535);
    m_port->setValue(settings.server.namingPort);
    m_port->setToolTip(tr("Port of the naming service"));
    serverRow->addWidget(m_host, 1);
    serverRow->addWidget(new QLabel(QStringLiteral(":"), this));
    serverRow->addWidget(m_port);
    form->addRow(tr("Server:"), serverRow);
    m_serverName = new QLineEdit(settings.server.serverName, this);
    form->addRow(tr("Server name:"), m_serverName);
    m_user = new QComboBox(this);
    m_user->setEditable(true);
    m_user->setEditText(settings.user);
    form->addRow(tr("User:"), m_user);
    m_password = new QLineEdit(settings.password, this);
    m_password->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Password:"), m_password);
    m_remember = new QCheckBox(tr("Remember password (stored obfuscated, not encrypted)"), this);
    m_remember->setChecked(settings.remember);
    form->addRow(QString(), m_remember);
    lay->addLayout(form);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setStyleSheet(QStringLiteral("color: #e08070;"));
    m_status->hide();
    lay->addWidget(m_status);

    auto *box = new QDialogButtonBox(this);
    m_connect = box->addButton(tr("Log In"), QDialogButtonBox::AcceptRole);
    m_connect->setDefault(true);
    box->addButton(tr("Work Offline"), QDialogButtonBox::RejectRole);
    connect(box, &QDialogButtonBox::accepted, this, &LoginDialog::startLogin);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);

    connect(m_client, &AssetServerClient::connected, this, &LoginDialog::fillUsers);
    connect(m_client, &AssetServerClient::loggedIn, this, [this] {
        if (m_busy)
            emit credentialsUsed(m_settings.user, m_settings.password);
        m_busy = false;
        accept();
    });
    connect(m_client, &AssetServerClient::loginFailed, this, [this](const QString &e) {
        m_busy = false;
        setError(e);
    });
    connect(m_client, &AssetServerClient::connectionFailed, this, [this](const QString &e) {
        if (m_busy) {
            m_busy = false;
            setError(e);
        }
    });
    // Fetch the user list in the background (pre-login, §5.1).
    if (m_client->state() == AssetServerClient::State::Disconnected)
        m_client->connectToServer(currentConfig());
    else
        fillUsers();
    m_password->setFocus();
    resize(440, sizeHint().height());
}

GhServerConfig LoginDialog::currentConfig() const
{
    GhServerConfig c;
    c.namingHost = m_host->text().trimmed();
    c.namingPort = quint16(m_port->value());
    c.serverName = m_serverName->text().trimmed();
    return c;
}

void LoginDialog::fillUsers()
{
    const QString cur = m_user->currentText();
    m_user->clear();
    for (const GhUser &u : m_client->users())
        m_user->addItem(u.nickName);
    m_user->setEditText(cur);
}

void LoginDialog::setError(const QString &text)
{
    m_status->setText(text);
    m_status->setVisible(!text.isEmpty());
    m_connect->setEnabled(true);
    for (QWidget *w : {static_cast<QWidget *>(m_host), static_cast<QWidget *>(m_port), static_cast<QWidget *>(m_serverName),
                       static_cast<QWidget *>(m_user), static_cast<QWidget *>(m_password)})
        w->setEnabled(true);
}

void LoginDialog::startLogin()
{
    const GhServerConfig cfg = currentConfig();
    // Only remember the server explicitly when the user changed it; otherwise
    // the engine's DATABASE STATUS keeps providing it.
    const bool changed = cfg.namingHost != m_settings.server.namingHost || cfg.namingPort != m_settings.server.namingPort
                         || cfg.serverName != m_settings.server.serverName;
    m_settings.configured = m_settings.configured || changed;
    m_settings.server = cfg;
    m_settings.user = m_user->currentText().trimmed();
    m_settings.password = m_password->text();
    m_settings.remember = m_remember->isChecked();
    m_settings.save();
    m_status->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    m_status->setText(tr("Connecting…"));
    m_status->show();
    m_connect->setEnabled(false);
    m_busy = true;
    const GhServerConfig &now = m_client->config();
    const bool sameServer = now.namingHost == cfg.namingHost && now.namingPort == cfg.namingPort && now.serverName == cfg.serverName;
    if (!sameServer || m_client->state() == AssetServerClient::State::Disconnected)
        m_client->connectToServer(cfg);
    m_client->login(m_settings.user, m_settings.password);
    m_status->setStyleSheet(QStringLiteral("color: #e08070;"));
}

// --- save dialog -----------------------------------------------------------------------------

SaveSceneDialog::SaveSceneDialog(AssetServerClient *client, const QString &folderPath, const QString &name, QWidget *parent)
    : QDialog(parent)
    , m_client(client)
    , m_folderPath(folderPath)
{
    setWindowTitle(tr("Save Scene As"));
    help::setHelpId(this, help::id::EditorSaveScene);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(new QLabel(tr("Folder on the asset server:"), this));
    m_model = new ServerTreeModel(client, this);
    m_tree = new QTreeView(this);
    m_tree->setModel(m_model);
    m_tree->setHeaderHidden(true);
    m_tree->setMinimumHeight(260);
    lay->addWidget(m_tree, 1);
    m_location = new QLabel(this);
    m_location->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(m_location);
    auto *form = new QFormLayout;
    m_name = new QLineEdit(name, this);
    form->addRow(tr("Scene name:"), m_name);
    lay->addLayout(form);
    m_status = new QLabel(this);
    m_status->setStyleSheet(QStringLiteral("color: #e08070;"));
    m_status->setWordWrap(true);
    lay->addWidget(m_status);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &SaveSceneDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);

    auto updateLocation = [this] {
        m_location->setText(m_folderPath.isEmpty() ? tr("Select a folder") : fullPath());
    };
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this, [this, updateLocation](const QModelIndex &i) {
        m_folderPath = m_model->pathOf(i);
        m_folder = m_model->idAt(i);
        updateLocation();
    });
    connect(m_name, &QLineEdit::textChanged, this, updateLocation);
    m_model->reload();
    if (!folderPath.isEmpty() && folderPath != QLatin1String("/")) {
        m_model->revealPath(folderPath, [this](const QModelIndex &idx) {
            if (!idx.isValid())
                return;
            for (QModelIndex p = idx.parent(); p.isValid(); p = p.parent())
                m_tree->expand(p);
            m_tree->setCurrentIndex(idx);
            m_tree->scrollTo(idx);
        });
    }
    updateLocation();
    m_name->setFocus();
    m_name->selectAll();
    resize(420, 520);
}

QString SaveSceneDialog::sceneName() const
{
    return m_name->text().trimmed();
}

QString SaveSceneDialog::fullPath() const
{
    QString p = m_folderPath;
    if (!p.endsWith(u'/'))
        p += u'/';
    return p + sceneName();
}

void SaveSceneDialog::accept()
{
    QString why;
    if (m_folderPath.isEmpty() || m_folderPath == QLatin1String("/") || m_folder.isNull()) {
        m_status->setText(tr("Select a folder (scenes cannot be stored in the root)."));
        return;
    }
    if (!AssetServerClient::isValidName(sceneName(), &why)) {
        m_status->setText(why);
        return;
    }
    if (m_checked) {
        QDialog::accept();
        return;
    }
    // Existence check like the original (§10.5): CantGetID means the name is free.
    m_status->setText(tr("Checking…"));
    m_client->fileId(m_folder, sceneName(), ObjectType::Scene, this, [this](const GhError &e, GhUuid existing) {
        m_status->clear();
        if (!e || !e.is("CantGetID")) {
            if (e) {
                m_status->setText(e.message());
                return;
            }
            QPointer<SaveSceneDialog> self(this);
            auto ask = [self](const QString &warning) {
                if (!self)
                    return;
                const bool yes = warning.isEmpty()
                    ? QMessageBox::question(self, tr("Save Scene As"), tr("%1 already exists. Overwrite it?").arg(self->fullPath())) == QMessageBox::Yes
                    : QMessageBox::warning(self, tr("Save Scene As"),
                                           tr("%1 already exists.\n\n%2\n\nOverwrite it?").arg(self->fullPath(), warning),
                                           QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
                if (!yes || !self)
                    return;
                self->m_checked = true;
                self->accept();
            };
            if (overwriteWarning)
                overwriteWarning(existing, ask);
            else
                ask(QString());
            return;
        }
        m_checked = true;
        accept();
    });
}

} // namespace obc
