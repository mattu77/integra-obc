// The cylinder body shared by Cylinder and Cylinder3 (RP§7), moved from the
// renderer's generator `cylinder(p, v3)` (SKM§2.2). The two classes declare
// different parameters; each module reads its own into CylinderInput.
#pragma once

#include <GeomKit.h>

namespace obc::geomkit {

struct CylinderInput {
    double height = 100, diameter = 100, rotation = 0, angle = 360, corners = 80, hole = 0, center = 0, bevel = 0;
    bool showTop = true, showBottom = true;
    bool innerBevel = true;
    // Cylinder3 only
    bool showOuter = true, showInner = true, showCaps = true;
    double opmode = 1;
};

void cylinder(const CylinderInput &p, bool v3, MeshOut &m);

} // namespace obc::geomkit
