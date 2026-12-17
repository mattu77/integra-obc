// Window Mask as measured (specs/plugins/window-mask.md PWM): frames of V3 and V4 scenes made by
// commands against the rectangle's law evaluated here — percent of the output, position and size
// truncated separately, the bottom anchor, single precision, sizes of zero and below (PWM§3) —,
// what is clipped (the container's own geometry and its subtree, nothing else; a nested mask
// replaces the outer one, PWM§5), tracking with the box rules and fallbacks of V3 and V4
// (PWM§4), Mask Source / Mask Target inside a window, the whole-pixel edge (PWM§6), a frame of
// another size, the commands (PWM§2) and the stored form with the V3 write-back (PWM§7). Uses
// only OBC's own data (the expectations are the law's, not recorded frames); the render checks
// skip when no QRhi backend can be created.
#include "MaskTestUtil.h"

#include "render/AssetLibrary.h"
#include "render/WindowMask.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTemporaryDir>

#include <cmath>

using namespace obc;
using namespace obc::masks;

namespace {

const QColor kRed(255, 0, 0), kGreen(0, 255, 0), kBlue(0, 0, 255);
constexpr QRgb Red = 0xFFFF0000, Green = 0xFF00FF00, Blue = 0xFF0000FF;
constexpr int N = 1920, M = 1080;
// Pixels per unit at z = 0 for the default camera (0 0 500, 45°) in a 1080-line frame.
const double K = 540.0 / std::tan(22.5 * M_PI / 180.0) / 500.0;

// A rectangle of the frame: left, right, top, bottom in top-down pixels, right / bottom exclusive.
struct Box {
    int l = 0, r = 0, t = 0, b = 0;
    bool empty() const { return r <= l || b <= t; }
    bool operator==(const Box &o) const { return (empty() && o.empty()) || (l == o.l && r == o.r && t == o.t && b == o.b); }
    QByteArray text() const
    {
        return empty() ? QByteArray("nothing")
                       : QByteArray::number(l) + ' ' + QByteArray::number(r) + ' ' + QByteArray::number(t) + ' ' + QByteArray::number(b);
    }
};
const Box kWhole{0, N, 0, M};

// The law of PWM§3, written out here: the scissor of POSITION / SIZE given in pixels of the
// N × M output, in single precision. `unclipped`: a negative size in V3.
struct Law {
    bool unclipped = false;
    Box box;
};
Law lawOfPixels(float px, float py, float sw, float sh, bool v4)
{
    auto tr = [](float v) { return int(std::trunc(v)); };
    volatile float fromBottom = float(M) - py;
    volatile float yf = fromBottom - sh;
    const int x = tr(px), w = tr(sw), y = tr(yf), h = tr(sh);
    Law l;
    if (w < 0 || h < 0) {
        l.unclipped = !v4;
        return l;
    }
    if (w == 0 || h == 0)
        return l;
    l.box = Box{std::clamp(x, 0, N), std::clamp(x + w, 0, N), std::clamp(M - y - h, 0, M), std::clamp(M - y, 0, M)};
    return l;
}
float percentToPixels(float percent, int n)
{
    volatile float product = percent * float(n);
    return product / 100.0f;
}
Law lawOfPercent(float posX, float posY, float sizeX, float sizeY, bool v4)
{
    return lawOfPixels(percentToPixels(posX, N), percentToPixels(posY, M), percentToPixels(sizeX, N), percentToPixels(sizeY, M), v4);
}

// The screen box of a w × h rectangle at (x, y, 0): xmin xmax ymin ymax, top-down pixels.
std::array<double, 4> screenBox(double w, double h, double x, double y)
{
    return {N / 2.0 + K * (x - w / 2), N / 2.0 + K * (x + w / 2), M / 2.0 - K * (y + h / 2), M / 2.0 - K * (y - h / 2)};
}
// PWM§4.1: the percent values a V3 scene makes of a tracked box.
std::array<float, 4> percentV3(const std::array<double, 4> &b)
{
    return {float(100.0 * b[0] / (N - 1)), float(100.0 * (b[2] - 1) / (M - 1)), float(100.0 * (b[1] - b[0]) / (N - 2)),
            float(100.0 * (b[3] - b[2]) / (M - 2))};
}
Law lawOfTracked(const std::array<double, 4> &b, bool v4)
{
    if (v4) // PWM§4.2: plain pixels
        return lawOfPixels(float(b[0]), float(b[2]), float(b[1] - b[0]), float(b[3] - b[2]), true);
    const std::array<float, 4> p = percentV3(b);
    return lawOfPercent(p[0], p[1], p[2], p[3], false);
}

// Where the frame holds `colour`: the bounding box of those pixels, and whether they fill it.
struct Seen {
    Box box;
    bool solid = true;
};
Seen seen(const QImage &image, QRgb colour)
{
    Seen s;
    int l = image.width(), r = 0, t = image.height(), b = 0;
    qint64 count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixel(x, y) != colour)
                continue;
            ++count;
            l = std::min(l, x);
            r = std::max(r, x + 1);
            t = std::min(t, y);
            b = std::max(b, y + 1);
        }
    }
    if (count) {
        s.box = Box{l, r, t, b};
        s.solid = count == qint64(r - l) * (b - t);
    }
    return s;
}

// A Window Mask container `w` (no geometry) at the origin with a red child `k` that fills the
// frame; POSITION 30 20, SIZE 25 40.
struct Scene {
    Session s;
    bool v4 = false;
    QString sc, w, k;

    explicit Scene(bool v4_, bool withMask = true) : v4(v4_)
    {
        sc = s.newScene(v4);
        w = container(s, sc, QStringLiteral("w"));
        if (withMask) {
            s.run(w + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
            window(30, 20, 25, 40);
        }
        k = colourRect(s, sc, v4, QStringLiteral("k"), 800, 500, 0, 0, 0, kRed, QStringLiteral("DOWN ") + w);
    }
    QString run(const QString &c) { return s.run(c); }
    void window(double x, double y, double sx, double sy, const QString &c = {})
    {
        const QString at = c.isEmpty() ? w : c;
        s.run(QStringLiteral("%1*WINDOW_MASK*POSITION SET %2 %3").arg(at).arg(x, 0, 'g', 12).arg(y, 0, 'g', 12));
        s.run(QStringLiteral("%1*WINDOW_MASK*SIZE SET %2 %3").arg(at).arg(sx, 0, 'g', 12).arg(sy, 0, 'g', 12));
    }
    QString rect(const QString &name, double rw, double rh, double x, double y, double z, const QColor &c, const QString &place)
    {
        return colourRect(s, sc, v4, name, rw, rh, x, y, z, c, place);
    }
    // An invisible rectangle to track (alpha 0 objects track, PWM§4).
    QString tracked(const QString &name, double rw, double rh, double x, double y, const QString &place)
    {
        QColor c = kGreen;
        c.setAlphaF(0);
        return colourRect(s, sc, v4, name, rw, rh, x, y, 0, c, place);
    }
    void track(const QString &origin, const QString &object = {})
    {
        s.run(w + QStringLiteral("*WINDOW_MASK*TRACK*OBJECT_ORIGIN SET ") + origin);
        if (!object.isEmpty())
            s.run(w + QStringLiteral("*WINDOW_MASK*TRACK*OBJECT SET ") + object);
        s.run(w + QStringLiteral("*WINDOW_MASK*TRACK*ACTIVE SET 1"));
    }
};

DrawOptions full(int samples = 1)
{
    DrawOptions o;
    o.size = QSize(N, M);
    o.samples = samples;
    return o;
}

} // namespace

#define SEEN(frame, colour, want)                                                                                          \
    do {                                                                                                                   \
        const Seen seen_ = seen((frame).image, colour);                                                                    \
        QVERIFY2(seen_.box == (want), (QByteArray(#colour " seen at ") + seen_.box.text() + ", expected " + (want).text()).constData()); \
        QVERIFY2(seen_.solid, #colour " does not fill its box");                                                           \
    } while (false)

class TstWindowMask : public QObject
{
    Q_OBJECT

    std::unique_ptr<render::OffscreenRenderer> m_renderer;

    Frame draw(Scene &b, const DrawOptions &o = full()) { return masks::draw(*m_renderer, b.s, b.sc, o); }
    static void engines()
    {
        QTest::addColumn<bool>("v4");
        QTest::newRow("V3") << false;
        QTest::newRow("V4") << true;
    }

private slots:
    void initTestCase()
    {
        QString e;
        m_renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
        if (!m_renderer)
            qInfo("no QRhi backend (%s): frame checks skipped", qPrintable(e));
        else
            qInfo("renderer: %s / %s", qPrintable(m_renderer->backendName()), qPrintable(m_renderer->deviceName()));
    }

    // --- the law, without a frame ---------------------------------------------------------------

    // PWM§3: the numbers of the specification, and render::windowScissor against the law written
    // out above over a grid of quarter pixels.
    void lawNumbers()
    {
        const QSize out(N, M);
        auto lrtb = [&](float x, float y, float sx, float sy, bool v4) {
            const render::WindowScissor s = render::windowScissor(x, y, sx, sy, out, v4);
            const auto r = s.lrtb(out);
            return std::pair<render::WindowScissor::Kind, Box>{s.kind, Box{r[0], r[1], r[2], r[3]}};
        };
        QCOMPARE(lrtb(30, 20, 25, 40, false).second, (Box{576, 1056, 216, 648}));
        QCOMPARE(lrtb(60, 30, 30, 10, true).second, (Box{1152, 1728, 324, 432}));
        QCOMPARE(lrtb(0, 0, 10, 10, false).second, (Box{0, 192, 0, 108}));
        QCOMPARE(lrtb(-10, -10, 60, 60, false).second, (Box{0, 960, 0, 540}));
        QCOMPARE(lrtb(-10, -10, 120, 120, true).second, kWhole);
        QCOMPARE(lrtb(80, 70, 40, 50, false).second, (Box{1536, 1920, 756, 1080}));
        // One pixel: 0.06 % of 1920 = 1.15 px, 0.1 % of 1080 = 1.08 px.
        QCOMPARE(lrtb(30, 20, 0.06f, 0.1f, false).second, (Box{576, 577, 217, 218}));
        // Sizes of zero and below.
        for (bool v4 : {false, true}) {
            QCOMPARE(lrtb(30, 20, 0, 0, v4).first, render::WindowScissor::Nothing);
            QCOMPARE(lrtb(30, 20, 0, 40, v4).first, render::WindowScissor::Nothing);
            QCOMPARE(lrtb(30, 20, 25, 0, v4).first, render::WindowScissor::Nothing);
            QCOMPARE(lrtb(30, 20, 0.01f, 0.01f, v4).first, render::WindowScissor::Nothing);
            QCOMPARE(lrtb(30, 20, -0.01f, 40, v4).first, render::WindowScissor::Nothing); // truncates to 0, not below
            const auto negative = v4 ? render::WindowScissor::Nothing : render::WindowScissor::Unclipped;
            QCOMPARE(lrtb(60, 60, -30, -20, v4).first, negative);
            QCOMPARE(lrtb(60, 60, -30, 20, v4).first, negative);
            QCOMPARE(lrtb(60, 60, 30, -20, v4).first, negative);
            QCOMPARE(lrtb(60, 60, -0.06f, 20, v4).first, negative); // −1.15 px
        }
        // Values no frame can hold stay defined.
        QCOMPARE(lrtb(0, 0, 1e30f, 1e30f, false).first, render::WindowScissor::Rect);
        QCOMPARE(lrtb(0, 0, 500, 500, false).second, kWhole);
        QCOMPARE(lrtb(0, 0, std::nanf(""), 10, false).first, render::WindowScissor::Nothing);
        // Quarter pixels: position, size, and both.
        int compared = 0;
        for (int v4 = 0; v4 < 2; ++v4)
            for (int i = -6; i <= 12; ++i)
                for (int j = 0; j <= 9; ++j) {
                    const float px = 576 + i * 0.25f, py = 216 + i * 0.25f, sw = 480 + j * 0.25f, sh = 432 + j * 0.25f;
                    // Percent values that are these pixels to well within a quarter.
                    const float x = px * 100 / N, y = py * 100 / M, sx = sw * 100 / N, sy = sh * 100 / M;
                    const Law want = lawOfPercent(x, y, sx, sy, v4);
                    const auto got = lrtb(x, y, sx, sy, v4);
                    QCOMPARE(got.first, render::WindowScissor::Rect);
                    QVERIFY2(got.second == want.box, (got.second.text() + " / " + want.box.text()).constData());
                    ++compared;
                }
        QCOMPARE(compared, 380);
        // Separate truncation: 576.75 + 480.75 is 1057.5, the right edge is 576 + 480.
        QCOMPARE(lrtb(576.75f * 100 / N, 20, 480.75f * 100 / N, 40, false).second, (Box{576, 1056, 216, 648}));
        // Towards zero: a position of −0.5 px starts at column 0 and is 100 columns wide.
        QCOMPARE(lrtb(-0.5f * 100 / N, 0, 100.0f * 100 / N, 10, false).second, (Box{0, 100, 0, 108}));
        // The bottom is anchored: 216.5 + 432.25 = 648.75 ends at row 649, 432 rows high.
        QCOMPARE(lrtb(30, 216.5f * 100 / M, 25, 432.25f * 100 / M, true).second, (Box{576, 1056, 217, 649}));
        // PWM§4.1: the V3 percent values of a tracked box (the specification's example: a 200 × 100
        // rectangle at −150 60) and the rectangle they give; PWM§4.2: the same box in V4.
        const std::array<double, 4> b = screenBox(200, 100, -150, 60);
        const std::array<float, 4> p = render::trackedPercentV3({b[0], b[1], b[2], b[3]}, out);
        QVERIFY(std::abs(p[0] - 16.058489f) < 1e-5f && std::abs(p[1] - 23.372698f) < 1e-5f);
        QVERIFY(std::abs(p[2] - 27.188219f) < 1e-5f && std::abs(p[3] - 24.186930f) < 1e-5f);
        QCOMPARE(lrtb(p[0], p[1], p[2], p[3], false).second, (Box{308, 830, 253, 514}));
        const auto r4 = render::trackedScissorV4({b[0], b[1], b[2], b[3]}, out).lrtb(out);
        QCOMPARE((Box{r4[0], r4[1], r4[2], r4[3]}), (Box{308, 829, 254, 514})); // 521 wide, 260 high, the bottom at ceil(513.93)
    }

    // --- the manual rectangle in frames ---------------------------------------------------------

    void manual_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::addColumn<double>("x");
        QTest::addColumn<double>("y");
        QTest::addColumn<double>("sx");
        QTest::addColumn<double>("sy");
        struct Row {
            const char *name;
            double x, y, sx, sy;
        };
        const Row rows[] = {
            {"a", 30, 20, 25, 40},
            {"b", 60, 30, 30, 10},
            {"default", 0, 0, 10, 10},
            {"out", 80, 70, 40, 50},
            {"negative position", -10, -10, 60, 60},
            {"whole", -10, -10, 120, 120},
            {"one pixel", 30, 20, 0.06, 0.1},
            {"position +0.25 px", 576.25 * 100 / N, 216.25 * 100 / M, 25, 40},
            {"position +0.75 px", 576.75 * 100 / N, 216.75 * 100 / M, 25, 40},
            {"size +0.5 px", 30, 20, 480.5 * 100 / N, 432.5 * 100 / M},
            {"both +0.75 px", 576.75 * 100 / N, 216.75 * 100 / M, 480.75 * 100 / N, 432.75 * 100 / M},
            {"left of the frame by half a pixel", -0.5 * 100 / N, -0.5 * 100 / M, 25, 40},
        };
        for (bool v4 : {false, true})
            for (const Row &r : rows)
                QTest::newRow((QByteArray(v4 ? "V4 " : "V3 ") + r.name).constData()) << v4 << r.x << r.y << r.sx << r.sy;
    }
    void manual()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        QFETCH(double, x);
        QFETCH(double, y);
        QFETCH(double, sx);
        QFETCH(double, sy);
        Scene b(v4);
        b.window(x, y, sx, sy);
        const Law want = lawOfPercent(float(x), float(y), float(sx), float(sy), v4);
        QVERIFY(!want.unclipped && !want.box.empty());
        const Frame f = draw(b);
        SEEN(f, Red, want.box);
        // Outside the window nothing is written: colour and alpha 0.
        qint64 other = 0;
        for (int py = 0; py < M; ++py)
            for (int px = 0; px < N; ++px)
                other += f.image.pixel(px, py) != Red && f.image.pixel(px, py) != 0;
        QCOMPARE(other, 0);
    }

    // PWM§3: a size that truncates to 0 draws nothing; a negative one: V3 unclipped, V4 nothing.
    void degenerate_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::addColumn<double>("sx");
        QTest::addColumn<double>("sy");
        QTest::addColumn<int>("kind"); // 0 nothing, 1 unclipped in V3 / nothing in V4
        struct Row {
            const char *name;
            double sx, sy;
            int kind;
        };
        const Row rows[] = {{"0 0", 0, 0, 0},        {"0 40", 0, 40, 0},       {"25 0", 25, 0, 0},      {"0.01 0.01", 0.01, 0.01, 0},
                            {"-0.01 40", -0.01, 40, 0}, {"-30 -20", -30, -20, 1}, {"-30 20", -30, 20, 1}, {"30 -20", 30, -20, 1}};
        for (bool v4 : {false, true})
            for (const Row &r : rows)
                QTest::newRow((QByteArray(v4 ? "V4 " : "V3 ") + r.name).constData()) << v4 << r.sx << r.sy << r.kind;
    }
    void degenerate()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        QFETCH(double, sx);
        QFETCH(double, sy);
        QFETCH(int, kind);
        Scene b(v4);
        b.window(60, 60, sx, sy);
        const Frame f = draw(b);
        SEEN(f, Red, (kind == 1 && !v4 ? kWhole : Box{}));
    }

    // --- what is clipped (PWM§5) ----------------------------------------------------------------

    // The container's own geometry and its subtree; siblings before and after are untouched.
    void scope_data() { engines(); }
    void scope()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Session s;
        const QString sc = s.newScene(v4);
        // before (green, behind), the mask container with its own blue geometry, a red child and a
        // grandchild, after (green).
        const QString before = colourRect(s, sc, v4, QStringLiteral("before"), 60, 60, -300, 150, 0, kGreen);
        const QString w = colourRect(s, sc, v4, QStringLiteral("w"), 200, 200, 0, 0, 0, kBlue, QStringLiteral("BOTTOM ") + before);
        const QString k = colourRect(s, sc, v4, QStringLiteral("k"), 100, 100, 200, 0, 0, kRed, QStringLiteral("DOWN ") + w);
        const QString after = colourRect(s, sc, v4, QStringLiteral("after"), 60, 60, 300, -150, 0, kGreen, QStringLiteral("BOTTOM ") + w);
        auto geometry = [](double rw, double rh, double x, double y) {
            const std::array<double, 4> bx = screenBox(rw, rh, x, y);
            return Box{int(std::lround(bx[0])), int(std::lround(bx[1])), int(std::lround(bx[2])), int(std::lround(bx[3]))};
        };
        auto cut = [](Box a, const Box &by) {
            a.l = std::max(a.l, by.l);
            a.r = std::min(a.r, by.r);
            a.t = std::max(a.t, by.t);
            a.b = std::min(a.b, by.b);
            return a;
        };
        const Box own = geometry(200, 200, 0, 0), child = geometry(100, 100, 200, 0);
        Frame f = masks::draw(*m_renderer, s, sc, full());
        SEEN(f, Blue, own);
        SEEN(f, Red, child);
        const Seen greens = seen(f.image, Green);
        // The window: columns 864 … 1343, rows 432 … 593 — through the own geometry and the child.
        s.run(w + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
        s.run(w + QStringLiteral("*WINDOW_MASK*POSITION SET 45 40"));
        s.run(w + QStringLiteral("*WINDOW_MASK*SIZE SET 25 15"));
        const Box window = lawOfPercent(45, 40, 25, 15, v4).box;
        QCOMPARE(window, (Box{864, 1344, 432, 594}));
        f = masks::draw(*m_renderer, s, sc, full());
        SEEN(f, Blue, cut(own, window));
        SEEN(f, Red, cut(child, window));
        QCOMPARE(seen(f.image, Green).box, greens.box); // both siblings as before
        // The container's own transformation does not move the window (percent of the output).
        s.run(w + QStringLiteral("*TRANSFORMATION*POSITION SET 40 20 0"));
        s.run(w + QStringLiteral("*TRANSFORMATION*SCALING SET 1.5 1.5 1"));
        f = masks::draw(*m_renderer, s, sc, full());
        const Seen moved = seen(f.image, Blue);
        QVERIFY(moved.box.l >= window.l && moved.box.r <= window.r && moved.box.t == window.t && moved.box.b == window.b);
        s.run(w + QStringLiteral("*TRANSFORMATION*POSITION SET 0 0 0"));
        s.run(w + QStringLiteral("*TRANSFORMATION*SCALING SET 1 1 1"));
        // ACTIVE 0: no clipping.
        s.run(w + QStringLiteral("*WINDOW_MASK*ACTIVE SET 0"));
        f = masks::draw(*m_renderer, s, sc, full());
        SEEN(f, Blue, own);
        SEEN(f, Red, child);
        // A size of 0: the own geometry and the subtree are gone, the siblings stay.
        s.run(w + QStringLiteral("*WINDOW_MASK*ACTIVE SET 1"));
        s.run(w + QStringLiteral("*WINDOW_MASK*SIZE SET 0 0"));
        f = masks::draw(*m_renderer, s, sc, full());
        SEEN(f, Blue, Box{});
        SEEN(f, Red, Box{});
        QCOMPARE(seen(f.image, Green).box, greens.box);
        // The hidden mask container draws nothing.
        s.run(w + QStringLiteral("*WINDOW_MASK*SIZE SET 25 15"));
        s.run(w + QStringLiteral("*ACTIVE SET 0"));
        f = masks::draw(*m_renderer, s, sc, full());
        SEEN(f, Blue, Box{});
        SEEN(f, Red, Box{});
    }

    // Nested masks replace, they do not intersect; the outer one is back after the inner subtree.
    void nesting_data() { engines(); }
    void nesting()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Scene b(v4); // outer window 30 20 / 25 40: 576 1056 216 648, the red child fills it
        const Box outer = lawOfPercent(30, 20, 25, 40, v4).box;
        // An inner mask container after `k` with a blue child, then a green child of the outer one.
        const QString in = container(b.s, b.sc, QStringLiteral("in"), QStringLiteral("BOTTOM ") + b.k);
        b.run(in + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
        const QString ik = b.rect(QStringLiteral("ik"), 800, 500, 0, 0, 1, kBlue, QStringLiteral("DOWN ") + in);
        const QString later = b.rect(QStringLiteral("later"), 800, 500, 0, 0, -1, kGreen, QStringLiteral("BOTTOM ") + in);
        Q_UNUSED(ik);
        Q_UNUSED(later);
        // (1) The inner window overlaps the outer one and reaches outside it.
        b.window(50, 50, 30, 30, in);
        const Box inner = lawOfPercent(50, 50, 30, 30, v4).box;
        QVERIFY(inner.r > outer.r && inner.b > outer.b && inner.l < outer.r && inner.t < outer.b);
        Frame f = draw(b);
        SEEN(f, Blue, inner); // its own rectangle only, also outside the outer one
        // The outer container's children before and after the inner one keep the outer rectangle:
        // red in front of green inside it, minus what the blue covers.
        const Seen red = seen(f.image, Red);
        QCOMPARE(red.box, outer);
        QCOMPARE(seen(f.image, Green).box, Box{});
        b.run(b.k + QStringLiteral("*ACTIVE SET 0"));
        f = draw(b);
        QCOMPARE(seen(f.image, Green).box, outer); // the later child: cut by the outer rectangle again
        b.run(b.k + QStringLiteral("*ACTIVE SET 1"));
        // (2) Disjoint windows: the inner one still draws.
        b.window(70, 70, 20, 20, in);
        f = draw(b);
        SEEN(f, Blue, lawOfPercent(70, 70, 20, 20, v4).box);
        SEEN(f, Red, outer);
        // (3) Inner ACTIVE 0: the outer rectangle applies to it.
        b.run(in + QStringLiteral("*WINDOW_MASK*ACTIVE SET 0"));
        f = draw(b);
        SEEN(f, Blue, outer);
        // (4) Outer ACTIVE 0: only the inner one clips.
        b.run(in + QStringLiteral("*WINDOW_MASK*ACTIVE SET 1"));
        b.run(b.w + QStringLiteral("*WINDOW_MASK*ACTIVE SET 0"));
        f = draw(b);
        SEEN(f, Blue, lawOfPercent(70, 70, 20, 20, v4).box);
        QCOMPARE(seen(f.image, Red).box.l, 0);
        b.run(b.w + QStringLiteral("*WINDOW_MASK*ACTIVE SET 1"));
        // (5) An inner negative size: V3 draws the inner subtree in full, also under the outer
        // mask; V4 draws nothing of it.
        b.window(60, 60, -30, -20, in);
        f = draw(b);
        SEEN(f, Blue, (v4 ? Box{} : kWhole));
        // (6) An inner size of 0: nothing of the inner subtree, the outer one is untouched.
        b.window(60, 60, 0, 0, in);
        f = draw(b);
        SEEN(f, Blue, Box{});
        SEEN(f, Red, outer);
    }

    // --- tracking (PWM§4) -----------------------------------------------------------------------

    // The four origins and "nothing to track": the manual rectangle.
    void trackingOrigins_data() { engines(); }
    void trackingOrigins()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Scene b(v4);
        const Box manual = lawOfPercent(30, 20, 25, 40, v4).box;
        // Tracking without an object (CUSTOM, the default origin): the manual rectangle.
        b.run(b.w + QStringLiteral("*WINDOW_MASK*TRACK*ACTIVE SET 1"));
        Frame f = draw(b);
        SEEN(f, Red, manual);
        // PREVIOUS on the first sibling, NEXT on the last: nothing to track.
        b.track(QStringLiteral("PREVIOUS"));
        SEEN(draw(b), Red, manual);
        b.track(QStringLiteral("NEXT"));
        SEEN(draw(b), Red, manual);
        // Three tracked rectangles: before, after, and one elsewhere for CUSTOM.
        const QString prev = b.tracked(QStringLiteral("prev"), 200.3, 100.7, -150.1, 60.2, QStringLiteral("TOP ") + b.w);
        const QString next = b.tracked(QStringLiteral("next"), 150.3, 120.7, 100.1, -70.2, QStringLiteral("BOTTOM ") + b.w);
        const QString other = b.tracked(QStringLiteral("other"), 90.3, 210.7, 250.1, 40.2, QStringLiteral("BOTTOM ") + next);
        const Law lp = lawOfTracked(screenBox(200.3, 100.7, -150.1, 60.2), v4), ln = lawOfTracked(screenBox(150.3, 120.7, 100.1, -70.2), v4),
                  lo = lawOfTracked(screenBox(90.3, 210.7, 250.1, 40.2), v4);
        Q_UNUSED(prev);
        b.track(QStringLiteral("PREVIOUS"));
        SEEN(draw(b), Red, lp.box);
        b.track(QStringLiteral("NEXT"));
        SEEN(draw(b), Red, ln.box);
        b.track(QStringLiteral("CUSTOM"), other);
        SEEN(draw(b), Red, lo.box);
        // POSITION / SIZE have no effect while a box is tracked, and keep their values.
        b.window(10, 10, 5, 5);
        SEEN(draw(b), Red, lo.box);
        QCOMPARE(b.run(b.w + QStringLiteral("*WINDOW_MASK*POSITION GET")), QStringLiteral("10.000000 10.000000"));
        QCOMPARE(b.run(b.w + QStringLiteral("*WINDOW_MASK*SIZE GET")), QStringLiteral("5.000000 5.000000"));
        // FIRSTCHILD: the red child itself (800 × 500: larger than the frame).
        b.track(QStringLiteral("FIRSTCHILD"));
        SEEN(draw(b), Red, kWhole);
        // Tracking off: the manual rectangle again.
        b.run(b.w + QStringLiteral("*WINDOW_MASK*TRACK*ACTIVE SET 0"));
        SEEN(draw(b), Red, lawOfPercent(10, 10, 5, 5, v4).box);
        // The mask's ACTIVE 0 switches the tracking off with it.
        b.track(QStringLiteral("CUSTOM"), other);
        b.run(b.w + QStringLiteral("*WINDOW_MASK*ACTIVE SET 0"));
        SEEN(draw(b), Red, kWhole);
    }

    // The box follows the tracked container's transformation, a parent's and the camera; V3
    // widens it by the N − 1 / N − 2 arithmetic, V4 takes the pixels.
    void trackingBox_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::addColumn<int>("variant");
        const char *names[] = {"plain", "scaled", "rotated z", "under a parent", "camera moved", "depth"};
        for (bool v4 : {false, true})
            for (int i = 0; i < 6; ++i)
                QTest::newRow((QByteArray(v4 ? "V4 " : "V3 ") + names[i]).constData()) << v4 << i;
    }
    void trackingBox()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        QFETCH(int, variant);
        Scene b(v4);
        // The tracked 200.3 × 100.7 rectangle at (−150.1, 60.2); its corners in the world.
        const double w = 200.3, h = 100.7;
        double cx = -150.1, cy = 60.2, cz = 0, sx = 1, sy = 1, rot = 0, camX = 0, camY = 0;
        QString place = QStringLiteral("BOTTOM ") + b.w;
        if (variant == 3) {
            const QString pa = container(b.s, b.sc, QStringLiteral("pa"), place);
            b.run(pa + QStringLiteral("*TRANSFORMATION*POSITION SET 30 -20 0"));
            b.run(pa + QStringLiteral("*TRANSFORMATION*SCALING SET 1.5 0.5 1"));
            place = QStringLiteral("DOWN ") + pa;
        }
        const QString o = b.tracked(QStringLiteral("o"), w, h, cx, cy, place);
        if (variant == 1) {
            sx = 1.7;
            sy = 0.6;
            b.run(o + QStringLiteral("*TRANSFORMATION*SCALING SET 1.7 0.6 1"));
        } else if (variant == 2) {
            rot = 30;
            b.run(o + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 0 30"));
        } else if (variant == 4) {
            camX = 40;
            camY = -25;
            b.run(b.sc + QStringLiteral("*CAMERA1*POSITION SET 40 -25 500"));
        } else if (variant == 5) {
            cz = -200;
            b.run(o + QStringLiteral("*TRANSFORMATION*POSITION SET -150.1 60.2 -200"));
        }
        b.track(QStringLiteral("CUSTOM"), o);
        // The four corners: local → (scale, rotate, translate) → parent → screen.
        std::array<double, 4> box{1e9, -1e9, 1e9, -1e9};
        const double cr = std::cos(rot * M_PI / 180), sr = std::sin(rot * M_PI / 180);
        for (int i = 0; i < 4; ++i) {
            const double lx = (i & 1 ? w / 2 : -w / 2) * sx, ly = (i & 2 ? h / 2 : -h / 2) * sy;
            double x = cx + lx * cr - ly * sr, y = cy + lx * sr + ly * cr;
            if (variant == 3) {
                x = 30 + 1.5 * x;
                y = -20 + 0.5 * y;
            }
            const double k = 540.0 / std::tan(22.5 * M_PI / 180.0) / (500.0 - cz);
            const double px = N / 2.0 + k * (x - camX), py = M / 2.0 - k * (y - camY);
            box = {std::min(box[0], px), std::max(box[1], px), std::min(box[2], py), std::max(box[3], py)};
        }
        // The expectation holds only away from a pixel boundary (the projection is computed in
        // double precision here and in the renderer, not bit for bit the same way).
        const Law want = lawOfTracked(box, v4);
        const Frame f = draw(b);
        const Seen got = seen(f.image, Red);
        QVERIFY(got.solid);
        QVERIFY2(std::abs(got.box.l - want.box.l) + std::abs(got.box.r - want.box.r) + std::abs(got.box.t - want.box.t) + std::abs(got.box.b - want.box.b) == 0,
                 (got.box.text() + ", expected " + want.box.text()).constData());
        // V3 against V4: the same box gives a V3 window that starts further right / lower by
        // x / 1919 and is wider by (N / (N − 2)).
        if (!v4) {
            const Law plain = lawOfTracked(box, true);
            QVERIFY(want.box.r >= plain.box.r && want.box.l >= plain.box.l);
        }
    }

    // Which box: V3 the tracked container's own geometry, V4 its visible subtree; the fallbacks.
    void trackingKinds_data() { engines(); }
    void trackingKinds()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Scene b(v4);
        const Box manual = lawOfPercent(30, 20, 25, 40, v4).box;
        // A group at (−50.1, 20.2) with two children.
        const QString g = container(b.s, b.sc, QStringLiteral("g"), QStringLiteral("BOTTOM ") + b.w);
        b.run(g + QStringLiteral("*TRANSFORMATION*POSITION SET -50.1 20.2 0"));
        const QString c1 = b.tracked(QStringLiteral("c1"), 60.3, 40.7, -100, 50, QStringLiteral("DOWN ") + g);
        const QString c2 = b.tracked(QStringLiteral("c2"), 40.3, 80.7, 120, -60, QStringLiteral("BOTTOM ") + c1);
        b.track(QStringLiteral("CUSTOM"), g);
        auto unite = [](const std::array<double, 4> &a, const std::array<double, 4> &c) {
            return std::array<double, 4>{std::min(a[0], c[0]), std::max(a[1], c[1]), std::min(a[2], c[2]), std::max(a[3], c[3])};
        };
        const std::array<double, 4> b1 = screenBox(60.3, 40.7, -150.1, 70.2), b2 = screenBox(40.3, 80.7, 69.9, -39.8);
        Frame f = draw(b);
        // V3: a group has no geometry — a box of no size, nothing is drawn. V4: the children's union.
        SEEN(f, Red, (v4 ? lawOfTracked(unite(b1, b2), true).box : Box{}));
        // A hidden child is left out of the V4 box.
        b.run(c2 + QStringLiteral("*ACTIVE SET 0"));
        SEEN(draw(b), Red, (v4 ? lawOfTracked(b1, true).box : Box{}));
        // An empty group: nothing in both.
        b.run(c1 + QStringLiteral("*ACTIVE SET 0"));
        SEEN(draw(b), Red, Box{});
        b.run(c1 + QStringLiteral("*ACTIVE SET 1"));
        b.run(c2 + QStringLiteral("*ACTIVE SET 1"));
        // A container with geometry and a child: V3 its own geometry only, V4 both.
        const QString o = b.tracked(QStringLiteral("o"), 100.3, 50.7, -200.1, -100.2, QStringLiteral("BOTTOM ") + g);
        const QString oc = b.tracked(QStringLiteral("oc"), 30.3, 30.7, 150, 100, QStringLiteral("DOWN ") + o);
        Q_UNUSED(oc);
        const std::array<double, 4> bo = screenBox(100.3, 50.7, -200.1, -100.2), boc = screenBox(30.3, 30.7, -50.1, -0.2);
        b.track(QStringLiteral("CUSTOM"), o);
        SEEN(draw(b), Red, lawOfTracked(v4 ? unite(bo, boc) : bo, v4).box);
        // Hidden — itself or an ancestor: V3 the manual rectangle, V4 nothing.
        b.run(o + QStringLiteral("*ACTIVE SET 0"));
        SEEN(draw(b), Red, (v4 ? Box{} : manual));
        b.run(o + QStringLiteral("*ACTIVE SET 1"));
        b.track(QStringLiteral("CUSTOM"), c1);
        SEEN(draw(b), Red, lawOfTracked(b1, v4).box);
        b.run(g + QStringLiteral("*ACTIVE SET 0"));
        SEEN(draw(b), Red, (v4 ? Box{} : manual));
        b.run(g + QStringLiteral("*ACTIVE SET 1"));
        // The mask's own container: V3 its own geometry (none: nothing), V4 its subtree (the
        // red child, larger than the frame).
        b.track(QStringLiteral("CUSTOM"), b.w);
        SEEN(draw(b), Red, (v4 ? kWhole : Box{}));
        // FIRSTCHILD without children is nothing to track: the manual rectangle. (The child is
        // moved out; the mask then clips its own geometry.)
        Scene own(v4, false);
        const QString w2 = own.rect(QStringLiteral("w2"), 800, 500, 0, 0, 0, kBlue, QStringLiteral("BOTTOM ") + own.w);
        own.run(w2 + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
        own.window(30, 20, 25, 40, w2);
        own.run(w2 + QStringLiteral("*WINDOW_MASK*TRACK*OBJECT_ORIGIN SET FIRSTCHILD"));
        own.run(w2 + QStringLiteral("*WINDOW_MASK*TRACK*ACTIVE SET 1"));
        SEEN(draw(own), Blue, manual);
        // … and tracking itself: the own geometry's box in both engines.
        own.run(w2 + QStringLiteral("*GEOM*width SET 200.3"));
        own.run(w2 + QStringLiteral("*GEOM*height SET 100.7"));
        own.run(w2 + QStringLiteral("*TRANSFORMATION*POSITION SET -150.1 60.2 0"));
        own.run(w2 + QStringLiteral("*WINDOW_MASK*TRACK*OBJECT_ORIGIN SET CUSTOM"));
        own.run(w2 + QStringLiteral("*WINDOW_MASK*TRACK*OBJECT SET ") + w2);
        const Seen self = seen(draw(own).image, Blue);
        const Box selfWant = lawOfTracked(screenBox(200.3, 100.7, -150.1, 60.2), v4).box;
        // The geometry is its own box: what is seen is the geometry cut by the window made of it.
        QVERIFY2(std::abs(self.box.l - selfWant.l) <= 1 && std::abs(self.box.r - selfWant.r) <= 2 && std::abs(self.box.t - selfWant.t) <= 1
                     && std::abs(self.box.b - selfWant.b) <= 1,
                 (self.box.text() + " / " + selfWant.text()).constData());
    }

    // --- Mask Source / Mask Target inside a window (PWM§5) ---------------------------------------

    void maskTargetInside_data() { engines(); }
    void maskTargetInside()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        // The red child is a target; a source outside the window container cuts a hole into it.
        Scene b(v4);
        b.run(b.k + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const QString src = b.rect(QStringLiteral("s"), 100, 100, -50, 30, 0, kGreen, QStringLiteral("BOTTOM ") + b.w);
        b.run(src + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        const Box window = lawOfPercent(30, 20, 25, 40, v4).box;
        const std::array<double, 4> hb = screenBox(100, 100, -50, 30);
        const Box hole{int(std::lround(hb[0])), int(std::lround(hb[1])), int(std::lround(hb[2])), int(std::lround(hb[3]))};
        const Frame f = draw(b);
        // Both: visible = inside the window and not under the source.
        int wrong = 0;
        for (int y = 0; y < M; ++y)
            for (int x = 0; x < N; ++x) {
                const bool in = x >= window.l && x < window.r && y >= window.t && y < window.b;
                const bool cut = x >= hole.l && x < hole.r && y >= hole.t && y < hole.b;
                wrong += f.image.pixel(x, y) != (in && !cut ? Red : 0u);
            }
        QCOMPARE(wrong, 0);
        // Target and Window Mask on one container, with its own geometry.
        Session s;
        const QString sc = s.newScene(v4);
        const QString w = colourRect(s, sc, v4, QStringLiteral("w"), 800, 500, 0, 0, 0, kRed);
        s.run(w + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        s.run(w + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
        s.run(w + QStringLiteral("*WINDOW_MASK*POSITION SET 30 20"));
        s.run(w + QStringLiteral("*WINDOW_MASK*SIZE SET 25 40"));
        const QString s2 = colourRect(s, sc, v4, QStringLiteral("s"), 100, 100, -50, 30, 0, kGreen, QStringLiteral("BOTTOM ") + w);
        s.run(s2 + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        const Frame g = masks::draw(*m_renderer, s, sc, full());
        QCOMPARE(g.image, f.image);
    }

    // A source under a Window Mask masks only inside the window in V3, everywhere in V4.
    void maskSourceInside_data()
    {
        QTest::addColumn<bool>("v4");
        QTest::addColumn<bool>("sameContainer");
        QTest::newRow("V3 child") << false << false;
        QTest::newRow("V3 same container") << false << true;
        QTest::newRow("V4 child") << true << false;
        QTest::newRow("V4 same container") << true << true;
    }
    void maskSourceInside()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        QFETCH(bool, sameContainer);
        Session s;
        const QString sc = s.newScene(v4);
        QString w, src;
        if (sameContainer) {
            w = src = colourRect(s, sc, v4, QStringLiteral("s"), 300, 300, 0, 0, 0, kGreen);
        } else {
            w = container(s, sc, QStringLiteral("w"));
            src = colourRect(s, sc, v4, QStringLiteral("s"), 300, 300, 0, 0, 0, kGreen, QStringLiteral("DOWN ") + w);
        }
        s.run(src + QStringLiteral("*MASK_SOURCE SET MASK_SOURCE*MASK_SOURCE"));
        s.run(w + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
        s.run(w + QStringLiteral("*WINDOW_MASK*POSITION SET 30 20"));
        s.run(w + QStringLiteral("*WINDOW_MASK*SIZE SET 25 40"));
        const QString tg = colourRect(s, sc, v4, QStringLiteral("tg"), 800, 500, 0, 0, -1, kRed, QStringLiteral("BOTTOM ") + w);
        s.run(tg + QStringLiteral("*MASK_TARGET SET MASK_TARGET*MASK_TARGET"));
        const Box window = lawOfPercent(30, 20, 25, 40, v4).box;
        const std::array<double, 4> sb = screenBox(300, 300, 0, 0);
        const Box source{int(std::lround(sb[0])), int(std::lround(sb[1])), int(std::lround(sb[2])), int(std::lround(sb[3]))};
        QVERIFY(source.l < window.l || source.r > window.r); // the source reaches outside the window
        const Frame f = masks::draw(*m_renderer, s, sc, full());
        int wrong = 0;
        for (int y = 0; y < M; ++y)
            for (int x = 0; x < N; ++x) {
                const bool in = x >= window.l && x < window.r && y >= window.t && y < window.b;
                const bool under = x >= source.l && x < source.r && y >= source.t && y < source.b;
                const bool hole = v4 ? under : under && in;
                wrong += f.image.pixel(x, y) != (hole ? 0u : Red);
            }
        QCOMPARE(wrong, 0);
        // The window inactive: the whole source masks.
        s.run(w + QStringLiteral("*WINDOW_MASK*ACTIVE SET 0"));
        const Frame g = masks::draw(*m_renderer, s, sc, full());
        QCOMPARE(g.image.pixel(source.l + 2, source.t + 2), 0u);
        QCOMPARE(g.image.pixel(source.r + 2, source.t + 2), Red);
    }

    // --- edges and sizes (PWM§6) ----------------------------------------------------------------

    // The window's edge is a whole pixel in a multisampled frame: every pixel is in or out, while
    // a geometry edge inside the window keeps its antialiasing; blending inside is as without.
    void edges_data() { engines(); }
    void edges()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Scene b(v4);
        // A window on quarter pixels around a slanted blue rectangle in front.
        b.window(576.25 * 100 / N, 216.75 * 100 / M, 480.5 * 100 / N, 432.25 * 100 / M);
        const QString tilt = b.rect(QStringLiteral("tilt"), 120, 60, 0, 0, 1, kBlue, QStringLiteral("BOTTOM ") + b.k);
        b.run(tilt + QStringLiteral("*TRANSFORMATION*ROTATION SET 0 0 17"));
        const Box window = lawOfPercent(float(576.25 * 100 / N), float(216.75 * 100 / M), float(480.5 * 100 / N), float(432.25 * 100 / M), v4).box;
        const Frame f = draw(b, full(4));
        int partialOutside = 0, wrongInside = 0, partialBlue = 0;
        for (int y = 0; y < M; ++y)
            for (int x = 0; x < N; ++x) {
                const QRgb p = f.image.pixel(x, y);
                const bool in = x >= window.l && x < window.r && y >= window.t && y < window.b;
                if (!in)
                    partialOutside += p != 0;
                else if (qAlpha(p) != 255)
                    ++wrongInside;
                else if (p != Red && p != Blue)
                    ++partialBlue;
            }
        QCOMPARE(partialOutside, 0);
        QCOMPARE(wrongInside, 0);
        QVERIFY2(partialBlue > 50, "the geometry edge inside the window is not antialiased");
        // A half transparent child over a backdrop behind the mask container: outside the window
        // the backdrop's pixels are unchanged, inside it the child blends as without the mask.
        Session s;
        const QString sc = s.newScene(v4);
        const QString back = colourRect(s, sc, v4, QStringLiteral("back"), 900, 600, 0, 0, -50, QColor(0, 128, 0));
        const QString w = container(s, sc, QStringLiteral("w"), QStringLiteral("BOTTOM ") + back);
        QColor half = kRed;
        half.setAlphaF(0.5);
        colourRect(s, sc, v4, QStringLiteral("k"), 800, 500, 0, 0, 0, half, QStringLiteral("DOWN ") + w);
        const Frame plain = masks::draw(*m_renderer, s, sc, full());
        s.run(w + QStringLiteral("*ACTIVE SET 0"));
        const Frame backdrop = masks::draw(*m_renderer, s, sc, full());
        s.run(w + QStringLiteral("*ACTIVE SET 1"));
        s.run(w + QStringLiteral("*WINDOW_MASK SET WINDOW_MASK*WINDOW_MASK"));
        s.run(w + QStringLiteral("*WINDOW_MASK*POSITION SET 30 20"));
        s.run(w + QStringLiteral("*WINDOW_MASK*SIZE SET 25 40"));
        const Frame masked = masks::draw(*m_renderer, s, sc, full());
        const Box m = lawOfPercent(30, 20, 25, 40, v4).box;
        int wrong = 0;
        for (int y = 0; y < M; ++y)
            for (int x = 0; x < N; ++x) {
                const bool in = x >= m.l && x < m.r && y >= m.t && y < m.b;
                wrong += masked.image.pixel(x, y) != (in ? plain : backdrop).image.pixel(x, y);
            }
        QCOMPARE(wrong, 0);
        QVERIFY(plain.image.pixel(960, 540) != backdrop.image.pixel(960, 540));
    }

    // A frame of another size than the output: the rectangle's edges scaled to its pixels; the
    // law itself is the output's (640 × 360 of a 1920 × 1080 output: the edges divided by 3).
    void otherFrameSize_data() { engines(); }
    void otherFrameSize()
    {
        if (!m_renderer)
            QSKIP("no QRhi backend");
        QFETCH(bool, v4);
        Scene b(v4);
        DrawOptions o;
        const Frame f = draw(b, o); // 640 × 360
        SEEN(f, Red, (Box{192, 352, 72, 216}));
        // An evaluation for another output: the percent are of that frame.
        render::EvalOptions eo;
        eo.animate = false;
        eo.camera = b.s.scene(b.sc)->currentCamera;
        eo.v4 = native::v4Settings(*b.s.scene(b.sc));
        eo.outputSize = QSize(1280, 720);
        const render::EvaluatedScene e = render::SceneEvaluator::evaluate(b.s.mirror(b.sc).live(), eo);
        QCOMPARE(e.outputSize, QSize(1280, 720));
        bool found = false;
        for (const render::DrawItem &i : e.items)
            if (i.windowRect) {
                QCOMPARE(*i.windowRect, (std::array<int, 4>{384, 704, 144, 432}));
                found = true;
            }
        QVERIFY(found);
        render::RenderOptions ro;
        ro.size = QSize(1280, 720);
        ro.keepAlpha = true;
        const render::RenderResult r = m_renderer->render(e, ro);
        QVERIFY2(r.ok, qPrintable(r.error));
        const Seen got = seen(r.image.convertToFormat(QImage::Format_RGBA8888), Red);
        QCOMPARE(got.box, (Box{384, 704, 144, 432}));
    }

    // --- commands (PWM§2) -----------------------------------------------------------------------

    void commands_data() { engines(); }
    void commands()
    {
        QFETCH(bool, v4);
        Session s;
        const QString sc = s.newScene(v4);
        const QString c = colourRect(s, sc, v4, QStringLiteral("c"), 100, 100, 0, 0, 0, kRed);
        const QString o = container(s, sc, QStringLiteral("o"), QStringLiteral("BOTTOM ") + c);
        const QString W = c + QStringLiteral("*WINDOW_MASK");
        auto error = [&](const QString &command, const QString &why) { return QStringLiteral("ERROR <%1 > : %2").arg(command, why); };
#define REPLY(command, want)                                                                                \
    do {                                                                                                    \
        const QString command_ = (command);                                                                 \
        QCOMPARE(s.run(command_), QString(want));                                                           \
    } while (false)
#define FAILS(command, why)                                                                                 \
    do {                                                                                                    \
        const QString command_ = (command);                                                                 \
        QCOMPARE(s.run(command_), error(command_, QStringLiteral(why)));                                    \
    } while (false)
        // The built-in absent.
        REPLY(W + QStringLiteral(" GET"), QString());
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("0"));
        REPLY(W + QStringLiteral("*ACTIVE SET 1"), QString());
        REPLY(W + QStringLiteral(" GET"), QString()); // nothing was created
        for (const char *p : {"*POSITION GET", "*POSITION SET 1 2", "*SIZE GET", "*TRACK*ACTIVE GET", "*TRACK*OBJECT GET", "*TRACK*OBJECT_ORIGIN GET", "*OBJECT_TYPE GET"})
            FAILS(W + QLatin1String(p), " at location <WINDOW_MASK>");
        // The add form ignores its argument.
        REPLY(W + QStringLiteral(" SET"), QString());
        REPLY(W + QStringLiteral(" GET"), W);
        REPLY(W + QStringLiteral("*OBJECT_TYPE GET"), QStringLiteral("CVWindowMask"));
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("1"));
        REPLY(W + QStringLiteral("*POSITION GET"), QStringLiteral("0.000000 0.000000"));
        REPLY(W + QStringLiteral("*SIZE GET"), QStringLiteral("10.000000 10.000000"));
        REPLY(W + QStringLiteral("*TRACK*ACTIVE GET"), QStringLiteral("0"));
        REPLY(W + QStringLiteral("*TRACK*OBJECT GET"), QString());
        REPLY(W + QStringLiteral("*TRACK*OBJECT_ORIGIN GET"), QStringLiteral("CUSTOM"));
        // Adding again keeps the values.
        REPLY(W + QStringLiteral("*POSITION SET 30 20"), QString());
        REPLY(W + QStringLiteral("*SIZE SET 25 40"), QString());
        REPLY(W + QStringLiteral("*ACTIVE SET 0"), QString());
        REPLY(W + QStringLiteral(" SET abc"), QString());
        REPLY(W + QStringLiteral(" SET WINDOW_MASK*WINDOW_MASK"), QString());
        REPLY(W + QStringLiteral(" SET"), QString());
        REPLY(W + QStringLiteral("*POSITION GET"), QStringLiteral("30.000000 20.000000"));
        REPLY(W + QStringLiteral("*SIZE GET"), QStringLiteral("25.000000 40.000000"));
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("0"));
        REPLY(W + QStringLiteral("*ACTIVE SET ON"), QString());
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("1"));
        REPLY(W + QStringLiteral("*ACTIVE SET 2"), QString()); // BOOL class: anything but 1, ON, TRUE is 0
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("0"));
        REPLY(W + QStringLiteral("*ACTIVE SET TRUE"), QString());
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("1"));
        FAILS(W + QStringLiteral("*ACTIVE SET"), "provided arguments do not match command");
        REPLY(W + QStringLiteral("*ACTIVE GET"), QStringLiteral("1"));
        // POSITION / SIZE: two numbers, no clamp; extra numbers ignored.
        FAILS(W + QStringLiteral("*POSITION SET 1"), "provided arguments do not match command");
        REPLY(W + QStringLiteral("*POSITION SET 1 2 3"), QString());
        FAILS(W + QStringLiteral("*POSITION SET a b"), "internal error");
        REPLY(W + QStringLiteral("*POSITION GET"), QStringLiteral("1.000000 2.000000"));
        REPLY(W + QStringLiteral("*POSITION SET 1e3 -2.5e1"), QString());
        REPLY(W + QStringLiteral("*POSITION GET"), QStringLiteral("1000.000000 -25.000000"));
        REPLY(W + QStringLiteral("*POSITION SET 1,5 2"), QString());
        REPLY(W + QStringLiteral("*POSITION GET"), QStringLiteral("1.000000 2.000000"));
        REPLY(W + QStringLiteral("*SIZE SET  7   8 "), QString());
        REPLY(W + QStringLiteral("*SIZE GET"), QStringLiteral("7.000000 8.000000"));
        REPLY(W + QStringLiteral("*SIZE SET -250 300.5"), QString());
        REPLY(W + QStringLiteral("*SIZE GET"), QStringLiteral("-250.000000 300.500000"));
        REPLY(W + QStringLiteral("*SIZE SET 10 10"), QString());
        // TRACK*OBJECT: the handle and the name; an argument that names no container clears it.
        REPLY(W + QStringLiteral("*TRACK*OBJECT SET ") + o, QString());
        REPLY(W + QStringLiteral("*TRACK*OBJECT GET"), o + QStringLiteral(" o"));
        REPLY(W + QStringLiteral("*TRACK*ACTIVE GET"), QStringLiteral("0")); // setting the object does not switch tracking on
        for (const QString &clear : {QStringLiteral("#999999999"), QStringLiteral("abc"), QString(), QStringLiteral("$o")}) {
            REPLY(W + QStringLiteral("*TRACK*OBJECT SET ") + o, QString());
            REPLY((W + QStringLiteral("*TRACK*OBJECT SET ") + clear).trimmed(), QString());
            REPLY(W + QStringLiteral("*TRACK*OBJECT GET"), QString());
        }
        REPLY(W + QStringLiteral("*TRACK*OBJECT SET ") + sc + QStringLiteral("*TREE*$o"), QString());
        REPLY(W + QStringLiteral("*TRACK*OBJECT GET"), o + QStringLiteral(" o"));
        REPLY(W + QStringLiteral("*TRACK*OBJECT SET ") + c, QString()); // its own container
        REPLY(W + QStringLiteral("*TRACK*OBJECT GET"), c + QStringLiteral(" c"));
        // TRACK*OBJECT_ORIGIN: the four upper-case names.
        for (const char *n : {"PREVIOUS", "NEXT", "FIRSTCHILD", "CUSTOM"}) {
            REPLY(W + QStringLiteral("*TRACK*OBJECT_ORIGIN SET ") + QLatin1String(n), QString());
            REPLY(W + QStringLiteral("*TRACK*OBJECT_ORIGIN GET"), QLatin1String(n));
        }
        FAILS(W + QStringLiteral("*TRACK*OBJECT_ORIGIN SET next"), "provided arguments invalid");
        FAILS(W + QStringLiteral("*TRACK*OBJECT_ORIGIN SET Next"), "provided arguments invalid");
        FAILS(W + QStringLiteral("*TRACK*OBJECT_ORIGIN SET 1"), "provided arguments invalid");
        FAILS(W + QStringLiteral("*TRACK*OBJECT_ORIGIN SET"), "provided arguments do not match command");
        REPLY(W + QStringLiteral("*TRACK*OBJECT_ORIGIN GET"), QStringLiteral("CUSTOM"));
        FAILS(W + QStringLiteral("*TRACK*ACTIVE SET"), "provided arguments do not match command");
        REPLY(W + QStringLiteral("*TRACK*ACTIVE SET 1"), QString());
        REPLY(W + QStringLiteral("*TRACK*ACTIVE GET"), QStringLiteral("1"));
        // No other property exists.
        for (const char *p : {"*NOPE", "*POS_X", "*WIDTH", "*HEIGHT", "*INVERT", "*INHERITED", "*DATA", "*COMMAND_INFO", "*POSITION*X", "*TRACK", "*TRACK*OBJECT*ACTIVE"})
            FAILS(W + QLatin1String(p) + QStringLiteral(" GET"), "invalid command GET");
        // The container's property list names the built-in: after the material in a V3 scene,
        // before the material definition in a V4 one.
        const QString list = s.run(c + QStringLiteral("*DATA_EX GET 0"));
        const int at = list.indexOf(QStringLiteral("{WINDOW_MASK WINDOW_MASK %1}").arg(W));
        QVERIFY2(at > 0, qPrintable(list));
        const int material = list.indexOf(v4 ? QLatin1String("MATERIAL_DEFINITION {") : QLatin1String("{MATERIAL MATERIAL "));
        QVERIFY2(material > 0 && (v4 ? at < material : at > material), qPrintable(list));
#undef REPLY
#undef FAILS
    }

    // --- the stored form (PWM§7) ----------------------------------------------------------------

    void storedForm_data() { engines(); }
    void storedForm()
    {
        QFETCH(bool, v4);
        using namespace native::el;
        Scene b(v4);
        const QString o = b.tracked(QStringLiteral("o"), 200, 100, -150, 60, QStringLiteral("BOTTOM ") + b.w);
        auto floats = [&](const codec::AssetItem &item, quint8 *track = nullptr, QString *object = nullptr, quint32 *origin = nullptr) {
            const codec::Element root = softmask::dataOf(item);
            const codec::Element *c = softmask::containerNamed(&root, QStringLiteral("w"));
            const codec::Element *m = path(c, {0x0331, 0x0A00});
            std::array<float, 4> v{};
            for (int i = 0; i < 4; ++i)
                v[size_t(i)] = getF32(kid(m, quint16(0x0A01 + i)), -1);
            if (track)
                *track = getU8(kid(m, 0x0A06), 9);
            if (object)
                *object = getString(kid(m, 0x0A07));
            if (origin)
                *origin = getU32(tableValue(m, 1), 99);
            return v;
        };
        // Manual: the values as set; no object: no 0A07; origin CUSTOM.
        quint8 track = 9;
        QString object;
        quint32 origin = 99;
        auto first = b.s.save(b.sc, QStringLiteral("manual"));
        QVERIFY(first);
        QCOMPARE(floats(*first, &track, &object, &origin), (std::array<float, 4>{30, 20, 25, 40}));
        QCOMPARE(track, quint8(0));
        QCOMPARE(object, QString());
        QCOMPARE(origin, 3u);
        {
            const codec::Element root = softmask::dataOf(*first);
            const codec::Element *c = softmask::containerNamed(&root, QStringLiteral("w"));
            QCOMPARE(getU8(kid(c, 0x0332), 9), quint8(1));
            QVERIFY(c->childIndex(0x0332) + 1 == c->childIndex(0x0331));
        }
        // Tracking: a V3 scene stores the tracked rectangle in percent, a V4 scene the manual values.
        b.track(QStringLiteral("CUSTOM"), o);
        auto tracked = b.s.save(b.sc, QStringLiteral("tracked"));
        QVERIFY(tracked);
        const std::array<float, 4> stored = floats(*tracked, &track, &object, &origin);
        const std::array<float, 4> percent = percentV3(screenBox(200, 100, -150, 60));
        for (int i = 0; i < 4; ++i)
            QVERIFY2(std::abs(stored[size_t(i)] - (v4 ? std::array<float, 4>{30, 20, 25, 40} : percent)[size_t(i)]) < 1e-5f,
                     QByteArray::number(stored[size_t(i)], 'f', 6).constData());
        QCOMPARE(track, quint8(1));
        QCOMPARE(object, QStringLiteral("CONTAINER|T0/2"));
        // The commands still answer the manual values, before and after the save.
        QCOMPARE(b.run(b.w + QStringLiteral("*WINDOW_MASK*POSITION GET")), QStringLiteral("30.000000 20.000000"));
        QCOMPARE(b.run(b.w + QStringLiteral("*WINDOW_MASK*SIZE GET")), QStringLiteral("25.000000 40.000000"));
        // Loaded, the stored values are the manual ones.
        const QString l = b.s.load(*tracked);
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString lw = b.s.named(l, QStringLiteral("w")), lo = b.s.named(l, QStringLiteral("o"));
        QCOMPARE(b.run(lw + QStringLiteral("*WINDOW_MASK*POSITION GET")),
                 v4 ? QStringLiteral("30.000000 20.000000") : QStringLiteral("%1 %2").arg(percent[0], 0, 'f', 6).arg(percent[1], 0, 'f', 6));
        QCOMPARE(b.run(lw + QStringLiteral("*WINDOW_MASK*TRACK*OBJECT GET")), lo + QStringLiteral(" o"));
        QCOMPARE(b.run(lw + QStringLiteral("*WINDOW_MASK*TRACK*ACTIVE GET")), QStringLiteral("1"));
        // … and saved again the file is the same, byte for byte.
        const auto again = b.s.save(l, QStringLiteral("again"));
        QVERIFY(again);
        QCOMPARE(again->unit("Data")->decoded().raw, tracked->unit("Data")->decoded().raw);
        // The tracked object hidden: V3 falls back to the manual rectangle and stores it.
        b.window(10, 10, 5, 5);
        b.run(o + QStringLiteral("*ACTIVE SET 0"));
        auto hidden = b.s.save(b.sc, QStringLiteral("hidden"));
        QVERIFY(hidden);
        QCOMPARE(floats(*hidden, &track), (std::array<float, 4>{10, 10, 5, 5}));
        QCOMPARE(track, quint8(1));
        b.run(o + QStringLiteral("*ACTIVE SET 1"));
        // Tracking off: the manual values.
        b.run(b.w + QStringLiteral("*WINDOW_MASK*TRACK*ACTIVE SET 0"));
        auto off = b.s.save(b.sc, QStringLiteral("off"));
        QVERIFY(off);
        QCOMPARE(floats(*off, &track), (std::array<float, 4>{10, 10, 5, 5}));
        QCOMPARE(track, quint8(0));
        // A tracked group without geometry: V3 stores its projected origin and a size of 0.
        const QString g = container(b.s, b.sc, QStringLiteral("g"), QStringLiteral("BOTTOM ") + o);
        b.run(g + QStringLiteral("*TRANSFORMATION*POSITION SET -50 20 0"));
        b.track(QStringLiteral("CUSTOM"), g);
        auto group = b.s.save(b.sc, QStringLiteral("group"));
        QVERIFY(group);
        const std::array<float, 4> gs = floats(*group);
        const std::array<float, 4> gp = percentV3(screenBox(0, 0, -50, 20));
        const std::array<float, 4> gw = v4 ? std::array<float, 4>{10, 10, 5, 5} : std::array<float, 4>{gp[0], gp[1], 0, 0};
        for (int i = 0; i < 4; ++i)
            QVERIFY2(std::abs(gs[size_t(i)] - gw[size_t(i)]) < 1e-5f, QByteArray::number(gs[size_t(i)], 'f', 6).constData());
        if (!v4)
            QVERIFY(std::abs(gp[0] - 43.232544f) < 1e-5f && std::abs(gp[1] - 45.120758f) < 1e-5f);
        // decode → encode of the codec, byte for byte.
        const QByteArray data = tracked->unit("Data")->decoded().raw;
        auto doc = codec::SceneDocument::decode(data, tracked->referenceIds());
        QVERIFY(doc);
        QCOMPARE(doc->encode(), data);
    }
};

int main(int argc, char **argv)
{
    // Settings, data and the plugin host's state stay in a directory of this run.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.path().toLocal8Bit() + "/config");
    qputenv("XDG_DATA_HOME", home.path().toLocal8Bit() + "/data");
    qputenv("OBC_PLUGIN_STATE_DIR", home.path().toLocal8Bit() + "/state");
    QLoggingCategory::setFilterRules(QStringLiteral("obc.plugin*.info=false")); // one line per loaded module
    // A Vulkan instance needs a platform with one; nothing is shown.
    if (qEnvironmentVariable("OBC_RHI") == QLatin1String("vulkan") && !qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "xcb");
    QGuiApplication app(argc, argv);
    TstWindowMask test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_window_mask.moc"
