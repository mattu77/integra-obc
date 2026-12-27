// The pages of the plugins whose original page is a custom (JAVASCRIPT) one with tabs, curve and colour
// ramp editors (plugins/particles.md §6.2 for RFxSmoke and Particle System; the Container / Text FX "Plus
// Plus" curves and the Wave envelope follow the same editors). OBC builds them from the descriptor: no
// field is added or removed (obc-no-obc-only-fields), the layout only groups the parameters into a top
// block and tabs, draws the curve strings as curves and the colour strings as ramps, hides the custom
// page's plumbing (`*return_value*`, Wave's derived `res`) and greys the parameters of the modes that
// are not selected. Pure data and string functions, no I/O.
#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <functional>

namespace obc::props {

// ---------------------------------------------------------------------------
// The curve strings (§1.2.4): "t v t v …" keys and "t r g b …" colour keys, numbers separated by blanks
// (a stored value may carry the quotes of a quoted SET: they are ignored). Keys sorted by t; a trailing
// incomplete group is dropped.

struct CurveKey {
    double t = 0;
    double v = 0;
    bool operator==(const CurveKey &o) const { return t == o.t && v == o.v; }
};
struct ColorKey {
    double t = 0;
    double r = 1, g = 1, b = 1;
    bool operator==(const ColorKey &o) const { return t == o.t && r == o.r && g == o.g && b == o.b; }
};

QList<CurveKey> parseCurve(const QString &text, bool *ok = nullptr);
// The canonical text: keys sorted by t, `%g` numbers, single spaces.
QString formatCurve(const QList<CurveKey> &keys);
// Piecewise linear, constant before the first and after the last key (the OBC law, §1.2.4).
double evalCurve(const QList<CurveKey> &keys, double t);

QList<ColorKey> parseGradient(const QString &text, bool *ok = nullptr);
QString formatGradient(const QList<ColorKey> &keys);
ColorKey evalGradient(const QList<ColorKey> &keys, double t);

// ---------------------------------------------------------------------------
// The layout

enum class Widget {
    Row,      // the generated row of its kind
    Curve,    // a curve editor on a "t v …" string
    Gradient, // a colour ramp on a "t r g b …" string
    Envelope, // Wave: the upper (this) and lower (`lower`) envelopes on one graph, with the time line
    Hidden,   // not shown (stored and sent as is)
};

struct CurveAxes {
    // X: the key's t over 0 … 1 shown as 0 … `xSpan` (the Life Time parameter `xSpanParam` when set,
    // "<n> sec"), or as 0 … 100 % (`xPercent`); the envelope: free x ≥ 0 in units.
    QString xSpanParam;
    bool xPercent = false;
    // Y: the value range drawn (bottom, top), shown as percent of 0 … 1 when `yPercent`.
    double yMin = 0, yMax = 1;
    bool yPercent = true;
    bool fixedEnds = true; // the first key stays at t 0 and the last at t 1 (moved up and down only)
};

struct Item {
    QString param;
    Widget widget = Widget::Row;
    QString label;     // shown instead of the descriptor's label (the original page's name); empty: the descriptor's
    QString title;     // the curve's / ramp's caption
    CurveAxes axes;
    QString lower;     // Envelope: the lower envelope's parameter
    QString timeParam; // Envelope: the parameter of the red time line
};

struct Tab {
    QString title;
    QList<Item> items;
};

// `param` is enabled while `control`'s value (RADIO index / BOOL 0 1) is one of `values`.
struct EnableRule {
    QString param;
    QString control;
    QList<int> values;
};

struct PageLayout {
    QString pluginId;
    QList<Item> top;  // above the tabs (or the whole page when there are no tabs: descriptor order)
    QList<Tab> tabs;
    bool descriptorOrder = false; // no tabs: every parameter in descriptor order, `top` only overrides widgets
    QList<EnableRule> rules;

    const Item *item(const QString &param) const;
    // Every parameter the layout places (top, tabs), in page order.
    QStringList placed() const;
    // Whether the rules leave `param` enabled for the current values.
    bool enabled(const QString &param, const std::function<QVariant(const QString &)> &value) const;
};

// The layout of a plugin class (`BUILT_IN*<KIND>*<Name>`), null when the generated page applies as is.
const PageLayout *pageLayout(const QString &pluginId);
// The classes that have one (tests, manual).
QStringList pageLayoutClasses();

} // namespace obc::props
