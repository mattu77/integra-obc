// Screen Transformations section of the Transformation editor: reply parsing,
// command forms and the GUI-side rules (specs/protocol/screen-transformations.md
// ST§2, §4.9, §4.10; specs/ui/property-editors.md §3.2). Pure, no I/O.
#pragma once

#include <QString>

namespace obc::props::screen {

// The seven screen values of `#c*TRANSFORMATION*DATA GET 1 0` (ST§2.1, indices 16–22).
struct Data {
    bool valid = false;  // status token is not INVALID and the reply was complete
    QString status;      // INVALID, OK, IMAGE, TEXT ("" when the reply was short)
    double boxX = 0, boxY = 0;     // indices 16, 17 (bounding box, SCR-1)
    double pivotX = 0, pivotY = 0; // indices 18, 19 (pivot)
    double width = 0, height = 0;  // indices 21, 22
};
// Parses a DATA GET reply. `swapPairs` exchanges the two position pairs
// (SCR-1: set when the box pair turns out to be second).
Data parseData(const QString &reply, bool swapPairs = false);

// `SCREEN_POSITION GET` -> "x y valid" (ST§2.1). Returns false when the reply
// is malformed or invalid.
bool parsePositionGet(const QString &reply, double *x, double *y);
// `MAIN*SYSTEM_GLOBALS*OUTPUT_SIZE GET` -> "1920 1080".
bool parseOutputSize(const QString &reply, int *w, int *h);

// SCR-1: true when the DATA reply's first pair is not the bounding box but the
// second pair is (compared with SCREEN_POSITION GET, 0.01 px).
bool pairsSwapped(const QString &dataReply, double getX, double getY);

// Field display: the engine float rounded half away from zero (ui §3.2).
int displayValue(double v);
// Align to Pixel is drawn red when either box value is off a whole pixel by
// 0.001 or more (ui §3.2, SCR-6).
bool offPixel(double boxX, double boxY);

// --- commands (ST§2.2); `obj` is "#c*TRANSFORMATION" ------------------------
enum class Ref { BoundingBox, Pivot };
// "<obj>*SCREEN_POSITION*X SET 120 DONT_USE_AXIS_ORIGIN" (axis 0 = X, 1 = Y).
QString positionAxisSet(const QString &obj, int axis, double v, Ref ref);
// "<obj>*SCREEN_POSITION*X SET L" — letter L C R for X, T C B for Y.
QString positionAlign(const QString &obj, int axis, QChar letter);
// Align to Pixel: the truncated GET values (ST§4.9),
// "<obj>*SCREEN_POSITION SET 829.000000 409.000000 DONT_USE_AXIS_ORIGIN".
QString alignToPixel(const QString &obj, double getX, double getY);
QString positionGet(const QString &obj);
// "<obj>*SCREEN_SIZE*X SET 520".
QString sizeAxisSet(const QString &obj, int axis, double v);
// Scale to Screen (ST§4.10): "<obj>*SCREEN_SIZE SET 1920.000000 1080.000000".
QString scaleToScreen(const QString &obj, int w, int h);
// Scale to Image: "<obj>*SCREEN_SIZE RESET".
QString scaleToImage(const QString &obj);
QString faceCamera(const QString &obj);     // "<obj>*ROTATION FACE_CAMERA"
QString centerToCamera(const QString &obj); // "<obj>*POSITION CENTER_TO_CAMERA"
QString dataGet(const QString &obj);        // "<obj>*DATA GET 1 0"

} // namespace obc::props::screen
