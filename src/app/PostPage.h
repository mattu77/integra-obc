// The Post page (specs/output/post.md PR§6): replaces the workspace like the
// On Air page; opening it puts the renderer into post mode
// (`RENDERER*POST_MODE SET 1`), leaving it ends post mode. Every control sends
// its `RENDER_TO_DISK…` SET at once and the page reads the values back: the
// renderer holds the settings.
#pragma once

#include <QWidget>

class QComboBox;
class QGroupBox;
class QListWidget;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTimer;
class QWidget;

namespace obc {

class EngineBackend;
struct EngineReply;

class PostPage : public QWidget
{
    Q_OBJECT
public:
    explicit PostPage(EngineBackend *engine, QWidget *parent = nullptr);
    ~PostPage() override;

    void activate();   // POST_MODE 1, read everything
    void deactivate(); // POST_MODE 0
    bool isActive() const { return m_active; }
    bool isRecording() const { return m_recording; }
    QString statusText() const;

signals:
    void leaveRequested();

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    void send(const QString &command, std::function<void(const EngineReply &)> then = {});
    void set(const QString &location, const QString &value, bool refreshAfter = false);
    void refresh();
    void refreshPlugin();
    void refreshCodecs();
    void refreshEncoders();
    void refreshPixelCaps();
    void updateVisibility();
    void updateRate();
    void updateDuration();
    void sendClipName();
    void pollStatus();
    void setRecording(bool on);
    void showError(const QString &text);
    void refreshTemplates();
    void saveTemplate(const QString &name);
    void templateMenu(const QPoint &pos);
    void renameTemplate(const QString &name);
    void pollPreview();

    EngineBackend *m_engine;
    bool m_active = false;
    bool m_recording = false;
    double m_clock = 50;  // program ticks per second
    QString m_status;

    QLabel *m_banner = nullptr;
    QComboBox *m_plugin = nullptr, *m_container = nullptr, *m_codec = nullptr, *m_encoder = nullptr;
    QComboBox *m_frameFormat = nullptr, *m_pixel = nullptr, *m_alpha = nullptr;
    QSpinBox *m_quality = nullptr, *m_width = nullptr, *m_height = nullptr, *m_start = nullptr, *m_end = nullptr;
    QDoubleSpinBox *m_bitrate = nullptr;
    QLineEdit *m_dir = nullptr, *m_name = nullptr;
    QLabel *m_rate = nullptr, *m_duration = nullptr, *m_statusLabel = nullptr, *m_frameLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_record = nullptr, *m_stop = nullptr;
    QList<QWidget *> m_ffmpegRows, m_qualityRows, m_alphaRows;
    QList<QWidget *> m_form; // disabled while recording
    QTimer *m_poll = nullptr;
    QGroupBox *m_clipBox = nullptr;
    QListWidget *m_templates = nullptr;
    QPushButton *m_save = nullptr, *m_saveAs = nullptr;
    QString m_loadedTemplate;
    class PostPreview *m_preview = nullptr;
    qint64 m_previewFrame = -2;
    bool m_previewPending = false;
};

} // namespace obc
