// Dark theme matching the reference layout (colours from the M1 brief).
#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

class QApplication;

namespace obc::theme {

// Palette
inline const QColor kBase{0x1e, 0x22, 0x26};     // content areas
inline const QColor kPanel{0x2b, 0x2e, 0x33};    // tab bars, rows
inline const QColor kChrome{0x36, 0x39, 0x3d};   // title rows, toolbars
inline const QColor kRaised{0x42, 0x45, 0x49};   // buttons, inputs
inline const QColor kText{0xd4, 0xd7, 0xdb};
inline const QColor kTextDim{0x9a, 0x9e, 0xa3};
inline const QColor kAccent{0x70, 0xa5, 0xe0};
inline const QColor kLabel{0x41, 0x7d, 0xd1};    // plugin name chips
inline const QColor kSelection{0x86, 0xbe, 0xff};
inline const QColor kOnAirRed{0xc5, 0x0f, 0x1f};  // the On Air button while on air

void apply(QApplication &app);
QString dockManagerStyleSheet();
// The On Air button while on air (OA§1.1): red with white text. Shared by OBC Editor's
// top bar and OBC Control's toolbar.
QString onAirButtonStyleSheet();

// Icons from :/icons/<name>.svg (our own artwork).
QIcon icon(const QString &name);

// A plugin icon from the renderer drawn for the dark theme: dark, colourless
// artwork (black line icons) is inverted to light; coloured icons stay as they are.
QPixmap forDarkTheme(const QPixmap &pm);

} // namespace obc::theme
