// Settings → Remote Access… (specs/control/README.md CT§8, notes C3a, C4): one HTTP
// server (port, default 9200; 127.0.0.1 or all interfaces) for the REST API (enabled,
// default off; an optional bearer token) and the web operator panel (enabled, default
// off; an optional password, stored only as a salted hash).
#pragma once

#include "RestServer.h"

#include <QDialog>

class QCheckBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;

namespace obc::control {

class RestDialog : public QDialog
{
    Q_OBJECT
public:
    // `status`: the server's state now (shown under the fields).
    RestDialog(const RestSettings &s, const QString &status, QWidget *parent = nullptr);
    // The settings as chosen; a newly typed password becomes its salted hash here.
    RestSettings settings() const;
    // Why OK is disabled ("" = it is not).
    QString problem() const;

private:
    void updateEnabled();

    RestSettings m_initial;
    QCheckBox *m_enabled = nullptr;
    QSpinBox *m_port = nullptr;
    QRadioButton *m_local = nullptr;
    QRadioButton *m_all = nullptr;
    QLineEdit *m_token = nullptr;
    QLabel *m_example = nullptr;
    QCheckBox *m_web = nullptr;
    QCheckBox *m_protect = nullptr;
    QLineEdit *m_password = nullptr;
    QLineEdit *m_confirm = nullptr;
    QLabel *m_passwordState = nullptr;
    QLabel *m_webUrl = nullptr;
    QLabel *m_problem = nullptr;
    QDialogButtonBox *m_buttons = nullptr;
    mutable QString m_hashedFor; // the typed password m_hash was made from
    mutable QString m_hash;
};

} // namespace obc::control
