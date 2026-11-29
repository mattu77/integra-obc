#include "KeyButton.h"

#include "Theme.h"
#include "model/AnimTime.h"
#include "model/StageSession.h"

#include <QContextMenuEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace obc::ui {

using namespace obc::anim;

namespace {
QPointer<StageSession> s_stage;
std::function<void(double)> s_seek;
std::function<void(const AnimField &)> s_show;
bool s_visible = true;
const QColor kOrange{0xe8, 0x96, 0x3a};
const QColor kGrey{0x8a, 0x8f, 0x96};
} // namespace

void KeyButton::setStage(StageSession *s)
{
    s_stage = s;
}

StageSession *KeyButton::stage()
{
    return s_stage;
}

void KeyButton::setSeekHandler(std::function<void(double)> fn)
{
    s_seek = std::move(fn);
}

void KeyButton::setShowInStageHandler(std::function<void(const AnimField &)> fn)
{
    s_show = std::move(fn);
}

void KeyButton::setVisibleByDefault(bool on)
{
    s_visible = on;
}

bool KeyButton::visibleByDefault()
{
    return s_visible;
}

KeyButton::KeyButton(FieldsFn fields, QWidget *parent)
    : QWidget(parent)
    , m_fields(std::move(fields))
{
    setObjectName(QStringLiteral("keyButton"));
    setFixedSize(14, 14);
    setCursor(Qt::PointingHandCursor);
    setVisible(s_visible);
    if (s_stage)
        connect(s_stage->index(), &AnimationIndex::changed, this, &KeyButton::refresh);
    refresh();
}

void KeyButton::refresh()
{
    StageSession *s = s_stage;
    const QList<AnimField> fs = fields();
    int keyed = 0, animated = 0, elsewhere = 0, total = 0;
    m_otherDirectors.clear();
    if (s) {
        for (const AnimField &f : fs) {
            const FieldStatus st = s->index()->status(f);
            if (st.state == FieldState::NotAnimatable)
                continue;
            ++total;
            switch (st.state) {
            case FieldState::Keyed:
                ++keyed;
                break;
            case FieldState::Animated:
                ++animated;
                break;
            case FieldState::AnimatedElsewhere:
                ++elsewhere;
                for (const QString &d : st.otherDirectors)
                    if (const Director *dir = s->model().director(d); dir && !m_otherDirectors.contains(dir->name))
                        m_otherDirectors << dir->name;
                break;
            default:
                break;
            }
        }
    }
    FieldState st = FieldState::NotAnimated;
    if (total == 0)
        st = FieldState::NotAnimatable;
    else if (keyed > 0)
        st = FieldState::Keyed;
    else if (animated > 0)
        st = FieldState::Animated;
    else if (elsewhere > 0)
        st = FieldState::AnimatedElsewhere;
    m_mixed = keyed > 0 && keyed < total;
    m_state = st;
    if (m_unkeyed && s && std::abs(s->activeTime() - m_unkeyedAt) > 1e-6)
        m_unkeyed = false; // the time change re-evaluated the property (A§5.10)
    if (st != FieldState::Animated && st != FieldState::Keyed)
        m_unkeyed = false;
    setToolTip(describe());
    if (m_label) {
        QFont f = m_label->font();
        const bool on = st == FieldState::Animated || st == FieldState::Keyed;
        if (f.underline() != on) {
            f.setUnderline(on);
            m_label->setFont(f);
        }
    }
    update();
}

QString KeyButton::describe() const
{
    StageSession *s = s_stage;
    const QList<AnimField> fs = fields();
    const QString what = fs.isEmpty() ? tr("Property") : fs.first().label;
    if (!s)
        return what;
    const Director *d = s->model().director(s->activeDirector());
    const QString dir = d ? d->name : tr("(no director)");
    const QString at = QString::number(s->activeTime(), 'f', 2) + QStringLiteral(" s");
    QString text;
    switch (m_state) {
    case FieldState::Keyed:
        text = m_mixed ? tr("%1 — partly keyed at %2 in %3").arg(what, at, dir) : tr("%1 — keyed at %2 in %3").arg(what, at, dir);
        break;
    case FieldState::Animated:
        text = tr("%1 — animated in %2, no key at %3").arg(what, dir, at);
        break;
    case FieldState::AnimatedElsewhere:
        text = tr("%1 — animated only in %2; click to key it in %3").arg(what, m_otherDirectors.join(QStringLiteral(", ")), dir);
        break;
    default:
        text = tr("%1 — not animated; click to set a key at %2 in %3").arg(what, at, dir);
        break;
    }
    if (m_unkeyed)
        text += tr("\nUnkeyed change: set a key or it is lost when the time changes");
    return text + tr("\nClick: set key · Shift+click: delete key · Right-click: more");
}

void KeyButton::markUnkeyedChange()
{
    if (m_state != FieldState::Animated && m_state != FieldState::Keyed)
        return;
    m_unkeyed = true;
    m_unkeyedAt = s_stage ? s_stage->activeTime() : 0;
    if (s_stage)
        emit s_stage->statusMessage(tr("Unkeyed change — set a key or it is lost when the time changes"));
    setToolTip(describe());
    update();
}

void KeyButton::click(Qt::KeyboardModifiers mods)
{
    StageSession *s = s_stage;
    if (!s)
        return;
    const QList<AnimField> fs = fields();
    if (fs.isEmpty())
        return;
    if (mods & Qt::ShiftModifier) {
        s->deleteFieldKeys(fs);
    } else {
        m_unkeyed = false;
        s->setFieldKeys(fs);
    }
    update();
}

void KeyButton::jumpKey(int dir)
{
    StageSession *s = s_stage;
    if (!s || !s_seek)
        return;
    const QList<AnimField> fs = fields();
    if (fs.isEmpty())
        return;
    const double now = s->activeTime();
    const double half = s->rate().halfField();
    double best = dir > 0 ? 1e300 : -1e300;
    bool found = false;
    for (double t : s->index()->keyTimes(fs.first())) {
        if (dir > 0 && t > now + half && t < best) {
            best = t;
            found = true;
        } else if (dir < 0 && t < now - half && t > best) {
            best = t;
            found = true;
        }
    }
    if (found)
        s_seek(best);
}

void KeyButton::showMenu(const QPoint &global)
{
    StageSession *s = s_stage;
    if (!s)
        return;
    const QList<AnimField> fs = fields();
    QMenu menu;
    const QString at = QString::number(s->activeTime(), 'f', 2) + QStringLiteral(" s");
    menu.addAction(tr("Set Key"), this, [this] { click(); });
    QAction *del = menu.addAction(tr("Delete Key at %1").arg(at), this, [this] { click(Qt::ShiftModifier); });
    del->setEnabled(m_state == FieldState::Keyed);
    menu.addSeparator();
    QAction *prev = menu.addAction(tr("Go to Previous Key"), this, [this] { jumpKey(-1); });
    QAction *next = menu.addAction(tr("Go to Next Key"), this, [this] { jumpKey(+1); });
    const bool animatedHere = m_state == FieldState::Keyed || m_state == FieldState::Animated;
    prev->setEnabled(animatedHere && s_seek);
    next->setEnabled(animatedHere && s_seek);
    QAction *show = menu.addAction(tr("Show in Stage"), this, [fs] {
        if (s_show && !fs.isEmpty())
            s_show(fs.first());
    });
    show->setEnabled(m_state != FieldState::NotAnimated && m_state != FieldState::NotAnimatable);
    menu.addSeparator();
    QAction *delAnim = menu.addAction(tr("Delete Animation of this Property"), this, [s, fs] { s->deleteFieldAnimation(fs); });
    delAnim->setEnabled(animatedHere);
    menu.exec(global);
}

void KeyButton::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) {
        click(e->modifiers());
        e->accept();
        return;
    }
    QWidget::mousePressEvent(e);
}

void KeyButton::contextMenuEvent(QContextMenuEvent *e)
{
    showMenu(e->globalPos());
    e->accept();
}

void KeyButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5);
    const QPointF c = r.center();
    QPainterPath diamond;
    diamond.moveTo(c.x(), r.top());
    diamond.lineTo(r.right(), c.y());
    diamond.lineTo(c.x(), r.bottom());
    diamond.lineTo(r.left(), c.y());
    diamond.closeSubpath();
    QColor col = kGrey;
    bool filled = false;
    switch (m_state) {
    case FieldState::Keyed:
        col = theme::kAccent;
        filled = true;
        break;
    case FieldState::Animated:
        col = theme::kAccent;
        break;
    case FieldState::AnimatedElsewhere:
        col = theme::kAccent;
        p.setOpacity(0.5);
        break;
    default:
        break;
    }
    if (m_unkeyed) {
        col = kOrange;
        filled = true;
    }
    p.setPen(QPen(col, 1.3));
    if (filled && m_mixed) {
        p.save();
        p.setClipRect(QRectF(r.left() - 1, r.top() - 1, c.x() - r.left() + 1, r.height() + 2));
        p.fillPath(diamond, col);
        p.restore();
    } else if (filled) {
        p.fillPath(diamond, col);
    }
    p.drawPath(diamond);
}

} // namespace obc::ui
