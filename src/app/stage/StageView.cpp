#include "StageView.h"

#include "EngineController.h"
#include "StageController.h"
#include "Theme.h"
#include "model/PropertyModel.h"
#include "model/StageFields.h"
#include "model/StageSession.h"

#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <climits>
#include <cmath>

namespace obc::stage {

using namespace obc::anim;

namespace {

const QColor kDirectorRow{0x34, 0x3e, 0x4e};
const QColor kDirectorBar{0x5d, 0x72, 0x92};
const QColor kContainerRow{0x43, 0x3a, 0x52};
const QColor kContainerBar{0x8e, 0x7a, 0xb0};
const QColor kCameraRow{0x34, 0x4a, 0x44};
const QColor kLightRow{0x4e, 0x46, 0x30};
const QColor kSceneRow{0x34, 0x47, 0x54};
const QColor kSubRow{0x35, 0x38, 0x3e};
const QColor kChannelRow{0x2a, 0x2d, 0x32};
const QColor kKey{0xc9, 0xcd, 0xd2};
const QColor kKeyBar{0x4a, 0x78, 0xb8};
const QColor kLoopBar{0x55, 0x58, 0x5e};
const QColor kLoopKey{0x7a, 0x7e, 0x85};
const QColor kMarker{0xe2, 0x44, 0x44};
const QColor kEvent{0xe8, 0x96, 0x3a};
const QColor kAction{0xe0, 0xc8, 0x40};

QColor actorRowColor(const QString &cls)
{
    if (cls == QLatin1String("Rendercamera"))
        return kCameraRow;
    if (cls == QLatin1String("LIGHT"))
        return kLightRow;
    if (cls == QLatin1String("SCENE"))
        return kSceneRow;
    return kContainerRow;
}

QColor curveColor(int curve)
{
    static const QColor c[] = {QColor(0xe0, 0x50, 0x50), QColor(0x60, 0xc0, 0x60), QColor(0x60, 0x90, 0xe8),
                               QColor(0xe8, 0xe8, 0xe8)};
    return c[std::clamp(curve, 0, 3)];
}

// A smaller copy of a font (pixel- or point-sized).
QFont smallFont(QFont f)
{
    if (f.pointSizeF() > 0)
        f.setPointSizeF(f.pointSizeF() * 0.85);
    else if (f.pixelSize() > 0)
        f.setPixelSize(std::max(8, int(f.pixelSize() * 0.85)));
    return f;
}

QString niceNumber(double v)
{
    if (std::abs(v) < 1e-9)
        return QStringLiteral("0");
    return QString::number(v, 'g', 6);
}

double niceStep(double range, double targetCount)
{
    const double raw = std::max(1e-9, range / std::max(1.0, targetCount));
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * mag >= raw)
            return m * mag;
    return 10 * mag;
}

bool valuesDiffer(const KeyData &a, const KeyData &b)
{
    if (a.cls == QLatin1String("CKeyframePos") && b.cls == a.cls)
        return a.values != b.values;
    if (a.values.size() != b.values.size())
        return true;
    for (int i = 0; i < a.values.size(); ++i)
        if (std::abs(a.values[i] - b.values[i]) > 1e-6)
            return true;
    return false;
}

// The summary of a split channel's row (S§12.3): one mark per stage time of its sub-channels'
// keys, with the keys there (those with a handle).
struct SplitMark {
    double time = 0;
    QSet<QString> keys;
};
QList<SplitMark> splitMarks(const StageViewState &s, const StageModel &m, const Channel &parent)
{
    QList<SplitMark> out;
    for (const QString &h : parent.subChannels) {
        const Channel *c = m.channel(h);
        if (!c)
            continue;
        for (const Key &k : c->keys) {
            const double t = s.keyStageTime(*c, k);
            auto it = std::find_if(out.begin(), out.end(), [&](const SplitMark &x) { return std::abs(x.time - t) < 1e-6; });
            if (it == out.end()) {
                out.append(SplitMark{t, {}});
                it = out.end() - 1;
            }
            if (!k.handle.isEmpty())
                it->keys.insert(k.handle);
        }
    }
    std::sort(out.begin(), out.end(), [](const SplitMark &a, const SplitMark &b) { return a.time < b.time; });
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// StageViewState

StageViewState::StageViewState(StageSession *session, StageController *controller, QObject *parent)
    : QObject(parent)
    , m_session(session)
    , m_controller(controller)
{
    connect(m_session, &StageSession::refreshed, this, &StageViewState::rebuildRows);
    connect(m_session, &StageSession::timeChanged, this, &StageViewState::viewChanged);
    connect(m_session, &StageSession::activeDirectorChanged, this, &StageViewState::rowsChanged);
}

const FieldRate &StageViewState::rate() const
{
    return m_session->rate();
}

void StageViewState::rebuildRows()
{
    const StageModel &m = m_session->model();
    const QList<StageRow> &rows = m.rows();
    QHash<QString, int> byPath;
    for (int i = 0; i < rows.size(); ++i)
        byPath.insert(rows[i].path, i);
    auto ancestorOf = [&](int i, RowKind kind) -> int {
        QString p = rows[i].parentPath();
        while (!p.isEmpty()) {
            const int j = byPath.value(p, -1);
            if (j >= 0 && rows[j].kind == kind)
                return j;
            p = rows[j >= 0 ? j : i].parentPath();
            if (j < 0)
                break;
        }
        return -1;
    };
    m_rows.clear();
    int hideDepth = INT_MAX;
    for (int i = 0; i < rows.size(); ++i) {
        const StageRow &r = rows[i];
        if (r.depth > hideDepth)
            continue;
        hideDepth = INT_MAX;
        if (r.kind == RowKind::Channel && !m_showEmpty) {
            const Channel *c = m.channel(r.handle);
            // Action and button channels stay: keys are added to them on the stage.
            bool empty = c && c->keysLoaded && c->keys.isEmpty() && !c->isAction() && !c->isButton();
            for (const QString &sub : c ? c->subChannels : QStringList{}) // a split channel: its X Y Z count
                if (const Channel *sc = m.channel(sub); !sc || !sc->keysLoaded || !sc->keys.isEmpty())
                    empty = false;
            if (empty) {
                hideDepth = r.depth; // with its sub-channels
                continue; // A§4.7: empty channels are hidden by default
            }
        }
        VisRow v;
        v.kind = r.kind;
        v.modelRow = i;
        v.depth = r.depth;
        v.handle = r.handle;
        v.name = r.name;
        v.cls = r.cls;
        v.hasChildren = i + 1 < rows.size() && rows[i + 1].depth > r.depth;
        v.expandKey = r.path + u'|' + r.handle;
        v.expanded = !m_collapsed.contains(v.expandKey);
        if (r.kind == RowKind::Director) {
            v.director = r.handle;
        } else {
            const int d = ancestorOf(i, RowKind::Director);
            v.director = d >= 0 ? rows[d].handle : QString();
            if (r.kind == RowKind::Actor) {
                v.actor = r.handle;
            } else {
                const int a = ancestorOf(i, RowKind::Actor);
                v.actor = a >= 0 ? rows[a].handle : QString();
            }
        }
        m_rows << v;
        if (v.hasChildren && !v.expanded)
            hideDepth = r.depth;
    }
    // Keep the current row on the same object.
    m_currentRow = -1;
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_selRowKeys.contains(m_rows[i].expandKey) && m_currentRow < 0)
            m_currentRow = i;
    // Drop selected keys that are gone.
    QSet<QString> keys;
    for (const QString &k : std::as_const(m_selKeys))
        if (m.findKey(k, nullptr, nullptr))
            keys.insert(k);
    m_selKeys = keys;
    if (!m_currentChannel.isEmpty() && !m.channel(m_currentChannel))
        m_currentChannel.clear();
    setScrollY(m_scrollY);
    emit rowsChanged();
}

void StageViewState::setScrollY(int y)
{
    const int maxY = std::max(0, contentHeight() - rowHeight());
    const int v = std::clamp(y, 0, maxY);
    if (v != m_scrollY) {
        m_scrollY = v;
        emit viewChanged();
    }
}

int StageViewState::rowAt(int y) const
{
    const int i = (y + m_scrollY) / rowHeight();
    return (y + m_scrollY) < 0 || i >= m_rows.size() ? -1 : i;
}

int StageViewState::rowOfChannel(const QString &channel) const
{
    return rowOfHandle(channel, RowKind::Channel);
}

int StageViewState::rowOfHandle(const QString &handle, RowKind kind) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows[i].kind == kind && m_rows[i].handle == handle)
            return i;
    return -1;
}

void StageViewState::toggleExpanded(int row, bool branch)
{
    if (row < 0 || row >= m_rows.size())
        return;
    const VisRow v = m_rows[row];
    const bool collapse = v.expanded;
    if (collapse)
        m_collapsed.insert(v.expandKey);
    else
        m_collapsed.remove(v.expandKey);
    if (branch) {
        // Alt+click: the whole branch.
        const QList<StageRow> &rows = m_session->model().rows();
        for (int i = v.modelRow + 1; i < rows.size() && rows[i].depth > rows[v.modelRow].depth; ++i) {
            const QString k = rows[i].path + u'|' + rows[i].handle;
            if (collapse)
                m_collapsed.insert(k);
            else
                m_collapsed.remove(k);
        }
    }
    rebuildRows();
}

void StageViewState::setAllExpanded(bool on)
{
    m_collapsed.clear();
    if (!on)
        for (const StageRow &r : m_session->model().rows())
            if (r.kind != RowKind::Channel)
                m_collapsed.insert(r.path + u'|' + r.handle);
    rebuildRows();
}

void StageViewState::ensureRowVisible(int row, int viewHeight)
{
    if (row < 0)
        return;
    const int top = row * rowHeight();
    if (top < m_scrollY)
        setScrollY(top);
    else if (top + rowHeight() > m_scrollY + viewHeight)
        setScrollY(top + rowHeight() - viewHeight);
}

void StageViewState::setShowEmpty(bool on)
{
    m_showEmpty = on;
    rebuildRows();
}

// The view starts at time 0; these pixels keep a key at 0 whole and clickable.
static constexpr double kLeftMargin = 8;

void StageViewState::zoomAround(double x, double factor)
{
    const double t = timeAt(x);
    m_pxPerSec = std::clamp(m_pxPerSec * factor, 2.0, 50000.0);
    m_t0 = std::max(t - x / m_pxPerSec, -kLeftMargin / m_pxPerSec);
    notifyView();
}

void StageViewState::pan(double dx)
{
    m_t0 = std::max(m_t0 - dx / m_pxPerSec, -kLeftMargin / m_pxPerSec);
    notifyView();
}

void StageViewState::setMapping(double t0, double pxPerSec)
{
    m_pxPerSec = std::clamp(pxPerSec, 2.0, 50000.0);
    m_t0 = std::max(t0, -kLeftMargin / m_pxPerSec);
    notifyView();
}

void StageViewState::zoomToRange(double a, double b, int width)
{
    const double span = std::max(0.1, b - a);
    const double px = std::max(40.0, double(width) - 40.0) / span;
    setMapping(a - 20.0 / px, px);
}

void StageViewState::setUnit(TimeUnit u)
{
    m_unit = u;
    notifyView();
}

void StageViewState::setShowGrid(bool on)
{
    m_grid = on;
    notifyView();
}

void StageViewState::setGridFields(int n)
{
    m_gridFields = std::max(1, n);
    notifyView();
}

double StageViewState::fieldTime(double t) const
{
    return snapToField(t, rate());
}

double StageViewState::snapTime(double t) const
{
    if (m_snap) {
        const double step = double(m_gridFields) / rate().fieldsPerSecond;
        return std::round(t / step) * step;
    }
    return snapToField(t, rate());
}

QList<int> StageViewState::selectedRows() const
{
    QList<int> out;
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_selRowKeys.contains(m_rows[i].expandKey))
            out << i;
    return out;
}

QStringList StageViewState::selectedChannels() const
{
    QStringList out;
    for (int i : selectedRows())
        if (m_rows[i].kind == RowKind::Channel)
            out << m_rows[i].handle;
    if (out.isEmpty() && !m_currentChannel.isEmpty())
        out << m_currentChannel;
    return out;
}

void StageViewState::selectKeys(const QSet<QString> &keys, bool add)
{
    selectItems(keys, {}, add);
}

void StageViewState::selectItems(const QSet<QString> &keys, const QSet<QString> &events, bool add)
{
    if (add) {
        m_selKeys.unite(keys);
        m_selEvents.unite(events);
    } else {
        m_selKeys = keys;
        m_selEvents = events;
        m_selDirectors.clear();
    }
    if (!keys.isEmpty())
        setCurrentKey(*keys.begin());
    emit selectionChanged();
}

void StageViewState::toggleKeys(const QSet<QString> &keys)
{
    if (m_selKeys.contains(keys))
        m_selKeys.subtract(keys);
    else
        selectItems(keys, {}, true);
    emit selectionChanged();
}

void StageViewState::toggleEvent(const QString &e)
{
    if (m_selEvents.remove(e))
        emit selectionChanged();
    else
        selectEvent(e, true);
}

void StageViewState::selectDirectorBar(const QString &d, bool add)
{
    if (!add) {
        m_selKeys.clear();
        m_selEvents.clear();
        m_selDirectors.clear();
    }
    m_selDirectors.insert(d);
    emit selectionChanged();
}

void StageViewState::toggleDirectorBar(const QString &d)
{
    if (!m_selDirectors.remove(d))
        m_selDirectors.insert(d);
    emit selectionChanged();
}

double StageViewState::directorBarEnd(const QString &d) const
{
    const StageModel &m = m_session->model();
    const Director *dir = m.director(d);
    if (!dir)
        return 0;
    const double off = m.totalOffset(d);
    double end = -1e300;
    for (const Event &ev : dir->events)
        end = std::max(end, off + ev.time);
    for (const QString &ch : m.channelsOf(d)) {
        const Channel *c = m.channel(ch);
        if (!c || c->keys.isEmpty())
            continue;
        const double last = keyStageTime(*c, c->keys.last());
        end = std::max(end, last);
        if (c->hasData && (c->data.postLoop || c->data.postSwing) && !(c->data.postLoop && c->data.postInfinite)) {
            QList<double> times;
            for (const Key &k : c->keys)
                times << k.data.time;
            const double toStage = last - c->keys.last().data.time;
            for (double g : ghostKeyTimes(c->data, times, 1e12)) // a finite loop: bounded by its count
                end = std::max(end, g + toStage);
        }
    }
    return end > -1e299 ? end : m.directorEnd(d);
}

bool StageViewState::dragMovesDirector(const QString &d) const
{
    if (!m_dragging || m_selDirectors.isEmpty())
        return false;
    QString at = d;
    while (!at.isEmpty()) {
        if (m_selDirectors.contains(at))
            return true;
        const anim::Director *dir = m_session->model().director(at);
        at = dir ? dir->parent : QString();
    }
    return false;
}

void StageViewState::toggleKey(const QString &k)
{
    if (m_selKeys.contains(k))
        m_selKeys.remove(k);
    else {
        m_selKeys.insert(k);
        setCurrentKey(k);
    }
    emit selectionChanged();
}

void StageViewState::setCurrentKey(const QString &k)
{
    QString ch;
    if (!m_session->model().findKey(k, &ch, nullptr))
        return;
    m_currentKey = k;
    m_focus = Focus::Key;
    if (ch != m_currentChannel) {
        m_currentChannel = ch;
        m_session->loadHandles(ch);
    }
    if (const Channel *c = m_session->model().channel(ch))
        m_controller->userPickedDirector(c->director);
    emit focusChanged();
}

void StageViewState::setCurrentChannel(const QString &ch)
{
    if (ch == m_currentChannel)
        return;
    m_currentChannel = ch;
    m_curve = 0;
    if (!ch.isEmpty())
        m_session->loadHandles(ch);
    emit selectionChanged();
}

void StageViewState::setCurrentCurve(int c)
{
    m_curve = std::max(0, c);
    emit viewChanged();
    if (m_focus == Focus::Key)
        emit focusChanged(); // the key editor shows the current spline's handles
}

void StageViewState::selectEvent(const QString &e, bool add)
{
    if (!add) {
        m_selEvents.clear();
        m_selKeys.clear();
        m_selDirectors.clear();
    }
    m_selEvents.insert(e);
    m_currentEvent = e;
    m_focus = Focus::Event;
    emit selectionChanged();
    emit focusChanged();
}

void StageViewState::clearKeySelection()
{
    if (m_selKeys.isEmpty() && m_selEvents.isEmpty() && m_selDirectors.isEmpty())
        return;
    m_selKeys.clear();
    m_selEvents.clear();
    m_selDirectors.clear();
    emit selectionChanged();
}

void StageViewState::selectRow(int row, Qt::KeyboardModifiers mods)
{
    if (row < 0 || row >= m_rows.size())
        return;
    const VisRow &v = m_rows[row];
    if (mods & Qt::ControlModifier) {
        if (m_selRowKeys.contains(v.expandKey))
            m_selRowKeys.remove(v.expandKey);
        else
            m_selRowKeys.insert(v.expandKey);
    } else if ((mods & Qt::ShiftModifier) && m_anchorRow >= 0 && m_anchorRow < m_rows.size()) {
        m_selRowKeys.clear();
        for (int i = std::min(m_anchorRow, row); i <= std::max(m_anchorRow, row); ++i)
            m_selRowKeys.insert(m_rows[i].expandKey);
    } else {
        m_selRowKeys = {v.expandKey};
        m_anchorRow = row;
    }
    m_currentRow = row;
    switch (v.kind) {
    case RowKind::Director:
        m_focus = Focus::Director;
        break;
    case RowKind::Actor:
    case RowKind::SubObject:
        m_focus = Focus::Actor;
        break;
    case RowKind::Channel:
        m_focus = Focus::Channel;
        setCurrentChannel(v.handle);
        break;
    }
    m_controller->userPickedDirector(v.director);
    if (v.kind == RowKind::Director)
        m_controller->selectDirector(v.director);
    // An actor or channel row also selects its container (ui §2.3).
    if (v.kind != RowKind::Director && v.actor.startsWith(u'#')) {
        const Channel *c = v.kind == RowKind::Channel ? m_session->model().channel(v.handle) : nullptr;
        const QString cls = c ? c->actorClass : v.cls;
        if (cls == QLatin1String("CONTAINER") || v.cls == QLatin1String("CONTAINER")) {
            if (EngineController *e = m_controller->engine()) {
                const int h = v.actor.mid(1).toInt();
                if (e->sceneTree()->contains(h))
                    e->session()->select({h});
            }
        }
    }
    emit selectionChanged();
    emit focusChanged();
}

void StageViewState::setDrag(bool on, double delta)
{
    m_dragging = on;
    m_dragDelta = delta;
    emit viewChanged();
}

double StageViewState::keyStageTime(const Channel &c, const Key &k) const
{
    const StageModel &m = m_session->model();
    return k.data.time + m.totalOffset(c.director) + m.actorOffset(c.actorHandle);
}

double StageViewState::markerTime() const
{
    return m_controller->markerTime();
}

// ---------------------------------------------------------------------------
// StageTreePane

StageTreePane::StageTreePane(StageViewState *state, QWidget *parent)
    : QWidget(parent)
    , m_s(state)
{
    setObjectName(QStringLiteral("stageTree"));
    setMinimumWidth(120);
    setFocusPolicy(Qt::ClickFocus);
    connect(m_s, &StageViewState::rowsChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::viewChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::selectionChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::requestRename, this, &StageTreePane::startRename);
}

void StageTreePane::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::kBase);
    const int rh = m_s->rowHeight();
    const QList<VisRow> &rows = m_s->rows();
    const QList<int> sel = m_s->selectedRows();
    const StageModel &m = m_s->session()->model();
    const QString active = m_s->session()->activeDirector();
    QFont normal = font();
    QFont bold = normal;
    bold.setBold(true);
    QFont dim = normal;
    dim.setItalic(true);
    for (int i = 0; i < rows.size(); ++i) {
        const int y = i * rh - m_s->scrollY();
        if (y + rh < 0)
            continue;
        if (y > height())
            break;
        const VisRow &v = rows[i];
        QColor bg = kChannelRow;
        if (v.kind == RowKind::Director)
            bg = kDirectorRow;
        else if (v.kind == RowKind::Actor)
            bg = actorRowColor(v.cls);
        else if (v.kind == RowKind::SubObject)
            bg = kSubRow;
        const QRect r(0, y, width(), rh - 1);
        p.fillRect(r, bg);
        if (sel.contains(i))
            p.fillRect(r, QColor(0x70, 0xa5, 0xe0, 90));
        const int indent = 6 + v.depth * 12;
        if (v.hasChildren) {
            p.setPen(Qt::NoPen);
            p.setBrush(theme::kTextDim);
            QPainterPath tri;
            const double cx = indent + 4, cy = y + rh / 2.0;
            if (v.expanded) {
                tri.moveTo(cx - 4, cy - 2);
                tri.lineTo(cx + 4, cy - 2);
                tri.lineTo(cx, cy + 3);
            } else {
                tri.moveTo(cx - 2, cy - 4);
                tri.lineTo(cx + 3, cy);
                tri.lineTo(cx - 2, cy + 4);
            }
            tri.closeSubpath();
            p.drawPath(tri);
        }
        // Our own small glyphs per row kind.
        const QRectF g(indent + 12, y + 4, rh - 8, rh - 8);
        p.setPen(QPen(theme::kText, 1.1));
        p.setBrush(Qt::NoBrush);
        switch (v.kind) {
        case RowKind::Director:
            p.drawRect(g);
            p.drawLine(g.topLeft() + QPointF(0, g.height() / 2), g.topRight() + QPointF(0, g.height() / 2));
            break;
        case RowKind::Actor:
            p.drawEllipse(g);
            break;
        case RowKind::SubObject:
            p.drawRoundedRect(g.adjusted(1, 1, -1, -1), 2, 2);
            break;
        case RowKind::Channel: {
            const Channel *c = m.channel(v.handle);
            p.setBrush(c && (c->isAction() || c->isButton()) ? kAction : kKeyBar);
            p.setPen(Qt::NoPen);
            p.drawEllipse(g.center(), 3, 3);
            break;
        }
        }
        QString text = v.name;
        p.setFont(normal);
        p.setPen(theme::kText);
        if (v.kind == RowKind::Director) {
            if (const Director *d = m.director(v.handle); d && d->data.infinite())
                text += QStringLiteral(" ∞");
            if (v.handle == active)
                p.setFont(bold);
        } else if (v.kind == RowKind::Channel) {
            const Channel *c = m.channel(v.handle);
            if (c && c->keysLoaded && c->keys.isEmpty()) {
                p.setFont(dim);
                p.setPen(theme::kTextDim);
            }
        }
        p.drawText(QRect(indent + 12 + rh - 4, y, width() - indent - rh - 8, rh), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(text, Qt::ElideRight, width() - indent - rh - 10));
    }
    if (rows.isEmpty()) {
        p.setPen(theme::kTextDim);
        p.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, tr("No directors"));
    }
}

void StageTreePane::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    const int row = m_s->rowAt(int(e->position().y()));
    if (row < 0) {
        QWidget::mousePressEvent(e);
        return;
    }
    const VisRow &v = m_s->rows()[row];
    const int indent = 6 + v.depth * 12;
    if (e->button() == Qt::LeftButton && v.hasChildren && e->position().x() >= indent - 2 && e->position().x() <= indent + 11) {
        m_s->toggleExpanded(row, e->modifiers() & Qt::AltModifier);
        return;
    }
    if (e->button() == Qt::LeftButton || (e->button() == Qt::RightButton && !m_s->selectedRows().contains(row)))
        m_s->selectRow(row, e->button() == Qt::LeftButton ? e->modifiers() : Qt::NoModifier);
}

void StageTreePane::mouseDoubleClickEvent(QMouseEvent *e)
{
    const int row = m_s->rowAt(int(e->position().y()));
    if (row >= 0 && m_s->rows()[row].kind == RowKind::Director)
        startRename(row);
}

void StageTreePane::wheelEvent(QWheelEvent *e)
{
    m_s->setScrollY(m_s->scrollY() - e->angleDelta().y() / 120 * m_s->rowHeight() * 3);
    e->accept();
}

void StageTreePane::contextMenuEvent(QContextMenuEvent *e)
{
    emit contextMenuRequested(m_s->rowAt(e->pos().y()), e->globalPos());
}

void StageTreePane::startRename(int row)
{
    if (row < 0 || row >= m_s->rows().size())
        return;
    const VisRow v = m_s->rows()[row];
    const Channel *action = v.kind == RowKind::Channel ? m_s->session()->model().channel(v.handle) : nullptr;
    const bool actionChannel = action && action->isAction();
    if (v.kind != RowKind::Director && !actionChannel)
        return;
    if (m_edit)
        m_edit->deleteLater();
    m_edit = new QLineEdit(v.name, this);
    const int indent = 6 + v.depth * 12 + 12 + m_s->rowHeight() - 4;
    m_edit->setGeometry(indent, row * m_s->rowHeight() - m_s->scrollY(), width() - indent - 2, m_s->rowHeight());
    m_edit->selectAll();
    m_edit->show();
    m_edit->setFocus();
    QPointer<QLineEdit> edit = m_edit;
    const QString handle = v.handle;
    const QString old = v.name;
    connect(m_edit, &QLineEdit::editingFinished, this, [this, edit, handle, old, actionChannel] {
        if (!edit)
            return;
        const QString name = edit->text();
        edit->deleteLater();
        if (name == old || name.trimmed().isEmpty())
            return;
        if (actionChannel)
            m_s->session()->renameActionChannel(handle, name);
        else
            m_s->session()->renameDirector(handle, name); // A§3.5 rules applied there
    });
}

// ---------------------------------------------------------------------------
// TimeRuler

TimeRuler::TimeRuler(StageViewState *state, QWidget *parent)
    : QWidget(parent)
    , m_s(state)
{
    setObjectName(QStringLiteral("stageRuler"));
    setFixedHeight(22);
    setCursor(Qt::SizeHorCursor);
    connect(m_s, &StageViewState::viewChanged, this, qOverload<>(&QWidget::update));
}

double TimeRuler::tickStep(double pxPerSec, TimeUnit unit, const FieldRate &rate, double minPx)
{
    QList<double> steps;
    if (unit == TimeUnit::Seconds) {
        steps = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600};
    } else {
        const double per = unit == TimeUnit::Fields ? rate.fieldsPerSecond : rate.framesPerSecond;
        for (double n : {1.0, 2.0, 5.0, 10.0, 25.0, 50.0, 100.0, 250.0, 500.0, 1000.0, 2500.0, 5000.0, 10000.0, 50000.0})
            steps << n / per;
    }
    for (double s : std::as_const(steps))
        if (s * pxPerSec >= minPx)
            return s;
    return steps.last();
}

void TimeRuler::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::kChrome);
    const double step = tickStep(m_s->pxPerSec(), m_s->unit(), m_s->rate(), 60);
    const double t0 = m_s->timeAt(0), t1 = m_s->timeAt(width());
    p.setPen(theme::kTextDim);
    p.setFont(smallFont(font()));
    const double minor = step / 5.0;
    for (double t = std::floor(t0 / minor) * minor; t <= t1; t += minor) {
        const double x = m_s->xAt(t);
        const bool major = std::abs(std::remainder(t, step)) < minor * 0.01;
        p.drawLine(QPointF(x, height() - (major ? 8 : 4)), QPointF(x, height()));
        if (major && t >= -1e-9) {
            QString label;
            switch (m_s->unit()) {
            case TimeUnit::Seconds:
                label = QString::number(t, 'f', step < 0.1 ? 2 : 1);
                break;
            case TimeUnit::Frames:
                label = QString::number(std::llround(t * m_s->rate().framesPerSecond));
                break;
            case TimeUnit::Fields:
                label = QString::number(std::llround(t * m_s->rate().fieldsPerSecond));
                break;
            }
            p.drawText(QPointF(x + 2, 11), label);
        }
    }
    // Marker handle: a small downward triangle (ui §3.1).
    const double mx = m_s->xAt(m_s->markerTime());
    QPainterPath tri;
    tri.moveTo(mx - 5, 0);
    tri.lineTo(mx + 5, 0);
    tri.lineTo(mx, 7);
    tri.closeSubpath();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillPath(tri, kMarker);
    p.setPen(kMarker);
    p.drawLine(QPointF(mx, 0), QPointF(mx, height()));
}

void TimeRuler::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
        return;
    m_scrubbing = true;
    m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(e->position().x())), true);
}

void TimeRuler::mouseMoveEvent(QMouseEvent *e)
{
    if (m_scrubbing)
        m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(e->position().x())), true); // ≤ 30 Hz (A§6.5)
}

void TimeRuler::mouseReleaseEvent(QMouseEvent *e)
{
    if (!m_scrubbing)
        return;
    m_scrubbing = false;
    m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(e->position().x())), false);
}

void TimeRuler::wheelEvent(QWheelEvent *e)
{
    m_s->zoomAround(e->position().x(), std::pow(1.25, e->angleDelta().y() / 120.0));
    e->accept();
}

// ---------------------------------------------------------------------------
// DopesheetPane

DopesheetPane::DopesheetPane(StageViewState *state, QWidget *parent)
    : QWidget(parent)
    , m_s(state)
{
    setObjectName(QStringLiteral("dopesheet"));
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(false);
    setMinimumHeight(60);
    connect(m_s, &StageViewState::rowsChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::viewChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::selectionChanged, this, qOverload<>(&QWidget::update));
    qApp->installEventFilter(this);
}

bool DopesheetPane::holdKey(int key, bool down)
{
    switch (key) {
    case Qt::Key_C:
        if (m_copyHeld != down && m_drag == Drag::Keys)
            update(); // the preview switches between move and copy
        m_copyHeld = down;
        return true;
    case Qt::Key_R:
    case Qt::Key_S: // S + drag: the rubber band too (guide, Key_Frames)
        m_rubberHeld = down;
        return true;
    case Qt::Key_P:
        m_stopHeld = down;
        return true;
    default:
        return false;
    }
}

bool DopesheetPane::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() != QEvent::KeyPress && e->type() != QEvent::KeyRelease)
        return QWidget::eventFilter(o, e);
    auto *k = static_cast<QKeyEvent *>(e);
    const bool down = e->type() == QEvent::KeyPress;
    if (!down) {
        // A release always ends the hold (the pointer may have left meanwhile); it is
        // swallowed only when the press was ours.
        if (k->isAutoRepeat())
            return false;
        const bool wasHeld = (k->key() == Qt::Key_C && m_copyHeld) || ((k->key() == Qt::Key_R || k->key() == Qt::Key_S) && m_rubberHeld)
                             || (k->key() == Qt::Key_P && m_stopHeld);
        holdKey(k->key(), false);
        return wasHeld && hasFocus() == false;
    }
    if (hasFocus() || !isVisible() || !underMouse() || (k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        return QWidget::eventFilter(o, e); // with focus, keyPressEvent has it
    // Typing elsewhere is not a hotkey.
    QWidget *f = QApplication::focusWidget();
    if (f && (f->inherits("QLineEdit") || f->inherits("QTextEdit") || f->inherits("QPlainTextEdit") || f->inherits("QAbstractSpinBox")))
        return QWidget::eventFilter(o, e);
    if (k->isAutoRepeat())
        return k->key() == Qt::Key_C || k->key() == Qt::Key_R || k->key() == Qt::Key_S || k->key() == Qt::Key_P;
    return holdKey(k->key(), true);
}

void DopesheetPane::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::kBase);
    const StageModel &m = m_s->session()->model();
    const int rh = m_s->rowHeight();
    const QList<VisRow> &rows = m_s->rows();
    // Row stripes.
    for (int i = 0; i < rows.size(); ++i) {
        const int y = i * rh - m_s->scrollY();
        if (y + rh < 0 || y > height())
            continue;
        p.fillRect(QRect(0, y, width(), rh - 1), i % 2 ? QColor(0x22, 0x26, 0x2b) : QColor(0x20, 0x24, 0x28));
    }
    // Grid (every grid step) and second lines.
    if (m_s->showGrid()) {
        const double gstep = double(m_s->gridFields()) / m_s->rate().fieldsPerSecond;
        if (gstep * m_s->pxPerSec() >= 6) {
            p.setPen(QColor(0x2c, 0x30, 0x36));
            for (double t = std::floor(m_s->timeAt(0) / gstep) * gstep; t <= m_s->timeAt(width()); t += gstep)
                p.drawLine(QPointF(m_s->xAt(t), 0), QPointF(m_s->xAt(t), height()));
        }
        const double major = TimeRuler::tickStep(m_s->pxPerSec(), m_s->unit(), m_s->rate(), 60);
        p.setPen(QColor(0x34, 0x39, 0x40));
        for (double t = std::floor(m_s->timeAt(0) / major) * major; t <= m_s->timeAt(width()); t += major)
            p.drawLine(QPointF(m_s->xAt(t), 0), QPointF(m_s->xAt(t), height()));
    }
    p.setRenderHint(QPainter::Antialiasing);
    // C + drag leaves everything in place and previews the copies of the selected keys.
    const bool copying = m_drag == Drag::Keys && m_copyHeld;
    const double delta = m_s->dragging() && !copying ? m_s->dragDelta() : 0.0;
    const double copyDelta = copying ? m_s->dragDelta() : 0.0;
    for (int i = 0; i < rows.size(); ++i) {
        const int y = i * rh - m_s->scrollY();
        if (y + rh < 0 || y > height())
            continue;
        const VisRow &v = rows[i];
        const double cy = y + rh / 2.0;
        if (v.kind == RowKind::Director) {
            const Director *d = m.director(v.handle);
            if (!d)
                continue;
            const bool moves = m_s->dragMovesDirector(v.handle);
            const double off = m.totalOffset(v.handle) + (moves ? delta : 0.0);
            const double x0 = m_s->xAt(off);
            const double x1 = d->data.infinite() ? width() + 10.0 : m_s->xAt(m_s->directorBarEnd(v.handle) + (moves ? delta : 0.0));
            p.setPen(Qt::NoPen);
            p.setBrush(m_s->selectedDirectorBars().contains(v.handle) ? theme::kSelection : kDirectorBar);
            p.drawRoundedRect(QRectF(x0, y + 4, std::max(2.0, x1 - x0), rh - 9), 2, 2);
            for (const Event &ev : d->events) {
                const bool sel = m_s->selectedEvents().contains(ev.handle);
                const double x = m_s->xAt(off + ev.time + (sel && !moves ? delta : 0.0));
                const QColor c = sel ? theme::kSelection : kEvent;
                QPainterPath path;
                if (ev.type == QLatin1String("TAG")) {
                    path.moveTo(x, y + 2);
                    path.lineTo(x, y + rh - 3);
                    path.moveTo(x, y + 2);
                    path.lineTo(x + 7, y + 5);
                    path.lineTo(x, y + 8);
                    p.setPen(QPen(c, 1.5));
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(path);
                    continue;
                }
                if (ev.type == QLatin1String("PAUSE")) {
                    const double x2 = m_s->xAt(off + ev.time + ev.pauseLength);
                    p.setPen(QPen(c, 1.5));
                    p.setBrush(Qt::NoBrush);
                    p.drawLine(QPointF(x, y + 3), QPointF(x, y + rh - 4));
                    p.drawLine(QPointF(x, y + 3), QPointF(std::max(x + 3, x2), y + 3));
                    p.drawLine(QPointF(std::max(x + 3, x2), y + 3), QPointF(std::max(x + 3, x2), y + rh - 4));
                    continue;
                }
                path.moveTo(x - 5, y + 2);
                path.lineTo(x + 5, y + 2);
                path.lineTo(x, y + rh - 4);
                path.closeSubpath();
                if (ev.type == QLatin1String("NEXT_SCENE")) {
                    path.moveTo(x - 5, y + 6);
                    path.lineTo(x + 5, y + 6);
                    path.lineTo(x, y + rh - 1);
                    path.closeSubpath();
                }
                p.setPen(QPen(c, 1.2));
                p.setBrush(ev.type == QLatin1String("LOCAL_STOP") ? QBrush(Qt::NoBrush) : QBrush(c));
                p.drawPath(path);
            }
            // The names of stops and tags next to their marks (a Transition Logic state is a
            // stop's name, `O` the out state), as far as the next event leaves room.
            QList<QPair<double, QString>> named;
            for (const Event &ev : d->events) {
                const bool sel = m_s->selectedEvents().contains(ev.handle);
                named.append({m_s->xAt(off + ev.time + (sel && !moves ? delta : 0.0)), ev.name});
            }
            std::sort(named.begin(), named.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            p.save();
            QFont small = p.font();
            small.setPointSizeF(std::max(6.0, small.pointSizeF() - 1.5));
            p.setFont(small);
            p.setPen(theme::kText);
            for (int e = 0; e < named.size(); ++e) {
                if (named[e].second.isEmpty())
                    continue;
                const double from = named[e].first + 7;
                const double room = (e + 1 < named.size() ? named[e + 1].first - 6 : width()) - from;
                if (room < 8 || from > width())
                    continue;
                p.drawText(QRectF(from, y, room, rh), Qt::AlignLeft | Qt::AlignVCenter,
                           p.fontMetrics().elidedText(named[e].second, Qt::ElideRight, int(room)));
            }
            p.restore();
            continue;
        }
        // Actor / sub-object rows: a bar over the key span of their channels.
        auto spanOf = [&](const Channel &c, double *lo, double *hi) {
            for (const Key &k : c.keys) {
                const double t = m_s->keyStageTime(c, k);
                *lo = std::min(*lo, t);
                *hi = std::max(*hi, t);
            }
        };
        if (v.kind == RowKind::Actor || v.kind == RowKind::SubObject) {
            double lo = 1e300, hi = -1e300;
            QSet<QString> keys;
            for (const QString &ch : m.channelsOf(v.director)) {
                const Channel *c = m.channel(ch);
                if (!c || c->actorHandle != v.actor)
                    continue;
                if (v.kind == RowKind::SubObject && c->subHandle != v.handle)
                    continue;
                spanOf(*c, &lo, &hi);
                for (const Key &k : c->keys)
                    if (!k.handle.isEmpty())
                        keys.insert(k.handle);
            }
            if (lo <= hi) {
                const bool selected = !keys.isEmpty() && m_s->selectedKeys().contains(keys);
                const double shift = selected || m_s->dragMovesDirector(v.director) ? delta : 0.0;
                p.setPen(Qt::NoPen);
                p.setBrush(selected ? theme::kSelection : v.kind == RowKind::Actor ? kContainerBar : kContainerBar.darker(130));
                p.drawRoundedRect(QRectF(m_s->xAt(lo + shift), y + 5, std::max(3.0, m_s->xAt(hi) - m_s->xAt(lo)), rh - 11), 2, 2);
            }
            continue;
        }
        const Channel *c = m.channel(v.handle);
        if (c && !c->subChannels.isEmpty()) {
            // A split channel: its sub-channels' keys summarised at their times.
            for (const SplitMark &mk : splitMarks(*m_s, m, *c)) {
                const bool sel = !mk.keys.isEmpty() && m_s->selectedKeys().contains(mk.keys);
                const double x = m_s->xAt(mk.time + (sel || m_s->dragMovesDirector(v.director) ? delta : 0.0));
                p.setPen(Qt::NoPen);
                p.setBrush(sel && !copying ? theme::kSelection : mk.keys.isEmpty() ? kKey.darker(170) : kKey.darker(125));
                p.drawRect(QRectF(x - 3, cy - 4, 6, 8));
            }
            continue;
        }
        if (!c || c->keys.isEmpty())
            continue;
        // Loops and swings: the repeated keys in grey, on a grey bar (guide, Advanced_Animation_Functions).
        if (c->hasData) {
            QList<double> keyTimes;
            for (const Key &key : c->keys)
                keyTimes << key.data.time;
            const double toStage = m_s->keyStageTime(*c, c->keys.first()) - c->keys.first().data.time; // local → stage
            const QList<double> ghosts = ghostKeyTimes(c->data, keyTimes, m_s->timeAt(width() + 10) - toStage);
            const double first = m_s->keyStageTime(*c, c->keys.first()), last = m_s->keyStageTime(*c, c->keys.last());
            double lo = first, hi = last;
            for (double g : ghosts) {
                lo = std::min(lo, g + toStage);
                hi = std::max(hi, g + toStage);
            }
            if (c->data.postLoop && c->data.postInfinite)
                hi = m_s->timeAt(width() + 10);
            p.setPen(Qt::NoPen);
            p.setBrush(kLoopBar);
            if (hi > last)
                p.drawRect(QRectF(m_s->xAt(last), cy - 1.5, m_s->xAt(hi) - m_s->xAt(last), 3));
            if (lo < first)
                p.drawRect(QRectF(m_s->xAt(lo), cy - 1.5, m_s->xAt(first) - m_s->xAt(lo), 3));
            p.setBrush(kLoopKey);
            for (double g : ghosts)
                p.drawRect(QRectF(m_s->xAt(g + toStage) - 3, cy - 5, 6, 10));
        }
        for (int k = 0; k < c->keys.size(); ++k) {
            const Key &key = c->keys[k];
            const bool sel = m_s->isKeySelected(key.handle) && !key.handle.isEmpty();
            const bool carried = m_s->dragMovesDirector(v.director);
            const double t = m_s->keyStageTime(*c, key) + (sel || carried ? delta : 0.0);
            // Connecting bar when the next key's value differs (Key_Frames.html).
            if (k + 1 < c->keys.size() && valuesDiffer(key.data, c->keys[k + 1].data)) {
                const Key &n = c->keys[k + 1];
                const bool nsel = m_s->isKeySelected(n.handle) && !n.handle.isEmpty();
                const double tn = m_s->keyStageTime(*c, n) + (nsel || carried ? delta : 0.0);
                p.setPen(Qt::NoPen);
                p.setBrush(sel && nsel ? theme::kSelection : kKeyBar);
                p.drawRect(QRectF(m_s->xAt(t), cy - 2, m_s->xAt(tn) - m_s->xAt(t), 4));
            }
            const double x = m_s->xAt(t);
            if (c->isButton()) {
                // A plugin button's key (TL§1.5): a triangle in its direction, both ways a diamond.
                QColor col = kAction;
                if (key.handle.isEmpty())
                    col = col.darker(170);
                QPainterPath mark;
                const QString &dir = key.data.eventDirection;
                if (dir == QLatin1String("NORMAL")) {
                    mark.moveTo(x - 4, cy - 5);
                    mark.lineTo(x + 4, cy);
                    mark.lineTo(x - 4, cy + 5);
                } else if (dir == QLatin1String("REVERSE")) {
                    mark.moveTo(x + 4, cy - 5);
                    mark.lineTo(x - 4, cy);
                    mark.lineTo(x + 4, cy + 5);
                } else {
                    mark.moveTo(x, cy - 5);
                    mark.lineTo(x + 4, cy);
                    mark.lineTo(x, cy + 5);
                    mark.lineTo(x - 4, cy);
                }
                mark.closeSubpath();
                p.setPen(Qt::NoPen);
                p.setBrush(sel && !copying ? theme::kSelection : col);
                p.drawPath(mark);
                if (key.handle == m_s->currentKey() && sel && !copying) {
                    p.setPen(QPen(Qt::white, 1));
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(mark);
                }
                continue;
            }
            const bool unlocked = key.data.cls == QLatin1String("CKeyframePos") && !key.data.locked;
            const QRectF kr(x - 3, unlocked ? cy - 2.5 : cy - 5, 6, unlocked ? 5 : 10);
            QColor col = c->isAction() ? kAction : kKey;
            if (key.handle.isEmpty())
                col = col.darker(170); // read-only: no handle known
            p.setPen(Qt::NoPen);
            p.setBrush(sel && !copying ? theme::kSelection : col);
            p.drawRect(kr);
            if (key.handle == m_s->currentKey() && sel && !copying) {
                p.setPen(QPen(Qt::white, 1));
                p.setBrush(Qt::NoBrush);
                p.drawRect(kr.adjusted(-1, -1, 1, 1));
            }
        }
        if (copying) {
            // The copies, with the bars between copied neighbours.
            p.setPen(Qt::NoPen);
            p.setBrush(theme::kSelection);
            for (int k = 0; k < c->keys.size(); ++k) {
                const Key &key = c->keys[k];
                if (key.handle.isEmpty() || !m_s->isKeySelected(key.handle))
                    continue;
                const double x = m_s->xAt(m_s->keyStageTime(*c, key) + copyDelta);
                if (k + 1 < c->keys.size() && valuesDiffer(key.data, c->keys[k + 1].data) && !c->keys[k + 1].handle.isEmpty()
                    && m_s->isKeySelected(c->keys[k + 1].handle))
                    p.drawRect(QRectF(x, cy - 2, m_s->xAt(m_s->keyStageTime(*c, c->keys[k + 1]) + copyDelta) - x, 4));
                const bool unlocked = key.data.cls == QLatin1String("CKeyframePos") && !key.data.locked;
                p.drawRect(QRectF(x - 3, unlocked ? cy - 2.5 : cy - 5, 6, unlocked ? 5 : 10));
            }
        }
    }
    // One marker per director, through its rows (ui §3.1).
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(kMarker, 1));
    const QList<VisRow> &markerRows = m_s->rows();
    for (int i = 0; i < markerRows.size();) {
        int end = i + 1;
        while (end < markerRows.size() && markerRows[end].director == markerRows[i].director)
            ++end;
        const double top = i * m_s->rowHeight() - m_s->scrollY(), bottom = end * m_s->rowHeight() - m_s->scrollY() - 1;
        // Stop points across the rows of their director, under the marker.
        if (const Director *d = m_s->session()->model().director(markerRows[i].director)) {
            const bool moves = m_s->dragMovesDirector(markerRows[i].director);
            const double off = m_s->session()->model().totalOffset(markerRows[i].director) + (moves ? delta : 0.0);
            for (const Event &ev : d->events)
                if (ev.type == QLatin1String("STOP") || ev.type == QLatin1String("LOCAL_STOP")) {
                    const bool sel = m_s->selectedEvents().contains(ev.handle);
                    const double x = m_s->xAt(off + ev.time + (sel && !moves ? delta : 0.0));
                    p.setPen(QPen(sel ? theme::kSelection : kEvent, 1)); // as its triangle
                    p.drawLine(QPointF(x, top), QPointF(x, bottom));
                }
        }
        const double mx = m_s->xAt(m_s->session()->directorTime(markerRows[i].director));
        p.setPen(QPen(kMarker, 1));
        p.drawLine(QPointF(mx, top), QPointF(mx, bottom));
        i = end;
    }
    if (m_drag == Drag::Rubber && !m_rubber.isNull()) {
        p.setPen(QPen(theme::kSelection, 1, Qt::DashLine));
        p.setBrush(QColor(0x86, 0xbe, 0xff, 40));
        p.drawRect(m_rubber.normalized());
    }
    if (rows.isEmpty()) {
        p.setPen(theme::kTextDim);
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap,
                   tr("No animation. Use Set Key or a property's key button to start one."));
    }
}

DopesheetPane::Hit DopesheetPane::hitTest(const QPoint &pt) const
{
    Hit h;
    h.row = m_s->rowAt(pt.y());
    if (h.row < 0)
        return h;
    const VisRow &v = m_s->rows()[h.row];
    const StageModel &m = m_s->session()->model();
    if (v.kind == RowKind::Channel) {
        const Channel *c = m.channel(v.handle);
        if (!c)
            return h;
        if (!c->subChannels.isEmpty()) {
            // A split channel's mark: the sub-channels' keys at that time.
            double best = 5;
            for (const SplitMark &mk : splitMarks(*m_s, m, *c))
                if (const double d = std::abs(m_s->xAt(mk.time) - pt.x()); d <= best && !mk.keys.isEmpty()) {
                    best = d;
                    h.kind = Hit::Group;
                    h.keys = mk.keys;
                    h.handle = *mk.keys.begin();
                }
            return h;
        }
        double best = 5;
        for (const Key &k : c->keys) {
            const double d = std::abs(m_s->xAt(m_s->keyStageTime(*c, k)) - pt.x());
            if (d <= best && !k.handle.isEmpty()) {
                best = d;
                h.kind = Hit::Key;
                h.handle = k.handle;
            }
        }
        if (h.kind == Hit::None)
            for (int i = 0; i + 1 < c->keys.size(); ++i) { // the bar between two keys
                const Key &a = c->keys[i], &b = c->keys[i + 1];
                if (!a.handle.isEmpty() && !b.handle.isEmpty() && valuesDiffer(a.data, b.data)
                    && pt.x() > m_s->xAt(m_s->keyStageTime(*c, a)) && pt.x() < m_s->xAt(m_s->keyStageTime(*c, b))) {
                    h.kind = Hit::Segment;
                    h.handle = a.handle;
                    h.keys = {a.handle, b.handle};
                    break;
                }
            }
        return h;
    }
    if (v.kind == RowKind::Actor || v.kind == RowKind::SubObject) {
        double lo = 1e300, hi = -1e300;
        for (const QString &ch : m.channelsOf(v.director)) {
            const Channel *c = m.channel(ch);
            if (!c || c->actorHandle != v.actor || (v.kind == RowKind::SubObject && c->subHandle != v.handle))
                continue;
            for (const Key &k : c->keys) {
                const double t = m_s->keyStageTime(*c, k);
                lo = std::min(lo, t);
                hi = std::max(hi, t);
                if (!k.handle.isEmpty())
                    h.keys.insert(k.handle);
            }
        }
        if (!h.keys.isEmpty() && pt.x() >= m_s->xAt(lo) - 3 && pt.x() <= m_s->xAt(hi) + 3) {
            h.kind = Hit::Group;
            h.handle = *h.keys.begin();
        }
        return h;
    }
    if (v.kind == RowKind::Director) {
        const Director *d = m.director(v.handle);
        if (!d)
            return h;
        const double off = m.totalOffset(v.handle);
        for (const Event &ev : d->events) {
            if (std::abs(m_s->xAt(off + ev.time) - pt.x()) <= 5) {
                h.kind = Hit::Event;
                h.handle = ev.handle;
                return h;
            }
        }
        const double x0 = m_s->xAt(off);
        const double x1 = d->data.infinite() ? width() + 10.0 : m_s->xAt(m_s->directorBarEnd(v.handle));
        if (pt.x() >= x0 && pt.x() <= std::max(x0 + 4, x1)) {
            h.kind = Hit::DirectorBar;
            h.handle = v.handle;
        }
    }
    return h;
}

void DopesheetPane::beginKeyDrag()
{
    m_drag = Drag::Keys;
    m_s->setDrag(true, 0);
}

void DopesheetPane::updateKeyDrag(double delta)
{
    m_s->setDrag(true, std::max(delta, -m_s->session()->earliestItemTime(m_s->selectedKeys().values(), m_s->selectedEvents().values(),
                                                                         m_s->selectedDirectorBars().values())));
}

void DopesheetPane::endKeyDrag(bool copy)
{
    const double delta = m_s->dragDelta();
    m_s->setDrag(false, 0);
    m_drag = Drag::None;
    QStringList keys;
    for (const QString &k : m_s->selectedKeys())
        if (!k.isEmpty())
            keys << k;
    keys.sort();
    QStringList events = m_s->selectedEvents().values(), directors = m_s->selectedDirectorBars().values();
    events.sort();
    directors.sort();
    if (std::abs(delta) < 1e-9)
        return;
    // One bracket listing every dragged item (A§9). Only keys can be copied.
    if (copy) {
        if (!keys.isEmpty())
            m_s->session()->copyKeysBy(keys, delta);
    } else {
        m_s->session()->moveItems(keys, events, directors, delta);
    }
}

void DopesheetPane::cancelDrag()
{
    m_s->setDrag(false, 0);
    m_drag = Drag::None;
    m_rubber = QRect();
    update();
}

void DopesheetPane::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    m_press = m_last = e->position().toPoint();
    if (e->button() == Qt::MiddleButton) {
        m_drag = Drag::Pan;
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    const Hit h = hitTest(m_press);
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    // R / S + drag: a rubber band wherever it starts, over keys and bars too.
    if (m_rubberHeld) {
        m_drag = Drag::Rubber;
        m_rubber = QRect(m_press, m_press);
        m_dragHandle.clear();
        if (!ctrl)
            m_s->clearKeySelection();
        return;
    }
    // A plain click in a director's rows selects that director (unless locked), so that a
    // scrub from here moves it.
    if (const int row = m_s->rowAt(m_press.y());
        row >= 0 && row < m_s->rows().size() && !ctrl && !(e->modifiers() & Qt::ShiftModifier) && !m_rubberHeld) {
        const QString director = m_s->rows()[row].director;
        m_s->controller()->userPickedDirector(director);
        m_s->controller()->selectDirector(director);
    }
    switch (h.kind) {
    case Hit::Key:
        if (ctrl)
            m_s->toggleKey(h.handle);
        else if (!m_s->isKeySelected(h.handle))
            m_s->selectKeys({h.handle});
        else
            m_s->setCurrentKey(h.handle);
        m_drag = Drag::None;
        m_dragHandle = h.handle;
        break;
    case Hit::Event:
        if (ctrl)
            m_s->toggleEvent(h.handle);
        else if (!m_s->selectedEvents().contains(h.handle))
            m_s->selectEvent(h.handle);
        m_dragHandle = h.handle;
        m_drag = Drag::None;
        break;
    case Hit::Segment:
    case Hit::Group:
        if (ctrl)
            m_s->toggleKeys(h.keys);
        else if (!m_s->selectedKeys().contains(h.keys))
            m_s->selectKeys(h.keys);
        m_dragHandle = h.handle;
        m_drag = Drag::None;
        break;
    case Hit::DirectorBar:
        if (m_stopHeld) { // P + click: add a stop (ui §3.2)
            m_s->session()->addEvent(h.handle, m_s->snapTime(m_s->timeAt(m_press.x())), QStringLiteral("STOP"));
            return;
        }
        m_s->selectRow(h.row, Qt::NoModifier);
        if (ctrl)
            m_s->toggleDirectorBar(h.handle);
        else if (!m_s->selectedDirectorBars().contains(h.handle))
            m_s->selectDirectorBar(h.handle);
        m_dragHandle = h.handle;
        m_drag = Drag::None;
        break;
    case Hit::None:
        if (m_rubberHeld || (e->modifiers() & Qt::ShiftModifier)) {
            m_drag = Drag::Rubber;
            m_rubber = QRect(m_press, m_press);
            if (!ctrl)
                m_s->clearKeySelection();
            return;
        }
        if (!ctrl)
            m_s->clearKeySelection();
        m_drag = Drag::Scrub;
        m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(m_press.x())), true);
        break;
    }
}

void DopesheetPane::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const QPoint d = pos - m_last;
    m_last = pos;
    if (m_drag == Drag::Pan) {
        m_s->pan(d.x());
        m_s->setScrollY(m_s->scrollY() - d.y());
        return;
    }
    if (!(e->buttons() & Qt::LeftButton))
        return;
    if (m_drag == Drag::None && (pos - m_press).manhattanLength() >= 4 && !m_dragHandle.isEmpty()) {
        if (hitTest(m_press).kind != Hit::None)
            beginKeyDrag(); // everything selected moves together
    }
    const double raw = m_s->timeAt(pos.x()) - m_s->timeAt(m_press.x());
    const double step = m_s->snap() ? double(m_s->gridFields()) / m_s->rate().fieldsPerSecond : m_s->rate().fieldDuration();
    const double delta = std::round(raw / step) * step;
    switch (m_drag) {
    case Drag::Keys: {
        updateKeyDrag(delta);
        const double moved = m_s->dragDelta(); // stopped at time 0
        QToolTip::showText(e->globalPosition().toPoint(),
                           tr("Δ %1%2 s (%3 f)%4")
                               .arg(moved >= 0 ? QStringLiteral("+") : QString())
                               .arg(moved, 0, 'f', 3)
                               .arg(std::llround(moved * m_s->rate().fieldsPerSecond))
                               .arg(m_copyHeld ? tr(" copy") : QString()),
                           this);
        break;
    }
    case Drag::Scrub:
        m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(pos.x())), true);
        break;
    case Drag::Rubber: {
        m_rubber = QRect(m_press, pos).normalized();
        QSet<QString> keys, events;
        const StageModel &m = m_s->session()->model();
        // Rows under the band, clamped: a band reaching past the first or last row still counts.
        const int rh = m_s->rowHeight();
        const int r0 = std::max(0, (m_rubber.top() + m_s->scrollY()) / rh);
        const int r1 = std::min(int(m_s->rows().size()) - 1, (m_rubber.bottom() + m_s->scrollY()) / rh);
        for (int r = r0; r <= r1; ++r) {
            const VisRow &v = m_s->rows()[r];
            if (v.kind == RowKind::Director) {
                if (const Director *d = m.director(v.handle))
                    for (const Event &ev : d->events)
                        if (const double x = m_s->xAt(m.totalOffset(v.handle) + ev.time); x >= m_rubber.left() && x <= m_rubber.right())
                            events.insert(ev.handle);
                continue;
            }
            QList<const Channel *> channels;
            if (v.kind == RowKind::Channel) {
                if (const Channel *c = m.channel(v.handle)) {
                    channels << c;
                    for (const QString &sub : c->subChannels) // a split channel: its X Y Z keys
                        if (const Channel *sc = m.channel(sub))
                            channels << sc;
                }
            } else { // a closed actor or sub-object row: the keys it summarises
                for (const QString &ch : m.channelsOf(v.director))
                    if (const Channel *c = m.channel(ch);
                        c && c->actorHandle == v.actor && (v.kind != RowKind::SubObject || c->subHandle == v.handle))
                        channels << c;
            }
            for (const Channel *c : std::as_const(channels))
                for (const Key &k : c->keys) {
                    const double x = m_s->xAt(m_s->keyStageTime(*c, k));
                    if (!k.handle.isEmpty() && x >= m_rubber.left() && x <= m_rubber.right())
                        keys.insert(k.handle);
                }
        }
        m_s->selectItems(keys, events, e->modifiers() & Qt::ControlModifier);
        update();
        break;
    }
    default:
        break;
    }
}

void DopesheetPane::mouseReleaseEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const double raw = m_s->timeAt(pos.x()) - m_s->timeAt(m_press.x());
    const double step = m_s->snap() ? double(m_s->gridFields()) / m_s->rate().fieldsPerSecond : m_s->rate().fieldDuration();
    const double delta = std::round(raw / step) * step;
    switch (m_drag) {
    case Drag::Keys:
        endKeyDrag(m_copyHeld);
        break;
    case Drag::Scrub:
        m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(pos.x())), false);
        break;
    default:
        break;
    }
    m_drag = Drag::None;
    m_dragHandle.clear();
    m_rubber = QRect();
    QToolTip::hideText();
    update();
}

void DopesheetPane::mouseDoubleClickEvent(QMouseEvent *e)
{
    const Hit h = hitTest(e->position().toPoint());
    if (h.kind == Hit::Key)
        emit keyDoubleClicked(h.handle);
}

void DopesheetPane::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ShiftModifier)
        m_s->setScrollY(m_s->scrollY() - e->angleDelta().y() / 120 * m_s->rowHeight() * 3);
    else
        m_s->zoomAround(e->position().x(), std::pow(1.25, e->angleDelta().y() / 120.0)); // 1.25 per notch
    e->accept();
}

void DopesheetPane::keyPressEvent(QKeyEvent *e)
{
    if (e->isAutoRepeat()) {
        QWidget::keyPressEvent(e);
        return;
    }
    if (!(e->modifiers() & Qt::ControlModifier) && holdKey(e->key(), true))
        return;
    switch (e->key()) {
    case Qt::Key_Escape:
        cancelDrag();
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(e);
}

void DopesheetPane::keyReleaseEvent(QKeyEvent *e)
{
    if (e->isAutoRepeat())
        return;
    holdKey(e->key(), false);
    QWidget::keyReleaseEvent(e);
}

void DopesheetPane::contextMenuEvent(QContextMenuEvent *e)
{
    const Hit h = hitTest(e->pos());
    if (h.kind == Hit::Key) {
        if (!m_s->isKeySelected(h.handle))
            m_s->selectKeys({h.handle});
        emit keyContextMenu(h.handle, e->globalPos());
        return;
    }
    emit rowContextMenu(h.row, e->globalPos());
}

bool DopesheetPane::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip && m_s->showInfo() && m_drag == Drag::None) {
        auto *he = static_cast<QHelpEvent *>(e);
        const Hit h = hitTest(he->pos());
        const StageModel &m = m_s->session()->model();
        QString text;
        if (h.kind == Hit::Key) {
            QString ch;
            int idx = -1;
            if (m.findKey(h.handle, &ch, &idx)) {
                const Channel *c = m.channel(ch);
                const Key &k = c->keys[idx];
                const double t = m_s->keyStageTime(*c, k);
                QStringList vals;
                for (double v : k.data.values)
                    vals << QString::number(v, 'f', 1);
                text = QStringLiteral("%1 · %2 s (%3 f) · %4")
                           .arg(c->name, QString::number(t, 'f', 3))
                           .arg(std::llround(t * m_s->rate().fieldsPerSecond))
                           .arg(vals.join(u' '));
                if (!k.data.name.isEmpty())
                    text += QStringLiteral(" · \"%1\"").arg(k.data.name);
            }
        } else if (h.kind == Hit::Event) {
            for (const QString &d : m.directorHandles())
                if (const Director *dir = m.director(d))
                    for (const Event &ev : dir->events)
                        if (ev.handle == h.handle) {
                            const QString type = ev.type.isEmpty() ? QStringLiteral("Event") : ev.type.left(1) + ev.type.mid(1).toLower();
                            text = tr("%1 at %2 sec.").arg(type, QString::number(ev.time, 'f', 3));
                            if (!ev.name.isEmpty())
                                text += QStringLiteral(" (%1)").arg(ev.name);
                        }
        } else if (h.kind == Hit::DirectorBar) {
            if (const Director *d = m.director(h.handle)) {
                const double off = m.totalOffset(h.handle);
                text = d->data.infinite() ? QStringLiteral("%1 · %2 – ∞ s").arg(d->name, QString::number(off, 'f', 3))
                                          : QStringLiteral("%1 · %2 – %3 s")
                                                .arg(d->name, QString::number(off, 'f', 3),
                                                     QString::number(m.directorEnd(h.handle), 'f', 3));
            }
        }
        if (text.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(he->globalPos(), text, this);
        return true;
    }
    return QWidget::event(e);
}

// ---------------------------------------------------------------------------
// SplinePane

SplinePane::SplinePane(StageViewState *state, QWidget *parent)
    : QWidget(parent)
    , m_s(state)
{
    setObjectName(QStringLiteral("splineEditor"));
    setFocusPolicy(Qt::ClickFocus);
    setMinimumHeight(60);
    connect(m_s, &StageViewState::rowsChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::viewChanged, this, qOverload<>(&QWidget::update));
    connect(m_s, &StageViewState::selectionChanged, this, qOverload<>(&QWidget::update));
    connect(m_s->session(), &StageSession::handlesLoaded, this, qOverload<>(&QWidget::update));
}

const Channel *SplinePane::channel() const
{
    return m_s->session()->model().channel(m_s->currentChannel());
}

BezierHandle SplinePane::handleOf(const Key &k, int curve) const
{
    const QString obj = handleObject(k.data.cls, curve);
    if (m_s->session()->hasHandle(k.handle, obj))
        return m_s->session()->handle(k.handle, obj);
    return BezierHandle{}; // SMOOTH 0 30 until read
}

double SplinePane::segment(const Channel &c, int i, int side) const
{
    if (side > 0 && i + 1 < c.keys.size())
        return c.keys[i + 1].data.time - c.keys[i].data.time;
    if (side < 0 && i > 0)
        return c.keys[i].data.time - c.keys[i - 1].data.time;
    return 0;
}

double SplinePane::curveValueAt(const Channel &c, int curve, double t) const
{
    if (c.keys.isEmpty())
        return 0;
    if (t <= c.keys.first().data.time)
        return curveValue(c.keys.first().data, curve);
    for (int i = 0; i + 1 < c.keys.size(); ++i) {
        const Key &a = c.keys[i], &b = c.keys[i + 1];
        if (t <= b.data.time)
            return segmentValueAt(a.data.time, curveValue(a.data, curve), handleOf(a, curve).right, b.data.time,
                                  curveValue(b.data, curve), handleOf(b, curve).left, t);
    }
    return curveValue(c.keys.last().data, curve);
}

void SplinePane::fitValues()
{
    const Channel *c = channel();
    if (!c || c->keys.isEmpty())
        return;
    const int curves = c->splineCount > 0 ? c->splineCount : defaultSplineCount(c->cls);
    double lo = 1e300, hi = -1e300;
    for (int cv = 0; cv < std::max(1, curves); ++cv)
        for (const Key &k : c->keys) {
            const double v = curveValue(k.data, cv);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
    if (hi - lo < 1e-6) {
        lo -= 1;
        hi += 1;
    }
    m_vMid = (lo + hi) / 2;
    m_pxPerValue = std::max(1e-6, (height() - 30.0) / ((hi - lo) * 1.15));
    m_fittedFor = c->handle;
    update();
}

void SplinePane::resetValues()
{
    m_vMid = 0;
    m_pxPerValue = 1;
    m_fittedFor = m_s->currentChannel();
    update();
}

int SplinePane::keyAt(const QPoint &pt) const
{
    const Channel *c = channel();
    if (!c)
        return -1;
    const int curve = m_s->currentCurve();
    for (int i = 0; i < c->keys.size(); ++i) {
        const double x = m_s->xAt(m_s->keyStageTime(*c, c->keys[i]));
        const double y = yAt(curveValue(c->keys[i].data, curve));
        if (std::abs(x - pt.x()) <= 5 && std::abs(y - pt.y()) <= 5)
            return i;
    }
    return -1;
}

SplinePane::HandleHit SplinePane::handleAt(const QPoint &pt) const
{
    HandleHit hit;
    const Channel *c = channel();
    if (!c)
        return hit;
    const int curve = m_s->currentCurve();
    const double off = m_s->session()->model().totalOffset(c->director) + m_s->session()->model().actorOffset(c->actorHandle);
    for (int i = 0; i < c->keys.size(); ++i) {
        const Key &k = c->keys[i];
        if (k.handle.isEmpty() || (!m_s->isKeySelected(k.handle) && c->keys.size() > 20))
            continue;
        const BezierHandle h = handleOf(k, curve);
        for (int side : {-1, +1}) {
            const HandleSide &s = side < 0 ? h.left : h.right;
            const double seg = segment(*c, i, side);
            if (seg <= 0 || s.mode != QLatin1String("SMOOTH"))
                continue;
            const CurvePoint e = handleEnd(k.data.time, curveValue(k.data, curve), s, side, seg);
            if (std::abs(m_s->xAt(e.t + off) - pt.x()) <= 5 && std::abs(yAt(e.v) - pt.y()) <= 5) {
                hit.key = i;
                hit.side = side;
                return hit;
            }
        }
    }
    return hit;
}

void SplinePane::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::kBase);
    const Channel *c = channel();
    if (!c) {
        p.setPen(theme::kTextDim);
        p.drawText(rect(), Qt::AlignCenter, tr("Select a channel or a key to see its spline"));
        return;
    }
    const int curves = c->splineCount >= 0 ? c->splineCount : defaultSplineCount(c->cls);
    if (curves == 0 || c->keys.isEmpty()) {
        p.setPen(theme::kTextDim);
        p.drawText(rect(), Qt::AlignCenter, tr("no spline available for this channel"));
        return;
    }
    if (m_fittedFor != c->handle)
        fitValues();
    const int cur = std::min(m_s->currentCurve(), curves - 1);
    // Value grid with labels.
    const double vTop = valueAt(0), vBottom = valueAt(height());
    const double vstep = niceStep(vTop - vBottom, height() / 40.0);
    p.setFont(smallFont(font()));
    for (double v = std::floor(vBottom / vstep) * vstep; v <= vTop; v += vstep) {
        const double y = yAt(v);
        p.setPen(std::abs(v) < vstep * 1e-3 ? QColor(0x45, 0x4a, 0x52) : QColor(0x2c, 0x30, 0x36));
        p.drawLine(QPointF(0, y), QPointF(width(), y));
        p.setPen(theme::kTextDim);
        p.drawText(QPointF(3, y - 2), niceNumber(v));
    }
    const double major = TimeRuler::tickStep(m_s->pxPerSec(), m_s->unit(), m_s->rate(), 60);
    p.setPen(QColor(0x2c, 0x30, 0x36));
    for (double t = std::floor(m_s->timeAt(0) / major) * major; t <= m_s->timeAt(width()); t += major)
        p.drawLine(QPointF(m_s->xAt(t), 0), QPointF(m_s->xAt(t), height()));
    p.setRenderHint(QPainter::Antialiasing);
    const StageModel &m = m_s->session()->model();
    const double off = m.totalOffset(c->director) + m.actorOffset(c->actorHandle);
    for (int pass = 0; pass < 2; ++pass) {
        for (int cv = 0; cv < curves; ++cv) {
            if ((pass == 0) == (cv == cur))
                continue; // others first, the current spline on top
            p.setOpacity(cv == cur ? 1.0 : 0.5);
            QPainterPath path;
            const Key &first = c->keys.first();
            const double firstT = first.data.time, lastT = c->keys.last().data.time;
            const bool preLooped = c->hasData && (c->data.preLoop || c->data.preSwing);
            const bool postLooped = c->hasData && (c->data.postLoop || c->data.postSwing);
            path.moveTo(preLooped ? m_s->xAt(firstT + off) : 0, yAt(curveValue(first.data, cv)));
            path.lineTo(m_s->xAt(firstT + off), yAt(curveValue(first.data, cv)));
            for (int i = 0; i + 1 < c->keys.size(); ++i) {
                const Key &a = c->keys[i], &b = c->keys[i + 1];
                const BezierHandle ha = handleOf(a, cv), hb = handleOf(b, cv);
                const double ta = a.data.time, tb = b.data.time;
                const double va = curveValue(a.data, cv), vb = curveValue(b.data, cv);
                const int steps = std::clamp(int((m_s->xAt(tb) - m_s->xAt(ta)) / 3), 2, 200);
                for (int s = 1; s <= steps; ++s) {
                    const double t = ta + (tb - ta) * s / steps;
                    path.lineTo(m_s->xAt(t + off), yAt(segmentValueAt(ta, va, ha.right, tb, vb, hb.left, t)));
                }
            }
            if (!postLooped)
                path.lineTo(width(), yAt(curveValue(c->keys.last().data, cv)));
            p.setPen(QPen(curveColor(cv), cv == cur ? 1.6 : 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            // The repeats in grey, where the loop or swing draws the value.
            if (preLooped || postLooped) {
                QPainterPath ghost;
                const auto stretch = [&](double x0, double x1) {
                    for (double x = x0; x <= x1 + 2; x += 2) {
                        const double local = m_s->timeAt(std::min(x, x1)) - off;
                        const QPointF pt(std::min(x, x1), yAt(curveValueAt(*c, cv, loopedTime(c->data, firstT, lastT, local))));
                        x == x0 ? ghost.moveTo(pt) : ghost.lineTo(pt);
                    }
                };
                if (preLooped)
                    stretch(0, std::max(0.0, m_s->xAt(firstT + off)));
                if (postLooped)
                    stretch(std::max(0.0, m_s->xAt(lastT + off)), width());
                p.setPen(QPen(kLoopKey, cv == cur ? 1.4 : 1.0));
                p.drawPath(ghost);
            }
        }
    }
    p.setOpacity(1.0);
    // Keys and handles of the current spline.
    const bool allHandles = c->keys.size() <= 20;
    for (int i = 0; i < c->keys.size(); ++i) {
        const Key &k = c->keys[i];
        const bool sel = m_s->isKeySelected(k.handle) && !k.handle.isEmpty();
        double t = k.data.time, v = curveValue(k.data, cur);
        if (m_drag == Drag::Key && i == m_dragKey) {
            t = m_previewT;
            v = m_previewV;
        }
        const double x = m_s->xAt(t + off), y = yAt(v);
        if ((sel || allHandles) && !k.handle.isEmpty()) {
            BezierHandle h = handleOf(k, cur);
            if (m_drag == Drag::Handle && i == m_dragKey)
                (m_dragSide < 0 ? h.left : h.right) = m_previewSide;
            for (int side : {-1, +1}) {
                const HandleSide &s = side < 0 ? h.left : h.right;
                const double seg = segment(*c, i, side);
                if (seg <= 0 || s.mode != QLatin1String("SMOOTH"))
                    continue; // linear sides draw no handle
                const CurvePoint e = handleEnd(t, v, s, side, seg);
                const QPointF ep(m_s->xAt(e.t + off), yAt(e.v));
                p.setPen(QPen(QColor(0xb0, 0xb4, 0xba), 1));
                p.drawLine(QPointF(x, y), ep);
                p.setBrush(QColor(0xb0, 0xb4, 0xba));
                p.drawEllipse(ep, 2.5, 2.5);
            }
        }
        p.setPen(Qt::NoPen);
        p.setBrush(sel ? theme::kSelection : (k.handle.isEmpty() ? kKey.darker(170) : kKey));
        p.drawRect(QRectF(x - 3, y - 3, 6, 6));
    }
    // Marker: the time of the channel's director.
    const double mx = m_s->xAt(m_s->session()->directorTime(c->director));
    p.setPen(QPen(kMarker, 1));
    p.drawLine(QPointF(mx, 0), QPointF(mx, height()));
    // Current spline label (lower left) and the curve shape note (M5-Q8).
    p.setPen(theme::kText);
    p.drawText(QPointF(6, height() - 6),
               curveLabel(c->name, c->keys.first().data.cls, cur) + tr("   (curve shape approximated)"));
}

void SplinePane::beginHandleDrag(const HandleHit &h)
{
    const Channel *c = channel();
    if (!c || h.key < 0)
        return;
    const Key &k = c->keys[h.key];
    const QString obj = handleObject(k.data.cls, m_s->currentCurve());
    EngineController *engine = m_s->controller()->engine();
    if (!engine)
        return;
    if (m_handleModel)
        m_handleModel->deleteLater();
    m_handleModel = new props::PropertyModel(engine->link(), this);
    m_handleModel->setFields(handleFields(obj, QString()));
    m_handleModel->setTargets({{engine->sceneHandle(), QString(), k.handle}});
    SceneSession *session = engine->session();
    m_handleModel->setUndoStackRefresher([session] { session->refreshUndoStack(); });
    StageSession *ss = m_s->session();
    const QString channelH = c->handle;
    connect(m_handleModel, &props::PropertyModel::bracketClosed, this, [ss, channelH] {
        ss->loadHandles(channelH);
    });
    // Opened at the first real change; ≤ 30 Hz while dragging (P§2.2).
    m_handleModel->beginGesture(QStringLiteral("Keyframe Handles"));
    m_drag = Drag::Handle;
    m_dragKey = h.key;
    m_dragSide = h.side;
    const BezierHandle bh = handleOf(k, m_s->currentCurve());
    m_previewSide = h.side < 0 ? bh.left : bh.right;
}

void SplinePane::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    m_press = m_last = e->position().toPoint();
    if (e->button() == Qt::MiddleButton) {
        m_drag = Drag::Pan;
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    const Channel *c = channel();
    if (!c)
        return;
    const HandleHit hh = handleAt(m_press);
    if (hh.key >= 0) {
        beginHandleDrag(hh);
        return;
    }
    const int k = keyAt(m_press);
    if (k >= 0 && !c->keys[k].handle.isEmpty()) {
        if (e->modifiers() & Qt::ControlModifier)
            m_s->toggleKey(c->keys[k].handle);
        else
            m_s->selectKeys({c->keys[k].handle});
        m_drag = Drag::Key;
        m_dragKey = k;
        m_previewT = c->keys[k].data.time;
        m_previewV = curveValue(c->keys[k].data, m_s->currentCurve());
        return;
    }
    const StageModel &m = m_s->session()->model();
    const double local = m_s->snapTime(m_s->timeAt(m_press.x())) - m.totalOffset(c->director) - m.actorOffset(c->actorHandle);
    if (m_insHeld && c->cls != QLatin1String("CChannelPos")) {
        // INS + click: a key with the curve's value at that time (ui §4).
        const int curves = c->splineCount > 0 ? c->splineCount : defaultSplineCount(c->cls);
        QStringList vals;
        for (int cv = 0; cv < curves; ++cv)
            vals << QString::number(cv == m_s->currentCurve() ? valueAt(m_press.y()) : curveValueAt(*c, cv, local), 'g', 9);
        m_s->session()->addKeyValue(c->handle, local, vals.join(u' '));
        return;
    }
    m_s->controller()->seekSelected(m_s->fieldTime(m_s->timeAt(m_press.x())));
}

void SplinePane::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint pos = e->position().toPoint();
    const QPoint d = pos - m_last;
    m_last = pos;
    const Channel *c = channel();
    if (m_drag == Drag::Pan) {
        m_s->pan(d.x());
        m_vMid += d.y() / m_pxPerValue;
        update();
        return;
    }
    if (!c)
        return;
    const StageModel &m = m_s->session()->model();
    const double off = m.totalOffset(c->director) + m.actorOffset(c->actorHandle);
    if (m_drag == Drag::Key && m_dragKey >= 0 && m_dragKey < c->keys.size()) {
        const Key &k = c->keys[m_dragKey];
        double t = m_s->snapTime(m_s->timeAt(pos.x())) - off;
        double v = valueAt(pos.y());
        if (e->modifiers() & Qt::ShiftModifier) { // one axis only
            if (std::abs(pos.x() - m_press.x()) > std::abs(pos.y() - m_press.y()))
                v = curveValue(k.data, m_s->currentCurve());
            else
                t = k.data.time;
        }
        if (k.data.cls == QLatin1String("CKeyframePos"))
            v = curveValue(k.data, 0); // position keys: time only
        m_previewT = std::max(0.0, t);
        m_previewV = v;
        update();
        return;
    }
    if (m_drag == Drag::Handle && m_handleModel && m_dragKey >= 0 && m_dragKey < c->keys.size()) {
        const Key &k = c->keys[m_dragKey];
        const int curve = m_s->currentCurve();
        const double seg = segment(*c, m_dragKey, m_dragSide);
        const CurvePoint end{m_s->timeAt(pos.x()) - off, valueAt(pos.y())};
        m_previewSide = sideFromEnd(k.data.time, curveValue(k.data, curve), end, m_dragSide, seg, QStringLiteral("SMOOTH"));
        const QString obj = handleObject(k.data.cls, curve);
        const QString side = m_dragSide < 0 ? QStringLiteral("LEFT") : QStringLiteral("RIGHT");
        // The engine applies the lock mode itself (LOCKED mirrors the bias, A§5.7.1).
        m_handleModel->gestureValues({{obj + u'*' + side + QStringLiteral("_BIAS"), m_previewSide.bias},
                                      {obj + u'*' + side + QStringLiteral("_WEIGHT"), m_previewSide.weight}});
        BezierHandle local = handleOf(k, curve);
        (m_dragSide < 0 ? local.left : local.right) = m_previewSide;
        if (local.lockMode != QLatin1String("SINGLE")) {
            HandleSide &o = m_dragSide < 0 ? local.right : local.left;
            o.bias = -m_previewSide.bias;
            if (local.lockMode == QLatin1String("LOCKED"))
                o.weight = m_previewSide.weight;
        }
        m_s->session()->setHandleLocal(k.handle, obj, local);
        update();
    }
}

void SplinePane::commitKeyMove()
{
    const Channel *c = channel();
    if (!c || m_dragKey < 0 || m_dragKey >= c->keys.size())
        return;
    const Key &k = c->keys[m_dragKey];
    if (k.handle.isEmpty())
        return;
    QStringList cmds;
    const double t = snapToField(m_previewT, m_s->rate());
    if (std::abs(t - k.data.time) > 1e-9)
        cmds << k.handle + QStringLiteral("*TIME SET ") + wireTime(t);
    const int curve = m_s->currentCurve();
    const double v = m_previewV;
    if (std::abs(v - curveValue(k.data, curve)) > 1e-9 && k.data.cls != QLatin1String("CKeyframePos")) {
        const QString &cls = k.data.cls;
        auto vecWith = [&](int n) {
            QStringList p;
            for (int i = 0; i < n; ++i)
                p << pv::num(i == curve ? v : k.data.values.value(i, i == 3 ? 1.0 : 0.0));
            return p.join(u' ');
        };
        if (cls == QLatin1String("CKeyframeFloat") || cls == QLatin1String("CKeyframeInt"))
            cmds << k.handle + QStringLiteral("*VALUE SET ") + pv::num(cls == QLatin1String("CKeyframeInt") ? std::round(v) : v);
        else if (cls == QLatin1String("CKeyframeRot"))
            cmds << k.handle + QStringLiteral("*XYZ SET ") + vecWith(3);
        else if (cls == QLatin1String("CKeyframeScale"))
            cmds << k.handle + QStringLiteral("*VALUE*") + QLatin1Char("XYZ"[std::clamp(curve, 0, 2)]) + QStringLiteral(" SET ") + pv::num(v);
        else if (cls == QLatin1String("CKeyframeColorRGBA"))
            cmds << k.handle + QStringLiteral("*VALUE SET ") + vecWith(4);
        else if (cls == QLatin1String("CKeyframeColorRGB"))
            cmds << k.handle + QStringLiteral("*VALUE SET ") + vecWith(3);
    }
    if (!cmds.isEmpty())
        m_s->session()->runBracket({k.handle}, QStringLiteral("Move Keyframe"), cmds);
}

void SplinePane::mouseReleaseEvent(QMouseEvent *)
{
    if (m_drag == Drag::Key)
        commitKeyMove();
    else if (m_drag == Drag::Handle && m_handleModel)
        m_handleModel->endGesture(); // one bracket "Keyframe Handles" on the key
    m_drag = Drag::None;
    m_dragKey = -1;
    update();
}

void SplinePane::wheelEvent(QWheelEvent *e)
{
    const double f = std::pow(1.25, e->angleDelta().y() / 120.0);
    if (e->modifiers() & Qt::ControlModifier) {
        const double v = valueAt(e->position().y());
        m_pxPerValue = std::clamp(m_pxPerValue * f, 1e-6, 1e6);
        m_vMid = v - (height() / 2.0 - e->position().y()) / m_pxPerValue;
        update();
    } else {
        m_s->zoomAround(e->position().x(), f);
    }
    e->accept();
}

void SplinePane::keyPressEvent(QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Insert:
        m_insHeld = true;
        return;
    case Qt::Key_A:
    case Qt::Key_S: {
        m_pxPerValue = std::clamp(m_pxPerValue * (e->key() == Qt::Key_A ? 1.25 : 0.8), 1e-6, 1e6);
        update();
        return;
    }
    case Qt::Key_D: {
        QStringList keys(m_s->selectedKeys().begin(), m_s->selectedKeys().end());
        m_s->session()->setInterpolation(keys, QStringLiteral("SMOOTH_SMOOTH")); // reset handles
        return;
    }
    case Qt::Key_1:
    case Qt::Key_2:
    case Qt::Key_3:
        m_s->setCurrentCurve(e->key() - Qt::Key_1);
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(e);
}

void SplinePane::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Insert)
        m_insHeld = false;
    QWidget::keyReleaseEvent(e);
}

} // namespace obc::stage
