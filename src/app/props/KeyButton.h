// Per-field key button of the property editors (ui/stage-editor.md §8): a
// small diamond at the right end of an animatable row. It shows whether the
// row's properties are animated / keyed at the current time in the active
// director, and sets or deletes keys through the StageSession (A§11).
#pragma once

#include "model/AnimationIndex.h"

#include <QPointer>
#include <QWidget>

#include <functional>

class QLabel;

namespace obc::anim {
class StageSession;
}

namespace obc::ui {

class KeyButton : public QWidget
{
    Q_OBJECT
public:
    // All fields of the row for every target (one per distinct channel).
    using FieldsFn = std::function<QList<anim::AnimField>()>;

    explicit KeyButton(FieldsFn fields, QWidget *parent = nullptr);

    // App-wide hooks (set by the main window; null in unit tests: no buttons).
    static void setStage(anim::StageSession *s);
    static anim::StageSession *stage();
    static void setSeekHandler(std::function<void(double stageTime)> fn);
    static void setShowInStageHandler(std::function<void(const anim::AnimField &)> fn);
    static void setVisibleByDefault(bool on);
    static bool visibleByDefault();

    QList<anim::AnimField> fields() const { return m_fields ? m_fields() : QList<anim::AnimField>{}; }
    // Aggregated state (Keyed only when every field is keyed).
    anim::FieldState state() const { return m_state; }
    bool mixed() const { return m_mixed; }
    bool unkeyedChange() const { return m_unkeyed; }
    QString describe() const;
    // The row label gets an accent underline while animated (ui §8.4).
    void setLabel(QLabel *l) { m_label = l; }

    // An edit of an animated field that was not keyed (ui §8.4).
    void markUnkeyedChange();
    void refresh();

    // In-process automation: exactly what a click does.
    void click(Qt::KeyboardModifiers mods = Qt::NoModifier);

    QSize sizeHint() const override { return {14, 14}; }
    QSize minimumSizeHint() const override { return {14, 14}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    void showMenu(const QPoint &global);
    void jumpKey(int dir);

    FieldsFn m_fields;
    anim::FieldState m_state = anim::FieldState::NotAnimated;
    bool m_mixed = false;
    bool m_unkeyed = false;
    double m_unkeyedAt = 0;
    QStringList m_otherDirectors;
    QPointer<QLabel> m_label;
};

} // namespace obc::ui
