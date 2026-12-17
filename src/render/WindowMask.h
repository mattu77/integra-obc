// The Window Mask rectangle (specs/plugins/window-mask.md PWM§3, §4): from the percent
// values, or from the screen box of a tracked container, to the whole-pixel scissor of an
// N × M output. Single precision throughout, as the measured engine computes it.
#pragma once

#include <QSize>

#include <array>
#include <cmath>
#include <limits>

namespace obc::render {

// The scissor of a Window Mask in output pixels, origin bottom-left (PWM§3): columns
// x … x + w − 1, rows from the bottom y … y + h − 1. Not clamped to the frame.
struct WindowScissor {
    enum Kind {
        Unclipped, // a negative size in V3: the container is drawn in full
        Nothing,   // a size of 0 pixels (V4: also a negative one): nothing of the container is drawn
        Rect,
    };
    Kind kind = Unclipped;
    int x = 0, y = 0, w = 0, h = 0;

    // Left, right, top, bottom in top-down pixels of the N × M frame, right / bottom
    // exclusive, cut at the frame; an empty rectangle has right ≤ left or bottom ≤ top.
    std::array<int, 4> lrtb(QSize output) const
    {
        const qint64 l = x, r = qint64(x) + w, b = qint64(output.height()) - y, t = b - h;
        auto cut = [](qint64 v, int hi) { return int(v < 0 ? 0 : v > hi ? hi : v); };
        return {cut(l, output.width()), cut(r, output.width()), cut(t, output.height()), cut(b, output.height())};
    }
};

namespace windowmask {

// Towards zero; values outside the integers (a size of 1e30 %, nan) are held at the range's
// ends / 0 so that the result is defined.
inline int trunc(float v)
{
    if (std::isnan(v))
        return 0;
    const float lim = 1.0e9f;
    return int(std::trunc(v < -lim ? -lim : v > lim ? lim : v));
}

// Percent of the output → pixels: float32(float32(value) · N) / 100 (PWM§3).
inline float pixels(float percent, int n)
{
    volatile float product = percent * float(n); // single precision, also where the compiler would keep more
    return product / 100.0f;
}

inline WindowScissor fromPixels(float px, float py, float sw, float sh, QSize output, bool v4)
{
    WindowScissor s;
    s.x = trunc(px);
    s.w = trunc(sw);
    volatile float fromBottom = float(output.height()) - py; // py counts from the top
    volatile float y = fromBottom - sh;
    s.y = trunc(y);
    s.h = trunc(sh);
    if (s.w < 0 || s.h < 0)
        s.kind = v4 ? WindowScissor::Nothing : WindowScissor::Unclipped;
    else if (s.w == 0 || s.h == 0)
        s.kind = WindowScissor::Nothing;
    else
        s.kind = WindowScissor::Rect;
    return s;
}

} // namespace windowmask

// PWM§3: POSITION (x, y from the top) and SIZE (width, height) in percent of the output.
inline WindowScissor windowScissor(float posX, float posY, float sizeX, float sizeY, QSize output, bool v4)
{
    using namespace windowmask;
    return fromPixels(pixels(posX, output.width()), pixels(posY, output.height()), pixels(sizeX, output.width()),
                      pixels(sizeY, output.height()), output, v4);
}

// The screen box of a tracked container: top-down output pixels, not rounded.
struct TrackedBox {
    double xmin = 0, xmax = 0, ymin = 0, ymax = 0;
};

// PWM§4.1: the effective POSITION / SIZE in percent a V3 scene makes of the box (and stores
// in the saved scene); the rectangle is windowScissor() of them.
inline std::array<float, 4> trackedPercentV3(const TrackedBox &b, QSize output)
{
    const double n = output.width(), m = output.height();
    return {float(100.0 * b.xmin / (n - 1)), float(100.0 * (b.ymin - 1) / (m - 1)), float(100.0 * (b.xmax - b.xmin) / (n - 2)),
            float(100.0 * (b.ymax - b.ymin) / (m - 2))};
}

// PWM§4.2: a V4 scene takes the box as POSITION / SIZE in pixels.
inline WindowScissor trackedScissorV4(const TrackedBox &b, QSize output)
{
    return windowmask::fromPixels(float(b.xmin), float(b.ymin), float(b.xmax - b.xmin), float(b.ymax - b.ymin), output, true);
}

} // namespace obc::render
