#include "AboutDialog.h"

#include "UpdateCheck.h"

#include <QCoreApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QWidget>

namespace obc {

QString aboutText(const QString &program)
{
    return QCoreApplication::translate("About",
                                       "<h3>Integra %1 %2</h3>"
                                       "<p>Qt %3</p>"
                                       "<p><a href=\"https://github.com/mattu77/integra-obc\">github.com/mattu77/integra-obc</a></p>"
                                       "<p>Author: Mateusz Ryczko, <a href=\"mailto:mateusz@integra.fun\">mateusz@integra.fun</a></p>"
                                       "<p>Copyright © INTEGRA Mateusz Ryczko</p>"
                                       "<p>This program is free software: you can redistribute it and/or modify it under the terms of the "
                                       "GNU General Public License, version 3, as published by the Free Software Foundation.</p>"
                                       "<p>This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without "
                                       "even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the "
                                       "<a href=\"https://www.gnu.org/licenses/gpl-3.0.html\">GNU General Public License</a> for more details.</p>")
        .arg(program, QStringLiteral(OBC_VERSION), QString::fromLatin1(qVersion()));
}

void showAboutDialog(QWidget *parent, const QString &program)
{
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("aboutDialog"));
    box.setWindowTitle(QCoreApplication::translate("About", "About %1").arg(program));
    if (parent)
        box.setIconPixmap(parent->windowIcon().pixmap(64, 64));
    box.setTextFormat(Qt::RichText);
    box.setText(aboutText(program));
    box.setStandardButtons(QMessageBox::Close);
    // Check for Updates: the answer is shown in the dialog, which stays open.
    QPushButton *check = box.addButton(QCoreApplication::translate("About", "Check for Updates"), QMessageBox::ActionRole);
    check->setObjectName(QStringLiteral("checkForUpdates"));
    check->disconnect(); // a click must not close the dialog (the button box no longer hears it)
    UpdateCheck updates;
    QObject::connect(check, &QPushButton::clicked, &box, [&] {
        check->setEnabled(false);
        box.setInformativeText(QCoreApplication::translate("About", "Checking for updates…"));
        updates.start();
    });
    QObject::connect(&updates, &UpdateCheck::finished, &box, [&](const UpdateCheck::Result &r) {
        check->setEnabled(true);
        if (!r.ok)
            box.setInformativeText(QCoreApplication::translate("About", "Could not check for updates: %1").arg(r.error.toHtmlEscaped()));
        else if (r.newer)
            box.setInformativeText(QCoreApplication::translate("About", "Version %1 is available: <a href=\"%2\">download</a>.")
                                       .arg(r.release.version.toHtmlEscaped(), r.release.page.toHtmlEscaped()));
        else
            box.setInformativeText(QCoreApplication::translate("About", "You have the latest version."));
    });
    box.exec();
}

} // namespace obc
