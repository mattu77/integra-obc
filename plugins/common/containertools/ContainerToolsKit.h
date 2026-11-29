// The common model of the B4e container tools (specs/plugins/b4e.md, PB4E): the naming rules of
// Corena / Cobra / Coco (index fill of `#` runs, PB4E§2–4), the line-up of Colin (§5), the colour
// groups of Colorize (§6), the camera zoom of Object_Zoom (§9), the pixel → container mapping of
// TimeDisplace (§10) and the level choice of LOD / LODManager (§12–13). Pure functions, no Qt and
// no host calls: compiled into each B4e module and into the B4e test.
#pragma once

#include <obc/math.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace obc::ctools {

using Vec3 = obc::math::Vec3;

// --- names (PB4E§2–4) -----------------------------------------------------------------------
// `name` with the index: with `#` the index printed zero-padded to the number of `#` fills them
// left to right (more digits than `#`: the name is cut after the last `#`, PB4E-Q2 [V]); without
// `#` the index is appended (addIndex) or not. Spaces become `_` (the container naming rule).
std::string indexedName(std::string_view name, long index, bool addIndex);
// Every `#` removed.
std::string withoutHashes(std::string_view s);
// Cobra's new name for `name`, or nothing when the pattern does not match (an empty search never
// matches). posi 0 Begin, 1 End, 2 Any (first occurrence); case-sensitive.
std::optional<std::string> cobraRename(std::string_view name, std::string_view search, std::string_view replace, int posi, bool addIndex,
                                       long index);
// The first `limit` code points of a UTF-8 string (the command's 120-character cut, PB4E§0).
std::string cutCodePoints(std::string_view s, size_t limit);
std::string spacesToUnderscores(std::string_view s);

// --- Colin (PB4E§5) -------------------------------------------------------------------------
struct ColinInput {
    Vec3 a, b;                 // the two containers' positions
    double hoffs = 0, voffs = 0, zoffs = 0;
    int rotalign = 0;          // 0 Off, 1 2D, 2 3D
    bool autoorient = true, autoscale = false;
    double scaleval = 100;
    double targetWidth = 0;    // the target's bounding-box width (autoscale)
};
struct ColinResult {
    Vec3 position;
    bool rotate = false;       // rotation written (rotalign ≠ Off)
    Vec3 rotation;
    bool scale = false;        // scaling x written (autoscale with a width)
    double scaleX = 1;
};
ColinResult colin(const ColinInput &in);

// --- Colorize (PB4E§6) ----------------------------------------------------------------------
struct ColorizeGroup {
    int size = 0;
    float rgba[4] = {1, 1, 1, 1};
};
// For each of `children` children: the index of the colour it shows (−1: untouched), and the
// colour. A[10], B[10] are the size / colour tables, `def` the default colour.
struct ColorizePick {
    bool touched = false;
    float rgba[4] = {1, 1, 1, 1};
};
std::vector<ColorizePick> colorize(size_t children, const ColorizeGroup *a, const ColorizeGroup *b, const float def[4], long k, int animType);

// The container rotation (XYZ Euler angles, R = Rx·Ry·Rz) of the camera orientation
// R_cam = Ry(pan)·Rx(tilt)·Rz(−twist) (Match_It, Object_Zoom: tilt −10, pan 30 → (−11.508, 29.499,
// 5.725) [V]).
Vec3 cameraEuler(double pan, double tilt, double twist);

// --- Object_Zoom (PB4E§9) -------------------------------------------------------------------
struct ZoomInput {
    double counter = 0, destDist = 100, destSize = 100, hoffset = 0, voffset = 0;
    bool cameraSpace = false;
    Vec3 cameraPosition{0, 0, 500}, forward{0, 0, -1}, right{1, 0, 0}, up{0, 1, 0};
    Vec3 cameraRotation; // the container rotation that matches the camera (pan → y, tilt → x)
};
struct ZoomResult {
    Vec3 position, rotation;
    double scale = 1;
    bool approximate = false; // offsets outside camera space (PB4E-Q4)
};
ZoomResult objectZoom(const ZoomInput &in);

// --- TimeDisplace (PB4E§10) -----------------------------------------------------------------
// A grey image (row-major, top row first, 0 … 255) box-filtered to w × h (rounded), returned in
// the walk order: rows from the bottom up, left to right.
std::vector<int> boxFilterBottomUp(const std::vector<uint8_t> &grey, int width, int height, int w, int h);
struct DisplaceInput {
    std::vector<int> pixels;   // walk order
    bool invert = false;
    int thresholdAction = 0;   // 0 None, 1 Skip Pixel, 2 Visible, 3 Invisible
    int threshold = 0;
    double range = 60, offset = 0; // frames
    double fps = 50;
};
struct DisplaceResult {
    double seconds = 0;
    bool active = true;
};
// The time offset and active flag of each of `containers` selected containers.
std::vector<DisplaceResult> timeDisplace(const DisplaceInput &in, size_t containers);
// A name filter with `*` / `?` wildcards (Including / Excluding, PB4E§10 [D]).
bool wildcardMatch(std::string_view pattern, std::string_view name);

// --- LOD (PB4E§12–13) -----------------------------------------------------------------------
struct LodInput {
    double distance = 0;       // |camera − centre|
    double scale = 1, managerScale = 1, zoom = 45, refFovy = 45;
    bool lock = false;
    int lockCont = -1;
    std::vector<double> ranges; // range0 … range100
    int children = 0;
};
// The visible child, −1: none.
int lodLevel(const LodInput &in);

} // namespace obc::ctools
