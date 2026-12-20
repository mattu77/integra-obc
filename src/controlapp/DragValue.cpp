#include "DragValue.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QSpinBox>

#include <algorithm>
#include <cmath>

namespace obc::control {

namespace {
// The editor's steps (NumberField::stepFor, ui/property-editors.md §1.4).
double stepFor(Qt::KeyboardModifiers mods, bool isFloat)
{
    const bool ctrl = mods & Qt::ControlModifier, shift = mods & Qt::ShiftModifier, alt = mods & Qt::AltModifier;
    double s = ctrl && shift ? 0.01 : ctrl ? 0.1 : alt && shift ? 100 : alt ? 10 : 1;
    return isFloat ? s : std::max(1.0, std::round(s));
}

class DragFilter : public QObject
{
public:
    explicit DragFilter(QAbstractSpinBox *box)
        : QObject(box)
        , m_box(box)
    {
    }

protected:
    bool eventFilter(QObject *, QEvent *e) override
    {
        switch (e->type()) {
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent *>(e);
            if (me->button() != Qt::LeftButton || !m_box->isEnabled() || m_box->isReadOnly())
                return false;
            m_pressed = true;
            m_dragging = false;
            m_press = m_last = me->globalPosition().toPoint();
            m_accum = 0;
            return false; // the line edit still places its cursor
        }
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(e);
            if (!m_pressed || !(me->buttons() & Qt::LeftButton))
                return false;
            const QPoint gp = me->globalPosition().toPoint();
            if (!m_dragging) {
                if ((gp - m_press).manhattanLength() < 3)
                    return false;
                m_dragging = true;
                m_last = m_press;
                if (QLineEdit *le = m_box->findChild<QLineEdit *>())
                    le->deselect();
                QApplication::setOverrideCursor(Qt::SizeHorCursor);
            }
            m_accum += double((gp.x() - m_last.x()) - (gp.y() - m_last.y()));
            m_last = gp;
            int steps = 0;
            while (std::abs(m_accum) >= 4.0) {
                const int dir = m_accum > 0 ? 1 : -1;
                steps += dir;
                m_accum -= dir * 4.0;
            }
            if (steps)
                apply(steps, me->modifiers());
            return true;
        }
        case QEvent::MouseButtonRelease: {
            if (!m_pressed)
                return false;
            m_pressed = false;
            if (!m_dragging)
                return false;
            m_dragging = false;
            QApplication::restoreOverrideCursor();
            emit m_box->editingFinished();
            return true;
        }
        default:
            return false;
        }
    }

private:
    void apply(int steps, Qt::KeyboardModifiers mods)
    {
        if (auto *d = qobject_cast<QDoubleSpinBox *>(m_box)) {
            d->setValue(d->value() + steps * stepFor(mods, true));
        } else if (auto *i = qobject_cast<QSpinBox *>(m_box)) {
            const double s = stepFor(mods, false);
            i->setValue(int(std::lround(double(i->value()) + steps * s)));
        }
    }

    QAbstractSpinBox *m_box;
    bool m_pressed = false;
    bool m_dragging = false;
    QPoint m_press, m_last;
    double m_accum = 0;
};
} // namespace

void enableDragValue(QAbstractSpinBox *box)
{
    if (!box || box->property("obcDragValue").toBool())
        return;
    box->setProperty("obcDragValue", true);
    if (QLineEdit *le = box->findChild<QLineEdit *>())
        le->installEventFilter(new DragFilter(box));
}

void enableDragValues(QWidget *root)
{
    if (!root)
        return;
    for (QAbstractSpinBox *b : root->findChildren<QAbstractSpinBox *>())
        enableDragValue(b);
}

void setCountSuffix(QSpinBox *box, const QString &one, const QString &many)
{
    const auto update = [box, one, many](int v) { box->setSuffix(v == 1 ? one : many); };
    update(box->value());
    QObject::connect(box, &QSpinBox::valueChanged, box, update);
}

} // namespace obc::control
