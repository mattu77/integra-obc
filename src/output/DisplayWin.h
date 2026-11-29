// The display output's Windows side (specs/output/outputs.md OO§7.8): a monitor that Windows
// keeps off the desktop (a "specialized display") is acquired with
// Windows.Devices.Display.Core; the renderer sets its mode and shows its own pictures on it.
// Written from the system's documentation and NOT run on such a display (OO§7.8 says what
// was and was not checked). Nothing of WinRT shows in this header.
//
// One WinDisplays owns every display of the group: one acquisition, one mode change for all,
// two pictures (front, back) per display. All calls are made on one thread.
#pragma once

#include "DrmLease.h"

#include <QSize>
#include <QString>
#include <QStringList>

#include <memory>

namespace obc::output {

// Every display target of the graphics cards: "leasable" (not part of the desktop), "desktop"
// or "disconnected". Names are "<connector kind>-<target id>" (DP-4352, HDMI-4353).
QList<DisplayConnector> winDisplayConnectors(QString *error);

class WinDisplays
{
public:
    ~WinDisplays();
    // Acquires `names` (all on one graphics card) and sets each to `size`, progressive, at the
    // refresh nearest to `hz` (within 0.1 %). Null with `error`.
    static std::unique_ptr<WinDisplays> acquire(const QStringList &names, QSize size, double hz, QString *error);
    // The refresh of display `index` as set.
    double refreshHz(int index) const;
    // The next picture of display `index`: size.height() rows of size.width() pixels,
    // 0xXXRRGGBB, top-down. `xrgb` may be changed (the channel order of the display's format).
    bool upload(int index, quint32 *xrgb, QString *error);
    // Shows the uploaded pictures on every display at the next vertical blank and returns
    // after the first display's blank.
    bool present(QString *error);

    struct Impl;

private:
    WinDisplays();
    std::unique_ptr<Impl> m_impl;
};

} // namespace obc::output
