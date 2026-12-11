// The About box shared by OBC Editor and OBC Control: version, Qt version,
// author, licence, and a Check for Updates button (UpdateCheck). All programs
// of the integra-obc package carry the same version (OBC_VERSION).
#pragma once

#include <QString>

class QWidget;

namespace obc {

// The rich text of the About box; program is e.g. "OBC Editor".
QString aboutText(const QString &program);
// Shows the About box (modal) for the program, with the window icon of parent.
void showAboutDialog(QWidget *parent, const QString &program);

} // namespace obc
