#include "CurveEditors.h"

#include "PropWidgets.h"
#include "app/Theme.h"

#include <QCheckBox>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace obc::ui {

using props::ColorKey;
using props::CurveKey;

namespace {

const QColor kPlotBack{0x26, 0x29, 0x2d};
const QColor kGrid{0x4a, 0x4e, 0x53};
const QColor kFrame{0x8a, 0x8e, 0x93};
const QColor kCurve{0xf2, 0xf2, 0xf2};
const QColor kKey{0xd8, 0xd8, 0xd8};
const QColor kSelected{0x5c, 0xc9, 0x8a};
const QColor kLower{0xb8, 0xc8, 0xe8};
const QColor kTime{0xe0, 0x30, 0x30};
constexpr double kHit = 8.0;    // px: a click this close picks a key
constexpr double kRadius = 6.0; // px: the key's circle
constexpr double kEps = 1e-4;   // the least t gap between keys

// Mouse values come at the pixel's resolution: rounded so the strings stay short (0.001 of the
// 0 … 1 curves, 0.1 of the envelope's units).
double snap(double v, bool unit)
{
    const double q = unit ? 1000.0 : 10.0;
    return std::round(v * q) / q;
}

double niceCeil(double v)
{
    if (v <= 0)
        return 1;
    const double p = std::pow(10.0, std::floor(std::log10(v)));
    for (double m : {1.0, 2.0, 2.5, 5.0, 10.0})
        if (m * p >= v)
            return m * p;
    return 10 * p;
}

} // namespace

// ---------------------------------------------------------------------------
// CurveGraph

CurveGraph::CurveGraph(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(150);
}

void CurveGraph::setTitle(const QString &title)
{
    m_title = title;
    update();
}

void CurveGraph::setAxes(const props::CurveAxes &axes)
{
    m_axes = axes;
    update();
}

void CurveGraph::setXSpan(double span)
{
    if (span == m_span)
        return;
    m_span = span;
    update();
}

void CurveGraph::setSeriesCount(int n)
{
    n = std::clamp(n, 1, 2);
    while (m_keys.size() < n)
        m_keys.append(QList<CurveKey>());
    while (m_keys.size() > n)
        m_keys.removeLast();
    m_selSeries = std::min(m_selSeries, n - 1);
    update();
}

void CurveGraph::setKeys(int series, const QList<CurveKey> &keys)
{
    if (series < 0 || series >= m_keys.size())
        return;
    if (m_drag == Drag::Key && series == m_selSeries)
        return;
    if (m_drag == Drag::Key && m_mirror)
        return;
    if (m_keys[series] == keys)
        return;
    m_keys[series] = keys;
    if (series == m_selSeries && m_selKey >= keys.size())
        m_selKey = keys.isEmpty() ? -1 : int(keys.size()) - 1;
    update();
    emit selectionChanged();
}

void CurveGraph::setTimeLine(std::optional<double> x)
{
    if (m_drag == Drag::Time || m_time == x)
        return;
    m_time = x;
    update();
}

void CurveGraph::setWaveLength(double len)
{
    if (len == m_waveLength)
        return;
    m_waveLength = len;
    update();
}

void CurveGraph::select(int series, int key)
{
    if (series < 0 || series >= m_keys.size())
        return;
    m_selSeries = series;
    m_selKey = key >= 0 && key < m_keys[series].size() ? key : -1;
    update();
    emit selectionChanged();
}

double CurveGraph::xMax() const
{
    if (m_axes.fixedEnds)
        return 1.0;
    // Envelopes: the break points and a margin, at least 150 units (the default's last point).
    double m = 150;
    for (const QList<CurveKey> &s : m_keys)
        for (const CurveKey &k : s)
            m = std::max(m, k.t * 1.1);
    return niceCeil(m);
}

double CurveGraph::yLo() const
{
    double lo = m_axes.yMin;
    for (const QList<CurveKey> &s : m_keys)
        for (const CurveKey &k : s)
            lo = std::min(lo, k.v);
    return lo;
}

double CurveGraph::yHi() const
{
    double hi = m_axes.yMax;
    for (const QList<CurveKey> &s : m_keys)
        for (const CurveKey &k : s)
            hi = std::max(hi, k.v);
    if (m_axes.fixedEnds && hi > m_axes.yMax)
        hi = std::ceil(hi * 4) / 4; // a size curve above 100 %: the range grows in quarters
    return hi;
}

QRectF CurveGraph::plotRect() const
{
    const QFontMetrics fm(font());
    const double left = fm.horizontalAdvance(QStringLiteral("100.0%")) + 14;
    return QRectF(left, 10, std::max(20.0, width() - left - 14), std::max(20.0, double(height() - 10 - fm.height() - 10)));
}

QPointF CurveGraph::toPixel(double x, double y) const
{
    const QRectF r = plotRect();
    const double lo = yLo(), hi = yHi();
    const double fx = x / xMax();
    const double fy = hi > lo ? (y - lo) / (hi - lo) : 0.5;
    return {r.left() + fx * r.width(), r.bottom() - fy * r.height()};
}

QPointF CurveGraph::fromPixel(QPointF p) const
{
    const QRectF r = plotRect();
    const double lo = yLo(), hi = yHi();
    const double x = (p.x() - r.left()) / r.width() * xMax();
    const double y = lo + (r.bottom() - p.y()) / r.height() * (hi - lo);
    return {x, y};
}

QString CurveGraph::xLabel(double x) const
{
    if (m_axes.fixedEnds) {
        if (m_span > 0)
            return QStringLiteral("%1 sec").arg(x * m_span, 0, 'f', 1);
        return QStringLiteral("%1 %").arg(x * 100, 0, 'f', 0);
    }
    return QString::number(x, 'g', 4);
}

void CurveGraph::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = plotRect();
    const QFontMetrics fm(font());
    p.fillRect(rect(), theme::kPanel);
    p.fillRect(r, kPlotBack);
    // The vertical grid (20 columns) and the frame: the guide's picture.
    p.setPen(QPen(kGrid, 1));
    for (int i = 1; i < 20; ++i) {
        const double x = r.left() + r.width() * i / 20.0;
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }
    const double lo = yLo(), hi = yHi();
    if (lo < 0 && hi > 0) {
        p.setPen(QPen(kFrame, 1, Qt::DashLine));
        const double y0 = toPixel(0, 0).y();
        p.drawLine(QPointF(r.left(), y0), QPointF(r.right(), y0));
    }
    p.setPen(QPen(kFrame, 2));
    p.drawLine(r.topLeft(), r.topRight());
    p.drawLine(r.bottomLeft(), r.bottomRight());
    p.setPen(QPen(kFrame, 1));
    p.drawLine(r.topLeft(), r.bottomLeft());
    p.drawLine(r.topRight(), r.bottomRight());

    // Labels: y range at the left, x ends and the title below.
    p.setPen(isEnabled() ? theme::kText : theme::kTextDim);
    auto yText = [&](double v) {
        return m_axes.yPercent ? QStringLiteral("%1%").arg(v * 100, 0, 'f', 1) : QString::number(v, 'g', 4);
    };
    const double lw = r.left() - 6;
    p.drawText(QRectF(0, r.top() - fm.height() / 2.0, lw, fm.height()), Qt::AlignRight | Qt::AlignVCenter, yText(hi));
    p.drawText(QRectF(0, r.bottom() - fm.height() / 2.0, lw, fm.height()), Qt::AlignRight | Qt::AlignVCenter, yText(lo));
    if (lo < 0 && hi > 0)
        p.drawText(QRectF(0, toPixel(0, 0).y() - fm.height() / 2.0, lw, fm.height()), Qt::AlignRight | Qt::AlignVCenter, yText(0));
    const QRectF below(r.left(), r.bottom() + 3, r.width(), fm.height() + 4);
    p.drawText(below, Qt::AlignLeft | Qt::AlignTop, xLabel(0));
    p.drawText(below, Qt::AlignRight | Qt::AlignTop, xLabel(xMax()));
    p.drawText(below, Qt::AlignHCenter | Qt::AlignTop, m_title);

    p.save();
    p.setClipRect(r.adjusted(-kRadius - 2, -kRadius - 2, kRadius + 2, kRadius + 2));
    // Envelopes: the wave they shape (upper where the sine is positive, lower where negative).
    if (!m_axes.fixedEnds && m_waveLength > 0 && m_keys.size() == 2) {
        auto env = [&](const QList<CurveKey> &k, double x) {
            if (k.isEmpty() || x > k.last().t + 1)
                return 0.0;
            QList<CurveKey> withOrigin = k;
            if (withOrigin.first().t > 0)
                withOrigin.prepend({0, 0});
            return props::evalCurve(withOrigin, x);
        };
        QPainterPath wave;
        const int n = int(r.width());
        for (int i = 0; i <= n; ++i) {
            const double x = xMax() * i / n;
            const double s = std::sin(x / m_waveLength);
            const double y = s >= 0 ? s * env(m_keys[0], x) : -s * env(m_keys[1], x);
            const QPointF q = toPixel(x, y);
            i == 0 ? wave.moveTo(q) : wave.lineTo(q);
        }
        QColor c = theme::kAccent;
        c.setAlpha(150);
        p.setPen(QPen(c, 1));
        p.drawPath(wave);
    }
    // The curves: piecewise linear (the OBC law); envelopes start at (0, 0) and drop to 0 after the last key.
    for (int s = int(m_keys.size()) - 1; s >= 0; --s) {
        const QList<CurveKey> &k = m_keys[s];
        if (k.isEmpty())
            continue;
        QPainterPath path;
        if (m_axes.fixedEnds) {
            path.moveTo(toPixel(0, k.first().v));
            for (const CurveKey &c : k)
                path.lineTo(toPixel(c.t, c.v));
            path.lineTo(toPixel(1, k.last().v));
        } else {
            path.moveTo(toPixel(0, 0));
            for (const CurveKey &c : k)
                path.lineTo(toPixel(c.t, c.v));
            path.lineTo(toPixel(k.last().t + 1, 0));
            path.lineTo(toPixel(xMax(), 0));
        }
        p.setPen(QPen(s == 0 ? kCurve : kLower, 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    // The time line.
    if (m_time) {
        const double x = toPixel(std::clamp(*m_time, 0.0, xMax()), 0).x();
        p.setPen(QPen(kTime, 1.5));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }
    // The keys.
    for (int s = 0; s < m_keys.size(); ++s)
        for (int i = 0; i < m_keys[s].size(); ++i) {
            const bool sel = s == m_selSeries && i == m_selKey;
            p.setPen(QPen(Qt::black, 2));
            p.setBrush(sel ? kSelected : kKey);
            p.drawEllipse(toPixel(m_keys[s][i].t, m_keys[s][i].v), kRadius, kRadius);
        }
    p.restore();
    if (hasFocus()) {
        p.setPen(QPen(theme::kAccent, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

std::pair<int, int> CurveGraph::keyAt(QPointF pos) const
{
    std::pair<int, int> best{-1, -1};
    double bestD = kHit;
    for (int s = 0; s < m_keys.size(); ++s)
        for (int i = 0; i < m_keys[s].size(); ++i) {
            const QPointF q = toPixel(m_keys[s][i].t, m_keys[s][i].v);
            const double d = std::hypot(q.x() - pos.x(), q.y() - pos.y());
            if (d <= bestD) {
                bestD = d;
                best = {s, i};
            }
        }
    return best;
}

int CurveGraph::seriesNear(QPointF pos) const
{
    if (m_keys.size() < 2)
        return 0;
    return fromPixel(pos).y() >= 0 ? 0 : 1; // the upper envelope above the zero line, the lower below
}

void CurveGraph::mirrorFrom(int series, int key)
{
    if (!m_mirror || m_keys.size() < 2)
        return;
    QList<CurveKey> &other = m_keys[1 - series];
    if (key < 0 || key >= m_keys[series].size() || key >= other.size())
        return;
    other[key] = {m_keys[series][key].t, -m_keys[series][key].v};
}

void CurveGraph::mousePressEvent(QMouseEvent *e)
{
    if (!isEnabled())
        return;
    if (e->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(e);
        return;
    }
    const QPointF pos = e->position();
    const auto [s, i] = keyAt(pos);
    m_moved = false;
    if (s >= 0) {
        select(s, i);
        m_drag = Drag::Key;
        emit editStarted(s);
        return;
    }
    if (m_time && std::abs(toPixel(std::clamp(*m_time, 0.0, xMax()), 0).x() - pos.x()) <= 4) {
        m_drag = Drag::Time;
        emit timeEditStarted();
        return;
    }
    const QRectF r = plotRect();
    if (!r.contains(pos))
        return;
    // A new key at the click (between the fixed ends), dragged on until the release: one edit.
    const int series = seriesNear(pos);
    const QPointF v = fromPixel(pos);
    if (insertKey(series, snap(v.x(), m_axes.fixedEnds), snap(v.y(), m_axes.fixedEnds)) < 0)
        return;
    m_drag = Drag::Key;
    m_moved = true; // the added key is an edit even without a move
    emit editStarted(series);
    emit editing(series, m_keys[series]);
}

int CurveGraph::insertKey(int series, double x, double y)
{
    if (series < 0 || series >= m_keys.size())
        return -1;
    if (m_axes.fixedEnds && !m_keys[series].isEmpty()) {
        const double first = m_keys[series].first().t, last = m_keys[series].last().t;
        if (x <= first + kEps || x >= last - kEps)
            return -1;
    }
    x = std::max(0.0, x);
    if (!m_axes.fixedEnds)
        y = series == 0 ? std::max(0.0, y) : std::min(0.0, y);
    QList<CurveKey> &k = m_keys[series];
    int at = 0;
    while (at < k.size() && k[at].t < x)
        ++at;
    k.insert(at, {x, y});
    if (m_mirror && m_keys.size() == 2 && m_keys[1 - series].size() == k.size() - 1)
        m_keys[1 - series].insert(at, {x, -y});
    select(series, at);
    update();
    return at;
}

bool CurveGraph::addKey(int series, double x, double y)
{
    if (insertKey(series, x, y) < 0)
        return false;
    emit editStarted(series);
    emit edited(series, m_keys[series]);
    return true;
}

void CurveGraph::mouseMoveEvent(QMouseEvent *e)
{
    const QPointF pos = e->position();
    if (m_drag == Drag::None) {
        const bool overKey = keyAt(pos).first >= 0;
        const bool overTime = m_time && std::abs(toPixel(std::clamp(*m_time, 0.0, xMax()), 0).x() - pos.x()) <= 4;
        setCursor(overKey ? Qt::PointingHandCursor : overTime ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    QPointF v = fromPixel(pos);
    if (m_drag == Drag::Time) {
        m_time = std::max(0.0, snap(v.x(), m_axes.fixedEnds));
        update();
        emit timeEditing(*m_time);
        return;
    }
    QList<CurveKey> &k = m_keys[m_selSeries];
    if (m_selKey < 0 || m_selKey >= k.size())
        return;
    double x = snap(v.x(), m_axes.fixedEnds), y = snap(v.y(), m_axes.fixedEnds);
    // The keys keep their order; the fixed ends keep their t.
    const double lo = m_selKey > 0 ? k[m_selKey - 1].t + kEps : 0.0;
    const double hi = m_selKey + 1 < k.size() ? k[m_selKey + 1].t - kEps : (m_axes.fixedEnds ? 1.0 : 1e9);
    if (m_axes.fixedEnds && (m_selKey == 0 || m_selKey == k.size() - 1))
        x = k[m_selKey].t;
    else
        x = std::clamp(x, lo, std::max(lo, hi));
    if (m_axes.fixedEnds)
        y = std::clamp(y, m_axes.yMin, std::max(m_axes.yMax, yHi()));
    else
        y = m_selSeries == 0 ? std::clamp(y, 0.0, m_axes.yMax * 2) : std::clamp(y, m_axes.yMin * 2, 0.0);
    k[m_selKey] = {x, y};
    mirrorFrom(m_selSeries, m_selKey);
    m_moved = true;
    update();
    emit editing(m_selSeries, k);
    emit selectionChanged();
}

void CurveGraph::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const Drag d = m_drag;
    m_drag = Drag::None;
    if (d == Drag::Time && m_time)
        emit timeEdited(*m_time);
    else if (d == Drag::Key && m_moved)
        emit edited(m_selSeries, m_keys[m_selSeries]); // a click that only selects sends nothing
    update();
}

void CurveGraph::deleteSelected()
{
    QList<CurveKey> &k = m_keys[m_selSeries];
    if (m_selKey < 0 || m_selKey >= k.size())
        return;
    if (m_axes.fixedEnds ? (m_selKey == 0 || m_selKey == k.size() - 1) : k.size() <= 1)
        return; // the ends of a curve over 0 … 1 stay; an envelope keeps one point
    k.removeAt(m_selKey);
    if (m_mirror && m_keys.size() == 2 && m_keys[1 - m_selSeries].size() == k.size() + 1)
        m_keys[1 - m_selSeries].removeAt(m_selKey);
    m_selKey = std::min(m_selKey, int(k.size()) - 1);
    update();
    emit selectionChanged();
    emit editStarted(m_selSeries);
    emit edited(m_selSeries, k);
}

void CurveGraph::moveSelected(std::optional<double> x, std::optional<double> y)
{
    QList<CurveKey> &k = m_keys[m_selSeries];
    if (m_selKey < 0 || m_selKey >= k.size())
        return;
    CurveKey c = k[m_selKey];
    const bool end = m_axes.fixedEnds && (m_selKey == 0 || m_selKey == k.size() - 1);
    if (x && !end) {
        const double lo = m_selKey > 0 ? k[m_selKey - 1].t + kEps : 0.0;
        const double hi = m_selKey + 1 < k.size() ? k[m_selKey + 1].t - kEps : (m_axes.fixedEnds ? 1.0 : 1e9);
        c.t = std::clamp(*x, lo, std::max(lo, hi));
    }
    if (y)
        c.v = m_axes.fixedEnds ? *y : (m_selSeries == 0 ? std::max(0.0, *y) : std::min(0.0, *y));
    k[m_selKey] = c;
    mirrorFrom(m_selSeries, m_selKey);
    update();
    emit selectionChanged();
    emit editStarted(m_selSeries);
    emit edited(m_selSeries, k);
}

void CurveGraph::keyPressEvent(QKeyEvent *e)
{
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && isEnabled()) {
        deleteSelected();
        return;
    }
    QWidget::keyPressEvent(e);
}

void CurveGraph::contextMenuEvent(QContextMenuEvent *e)
{
    if (!isEnabled())
        return;
    const auto [s, i] = keyAt(e->pos());
    if (s >= 0)
        select(s, i);
    const int series = s >= 0 ? s : seriesNear(e->pos());
    QMenu menu(this);
    QAction *del = menu.addAction(tr("Delete Key"));
    const QList<CurveKey> &k = m_keys[m_selSeries];
    del->setEnabled(s >= 0 && (m_axes.fixedEnds ? (i > 0 && i < k.size() - 1) : k.size() > 1));
    menu.addSeparator();
    QAction *text = menu.addAction(tr("Edit as Text…"));
    QAction *reset = menu.addAction(tr("Reset to Default"));
    QAction *chosen = menu.exec(e->globalPos());
    if (chosen == del)
        deleteSelected();
    else if (chosen == text)
        emit textEditRequested(series);
    else if (chosen == reset)
        emit resetRequested(series);
}

// ---------------------------------------------------------------------------
// GradientEditor

namespace {
constexpr int kRampTop = 8;
constexpr int kRampH = 26;
constexpr int kSide = 10;
} // namespace

GradientEditor::GradientEditor(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(kSide, kRampTop + kRampH + 10, kSide, 4);
    m_well = new ColorWell(this);
    m_well->setAlphaEnabled(false); // the ramp has no alpha (the Alpha curve has it)
    m_well->setFixedHeight(22);
    lay->addWidget(m_well);
    setFixedHeight(kRampTop + kRampH + 10 + 22 + 6);
    auto apply = [this](const QList<double> &rgba) {
        if (m_sel < 0 || m_sel >= m_keys.size() || rgba.size() < 3)
            return false;
        ColorKey &k = m_keys[m_sel];
        k.r = rgba[0];
        k.g = rgba[1];
        k.b = rgba[2];
        update();
        return true;
    };
    connect(m_well, &ColorWell::previewed, this, [this, apply](const QList<double> &rgba) {
        if (!apply(rgba))
            return;
        emit editStarted();
        emit editing(m_keys);
    });
    connect(m_well, &ColorWell::accepted, this, [this, apply](const QList<double> &rgba) {
        if (!apply(rgba))
            return;
        emit editStarted();
        emit edited(m_keys);
    });
    connect(m_well, &ColorWell::cancelled, this, [this, apply](const QList<double> &rgba) {
        if (!apply(rgba))
            return;
        emit edited(m_keys);
    });
}

bool GradientEditor::isEditing() const
{
    return m_dragging || m_well->dialogOpen();
}

void GradientEditor::setKeys(const QList<ColorKey> &keys)
{
    if (isEditing() || keys == m_keys)
        return;
    m_keys = keys;
    m_sel = std::clamp(m_sel, 0, std::max(0, int(m_keys.size()) - 1));
    syncWell();
    update();
}

void GradientEditor::select(int key)
{
    if (key < 0 || key >= m_keys.size())
        return;
    m_sel = key;
    syncWell();
    update();
}

void GradientEditor::syncWell()
{
    if (m_sel >= 0 && m_sel < m_keys.size()) {
        const ColorKey &k = m_keys[m_sel];
        m_well->setColor({k.r, k.g, k.b, 1.0});
    }
}

QRectF GradientEditor::rampRect() const
{
    return QRectF(kSide, kRampTop, std::max(10, width() - 2 * kSide), kRampH);
}

double GradientEditor::tAt(double x) const
{
    const QRectF r = rampRect();
    return std::clamp((x - r.left()) / r.width(), 0.0, 1.0);
}

int GradientEditor::handleAt(QPointF p) const
{
    const QRectF r = rampRect();
    if (p.y() < r.top() - 8 || p.y() > r.bottom() + 8)
        return -1;
    int best = -1;
    double bestD = 6;
    for (int i = 0; i < m_keys.size(); ++i) {
        const double d = std::abs(r.left() + m_keys[i].t * r.width() - p.x());
        if (d <= bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

void GradientEditor::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    update();
}

void GradientEditor::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), theme::kPanel);
    const QRectF r = rampRect();
    auto qc = [](const ColorKey &k) {
        return QColor::fromRgbF(float(std::clamp(k.r, 0.0, 1.0)), float(std::clamp(k.g, 0.0, 1.0)), float(std::clamp(k.b, 0.0, 1.0)));
    };
    QLinearGradient g(r.topLeft(), r.topRight());
    if (m_keys.isEmpty()) {
        g.setColorAt(0, Qt::white);
        g.setColorAt(1, Qt::white);
    } else {
        // Constant before the first and after the last key, linear between (as the plugins read it).
        g.setColorAt(0, qc(m_keys.first()));
        for (const ColorKey &k : m_keys)
            g.setColorAt(std::clamp(k.t, 0.0, 1.0), qc(k));
        g.setColorAt(1, qc(m_keys.last()));
    }
    p.fillRect(r, g);
    p.setPen(QPen(QColor(0x1a, 0x1c, 0x1f), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r);
    // The handles: brackets above and below the ramp at each key.
    for (int i = 0; i < m_keys.size(); ++i) {
        const double x = r.left() + std::clamp(m_keys[i].t, 0.0, 1.0) * r.width();
        const QColor c = i == m_sel ? kSelected : kKey;
        p.setPen(QPen(c, 3));
        p.drawLine(QPointF(x, r.top() - 6), QPointF(x, r.bottom() + 6));
        QPolygonF top{{x - 5, r.top() - 7}, {x + 5, r.top() - 7}, {x, r.top() - 1}};
        QPolygonF bottom{{x - 5, r.bottom() + 7}, {x + 5, r.bottom() + 7}, {x, r.bottom() + 1}};
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPolygon(top);
        p.drawPolygon(bottom);
    }
    if (hasFocus()) {
        p.setPen(QPen(theme::kAccent, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

void GradientEditor::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !isEnabled())
        return;
    const QPointF pos = e->position();
    m_moved = false;
    if (const int h = handleAt(pos); h >= 0) {
        select(h);
        m_dragging = h > 0 && h < m_keys.size() - 1; // the ends stay at birth and death
        return;
    }
    const QRectF r = rampRect();
    if (!r.adjusted(0, -8, 0, 8).contains(pos) || m_keys.size() < 2)
        return;
    if (insertKey(snap(tAt(pos.x()), true)) < 0)
        return;
    m_dragging = true;
    m_moved = true;
    emit editStarted();
    emit editing(m_keys);
}

int GradientEditor::insertKey(double t)
{
    if (m_keys.size() < 2 || t <= m_keys.first().t + kEps || t >= m_keys.last().t - kEps)
        return -1;
    // A new key with the ramp's colour there.
    const ColorKey k = props::evalGradient(m_keys, t);
    int at = 0;
    while (at < m_keys.size() && m_keys[at].t < t)
        ++at;
    m_keys.insert(at, k);
    select(at);
    return at;
}

bool GradientEditor::addKey(double t)
{
    if (insertKey(t) < 0)
        return false;
    emit editStarted();
    emit edited(m_keys);
    return true;
}

void GradientEditor::setSelectedColor(double r, double g, double b)
{
    if (m_sel < 0 || m_sel >= m_keys.size())
        return;
    m_keys[m_sel].r = r;
    m_keys[m_sel].g = g;
    m_keys[m_sel].b = b;
    syncWell();
    update();
    emit editStarted();
    emit edited(m_keys);
}

void GradientEditor::mouseMoveEvent(QMouseEvent *e)
{
    const QPointF pos = e->position();
    if (!m_dragging) {
        setCursor(handleAt(pos) >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    if (m_sel <= 0 || m_sel >= m_keys.size() - 1)
        return;
    const double lo = m_keys[m_sel - 1].t + kEps, hi = m_keys[m_sel + 1].t - kEps;
    const double t = std::clamp(snap(tAt(pos.x()), true), lo, std::max(lo, hi));
    if (t == m_keys[m_sel].t)
        return;
    if (!m_moved)
        emit editStarted();
    m_keys[m_sel].t = t;
    m_moved = true;
    update();
    emit editing(m_keys);
}

void GradientEditor::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const bool was = m_dragging && m_moved;
    m_dragging = false;
    if (was)
        emit edited(m_keys);
}

void GradientEditor::keyPressEvent(QKeyEvent *e)
{
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && isEnabled() && m_sel > 0 && m_sel < m_keys.size() - 1) {
        m_keys.removeAt(m_sel);
        m_sel = std::min(m_sel, int(m_keys.size()) - 1);
        syncWell();
        update();
        emit editStarted();
        emit edited(m_keys);
        return;
    }
    QWidget::keyPressEvent(e);
}

void GradientEditor::contextMenuEvent(QContextMenuEvent *e)
{
    if (!isEnabled())
        return;
    if (const int h = handleAt(e->pos()); h >= 0)
        select(h);
    QMenu menu(this);
    QAction *del = menu.addAction(tr("Delete Key"));
    del->setEnabled(m_sel > 0 && m_sel < m_keys.size() - 1);
    menu.addSeparator();
    QAction *text = menu.addAction(tr("Edit as Text…"));
    QAction *reset = menu.addAction(tr("Reset to Default"));
    QAction *chosen = menu.exec(e->globalPos());
    if (chosen == del) {
        m_keys.removeAt(m_sel);
        m_sel = std::min(m_sel, int(m_keys.size()) - 1);
        syncWell();
        update();
        emit editStarted();
        emit edited(m_keys);
    } else if (chosen == text) {
        emit textEditRequested();
    } else if (chosen == reset) {
        emit resetRequested();
    }
}

// ---------------------------------------------------------------------------
// EnvelopeEditor

EnvelopeEditor::EnvelopeEditor(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(3);
    m_graph = new CurveGraph(this);
    m_graph->setSeriesCount(2);
    m_graph->setFixedHeight(170);
    v->addWidget(m_graph);
    auto *h = new QHBoxLayout;
    h->setSpacing(6);
    m_mirror = new QCheckBox(tr("Mirror"), this);
    m_mirror->setToolTip(tr("Edit the crest and trough points together"));
    h->addWidget(m_mirror);
    h->addStretch(1);
    h->addWidget(new QLabel(tr("Position X"), this));
    m_x = new NumberField(this);
    m_x->setFloat(true);
    m_x->setRange(0, 1e6);
    h->addWidget(m_x, 1);
    h->addWidget(new QLabel(tr("Y"), this));
    m_y = new NumberField(this);
    m_y->setFloat(true);
    m_y->setRange(-1e6, 1e6);
    h->addWidget(m_y, 1);
    v->addLayout(h);
    connect(m_mirror, &QCheckBox::toggled, m_graph, &CurveGraph::setMirror);
    connect(m_graph, &CurveGraph::selectionChanged, this, &EnvelopeEditor::syncFields);
    connect(m_x, &NumberField::committed, this, [this](double x) { m_graph->moveSelected(x, std::nullopt); });
    connect(m_y, &NumberField::committed, this, [this](double y) { m_graph->moveSelected(std::nullopt, y); });
    syncFields();
}

void EnvelopeEditor::syncFields()
{
    const int s = m_graph->selectedSeries(), k = m_graph->selectedKey();
    const QList<CurveKey> keys = m_graph->keys(s);
    const bool has = k >= 0 && k < keys.size();
    m_x->setEnabled(has);
    m_y->setEnabled(has);
    if (has && !m_x->isEditing())
        m_x->setValue(keys[k].t);
    if (has && !m_y->isEditing())
        m_y->setValue(keys[k].v);
}

} // namespace obc::ui
