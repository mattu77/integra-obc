#include "RestDialog.h"
#include "help/HelpMenu.h"

#include "WebPanel.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace obc::control {

RestDialog::RestDialog(const RestSettings &s, const QString &status, QWidget *parent)
    : QDialog(parent)
    , m_initial(s)
{
    setWindowTitle(QStringLiteral("Remote Access"));
    help::setHelpId(this, help::id::ControlRemoteAccess);
    auto *v = new QVBoxLayout(this);

    // The server both use.
    auto *serverBox = new QGroupBox(QStringLiteral("Server"));
    auto *form = new QFormLayout(serverBox);
    m_port = new QSpinBox;
    m_port->setObjectName(QStringLiteral("restPort"));
    m_port->setRange(1, 65535);
    m_port->setValue(s.port);
    form->addRow(QStringLiteral("Port:"), m_port);
    m_local = new QRadioButton(QStringLiteral("This computer only (127.0.0.1)"));
    m_local->setObjectName(QStringLiteral("restLocal"));
    m_all = new QRadioButton(QStringLiteral("All network interfaces"));
    m_all->setObjectName(QStringLiteral("restAll"));
    (s.allInterfaces ? m_all : m_local)->setChecked(true);
    auto *bind = new QVBoxLayout;
    bind->addWidget(m_local);
    bind->addWidget(m_all);
    form->addRow(QStringLiteral("Listen on:"), bind);
    v->addWidget(serverBox);

    // The REST API (notes C3a).
    auto *restBox = new QGroupBox(QStringLiteral("REST API"));
    auto *rv = new QVBoxLayout(restBox);
    m_enabled = new QCheckBox(QStringLiteral("Enable the REST API"));
    m_enabled->setObjectName(QStringLiteral("restEnabled"));
    m_enabled->setChecked(s.enabled);
    rv->addWidget(m_enabled);
    auto *restForm = new QFormLayout;
    m_token = new QLineEdit(s.token);
    m_token->setObjectName(QStringLiteral("restToken"));
    m_token->setPlaceholderText(QStringLiteral("none: no token required"));
    auto *generate = new QPushButton(QStringLiteral("Generate"));
    connect(generate, &QPushButton::clicked, this, [this] { m_token->setText(QString::fromLatin1(webauth::randomToken(24))); });
    auto *tokenRow = new QHBoxLayout;
    tokenRow->addWidget(m_token, 1);
    tokenRow->addWidget(generate);
    restForm->addRow(QStringLiteral("Bearer token:"), tokenRow);
    rv->addLayout(restForm);
    m_example = new QLabel;
    m_example->setWordWrap(true);
    m_example->setTextInteractionFlags(Qt::TextSelectableByMouse);
    rv->addWidget(m_example);
    v->addWidget(restBox);

    // The web operator panel (notes C4).
    auto *webBox = new QGroupBox(QStringLiteral("Web panel"));
    auto *wv = new QVBoxLayout(webBox);
    m_web = new QCheckBox(QStringLiteral("Enable the web panel (the loaded project in a browser, On Air: run actions only)"));
    m_web->setObjectName(QStringLiteral("webEnabled"));
    m_web->setChecked(s.webEnabled);
    wv->addWidget(m_web);
    m_protect = new QCheckBox(QStringLiteral("Password protection"));
    m_protect->setObjectName(QStringLiteral("webProtect"));
    m_protect->setChecked(s.webPasswordProtected);
    wv->addWidget(m_protect);
    auto *webForm = new QFormLayout;
    m_password = new QLineEdit;
    m_password->setObjectName(QStringLiteral("webPassword"));
    m_password->setEchoMode(QLineEdit::Password);
    m_confirm = new QLineEdit;
    m_confirm->setObjectName(QStringLiteral("webPasswordConfirm"));
    m_confirm->setEchoMode(QLineEdit::Password);
    webForm->addRow(QStringLiteral("New password:"), m_password);
    webForm->addRow(QStringLiteral("Repeat:"), m_confirm);
    wv->addLayout(webForm);
    m_passwordState = new QLabel;
    m_passwordState->setObjectName(QStringLiteral("webPasswordState"));
    m_passwordState->setWordWrap(true);
    wv->addWidget(m_passwordState);
    m_webUrl = new QLabel;
    m_webUrl->setWordWrap(true);
    m_webUrl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    wv->addWidget(m_webUrl);
    v->addWidget(webBox);

    auto *state = new QLabel(status);
    state->setObjectName(QStringLiteral("restState"));
    state->setWordWrap(true);
    v->addWidget(state);
    auto *note = new QLabel(QStringLiteral("With all interfaces, anyone on the network who can reach this port can run actions: "
                                           "set a token and a password. Requests travel as plain HTTP."));
    note->setWordWrap(true);
    v->addWidget(note);
    m_problem = new QLabel;
    m_problem->setObjectName(QStringLiteral("remoteProblem"));
    m_problem->setStyleSheet(QStringLiteral("color:#f0a830"));
    m_problem->setWordWrap(true);
    v->addWidget(m_problem);

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(m_buttons);

    for (QCheckBox *c : {m_enabled, m_web, m_protect})
        connect(c, &QCheckBox::toggled, this, &RestDialog::updateEnabled);
    connect(m_all, &QRadioButton::toggled, this, &RestDialog::updateEnabled);
    connect(m_port, &QSpinBox::valueChanged, this, &RestDialog::updateEnabled);
    for (QLineEdit *e : {m_token, m_password, m_confirm})
        connect(e, &QLineEdit::textChanged, this, &RestDialog::updateEnabled);
    updateEnabled();
}

QString RestDialog::problem() const
{
    if (!m_web->isChecked() || !m_protect->isChecked())
        return {};
    if (m_password->text() != m_confirm->text())
        return QStringLiteral("The two passwords differ.");
    if (m_password->text().isEmpty() && m_initial.webPasswordHash.isEmpty())
        return QStringLiteral("Type a password for the web panel (or turn the protection off).");
    return {};
}

void RestDialog::updateEnabled()
{
    const bool rest = m_enabled->isChecked();
    const bool web = m_web->isChecked();
    for (QWidget *w : {static_cast<QWidget *>(m_port), static_cast<QWidget *>(m_local), static_cast<QWidget *>(m_all)})
        w->setEnabled(rest || web);
    m_token->setEnabled(rest);
    m_protect->setEnabled(web);
    const bool protect = web && m_protect->isChecked();
    m_password->setEnabled(protect);
    m_confirm->setEnabled(protect);
    QString example = QStringLiteral("curl http://127.0.0.1:%1/api/status").arg(m_port->value());
    if (!m_token->text().trimmed().isEmpty())
        example = QStringLiteral("curl -H 'Authorization: Bearer …' http://127.0.0.1:%1/api/status").arg(m_port->value());
    m_example->setText(rest ? QStringLiteral("Example: ") + example : QString());
    if (!protect)
        m_passwordState->setText(web ? QStringLiteral("Anyone who reaches the port can use the panel.") : QString());
    else if (!m_initial.webPasswordHash.isEmpty())
        m_passwordState->setText(QStringLiteral("A password is set (only its salted hash is stored). Type a new one to change it."));
    else
        m_passwordState->setText(QStringLiteral("No password set yet."));
    m_webUrl->setText(web ? QStringLiteral("Address: http://%1:%2/panel/")
                                .arg(m_all->isChecked() ? QStringLiteral("<this computer's address>") : QStringLiteral("127.0.0.1"))
                                .arg(m_port->value())
                          : QString());
    const QString why = problem();
    m_problem->setText(why);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(why.isEmpty());
}

RestSettings RestDialog::settings() const
{
    RestSettings s = m_initial;
    s.enabled = m_enabled->isChecked();
    s.port = quint16(m_port->value());
    s.allInterfaces = m_all->isChecked();
    s.token = m_token->text().trimmed();
    s.webEnabled = m_web->isChecked();
    s.webPasswordProtected = m_protect->isChecked();
    const QString typed = m_password->text();
    if (s.webPasswordProtected && !typed.isEmpty() && typed == m_confirm->text()) {
        if (m_hashedFor != typed || m_hash.isEmpty()) {
            m_hash = webauth::hashPassword(typed);
            m_hashedFor = typed;
        }
        s.webPasswordHash = m_hash;
    }
    return s;
}

} // namespace obc::control
