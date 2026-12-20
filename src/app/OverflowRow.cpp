#include "OverflowRow.h"

#include <QAbstractButton>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>

#include <algorithm>

namespace obc::ui {

OverflowRow::OverflowRow(QWidget *parent) : QWidget(parent)
{
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(1);
    m_layout->addStretch(1);
    m_more = new QToolButton(this);
    m_more->setObjectName(QStringLiteral("overflowButton"));
    m_more->setText(QStringLiteral("\u00BB"));
    m_more->setToolTip(tr("More buttons"));
    m_more->setAutoRaise(true);
    m_more->setFixedSize(16, 24);
    m_more->setPopupMode(QToolButton::InstantPopup);
    m_menu = new QMenu(m_more);
    m_more->setMenu(m_menu);
    connect(m_menu, &QMenu::aboutToShow, this, &OverflowRow::fillMenu);
    m_more->hide();
    m_layout->addWidget(m_more);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void OverflowRow::addButton(QAbstractButton *button, const QString &menuText)
{
    button->setParent(this);
    m_layout->insertWidget(int(m_items.size()), button);
    m_items.append({button, button, menuText});
    relayout();
}

void OverflowRow::addSeparator()
{
    auto *f = new QFrame(this);
    f->setObjectName(QStringLiteral("toolSeparator"));
    f->setFrameShape(QFrame::NoFrame);
    f->setFixedWidth(1);
    m_layout->insertWidget(int(m_items.size()), f);
    m_items.append({f, nullptr, QString()});
    relayout();
}

QList<QAbstractButton *> OverflowRow::hiddenButtons() const
{
    QList<QAbstractButton *> out;
    for (const Item &it : m_items)
        if (it.button && it.widget->isHidden())
            out << it.button;
    return out;
}

QSize OverflowRow::sizeHint() const
{
    int w = 0, h = m_more->sizeHint().height();
    for (const Item &it : m_items) {
        w += it.widget->sizeHint().width() + m_layout->spacing();
        h = std::max(h, it.widget->sizeHint().height());
    }
    return {w, h};
}

QSize OverflowRow::minimumSizeHint() const
{
    return {m_more->width(), m_more->sizeHint().height()};
}

void OverflowRow::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    relayout();
}

void OverflowRow::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    relayout();
}

void OverflowRow::relayout()
{
    const int spacing = m_layout->spacing();
    int total = 0;
    for (const Item &it : m_items)
        total += it.widget->sizeHint().width() + spacing;
    const bool overflow = total > width();
    const int available = overflow ? width() - m_more->width() - spacing : width();
    int used = 0;
    bool full = false;
    QList<bool> visible;
    for (const Item &it : m_items) {
        const int w = it.widget->sizeHint().width() + spacing;
        if (!full && used + w <= available) {
            used += w;
            visible << true;
        } else {
            full = true;
            visible << false;
        }
    }
    // No separator at the end of the visible part.
    for (qsizetype i = visible.size() - 1; i >= 0; --i) {
        if (!visible[i])
            continue;
        if (m_items[i].button)
            break;
        visible[i] = false;
    }
    bool anyHidden = false;
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        m_items[i].widget->setVisible(visible[i]);
        anyHidden = anyHidden || (!visible[i] && m_items[i].button);
    }
    m_more->setVisible(anyHidden);
}

void OverflowRow::fillMenu()
{
    m_menu->clear();
    bool separatorPending = false;
    for (const Item &it : m_items) {
        if (!it.widget->isHidden())
            continue;
        if (!it.button) {
            separatorPending = !m_menu->isEmpty();
            continue;
        }
        if (separatorPending) {
            m_menu->addSeparator();
            separatorPending = false;
        }
        QString text = it.text.isEmpty() ? it.button->toolTip() : it.text;
        QAction *a = m_menu->addAction(it.button->icon(), text);
        a->setEnabled(it.button->isEnabled());
        if (it.button->isCheckable()) {
            a->setCheckable(true);
            a->setChecked(it.button->isChecked());
        }
        QAbstractButton *b = it.button;
        connect(a, &QAction::triggered, b, [b] { b->click(); });
    }
}

} // namespace obc::ui
