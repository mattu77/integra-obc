// A row of tool buttons that never paints over its neighbours: when the row is narrower
// than its buttons, the buttons that do not fit are hidden, from the end, and offered in a
// "»" menu at the right instead (the Scene Tree's top bar at the default dock width).
#pragma once

#include <QList>
#include <QString>
#include <QWidget>

class QAbstractButton;
class QHBoxLayout;
class QMenu;
class QToolButton;

namespace obc::ui {

class OverflowRow : public QWidget
{
    Q_OBJECT
public:
    explicit OverflowRow(QWidget *parent = nullptr);

    // A button of the row; in the menu it shows its icon and `menuText` (default: its tool
    // tip). The row owns the button.
    void addButton(QAbstractButton *button, const QString &menuText = QString());
    // A thin separator between groups (hidden with the group that follows it).
    void addSeparator();

    QToolButton *overflowButton() const { return m_more; }
    // The buttons hidden at the current width, in row order.
    QList<QAbstractButton *> hiddenButtons() const;
    // The menu the "»" button shows (rebuilt each time it opens).
    QMenu *overflowMenu() const { return m_menu; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;

private:
    struct Item {
        QWidget *widget = nullptr;
        QAbstractButton *button = nullptr; // null: a separator
        QString text;
    };
    void relayout();
    void fillMenu();

    QHBoxLayout *m_layout = nullptr;
    QToolButton *m_more = nullptr;
    QMenu *m_menu = nullptr;
    QList<Item> m_items;
};

} // namespace obc::ui
