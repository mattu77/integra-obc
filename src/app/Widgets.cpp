#include "Widgets.h"

#include "Theme.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace obc::ui {

QToolButton *toolButton(QWidget *parent, const QString &icon, const QString &tip, bool checkable, int iconPx)
{
    auto *b = new QToolButton(parent);
    b->setIcon(theme::icon(icon));
    b->setIconSize(QSize(iconPx, iconPx));
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setFixedSize(iconPx + 8, iconPx + 8);
    return b;
}

QFrame *separator(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("toolSeparator"));
    f->setFrameShape(QFrame::NoFrame);
    f->setFixedWidth(1);
    return f;
}

QLabel *placeholder(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setObjectName(QStringLiteral("placeholder"));
    l->setAlignment(Qt::AlignCenter);
    l->setWordWrap(true);
    return l;
}

QWidget *bar(const QString &objectName, QWidget *parent, int height)
{
    auto *w = new QWidget(parent);
    w->setObjectName(objectName);
    w->setAttribute(Qt::WA_StyledBackground, true);
    w->setFixedHeight(height);
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(4, 1, 4, 1);
    l->setSpacing(1);
    return w;
}

} // namespace obc::ui
