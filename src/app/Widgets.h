// Small widget helpers shared by the docks.
#pragma once

#include <QString>

class QBoxLayout;
class QFrame;
class QLabel;
class QToolButton;
class QWidget;

namespace obc::ui {

QToolButton *toolButton(QWidget *parent, const QString &icon, const QString &tip, bool checkable = false,
                        int iconPx = 16);
QFrame *separator(QWidget *parent);
QLabel *placeholder(const QString &text, QWidget *parent);
// Horizontal bar with the given object name (styled in Theme.cpp).
QWidget *bar(const QString &objectName, QWidget *parent, int height = 26);

} // namespace obc::ui
