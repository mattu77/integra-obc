// Live channels drawn as DVEs (specs/render/live-inputs.md LI§4.2): the draw
// order and the rectangle maths, shared by the renderer's output-stage pass
// (LivePass) and the tests.
#pragma once

#include "codec/LiveChannels.h"

#include <QList>
#include <QSize>

#include <array>

namespace obc::render {

// The channels drawn as DVEs, bottom first: TARGET DVE or HYBRID, ACTIVE, ALPHA
// > 0, by ascending PRIORITY (equal priorities in channel order). Background
// (the scene graphics) is drawn over them (LI§4.2, OBC first version [I]).
QList<codec::LiveChannelSettings> dveOrder(const QList<codec::LiveChannelSettings> &channels);

// A DVE in fractions of the output (0 … 1, top-left origin, y down).
struct DveGeometry {
    bool visible = false;
    std::array<double, 4> box{0, 0, 0, 0};     // x0 y0 w h: POS, SIZE
    std::array<double, 4> clip{0, 0, 0, 0};    // x0 y0 x1 y1: the box after the crop
    // The picture inside the box, in box fractions: its rectangle (x0 y0 w h)
    // and the part of it shown (u0 v0 u1 v1 in picture fractions, CONTENT*CROP).
    std::array<double, 4> content{0, 0, 1, 1};
    std::array<double, 4> shown{0, 0, 1, 1};
    double alpha = 1;
};

// LI§4.2 with the [I] readings of live-sources.md LS§7: w = SIZE_X·W/100,
// x0 = POS_X·W/100 (likewise y); the crop removes CROP_* % of the box from
// each side (negative values are kept in the scene, drawn as 0); the picture
// is placed by CONTENT*ZOOM_MODE (SCALE_TO_FILL stretches to the box,
// SCALE_TO_FIT_MAX fits inside, SCALE_TO_FIT_MIN covers, ORIGINAL is the
// source's pixel size), scaled by CONTENT*SIZE %, and its CONTENT*CENTER point
// is put at CONTENT*POS of the box. `output` is the frame size in pixels,
// `source` the picture's.
DveGeometry dveGeometry(const codec::LiveChannelSettings &c, QSize output, QSize source);

// A GFX DVE as drawn (gfx-channels.md GFX§6, §8.2.5): KEEP_ASPECT 1 keeps the nested scene's aspect
// inside the box (letterboxed, centred: SCALE_TO_FIT_MAX), 0 stretches it; other kinds unchanged.
codec::LiveChannelSettings gfxDveSettings(const codec::LiveChannelSettings &c);

} // namespace obc::render
