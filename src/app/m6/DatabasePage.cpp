#include "DatabasePage.h"

#include "dialogs/AssetServerDialogs.h"
#include "engine/CommandBackend.h"
#include "engine/EngineLink.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

namespace obc {

DatabasePage::DatabasePage(const gh::GhServerConfig &current, CommandBackend *link, QWidget *parent)
    : QWidget(parent)
{
    const AssetServerSettings s = AssetServerSettings::load();
    const gh::GhServerConfig server = s.configured ? s.server : current;
    auto *lay = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_host = new QLineEdit(server.namingHost, this);
    m_host->setToolTip(tr("The host of the database's naming service"));
    m_hub = new QLineEdit(server.serverName, this);
    m_hub->setToolTip(tr("The database server name"));
    m_port = new QSpinBox(this);
    m_port->setRange(1, 65535);
    m_port->setValue(server.namingPort);
    m_port->setToolTip(tr("The naming service port (normally 19396)"));
    m_user = new QLineEdit(s.user, this);
    m_user->setToolTip(tr("The default user"));
    m_password = new QLineEdit(s.remember ? s.password : QString(), this);
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setToolTip(tr("The default user's password, kept for Auto Log On"));
    m_autoLogOn = new QCheckBox(this);
    m_autoLogOn->setChecked(s.remember);
    m_autoLogOn->setToolTip(tr("Log on with the default user at start, without the log-on window"));
    m_password->setEnabled(s.remember);
    m_host->setObjectName(QStringLiteral("dbHost"));
    m_hub->setObjectName(QStringLiteral("dbHub"));
    m_port->setObjectName(QStringLiteral("dbPort"));
    m_user->setObjectName(QStringLiteral("dbUser"));
    m_password->setObjectName(QStringLiteral("dbPassword"));
    m_autoLogOn->setObjectName(QStringLiteral("dbAutoLogOn"));
    form->addRow(tr("Host Name"), m_host);
    form->addRow(tr("Hub"), m_hub);
    form->addRow(tr("Port Number"), m_port);
    form->addRow(tr("User"), m_user);
    form->addRow(tr("Password"), m_password);
    form->addRow(tr("Auto Log On"), m_autoLogOn);
    if (link && link->capabilities().hasToken(QStringLiteral("save-as-viz"))) {
        m_saveAsViz = new QCheckBox(this);
        m_saveAsViz->setObjectName(QStringLiteral("dbSaveAsViz"));
        m_saveAsViz->setToolTip(tr("Scenes and other objects the renderer saves name Viz 5.3 as the application that saved them, "
                                   "instead of Integra OBC and its version."));
        m_saveAsViz->setEnabled(false);
        form->addRow(tr("Save as Viz"), m_saveAsViz);
        QPointer<CommandBackend> l = link;
        link->send(QStringLiteral("CONFIGURATION*OBC_SAVE_AS_VIZ GET"), this, [this, l](const EngineReply &r) {
            m_saveAsViz->setChecked(r.ok() && r.trimmed() == QLatin1String("1"));
            m_saveAsViz->setEnabled(r.ok());
            connect(m_saveAsViz, &QCheckBox::toggled, this, [this, l](bool on) {
                if (!l)
                    return;
                l->send(QStringLiteral("CONFIGURATION*OBC_SAVE_AS_VIZ SET %1").arg(on ? 1 : 0), this, [this, on](const EngineReply &w) {
                    if (w.ok())
                        return;
                    QSignalBlocker b(m_saveAsViz);
                    m_saveAsViz->setChecked(!on);
                    m_saveAsViz->setToolTip(w.errorReason);
                });
            });
        });
    }
    lay->addLayout(form);
    auto *note = new QLabel(tr("The editor connects with these settings when the Configuration window closes."), this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    lay->addWidget(note);
    lay->addStretch(1);
    for (QLineEdit *e : {m_host, m_hub, m_user, m_password})
        connect(e, &QLineEdit::editingFinished, this, &DatabasePage::save);
    connect(m_port, &QSpinBox::editingFinished, this, &DatabasePage::save);
    connect(m_autoLogOn, &QCheckBox::toggled, this, [this](bool on) {
        m_password->setEnabled(on);
        save();
    });
    m_loading = false;
}

void DatabasePage::save()
{
    if (m_loading)
        return;
    AssetServerSettings s = AssetServerSettings::load();
    const QString host = m_host->text().trimmed(), hub = m_hub->text().trimmed(), user = m_user->text().trimmed();
    if (host.isEmpty() || hub.isEmpty() || user.isEmpty())
        return; // incomplete: the stored settings stay
    AssetServerSettings n = s;
    n.server.namingHost = host;
    n.server.serverName = hub;
    n.server.namingPort = quint16(m_port->value());
    n.user = user;
    n.remember = m_autoLogOn->isChecked();
    n.password = n.remember ? m_password->text() : QString();
    const bool addressChanged = !s.configured || s.server.namingHost != host || s.server.serverName != hub
                                || s.server.namingPort != n.server.namingPort;
    if (!addressChanged && s.user == n.user && s.remember == n.remember && s.password == n.password)
        return;
    n.configured = true;
    n.save();
    m_changed = true;
}

} // namespace obc
