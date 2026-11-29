// The playback bar under the Scene Editor view (ui/stage-editor.md §6),
// replacing the M1 stub: Director popup, Lock Selection, Reverse, Go to
// Start, Start, Stop, Continue, Go to End, previous / next key, jump −/+, the
// frame field, Create Keyframe, Advance and the jump amount.
#pragma once

#include <QWidget>

class QLabel;
class QToolButton;

namespace obc::ui {
class NumberField;
}

namespace obc::stage {

class StageController;

class PlaybackBar : public QWidget
{
    Q_OBJECT
public:
    explicit PlaybackBar(StageController *controller, QWidget *parent = nullptr);
    void setRenderEngine(const QString &re);

    // Automation / inspection.
    QToolButton *playButton() const { return m_play; }
    QToolButton *stopButton() const { return m_stop; }
    QToolButton *keyButton() const { return m_createKey; }
    ui::NumberField *frameField() const { return m_frame; }

private:
    void updateFrame();
    void updateEnabled();
    void showDirectorPopup();
    double fromUnit(double v) const;
    double toUnit(double seconds) const;

    StageController *m_c;
    QLabel *m_layer = nullptr;
    QToolButton *m_director = nullptr;
    QToolButton *m_lock = nullptr;
    QToolButton *m_reverse = nullptr;
    QToolButton *m_toStart = nullptr;
    QToolButton *m_play = nullptr;
    QToolButton *m_stop = nullptr;
    QToolButton *m_continue = nullptr;
    QToolButton *m_toEnd = nullptr;
    QToolButton *m_prevKey = nullptr;
    QToolButton *m_minus = nullptr;
    QToolButton *m_plus = nullptr;
    QToolButton *m_nextKey = nullptr;
    QToolButton *m_createKey = nullptr;
    QToolButton *m_advance = nullptr;
    QLabel *m_unitLabel = nullptr;
    QLabel *m_jumpLabel = nullptr;
    ui::NumberField *m_frame = nullptr;
    ui::NumberField *m_jump = nullptr;
};

} // namespace obc::stage
