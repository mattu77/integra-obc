// OverflowRow (src/app/OverflowRow.cpp): the Scene Tree's top bar keeps its buttons inside
// the dock's width; the ones that do not fit go into the "»" menu, nothing overlaps.
#include "OverflowRow.h"

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QHBoxLayout>
#include <QMenu>
#include <QTest>
#include <QToolButton>

using obc::ui::OverflowRow;

class TstOverflowRow : public QObject
{
    Q_OBJECT
private:
    struct Bar {
        QWidget top;
        QComboBox *combo = nullptr;
        OverflowRow *row = nullptr;
        QToolButton *search = nullptr;
        QList<QToolButton *> buttons;
        int clicked = -1;
    };
    // The Scene Tree's layout: combo, row of ten buttons in five groups, search button.
    static void build(Bar &b)
    {
        auto *l = new QHBoxLayout(&b.top);
        l->setContentsMargins(4, 1, 4, 1);
        l->setSpacing(1);
        b.combo = new QComboBox(&b.top);
        b.combo->addItem(QStringLiteral("a_rather_long_scene_name"));
        b.combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        b.combo->setMinimumContentsLength(10);
        b.combo->setMaximumWidth(220);
        b.combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        l->addWidget(b.combo);
        b.row = new OverflowRow(&b.top);
        for (int i = 0; i < 10; ++i) {
            if (i && i % 2 == 0)
                b.row->addSeparator();
            auto *t = new QToolButton;
            t->setFixedSize(24, 24);
            t->setToolTip(QStringLiteral("Button %1").arg(i));
            QObject::connect(t, &QToolButton::clicked, &b.top, [&b, i] { b.clicked = i; });
            b.row->addButton(t);
            b.buttons << t;
        }
        l->addWidget(b.row, 1);
        b.search = new QToolButton(&b.top);
        b.search->setFixedSize(24, 24);
        l->addWidget(b.search);
    }
    static QList<QWidget *> visibleParts(Bar &b)
    {
        QList<QWidget *> out{b.combo};
        for (QToolButton *t : b.buttons)
            if (t->isVisible())
                out << t;
        if (b.row->overflowButton()->isVisible())
            out << b.row->overflowButton();
        out << b.search;
        return out;
    }

private slots:
    void wideShowsEverything()
    {
        Bar b;
        build(b);
        b.top.resize(700, 28);
        b.top.show();
        QVERIFY(QTest::qWaitForWindowExposed(&b.top));
        QTRY_VERIFY(b.row->hiddenButtons().isEmpty());
        QVERIFY(!b.row->overflowButton()->isVisible());
    }

    void narrowNothingOverlaps_data()
    {
        QTest::addColumn<int>("width");
        for (int w : {420, 340, 300, 260, 200, 160})
            QTest::addRow("%d", w) << w;
    }
    void narrowNothingOverlaps()
    {
        QFETCH(int, width);
        Bar b;
        build(b);
        b.top.resize(width, 28);
        b.top.show();
        QVERIFY(QTest::qWaitForWindowExposed(&b.top));
        QTest::qWait(50);
        const QList<QWidget *> parts = visibleParts(b);
        QRect prev;
        for (QWidget *w : parts) {
            const QRect r(w->mapTo(&b.top, QPoint(0, 0)), w->size());
            QVERIFY2(r.left() >= 0 && r.right() < b.top.width(), qPrintable(QStringLiteral("outside at %1").arg(width)));
            if (prev.isValid())
                QVERIFY2(r.left() > prev.right(), qPrintable(QStringLiteral("overlap at %1").arg(width)));
            prev = r;
        }
        // The combo keeps a usable width; hidden buttons are offered in the menu.
        QVERIFY(b.combo->width() >= 80);
        const QList<QAbstractButton *> hidden = b.row->hiddenButtons();
        QCOMPARE(b.row->overflowButton()->isVisible(), !hidden.isEmpty());
        if (width <= 340)
            QVERIFY(!hidden.isEmpty());
        // Hidden from the end: a hidden button is never followed by a shown one.
        bool seenHidden = false;
        for (QToolButton *t : b.buttons) {
            if (t->isHidden())
                seenHidden = true;
            else
                QVERIFY(!seenHidden);
        }
        emit b.row->overflowMenu()->aboutToShow();
        int actions = 0;
        for (QAction *a : b.row->overflowMenu()->actions())
            if (!a->isSeparator())
                ++actions;
        QCOMPARE(actions, int(hidden.size()));
    }

    void menuClicksTheButton()
    {
        Bar b;
        build(b);
        b.top.resize(260, 28);
        b.top.show();
        QVERIFY(QTest::qWaitForWindowExposed(&b.top));
        QTRY_VERIFY(!b.row->hiddenButtons().isEmpty());
        emit b.row->overflowMenu()->aboutToShow();
        QAction *last = nullptr;
        for (QAction *a : b.row->overflowMenu()->actions())
            if (!a->isSeparator())
                last = a;
        QVERIFY(last);
        QCOMPARE(last->text(), QStringLiteral("Button 9"));
        last->trigger();
        QCOMPARE(b.clicked, 9);
    }
};

QTEST_MAIN(TstOverflowRow)
#include "tst_overflow_row.moc"
