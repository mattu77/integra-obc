// The Clip section of the Media Asset panel (specs/render/clip-channels.md CL§7,
// clip-players.md CP§6): the clip of a Clip channel (Browse… rooted at the renderer's
// clip root), In / Out, the transport (to start, step, play, pause, stop), a seek bar
// with the position and length polled from STATUS, Autorun, Loop Mode, Upscale Luma,
// Repeat Mode, Speed and the 4-point loop. Every value is the command of CL§2.2–§2.3;
// the settings the scene stores go through the Media Asset session's undo brackets.
//
// ClipBrowserDialog: the files below the renderer's clip root, listed by the renderer
// (`CONFIGURATION*OBC_CLIPIN*LIST GET "<subdir>"`, CP§4.3), so a renderer on another
// machine is browsed, not the editor's disk; the selection's INFO (CL§2.6) is shown and
// the result is a `<clip_root>…` name. The original engine (no clip-channels
// capability): a local file dialog.
#pragma once

#include <QDialog>
#include <QHash>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSlider;
class QSpinBox;
class QTimer;
class QToolButton;

namespace obc {

class CommandBackend;
class MediaAssetSession;

// The parsed STATUS GET block (CL§2.6).
struct ClipStatus {
    qint64 duration = 0, position = 0, markIn = 0, markOut = 0;
    QString playMode, fileName, error;
    double frameRate = 0, outputFrameRate = 0;
    bool valid = false;
};
ClipStatus parseClipStatus(const QString &payload);
// `hh:mm:ss:ff` at `fps` of a time in seconds.
QString clipTimecode(double seconds, double fps);

class ClipBrowserDialog : public QDialog
{
    Q_OBJECT
public:
    ClipBrowserDialog(CommandBackend *link, const QString &scene, QWidget *parent = nullptr);
    // The chosen name (`<clip_root>sub/file.mov`), empty when cancelled.
    QString chosen() const { return m_chosen; }
    QListWidget *list() const { return m_list; }
    QString directory() const { return m_dir; }
    void open(const QString &subdir); // lists a directory below the root
    QLabel *info() const { return m_info; }

private:
    void showInfo(const QString &file);
    QPointer<CommandBackend> m_link;
    QString m_scene;
    QString m_dir;
    QString m_chosen;
    QListWidget *m_list = nullptr;
    QLabel *m_path = nullptr;
    QLabel *m_info = nullptr;
};

class ClipControls : public QWidget
{
    Q_OBJECT
public:
    ClipControls(CommandBackend *link, MediaAssetSession *media, QWidget *parent = nullptr);
    // The scene and its clip channel (1 … 32; 0: none).
    void setChannel(const QString &scene, int clip);
    int channel() const { return m_clip; }
    // Reads the stored settings and the player's state again.
    void reload();
    // One STATUS poll (the panel polls while shown).
    void poll();
    const ClipStatus &status() const { return m_status; }
    QLineEdit *clipEdit() const { return m_name; }
    QSlider *seekBar() const { return m_seek; }
    QLabel *positionLabel() const { return m_position; }
    // Sends `CONTROL <verb>` (PLAY PAUSE STOP INC_FRAME DEC_FRAME …).
    void control(const QString &verb);
    void loadClip(const QString &name);

signals:
    void statusMessage(const QString &text);

protected:
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    QString location() const;
    void setStored(const QString &property, const QString &value, const QString &label);
    void browse();
    void seekTo(int frame);

    QPointer<CommandBackend> m_link;
    MediaAssetSession *m_media;
    QString m_scene;
    int m_clip = 0;
    bool m_loading = false;
    ClipStatus m_status;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_in = nullptr, *m_out = nullptr;
    QLineEdit *m_loopIn = nullptr, *m_loopOut = nullptr;
    QSpinBox *m_loopCount = nullptr;
    QCheckBox *m_autorun = nullptr, *m_loopMode = nullptr, *m_upscale = nullptr;
    QComboBox *m_repeat = nullptr;
    QDoubleSpinBox *m_speed = nullptr;
    QSlider *m_seek = nullptr;
    QLabel *m_position = nullptr;
    QTimer *m_poll = nullptr;
    bool m_seeking = false;
};

} // namespace obc
